// SPDX-License-Identifier: GPL-3.0-or-later
// The real Emuji, started twice, and closed from a terminal.
// instance_test <emuji> <fakesave core>
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <csignal>
#include <cstdio>
#include <functional>
#include <memory>
#include <unistd.h>

static int bad = 0;
static void check(bool ok, const char *what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    std::fflush(stdout);
    bad += !ok;
}
static QByteArray read(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
static void write(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size())
        qFatal("cannot write %s", qPrintable(path));
}
static bool wait(const std::function<bool()> &done, int ms = 20000)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 20);
    return done();
}

static QString g_emuji, g_dir, g_core;

struct Place {
    QString dir;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    explicit Place(const char *name)
        : dir(g_dir + u'/' + QLatin1String(name))
    {
        for (const char *d : {"cfg", "share", "cache", "run", "cores", "E/Games", "E/Saves", "E/Bios"})
            QDir().mkpath(dir + u'/' + QLatin1String(d));
        QFile::setPermissions(dir + QStringLiteral("/run"), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QFile::copy(g_core, dir + QStringLiteral("/cores/mgba_libretro.so"));
        write(dir + QStringLiteral("/cfg/emuji/emuji.conf"),
              "[onboarding]\nversion=2\n[folders]\nroot=" + dir.toUtf8() + "/E\n[library]\nautoCovers=false\n");
        write(game(1), "one" + QByteArray(1000, '1'));
        write(game(2), "two" + QByteArray(2000, '2'));
        const std::initializer_list<std::pair<const char *, QString>> vars = {
            {"XDG_CONFIG_HOME", dir + QStringLiteral("/cfg")}, {"XDG_DATA_HOME", dir + QStringLiteral("/share")},
            {"XDG_CACHE_HOME", dir + QStringLiteral("/cache")}, {"XDG_RUNTIME_DIR", dir + QStringLiteral("/run")},
            {"EMUJI_CORE_DIR", dir + QStringLiteral("/cores")}, {"SDL_AUDIODRIVER", QStringLiteral("dummy")},
            {"QT_QPA_PLATFORM", QStringLiteral("offscreen")}, {"QT_QUICK_BACKEND", QStringLiteral("software")},
            {"EMUJI_CORES_INDEX", QStringLiteral("http://127.0.0.1:1/")}};
        for (const auto &[name, value] : vars)
            env.insert(QLatin1String(name), value);
        for (const char *v : {"EMUJI_SMOKE_TEST", "FLATPAK_ID"})
            env.remove(QLatin1String(v));
    }
    QString game(int n) const { return QStringLiteral("%1/E/Games/Game %2.gba").arg(dir).arg(n); }
    QString state(int n) const { return QStringLiteral("%1/E/Saves/gba/States/Game %2/auto.state").arg(dir).arg(n); }
    std::unique_ptr<QProcess> start(const QStringList &args, bool ownGroup = false) const
    {
        auto p = std::make_unique<QProcess>();
        p->setProcessEnvironment(env);
        p->setWorkingDirectory(dir + QStringLiteral("/E/Games"));
        p->setStandardOutputFile(QProcess::nullDevice());
        p->setStandardErrorFile(QProcess::nullDevice());
        if (ownGroup)
            p->setChildProcessModifier([] { ::setpgid(0, 0); });
        p->start(g_emuji, args);
        p->waitForStarted();
        return p;
    }
    // The games being played by the Emuji of this place.
    QStringList playing() const
    {
        QStringList games;
        for (const QString &pid : QDir(QStringLiteral("/proc")).entryList(QDir::Dirs)) {
            if (pid.toInt() <= 0)
                continue;
            const QByteArray command = read(QStringLiteral("/proc/%1/cmdline").arg(pid));
            if (!command.contains("--core-host") || !command.contains(dir.toUtf8() + '/'))
                continue;
            for (const int n : {1, 2})
                if (command.contains(game(n).toUtf8()))
                    games << QString::number(n);
        }
        return games;
    }
};

static bool gone(QProcess &p, int ms = 20000)
{
    return wait([&] { return p.state() == QProcess::NotRunning; }, ms);
}

static void twice()
{
    const Place place("twice");
    const auto first = place.start({QStringLiteral("--no-resume"), place.game(1)});
    check(wait([&] { return place.playing() == QStringList{QStringLiteral("1")}; }), "(a game is being played)");
    wait([] { return false; }, 1500);
    const QString logPath = place.dir + QStringLiteral("/share/emuji/emuji.log");
    const QByteArray log = read(logPath);
    {
        const auto again = place.start({place.game(1)});
        check(gone(*again) && again->exitCode() == 0, "the same game opened again: the second Emuji leaves");
        check(place.playing() == QStringList{QStringLiteral("1")} && !QFile::exists(place.state(1)), "and the game goes on, untouched");
    }
    {
        // As a terminal would, from the folder the game is in.
        const auto other = place.start({QStringLiteral("--no-resume"), QStringLiteral("Game 2.gba")});
        check(gone(*other) && other->exitCode() == 0, "another game: the second Emuji leaves");
        check(wait([&] { return place.playing() == QStringList{QStringLiteral("2")}; }), "and the first plays it");
        check(QFile::exists(place.state(1)), "with the game before it saved");
    }
    {
        const auto plain = place.start({});
        check(gone(*plain) && place.playing() == QStringList{QStringLiteral("2")}, "started with no game: nothing but the window");
    }
    check(!log.isEmpty() && read(logPath).startsWith(log), "the log of the one that is open isn't started over");

    // Opened again while the first is closing: after it, not beside it.
    wait([] { return false; }, 1000);
    first->terminate();
    const auto next = place.start({QStringLiteral("--no-resume"), place.game(1)});
    check(gone(*first) && QFile::exists(place.state(2)), "closed: its game is saved");
    check(wait([&] { return place.playing() == QStringList{QStringLiteral("1")}; }), "one started meanwhile takes its place");
    // A crash leaves the meeting point behind.
    next->kill();
    gone(*next);
    wait([&] { return place.playing().isEmpty(); });
    const auto after = place.start({QStringLiteral("--no-resume"), place.game(2)});
    check(wait([&] { return place.playing() == QStringList{QStringLiteral("2")}; }), "after a crash Emuji starts as usual");
    // Two at the same moment.
    after->terminate();
    gone(*after);
    const auto a = place.start({QStringLiteral("--no-resume"), place.game(1)});
    const auto b = place.start({QStringLiteral("--no-resume"), place.game(1)});
    wait([&] { return a->state() == QProcess::NotRunning || b->state() == QProcess::NotRunning; });
    wait([&] { return !place.playing().isEmpty(); });
    check((a->state() == QProcess::NotRunning) != (b->state() == QProcess::NotRunning) && place.playing().size() == 1,
          "two starts at the same moment: one stays");
    // The checks from the command line don't care.
    const auto selftest = place.start({QStringLiteral("--selftest"), place.game(2), QStringLiteral("-n"), QStringLiteral("5")});
    const bool ended = gone(*selftest);
    const QStringList left = place.playing();
    if (!ended || left.size() != 1)
        std::printf("     (ended %d, code %d, playing %s)\n", ended, selftest->exitCode(), qPrintable(left.join(u',')));
    check(ended && left.size() == 1, "--selftest runs on its own");
    for (QProcess *p : {a.get(), b.get()}) {
        p->terminate();
        gone(*p);
    }
}

// The two can't talk to each other: one from a Flatpak, a system that allows no
// sockets, the first one hung. The saves still have one writer.
static void apart()
{
    Place place("apart");
    const auto first = place.start({QStringLiteral("--no-resume"), place.game(1)});
    check(wait([&] { return place.playing() == QStringList{QStringLiteral("1")}; }), "(a game is being played)");
    wait([] { return false; }, 1500);
    Place other = place;
    other.env.insert(QStringLiteral("XDG_RUNTIME_DIR"), place.dir + QStringLiteral("/run2"));
    QDir().mkpath(place.dir + QStringLiteral("/run2"));
    QFile::setPermissions(place.dir + QStringLiteral("/run2"), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    for (const int n : {1, 2}) {
        const auto second = other.start({QStringLiteral("--no-resume"), place.game(n)});
        wait([&] { return second->state() == QProcess::NotRunning || place.playing().size() > 1; }, 5000);
        check(second->state() == QProcess::Running && place.playing() == QStringList{QStringLiteral("1")},
              n == 1 ? "a second Emuji that can't see the first opens, but doesn't play the same game" : "nor another one: some emulators share their saves");
        second->terminate();
        gone(*second);
    }
    // Hung.
    if (first->processId() <= 0)
        return;
    ::kill(pid_t(first->processId()), SIGSTOP);
    {
        const auto second = place.start({QStringLiteral("--no-resume"), place.game(1)});
        wait([&] { return second->state() == QProcess::NotRunning || place.playing().size() > 1; }, 15000);
        check(second->state() == QProcess::Running && place.playing() == QStringList{QStringLiteral("1")}, "the first one hung: the same");
        second->terminate();
        gone(*second);
    }
    check(!QFile::exists(place.state(1)), "nothing written meanwhile");
    ::kill(pid_t(first->processId()), SIGCONT);
    first->terminate();
    check(gone(*first) && QFile::exists(place.state(1)), "the first one's save is written, whole");
    // Now free.
    const auto after = other.start({QStringLiteral("--no-resume"), place.game(2)});
    check(wait([&] { return place.playing() == QStringList{QStringLiteral("2")}; }), "closed, the other can play");
    after->terminate();
    gone(*after);
}

static void signalled(int sig, const char *what)
{
    const Place place(QByteArray("signal" + QByteArray::number(sig)).constData());
    const auto p = place.start({QStringLiteral("--no-resume"), place.game(1)}, true);
    wait([&] { return place.playing().size() == 1; });
    wait([] { return false; }, 1500);
    if (p->processId() > 0)
        ::kill(-pid_t(p->processId()), sig);
    check(gone(*p) && QFile::exists(place.state(1)), what);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir tmp;
    g_emuji = QFileInfo(app.arguments().value(1)).absoluteFilePath();
    g_core = QFileInfo(app.arguments().value(2)).absoluteFilePath();
    g_dir = tmp.path();
    twice();
    apart();
    signalled(SIGHUP, "terminal closed: the game is saved");
    signalled(SIGINT, "Ctrl+C: the game is saved");
    signalled(SIGTERM, "end of the session: the game is saved");
    return bad ? 1 : 0;
}
