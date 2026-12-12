// SPDX-License-Identifier: GPL-3.0-or-later
// Feeds a 440 Hz tone through AudioOutput at 4x speed with SDL's disk driver
// and writes what the device received, so the pitch can be checked.
#include <SDL3/SDL.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>

#include "audio/AudioOutput.h"

int main(int argc, char **argv)
{
    const double speed = argc > 1 ? std::atof(argv[1]) : 4.0;
    const double rate = 32040.5;
    emuji::AudioOutput out;
    if (!out.open(rate))
        return 1;
    out.setSpeed(speed);
    std::vector<int16_t> buf;
    double phase = 0;
    const int framesPerVideoFrame = int(rate / 60.0);
    // 6 seconds of game audio = 1.5 s of real time at 4x.
    for (int f = 0; f < 360; ++f) {
        buf.resize(size_t(framesPerVideoFrame) * 2);
        for (int i = 0; i < framesPerVideoFrame; ++i) {
            const int16_t v = int16_t(std::sin(phase) * 12000);
            phase += 2 * M_PI * 440.0 / rate;
            buf[size_t(i) * 2] = buf[size_t(i) * 2 + 1] = v;
        }
        out.push(buf.data(), size_t(framesPerVideoFrame));
        while (out.queuedMs() > emuji::AudioOutput::kTargetMs)
            std::this_thread::sleep_for(std::chrono::microseconds(500));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    out.close();
    SDL_Quit();
    return 0;
}
