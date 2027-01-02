// SPDX-License-Identifier: GPL-3.0-or-later
// A real core host with a fake emulator, from the outside: does the game run
// at its own speed, do keys get through, what happens to a resume point.
// host_test <emuji> <fakesave core>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <functional>
#include <thread>

#include "isolate.h"
#include "core/CoreTags.h"
#include "core/Emulator.h"
#include "core/OldCores.h"
#include "core/ResumeManifest.h"
#include "core/SystemCatalog.h"
#include "core/Platform.h"
#include "core/StateFile.h"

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
static bool wait(const std::function<bool()> &done, int ms)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 10);
    return done();
}
static void spin(int ms)
{
    wait([] { return false; }, ms);
}

namespace {
// A screen of 60 Hz showing the game.
struct Screen {
    std::atomic<bool> off{false};
    std::thread thread;
    explicit Screen(Emulator &emu)
        : thread([this, &emu] {
            auto next = std::chrono::steady_clock::now();
            while (!off) {
                next += std::chrono::microseconds(16667);
                std::this_thread::sleep_until(next);
                emu.vsyncTick();
            }
        })
    {
    }
    ~Screen()
    {
        off = true;
        thread.join();
    }
};
} // namespace

static QString g_dir, g_game, g_count;

static int frames()
{
    for (int i = 0; i < 50; ++i) // it may be being written
        if (const int n = read(g_count).split(' ').value(0).toInt())
            return n;
    return 0;
}

static void speed()
{
    struct Case {
        const char *from, *to, *sound;
        bool geometry;
        double expected;
        const char *what;
    };
    for (const Case &c : {Case{"60", nullptr, nullptr, false, 60, "60 Hz, all along"},
                          Case{"60", "50", nullptr, false, 50, "from 60 to 50 Hz after the start (European PlayStation 2 games)"},
                          Case{"50", "60", nullptr, false, 60, "from 50 to 60 Hz"},
                          Case{"60", "50", nullptr, true, 50, "to 50 Hz, said with the picture's size only (Dolphin)"},
                          Case{"60", "50", "32000", false, 50, "to 50 Hz, and another sound rate"}}) {
        qputenv("FAKE_FPS", c.from);
        c.to ? qputenv("FAKE_NEW_FPS", c.to) : qunsetenv("FAKE_NEW_FPS");
        c.sound ? qputenv("FAKE_NEW_SOUND", c.sound) : qunsetenv("FAKE_NEW_SOUND");
        c.geometry ? qputenv("FAKE_GEOMETRY_ONLY", "1") : qunsetenv("FAKE_GEOMETRY_ONLY");
        Emulator emu;
        emu.setDisplayRate(60);
        emu.start(g_game, false);
        double rate = 0;
        {
            Screen screen(emu);
            spin(2500);
            // A busy machine may lose some frames: measured again then. A game
            // at the wrong speed (60 for 50) is wrong every time.
            for (int attempt = 0; attempt < 3 && std::abs(rate - c.expected) >= 2.5; ++attempt) {
                const int before = frames();
                QElapsedTimer t;
                t.start();
                spin(4000);
                rate = (frames() - before) * 1000.0 / double(t.elapsed());
            }
        }
        emu.stopAndWait();
        std::printf("     (%.1f a second)\n", rate);
#ifdef __APPLE__
        // SDL's pretend sound card sleeps from one piece to the next, and a
        // Mac's sleeps are a little long: slower by that, never by more.
        check(rate < c.expected + 2.5 && rate > c.expected * 0.88, c.what);
#else
        check(std::abs(rate - c.expected) < 2.5, c.what);
#endif
    }
    for (const char *v : {"FAKE_FPS", "FAKE_NEW_FPS", "FAKE_NEW_SOUND", "FAKE_GEOMETRY_ONLY"})
        qunsetenv(v);
}

