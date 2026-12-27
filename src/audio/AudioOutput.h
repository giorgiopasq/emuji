// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - audio output through SDL3, with dynamic rate control.
//
// The core produces samples at its own (often odd) rate, e.g. 32040.5 Hz for
// the SNES. SDL resamples to the device rate; we nudge the resampling ratio by
// a fraction of a percent depending on how full the queue is, so the queue
// never runs dry (crackles) nor grows (latency). The emulation thread also
// uses queuedMs() to pace itself: audio is the master clock.
#pragma once

#include <cstddef>
#include <cstdint>

#include <memory>
#include <vector>

struct SDL_AudioStream;
namespace soundtouch { class SoundTouch; }

namespace emuji {

class AudioOutput {
public:
    AudioOutput();
    ~AudioOutput();

    bool open(double sourceRate);
    void close();
    // The core changed its rate while running.
    void setSourceRate(double rate);
    bool isOpen() const { return m_stream != nullptr; }

    void push(const int16_t *samples, size_t frames);
    // Milliseconds (of real time) of audio waiting to be played.
    double queuedMs() const;
    void clear();
    void setPaused(bool paused);
    // Playback speed for fast forward. The sound is time-stretched: faster,
    // same pitch.
    void setSpeed(double speed);
    // Small resampling correction when video (vsync) drives the timing:
    // display rate / core rate, e.g. 60 / 59.73.
    void setRateCorrection(double r) { m_rateCorrection = r > 0.9 && r < 1.1 ? r : 1.0; }

    // Target latency the pacing aims for.
    static constexpr double kTargetMs = 64.0;
    // Times the queue was found empty since the last call (for the log).
    int takeUnderruns() { const int n = m_underruns; m_underruns = 0; return n; }

private:
    SDL_AudioStream *m_stream = nullptr;
    double m_sourceRate = 44100.0;
    int m_sourceRateInt = 44100;
    double m_speed = 1.0;
    double m_rateCorrection = 1.0;
    std::unique_ptr<soundtouch::SoundTouch> m_stretch;
    int m_underruns = 0;
    std::vector<float> m_floatIn;
    std::vector<float> m_floatOut;
    std::vector<int16_t> m_pcmOut;
};

} // namespace emuji
