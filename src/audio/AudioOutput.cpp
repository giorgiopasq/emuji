// SPDX-License-Identifier: GPL-3.0-or-later
#include "AudioOutput.h"

#include <SDL3/SDL.h>
#include <SoundTouch.h>

#include <QLoggingCategory>

#include <algorithm>
#include <cmath>
#include <type_traits>

Q_LOGGING_CATEGORY(lcAudio, "emuji.audio", QtInfoMsg)

namespace emuji {

static_assert(std::is_same_v<soundtouch::SAMPLETYPE, float>, "SoundTouch must use float samples");

AudioOutput::AudioOutput() = default;

AudioOutput::~AudioOutput()
{
    close();
}

bool AudioOutput::open(double sourceRate)
{
    close();
    if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        qCWarning(lcAudio) << "SDL audio non disponibile:" << SDL_GetError();
        return false;
    }

    m_sourceRate = sourceRate > 0 ? sourceRate : 44100.0;
    m_sourceRateInt = static_cast<int>(std::lround(m_sourceRate));

    SDL_AudioSpec spec{};
    spec.format = SDL_AUDIO_S16;
    spec.channels = 2;
    spec.freq = m_sourceRateInt;

    m_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (!m_stream) {
        qCWarning(lcAudio) << "Impossibile aprire il dispositivo audio:" << SDL_GetError();
        return false;
    }
    SDL_ResumeAudioStreamDevice(m_stream);
    qCInfo(lcAudio) << "Audio aperto a" << m_sourceRate << "Hz, driver" << SDL_GetCurrentAudioDriver();
    return true;
}

void AudioOutput::setSourceRate(double rate)
{
    if (rate <= 0 || rate == m_sourceRate)
        return;
    m_sourceRate = rate;
    m_sourceRateInt = static_cast<int>(std::lround(rate));
    if (m_stretch)
        m_stretch->setSampleRate(static_cast<unsigned>(m_sourceRateInt));
    if (!m_stream)
        return;
    SDL_AudioSpec spec{};
    spec.format = SDL_AUDIO_S16;
    spec.channels = 2;
    spec.freq = m_sourceRateInt;
    // What is queued is played at the rate it was made for.
    if (!SDL_SetAudioStreamFormat(m_stream, &spec, nullptr))
        qCWarning(lcAudio) << "Frequenza audio non cambiata:" << SDL_GetError();
}

void AudioOutput::close()
{
    if (m_stream) {
        SDL_DestroyAudioStream(m_stream);
        m_stream = nullptr;
    }
}

void AudioOutput::setSpeed(double speed)
{
    speed = speed > 0 ? speed : 1.0;
    if (speed == m_speed)
        return;
    m_speed = speed;
    if (m_speed == 1.0) {
        m_stretch.reset();
        return;
    }
    if (!m_stretch) {
        m_stretch = std::make_unique<soundtouch::SoundTouch>();
        m_stretch->setSampleRate(static_cast<unsigned>(m_sourceRateInt));
        m_stretch->setChannels(2);
        // Cheaper search; at 4x nobody hears the difference.
        m_stretch->setSetting(SETTING_USE_QUICKSEEK, 1);
        m_stretch->clear();
    }
    // Changed on the fly while fast-forwarding, to follow the speed the
    // emulator really reaches: no clear, or every change would click.
    m_stretch->setTempo(m_speed);
}

void AudioOutput::push(const int16_t *samples, size_t frames)
{
    if (!m_stream || frames == 0)
        return;
    if (SDL_GetAudioStreamQueued(m_stream) == 0)
        ++m_underruns;

    if (m_stretch) {
        // Time-stretch: fewer samples out, same pitch.
        m_floatIn.resize(frames * 2);
        for (size_t i = 0; i < frames * 2; ++i)
            m_floatIn[i] = samples[i] / 32768.0f;
        m_stretch->putSamples(m_floatIn.data(), static_cast<unsigned>(frames));
        const unsigned available = m_stretch->numSamples();
        if (available == 0)
            return;
        m_floatOut.resize(size_t(available) * 2);
        const unsigned got = m_stretch->receiveSamples(m_floatOut.data(), available);
        m_pcmOut.resize(size_t(got) * 2);
        for (size_t i = 0; i < size_t(got) * 2; ++i)
            m_pcmOut[i] = static_cast<int16_t>(std::clamp(m_floatOut[i], -1.0f, 1.0f) * 32767.0f);
        samples = m_pcmOut.data();
        frames = got;
        if (frames == 0)
            return;
    }

    // Dynamic rate control: +/- 0.5% at most, proportional to the queue error.
    const double error = (queuedMs() - kTargetMs) / kTargetMs;
    const double ratio = 1.0 + std::clamp(error, -1.0, 1.0) * 0.005;
    // A ratio > 1 consumes input faster; include the fractional part of the core rate.
    const double base = m_sourceRate / m_sourceRateInt;
    SDL_SetAudioStreamFrequencyRatio(m_stream, static_cast<float>(base * ratio * m_rateCorrection));

    SDL_PutAudioStreamData(m_stream, samples, static_cast<int>(frames * 2 * sizeof(int16_t)));
}

double AudioOutput::queuedMs() const
{
    if (!m_stream)
        return 0.0;
    const int bytes = SDL_GetAudioStreamQueued(m_stream);
    const double frames = bytes / (2.0 * sizeof(int16_t));
    return frames * 1000.0 / m_sourceRate;
}

void AudioOutput::clear()
{
    if (m_stretch)
        m_stretch->clear();
    if (m_stream)
        SDL_ClearAudioStream(m_stream);
}

void AudioOutput::setPaused(bool paused)
{
    if (!m_stream)
        return;
    if (paused)
        SDL_PauseAudioStreamDevice(m_stream);
    else
        SDL_ResumeAudioStreamDevice(m_stream);
}

} // namespace emuji
