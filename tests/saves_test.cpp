// SPDX-License-Identifier: GPL-3.0-or-later
// What must never be lost: battery saves, states, resume points.
// saves_test [<emuji> <fakesave core>]: with the two arguments (Linux) also
// whole games, played by a real core host.
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>

#include <cstdio>
#include <functional>
#include <tuple>

#include "core/Emulator.h"
#include "core/ResumeManifest.h"
#include "core/SaveFiles.h"
#include "core/SystemCatalog.h"
#include "full_disk.h"
#include "library/GameIdentity.h"

using namespace emuji;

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

static void files(const QString &dir)
{
    const QString a = dir + QStringLiteral("/a"), b = dir + QStringLiteral("/b");
    write(a, "old a");
    write(b, "old b");
    check(!saves::writeTogether({{a, "new a"}, {dir + QStringLiteral("/no such folder/c"), "c"}}) && read(a) == "old a",
          "one file can't be written: none is");
#ifdef __linux__
    bool written;
    {
        const FullDisk full(100); // nothing printed in here: that may be a file too
        written = saves::writeTogether({{a, "new a"}, {b, QByteArray(5000, 'b')}});
    }
    check(!written, "full disk: said");
    check(read(a) == "old a" && read(b) == "old b" && QDir(dir).entryList(QDir::Files).size() == 2,
          "full disk: the old files are all there, and nothing else");
#endif
    check(saves::writeTogether({{a, "new a"}, {b, "new b"}}) && read(a) == "new a" && read(b) == "new b", "room for all: all written");

    const QString srm = dir + QStringLiteral("/Game.srm");
    check(saves::keepCopy(srm, "12345") && read(srm + QStringLiteral("-5")) == "12345", "a copy is kept");
    check(saves::keepCopy(srm, "12345") && !QFile::exists(srm + QStringLiteral("-5-2")), "the same again: no second copy");
    check(saves::keepCopy(srm, "abcde") && read(srm + QStringLiteral("-5")) == "12345" && read(srm + QStringLiteral("-5-2")) == "abcde",
          "another of the same size: beside, not over");
}

static void playlists(const QString &dir)
{
    const QString lists = dir + QStringLiteral("/playlists"), games = dir + QStringLiteral("/Games");
    const QString d1 = games + QStringLiteral("/FF (Disc 1).bin"), d2 = games + QStringLiteral("/FF (Disc 2).bin");
    const QString own = lists + QStringLiteral("/psx/FF.m3u"), foreign = dir + QStringLiteral("/other/FF.m3u");
    write(d1, "one");
    write(d2, "two");
    for (const QString &l : {own, foreign})
        write(l, (d1 + u'\n' + d2 + u'\n').toUtf8());
    const QString states = dir + QStringLiteral("/states");
    write(resume::statePath(states), "state");
    write(resume::manifestPath(states), resume::build(own, QStringLiteral("Core 1"))); // as until 0.37.1: the list only
    resume::setOwnLists(lists);
    check(resume::gameFiles(own) == QStringList{own, d1, d2}, "Emuji's own list: the discs are the game's files");
    check(resume::gameFiles(foreign) == QStringList{foreign}, "a user's list still counts only inside its folder");
    check(resume::check(states, own, QStringLiteral("Core 1")) == resume::Status::Valid, "a multi-disc resume point from before is still good");
    write(resume::manifestPath(states), resume::build(own, QStringLiteral("Core 1")));
    check(resume::check(states, own, QStringLiteral("Core 1")) == resume::Status::Valid, "a new one is good");
    write(d2, "another disc two");
    check(resume::check(states, own, QStringLiteral("Core 1")) == resume::Status::Changed, "disc 2 replaced: noticed");
    check(resume::madeBy(states, QStringLiteral("auto")) == u"Core 1", "the resume point says which emulator made it");
}

