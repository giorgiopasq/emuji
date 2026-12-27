// SPDX-License-Identifier: GPL-3.0-or-later
// A real core host with a fake emulator, from the outside: does the game run
// at its own speed, do keys get through, what happens to a resume point.
// host_test <emuji> <fakesave core>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <thread>

#include "core/Emulator.h"
#include "core/Platform.h"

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
            const int before = frames();
            QElapsedTimer t;
            t.start();
            spin(4000);
            rate = (frames() - before) * 1000.0 / double(t.elapsed());
        }
        emu.stopAndWait();
        std::printf("     (%.1f a second)\n", rate);
        check(std::abs(rate - c.expected) < 2.5, c.what);
    }
    for (const char *v : {"FAKE_FPS", "FAKE_NEW_FPS", "FAKE_NEW_SOUND", "FAKE_GEOMETRY_ONLY"})
        qunsetenv(v);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc < 3)
        return 2;
    QTemporaryDir tmp;
    g_dir = QFileInfo(tmp.path()).canonicalFilePath();
    g_game = g_dir + QStringLiteral("/Game.gba");
    g_count = g_dir + QStringLiteral("/count");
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
    return bad ? 1 : 0;
}
