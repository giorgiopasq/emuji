// SPDX-License-Identifier: GPL-3.0-or-later
// Starts a game in the core host and plays the part of a display: sends a
// vsync tick at the given rate, then stops. The host must switch to vsync
// pacing while ticks arrive at the right rate, and back to the audio clock.
// Usage: vsync_test <emuji binary> <game> <display Hz>
#include <QCoreApplication>
#include <QTimer>

#include <cstdio>

#include "core/Emulator.h"

using namespace emuji;

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc < 4)
        return 2;
    Emulator emu;
    const double hz = QString::fromLocal8Bit(argv[3]).toDouble();
    emu.setDisplayRate(hz);
    bool sawVsync = false, sawBack = false;
    QObject::connect(&emu, &Emulator::vsyncChanged, &app, [&] {
        std::printf("vsync=%d\n", emu.vsync());
        if (emu.vsync())
            sawVsync = true;
        else if (sawVsync)
            sawBack = true;
    });
    QObject::connect(&emu, &Emulator::errorChanged, &app, [&] { std::printf("error: %s\n", qPrintable(emu.errorString())); });
    if (!emu.start(QString::fromLocal8Bit(argv[2]), false))
        return 1;
    QTimer ticks;
    ticks.setTimerType(Qt::PreciseTimer);
    ticks.setInterval(int(1000.0 / hz + 0.5));
    QObject::connect(&ticks, &QTimer::timeout, &emu, &Emulator::vsyncTick);
    ticks.start();
    QTimer::singleShot(4000, &app, [&] { ticks.stop(); });          // display stops presenting
    QTimer::singleShot(5000, &app, [&] { emu.stopAndWait(); app.quit(); });
    app.exec();
    std::printf("vsync seen=%d, back to audio clock=%d\n", sawVsync, sawBack);
    return sawVsync && sawBack ? 0 : 1;
}