static void renames(const QString &dir)
{
    using Games = QList<std::tuple<QString, QString, QString>>;
    const QString gba = dir + QStringLiteral("/gba/"), psx = dir + QStringLiteral("/psx/");
    write(gba + QStringLiteral("Saga.srm"), "saga");
    write(gba + QStringLiteral("Saga_1.srm"), "saga one");
    write(psx + QStringLiteral("Saga.srm"), "card");
    write(psx + QStringLiteral("Saga_1.mcd"), "card 1");
    const QString s = QStringLiteral("Saga"), s1 = QStringLiteral("Saga_1"), adv = QStringLiteral("Adventure");
    const QString G = QStringLiteral("gba"), P = QStringLiteral("psx"), f1 = QStringLiteral("f1"), f2 = QStringLiteral("f2"), f3 = QStringLiteral("f3");
    {
        GameIndex index(dir);
        index.reconcile(Games{{f1, G, s}, {f2, G, s1}, {f3, P, s}});
        check(index.reconcile(Games{{f1, G, adv}, {f2, G, s1}, {f3, P, adv}}).size() == 2, "two games renamed");
        index.save();
    }
    check(read(gba + QStringLiteral("Adventure.srm")) == "saga", "the save follows its game");
    check(read(gba + QStringLiteral("Saga_1.srm")) == "saga one", "Saga renamed: the save of Saga_1 stays where it is");
    check(read(psx + QStringLiteral("Adventure_1.mcd")) == "card 1", "a PlayStation memory card follows its game");

    // A move that fails (here: a name too long for the disk, with its ending).
    const QString tooLong(253, u'x');
    {
        GameIndex index(dir);
        check(index.reconcile(Games{{f1, G, tooLong}}).isEmpty(), "a rename whose save can't be moved is not reported as done");
        index.save();
    }
    check(read(gba + QStringLiteral("Adventure.srm")) == "saga", "its save is still there");
    {
        GameIndex index(dir);
        const auto again = index.reconcile(Games{{f1, G, QStringLiteral("Later")}});
        check(again.size() == 1 && read(gba + QStringLiteral("Later.srm")) == "saga", "and follows as soon as it can");
        index.save();
    }
    write(gba + QStringLiteral("Taken.srm"), "played already");
    {
        GameIndex index(dir);
        index.reconcile(Games{{f1, G, QStringLiteral("Taken")}});
    }
    check(read(gba + QStringLiteral("Taken.srm")) == "played already" && read(gba + QStringLiteral("Later.srm")) == "saga",
          "a save already at the new name: both are kept");
}

#ifdef __linux__
#include <sys/resource.h>

static bool wait(const std::function<bool()> &done, int ms)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return done();
}

static pid_t child()
{
    QDirIterator it(QStringLiteral("/proc/self/task"), QDir::Dirs | QDir::NoDotAndDotDot);
    while (it.hasNext())
        if (const int pid = read(it.next() + QStringLiteral("/children")).split(' ').first().toInt())
            return pid;
    return 0;
}

