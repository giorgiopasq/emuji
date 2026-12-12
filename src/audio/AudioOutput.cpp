// SPDX-License-Identifier: GPL-3.0-or-later
#include "AudioOutput.h"

#include <SDL3/SDL.h>

#include <QLoggingCategory>

#include <algorithm>
#include <cmath>

Q_LOGGING_CATEGORY(lcAudio, "emuji.audio", QtInfoMsg)

namespace emuji {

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

void AudioOutput::close()
{
    if (m_stream) {
        SDL_DestroyAudioStream(m_stream);
        m_stream = nullptr;
    }
}

void AudioOutput::push(const int16_t *samples, size_t frames)
{
    if (!m_stream || frames == 0)
        return;

    // Dynamic rate control: +/- 0.5% at most, proportional to the queue error.
    const double error = (queuedMs() - kTargetMs) / kTargetMs;
    const double ratio = 1.0 + std::clamp(error, -1.0, 1.0) * 0.005;
    // A ratio > 1 consumes input faster; include the fractional part of the core rate.
    const double base = m_sourceRate / m_sourceRateInt;
    SDL_SetAudioStreamFrequencyRatio(m_stream, static_cast<float>(base * ratio * m_speed));

    SDL_PutAudioStreamData(m_stream, samples, static_cast<int>(frames * 2 * sizeof(int16_t)));
}

double AudioOutput::queuedMs() const
{
    if (!m_stream)
        return 0.0;
    const int bytes = SDL_GetAudioStreamQueued(m_stream);
    const double frames = bytes / (2.0 * sizeof(int16_t));
    return frames * 1000.0 / (m_sourceRate * m_speed);
}

void AudioOutput::clear()
{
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