// A resume point the game didn't start from is never lost, and the user knows
// before choosing.
static void resumePoints()
{
    const QString data = g_dir + QStringLiteral("/Saves/gba/States/"), core = g_dir + QStringLiteral("/cores/mgba") + platform::coreSuffix();
    int n = 0;
    QString game, at;
    QStringList said;
    Emulator emu;
    QObject::connect(&emu, &Emulator::message, [&said](const QString &m) { said << m; });
    auto touch = [](const QString &path, qint64 ms) {
        QFile f(path);
        if (f.open(QIODevice::ReadWrite))
            f.setFileTime(QDateTime::fromMSecsSinceEpoch(ms), QFileDevice::FileModificationTime);
    };
    auto version = [&](const char *v) { // another build: another file
        qputenv("FAKE_VERSION", v);
        touch(core, 1700000000000 + v[0] * 100000);
    };
    auto fresh = [&] {
        const QString name = QStringLiteral("R%1").arg(++n);
        game = g_dir + u'/' + name + QStringLiteral(".gba");
        at = data + name;
        write(game, QByteArray(1024, char('a' + n)));
    };
    auto play = [&](bool resume, int ms = 700) {
        said.clear();
        emu.start(game, resume);
        spin(ms);
        emu.stopAndWait();
    };
    auto state = [&] { return read(at + QStringLiteral("/auto.state")); };
    auto status = [&] { return emu.resumeInfo(game).value(QStringLiteral("status")).toString(); };
    // The point is somewhere among the saves, with its picture and a title.
    auto kept = [&](const QByteArray &point, const char *prefix) {
        const QDir dir(at);
        for (const QString &f : dir.entryList({QLatin1String(prefix) + QStringLiteral("*.state")}, QDir::Files)) {
            const QString name = QFileInfo(f).completeBaseName();
            if (read(dir.filePath(f)) == point)
                return !state::picture(at, name).isEmpty() && read(dir.filePath(name + QStringLiteral(".json"))).contains("title");
        }
        return false;
    };
    qputenv("FAKE_COUNT", "");

    // The emulator is updated.
    fresh();
    version("1");
    play(false);
    QByteArray point = state();
    check(!point.isEmpty() && status() == u"valid", "the same emulator: can be resumed");
    version("2");
    check(status() == u"updated" && !emu.resumeInfo(game).value(QStringLiteral("date")).toString().isEmpty(),
          "the emulator was updated: known before the game starts");
    play(true);
    check(said.join(u' ').contains(u"stays among") && kept(point, "resume-") && state() != point && status() == u"valid",
          "started all the same: the old point is among the saves, the new one is made");

    // The emulator refuses the state.
    fresh();
    play(false);
    point = state();
    qputenv("FAKE_REFUSE", "1");
    play(true, 900);
    qunsetenv("FAKE_REFUSE");
    check(said.join(u' ').contains(u"could not be loaded") && kept(point, "resume-"), "a state the emulator refuses: said, and kept");

    // Resumed: nothing to keep.
    fresh();
    play(false);
    play(true, 900);
    check(QDir(at).entryList({QStringLiteral("*.state")}, QDir::Files) == QStringList{QStringLiteral("auto.state")}, "resumed: the point goes on, no copies");

    // Start over, by choice: the last three are kept.
    QList<QByteArray> points;
    for (int i = 0; i < 5; ++i) {
        points << state();
        play(false, 500 + i * 60);
        spin(1100); // the names have the second in them
    }
    check(kept(points[4], "before-") && kept(points[2], "before-") && !kept(points[1], "before-")
              && QDir(at).entryList({QStringLiteral("before-*.state")}, QDir::Files).size() == 3,
          "started over by choice: the last three points are kept");

    // An error while loading.
    fresh();
    play(false);
    point = state();
    qputenv("FAKE_LOAD_ERROR", "1");
    play(false);
    check(state() == point && said.join(u' ').contains(u"No resume point was made"), "an error while loading, closed soon: no point is made, and it is said");
    if (state() != point || !said.join(u' ').contains(u"No resume point was made"))
        std::printf("     the point %s, said: %s\n", state() == point ? "as it was" : "another", qPrintable(said.join(u" | ")));
    // Played for a minute (of the game: here they are short).
    said.clear();
    QFile::remove(g_count);
    qputenv("FAKE_COUNT", QFile::encodeName(g_count));
    emu.start(game, false);
    emu.setFastForward(true);
    // By its frames, not by the clock: a slow computer can't keep up.
    int run = 0;
    wait([&] { return (run = frames()) >= 3700; }, 120000);
    std::printf("     %d frames played\n", run);
    emu.stopAndWait();
    check(state() != point && !said.join(u' ').contains(u"No resume point"), "but played for a minute, it is surely the game: its point is made");
    point = state();
    play(true, 900);
    qunsetenv("FAKE_LOAD_ERROR");
    check(state() != point && said.join(u' ').contains(u"Resumed"), "but a game that resumed is running: its point is made");

    // Dates.
    fresh();
    play(false);
    const qint64 date = QFileInfo(game).lastModified().toMSecsSinceEpoch();
    touch(game, date / 1000 * 1000);
    check(status() == u"valid", "the date rounded to the second by a copy: the same game");
    touch(game, date + 3600 * 1000);
    check(status() == u"valid", "another date, the same content: the same game");
    const QByteArray content = read(game);
    write(game, QByteArray(1024, 'z'));
    touch(game, date + 9000);
    check(status() == u"changed", "the same size, another content: changed");
    write(game, content);
    touch(game, date + 5000);
    QFile::rename(game, g_dir + QStringLiteral("/Renamed.gba"));
    QDir().rename(at, data + QStringLiteral("Renamed"));
    game = g_dir + QStringLiteral("/Renamed.gba");
    at = data + QStringLiteral("Renamed");
    check(status() == u"valid", "renamed, with its saves: still good");
    // Changed, and started: kept.
    point = state();
    write(game, QByteArray(1024, 'z'));
    touch(game, date + 9000);
    play(true);
    check(kept(point, "resume-"), "played with other files: the point of the first is kept");
    qputenv("FAKE_COUNT", g_count.toLocal8Bit());
}