static void played(const QString &dir, const QString &emuji, const QString &core)
{
    const QString cores = dir + QStringLiteral("/cores"), data = dir + QStringLiteral("/Saves"), log = dir + QStringLiteral("/loaded");
    QDir().mkpath(cores);
    QFile::copy(core, cores + QStringLiteral("/mgba_libretro.so"));
    qputenv("EMUJI_CORE_HOST", emuji.toLocal8Bit());
    qputenv("EMUJI_CORE_DIR", cores.toLocal8Bit());
    qputenv("EMUJI_DATA_DIR", data.toLocal8Bit());
    qputenv("XDG_DATA_HOME", (dir + QStringLiteral("/share")).toLocal8Bit());
    qputenv("FAKE_LOG", log.toLocal8Bit());
    qputenv("SDL_AUDIODRIVER", "dummy");
    const QString game = dir + QStringLiteral("/Game.gba");
    write(game, QByteArray(1024, 'g'));
    const QString states = data + QStringLiteral("/gba/States/Game"), srm = data + QStringLiteral("/gba/Game.srm");
    auto set = [&states] {
        QList<QByteArray> all;
        for (const char *f : {"auto.state", "auto.manifest", "auto.png", "slot1.state", "slot1.core", "slot1.png"})
            all << read(states + u'/' + QLatin1String(f));
        return all;
    };

    QStringList said;
    std::signal(SIGXFSZ, SIG_IGN); // the core host inherits it
    Emulator emu;
    int saved = -1;
    QObject::connect(&emu, &Emulator::message, [&said](const QString &m) { said << m; });
    QObject::connect(&emu, &Emulator::stateSaved, [&saved](const QString &, bool ok) { saved = ok; });
    auto play = [&](const char *version) {
        qputenv("FAKE_VERSION", version);
        said.clear();
        saved = -1;
        const bool ok = emu.start(game, false);
        QElapsedTimer t;
        t.start();
        wait([&t] { return t.elapsed() > 1200; }, 3000);
        return ok && emu.running();
    };

    // Version 1 leaves a resume point and a quick save.
    check(play("1"), "a game runs");
    emu.saveState(1);
    wait([&saved] { return saved >= 0; }, 5000);
    emu.stopAndWait();
    const auto first = set();
    check(saved == 1 && !first.contains(QByteArray()), "quick save and resume point written, with their notes and pictures");
    check(resume::madeBy(states, QStringLiteral("auto")) == u"fakesave 1", "the resume point names version 1");

    // Version 2: neither can be loaded, from the saves window either.
    check(play("2"), "the emulator is updated");
    for (const char *name : {"auto", "slot1"}) {
        said.clear();
        emu.loadStateNamed(QLatin1String(name));
        wait([&said] { return !said.isEmpty(); }, 5000);
        check(said.value(0).contains(u"another version") && !QFile::exists(log),
              name[0] == 'a' ? "a resume point of version 1 is refused" : "a quick save of version 1 is refused");
    }

    // The disk fills up while playing: small files still fit, states don't.
    emu.saveState(1);
    saved = -1;
    wait([&saved] { return saved >= 0; }, 5000);
    const auto before = set();
    const rlimit small{4096, RLIM_INFINITY};
    check(child() > 0 && prlimit(child(), RLIMIT_FSIZE, &small, nullptr) == 0, "(the disk of the core host is full)");
    saved = -1;
    emu.saveState(1);
    wait([&saved] { return saved >= 0; }, 5000);
    check(saved == 0 && set() == before, "full disk: the quick save is as it was, picture included");
    said.clear();
    emu.stopAndWait();
    check(set() == before, "full disk at the end: the resume point is as it was, all of it");
    check(said.join(u' ').contains(u"resume point could not be saved"), "and it is said");
    check(read(srm).size() == 1024, "the game's own save, small, is written");

    // The same version again: loads.
    check(play("1"), "version 1 again");
    emu.loadStateNamed(QStringLiteral("auto"));
    check(wait([&log] { return QFile::exists(log); }, 5000), "its own resume point is loaded");
    emu.stopAndWait();

    // An emulator with less battery memory than the save has.
    const QByteArray big = QByteArray(32768, 'S');
    write(srm, big);
    qputenv("FAKE_SRAM", "8192");
    check(play("1"), "an emulator with a smaller save memory");
    emu.stopAndWait();
    check(read(srm).size() == 8192 && read(srm).mid(1, 100) == QByteArray(100, 'S'), "it reads what it can and writes its own size");
    check(read(srm + QStringLiteral("-32768")) == big, "the whole original is kept beside");
}
#endif

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir tmp;
    QDir().mkpath(tmp.filePath(QStringLiteral("files")));
    files(tmp.filePath(QStringLiteral("files")));
    playlists(tmp.filePath(QStringLiteral("lists")));
    renames(tmp.filePath(QStringLiteral("names")));
#ifdef __linux__
    if (argc == 3)
        played(tmp.filePath(QStringLiteral("play")), app.arguments().at(1), app.arguments().at(2));
#endif
    return bad ? 1 : 0;
}