// Updates of the emulator, one after the other: every quick save goes on
// opening, each with the version that made it.
static void oldEmulators()
{
    const QString core = g_dir + QStringLiteral("/cores/mgba") + platform::coreSuffix();
    const QString game = g_dir + QStringLiteral("/Updates.gba");
    const QString at = g_dir + QStringLiteral("/Saves/gba/States/Updates");
    write(game, QByteArray(1024, 'u'));
    int n = 0;
    auto install = [&](const char *commit) { // what an update does
        check(OldCores::keep(core), "(the version before is kept)");
        write(core + QStringLiteral(".json"), QByteArray(R"({"commit":")") + commit + R"("})");
        QFile f(core); // another file: another date
        if (f.open(QIODevice::ReadWrite))
            f.setFileTime(QDateTime::fromMSecsSinceEpoch(1710000000000 + ++n * 100000), QFileDevice::FileModificationTime);
    };
    Emulator emu;
    QStringList said;
    QObject::connect(&emu, &Emulator::message, [&said](const QString &m) { said << m; });
    // As Main.qml does.
    QObject::connect(&emu, &Emulator::restartIntoState, [&](const QString &id, const QString &state) { emu.start(game, false, id, state); });
    auto madeBy = [&](const char *name) { return resume::madeBy(at, QLatin1String(name)); };
    auto wasLoaded = [&](const QString &name) {
        said.clear();
        emu.loadStateNamed(name);
        return wait([&] { return said.join(u' ').contains(u"Save loaded"); }, 5000);
    };

    write(core + QStringLiteral(".json"), R"({"commit":"aaaaaaaaaaaa"})");
    emu.start(game, false);
    spin(700);
    emu.saveState(1);
    spin(500);
    emu.stopAndWait();
    const QByteArray first = read(at + QStringLiteral("/slot1.state")), point = read(at + QStringLiteral("/auto.state"));
    install("bbbbbbbbbbbb");
    check(emu.resumeInfo(game).value(QStringLiteral("status")).toString() == u"valid", "updated: the game can still be resumed");
    install("cccccccccccc");
    install("dddddddddddd");
    check(emu.resumeInfo(game).value(QStringLiteral("status")).toString() == u"valid", "after three updates as well");

    said.clear();
    emu.start(game, true);
    check(wait([&] { return said.join(u' ').contains(u"Resumed"); }, 5000), "and it is, with the version it was left with");
    emu.stopAndWait();
    check(madeBy("auto").contains(u"aaaaaaa"), "which it goes on with");

    // From the beginning: the new version. A save of the first one from there.
    emu.start(game, false);
    spin(700);
    emu.saveState(2);
    spin(500);
    check(madeBy("slot2").contains(u"ddddddd"), "started over: the version installed");
    said.clear();
    emu.loadState(1);
    check(wait([&] { return said.join(u' ').contains(u"the version of the emulator that made it"); }, 5000), "a quick save of three updates ago is loaded");
    check(read(at + QStringLiteral("/slot1.state")) == first, "and untouched");
    check(wasLoaded(QStringLiteral("slot2")), "and back to one of the new version");
    emu.stopAndWait();

    // The points closed games leave are saves too, also while they are opened.
    const QDir dir(at);
    const QStringList left = dir.entryList({QStringLiteral("before-*.state")}, QDir::Files, QDir::Name);
    QString oldest;
    for (const QString &f : left)
        if (read(dir.filePath(f)).size() && resume::madeBy(at, QFileInfo(f).completeBaseName()).contains(u"aaaaaaa"))
            oldest = QFileInfo(f).completeBaseName();
    check(!oldest.isEmpty(), "(a point of the first version is among the saves)");
    emu.start(game, false);
    spin(700);
    const QByteArray content = read(dir.filePath(oldest + QStringLiteral(".state")));
    check(wasLoaded(oldest), "a point left by starting over opens too");
    emu.stopAndWait();
    bool there = false;
    for (const QString &f : dir.entryList({QStringLiteral("resume-*.state")}, QDir::Files))
        there |= read(dir.filePath(f)) == content;
    check(there, "and isn't tidied away by its own opening");

    // Its version is nowhere: asked for, the save stays.
    QString needed;
    QObject::connect(&emu, &Emulator::olderCoreNeeded, [&](const QString &, const QString &made) { needed = made; });
    QDir(QDir(Paths::userCoreDir()).filePath(QStringLiteral("previous"))).removeRecursively();
    emu.start(game, false);
    spin(700);
    said.clear();
    emu.loadState(1);
    check(needed.contains(u"aaaaaaa") && read(at + QStringLiteral("/slot1.state")) == first, "without that version: it is asked for, and the save is left alone");
    emu.stopAndWait();
    QFile::remove(core + QStringLiteral(".json"));

    // A damaged emulator is told at once, with no window of the system's.
#ifdef _WIN32
    const QByteArray broken = "MZ and nothing else";
#else
    const QByteArray broken = "\x7f" "ELF and nothing else";
#endif
    const QString file = g_dir + QStringLiteral("/broken") + platform::coreSuffix();
    write(file, broken);
    QElapsedTimer t;
    t.start();
    check(CoreTags::of(file, g_dir, qEnvironmentVariable("EMUJI_CORE_HOST")).isEmpty() && t.elapsed() < 6000, "a damaged emulator: an error, not a wait");

    // Many kept, and none of them answers: the window waits once, and not for each.
#ifndef _WIN32
    const QString mute = g_dir + QStringLiteral("/mute.sh");
    write(mute, "#!/bin/sh\nexec sleep 60\n");
    QFile::setPermissions(mute, QFile::ReadOwner | QFile::ExeOwner);
    for (int i = 0; i < 6; ++i)
        write(Paths::userCoreDir() + QStringLiteral("/previous/%1/mgba").arg(i) + platform::coreSuffix(), broken + QByteArray::number(i));
    write(core + QStringLiteral(".json"), R"({"commit":"eeeeeeeeeeee"})");
    const SystemDef *gba = SystemCatalog::instance().byId(QStringLiteral("gba"));
    t.start();
    OldCores::thatMade(QStringLiteral("fakesave 1 aaaaaaa"), *gba, mute);
    const qint64 once = t.restart();
    OldCores::thatMade(QStringLiteral("fakesave 1 aaaaaaa"), *gba, mute);
    std::printf("     (%lld ms, then %lld)\n", static_cast<long long>(once), static_cast<long long>(t.elapsed()));
    check(once < 13000, "emulators that don't answer: a limit for all of them together");
    QDir(Paths::userCoreDir() + QStringLiteral("/previous")).removeRecursively();
    QFile::remove(core + QStringLiteral(".json"));
#endif
}

#ifdef __linux__
// The emulator stops answering for a while (loading, a slow disk).
static int childPid()
{
    for (const QString &t : QDir(QStringLiteral("/proc/self/task")).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        if (const int pid = read(QStringLiteral("/proc/self/task/%1/children").arg(t)).split(' ').first().toInt())
            return pid;
    return -1;
}

// What doesn't start or doesn't end: said, and over by itself. (An alarm:
// what is looked for here is an app that never answers again.)
static void noEnd()
{
    std::signal(SIGALRM, [](int) {
        static const char text[] = "FAIL the app itself is stuck\n";
        (void)!write(1, text, sizeof text - 1);
        _exit(1);
    });
    {
        // Emuji's program gone from its place: updated while it was open.
        const QByteArray host = qgetenv("EMUJI_CORE_HOST");
        qputenv("EMUJI_CORE_HOST", QFile::encodeName(g_dir + QStringLiteral("/not there")));
        Emulator emu;
        alarm(10);
        const bool started = emu.start(g_game, false);
        alarm(0);
        check(!started && !emu.running() && !emu.errorString().isEmpty(), "the emulator's process can't start: said, and nothing hangs");
        qputenv("EMUJI_CORE_HOST", host);
        check(emu.start(g_game, false), "and the next one starts");
        emu.stopAndWait();
    }
    {
        qputenv("FAKE_HANG_END", "1");
        Emulator emu;
        emu.start(g_game, false);
        Screen screen(emu);
        spin(1500);
        emu.stop();
        check(wait([&] { return !emu.running(); }, 14000) && emu.errorString().isEmpty(), "saved, then stuck while closing: ended, and no error");
        qunsetenv("FAKE_HANG_END");
        emu.stopAndWait();
    }
    {
        Emulator emu;
        emu.start(g_game, false);
        Screen screen(emu);
        spin(1500);
        const int pid = childPid();
        check(pid > 0 && kill(pid, SIGSTOP) == 0, "(the emulator is stopped)");
        emu.stop();
        check(wait([&] { return !emu.running(); }, 20000) && !emu.errorString().isEmpty(), "closed while it doesn't answer: ended after a while, and said");
        if (emu.running())
            kill(pid, SIGCONT);
        emu.stopAndWait();
        check(emu.start(g_game, false), "and the game starts again");
        emu.stopAndWait();
    }
}

static void stuck()
{
    auto start = [] { return read(g_count).trimmed().split(' ').value(1); };
    Emulator emu;
    emu.setKeyMaps({{QStringLiteral("nintendo"), {{int(Qt::Key_Return), 1u << 3}}}});
    emu.setDisplayRate(60);
    emu.start(g_game, false);
    Screen screen(emu);
    spin(1500);
    emu.keyEvent(Qt::Key_Return, true);
    check(wait([&] { return start() == "1"; }, 3000), "a key pressed is seen by the game");
    const int pid = childPid();
    check(pid > 0 && kill(pid, SIGSTOP) == 0, "(the emulator is stopped)");
    spin(5000);
    QElapsedTimer t;
    t.start();
    emu.keyEvent(Qt::Key_Return, false);
    for (int i = 0; i < 20; ++i) {
        emu.pointerEvent(i / 20.0, 0.5, false);
        emu.setPaused(i % 2 == 0);
    }
    const qint64 took = t.elapsed();
    std::printf("     (%lld ms)\n", static_cast<long long>(took));
    check(took < 50, "with the emulator stuck, keys and commands don't hold the interface");
    spin(300);
    kill(pid, SIGCONT);
    check(wait([&] { return start() == "0"; }, 3000), "back again, the game knows the key was let go");
    const int before = frames();
    spin(500);
    check(frames() > before, "and goes on");
    emu.stopAndWait();
}
#endif

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc < 3)
        return 2;
    isolateData();
    QTemporaryDir tmp;
    g_dir = QFileInfo(tmp.path()).canonicalFilePath();
    g_game = g_dir + QStringLiteral("/Game.gba");
    // Written at every frame: in memory where there is a folder for that. On a
    // CI machine whose disk stood still for half a second, the speeds measured
    // were the disk's.
    QTemporaryDir memory(QStringLiteral("/dev/shm/emuji-test-XXXXXX"));
    g_count = (QDir(QStringLiteral("/dev/shm")).exists() && memory.isValid() ? memory.path() : g_dir) + QStringLiteral("/count");
    write(g_game, QByteArray(1024, 'g'));
    const QString cores = g_dir + QStringLiteral("/cores");
    QDir().mkpath(cores);
    QFile::copy(app.arguments().at(2), cores + QStringLiteral("/mgba") + platform::coreSuffix());
    qputenv("EMUJI_CORE_HOST", app.arguments().at(1).toLocal8Bit());
    qputenv("EMUJI_CORE_DIR", cores.toLocal8Bit());
    qputenv("EMUJI_DATA_DIR", (g_dir + QStringLiteral("/Saves")).toLocal8Bit());
    qputenv("XDG_DATA_HOME", (g_dir + QStringLiteral("/share")).toLocal8Bit());
    qputenv("XDG_CACHE_HOME", (g_dir + QStringLiteral("/cache")).toLocal8Bit());
    qputenv("SDL_AUDIODRIVER", "dummy");
    qputenv("FAKE_COUNT", g_count.toLocal8Bit());
    speed();
    resumePoints();
    oldEmulators();
#ifdef __linux__
    stuck();
    noEnd();
#endif
    return bad ? 1 : 0;
}
