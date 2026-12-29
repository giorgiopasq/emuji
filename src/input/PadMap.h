// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - which button of the controller does what in a game. Buttons are
// numbered as libretro does (RETRO_DEVICE_ID_JOYPAD_*), by position, on both
// sides: with nothing changed each one is itself. Only for games: Emuji's own
// menus, the guide button and Start + Select never go through this, so no
// choice made here can leave someone unable to get out of a game.
#pragma once

#include <QByteArray>
#include <QList>

#include <array>
#include <cstdint>

namespace emuji {

struct PadMap {
    static constexpr int kButtons = 16;
    // For each button of the console, the controller's one (-1: none).
    std::array<int8_t, kButtons> from;
    int8_t fastForward = -1;

    PadMap()
    {
        for (int i = 0; i < kButtons; ++i)
            from[size_t(i)] = int8_t(i);
    }
    bool operator==(const PadMap &) const = default;

    uint16_t apply(uint16_t pressed) const
    {
        uint16_t out = 0;
        for (int i = 0; i < kButtons; ++i)
            if (from[size_t(i)] >= 0 && (pressed >> from[size_t(i)]) & 1)
                out |= uint16_t(1u << i);
        return out;
    }
    bool isFastForward(uint16_t pressed) const { return fastForward >= 0 && (pressed >> fastForward) & 1; }

    // Between the app and the emulator's process.
    QByteArray toText() const
    {
        QByteArray t;
        for (const int8_t b : from)
            t += QByteArray::number(b) + ',';
        return t + QByteArray::number(fastForward);
    }
    static PadMap fromText(const QByteArray &text)
    {
        const QList<QByteArray> parts = text.split(',');
        PadMap m;
        if (parts.size() != kButtons + 1)
            return m;
        std::array<int8_t, kButtons + 1> read{};
        for (int i = 0; i <= kButtons; ++i) {
            bool ok = false;
            const int b = parts.at(i).toInt(&ok);
            if (!ok || b < -1 || b >= kButtons)
                return m;
            read[size_t(i)] = int8_t(b);
        }
        for (int i = 0; i < kButtons; ++i)
            m.from[size_t(i)] = read[size_t(i)];
        m.fastForward = read[kButtons];
        return m;
    }
};

// "Press the button you want": the next one pressed, once those held (the one
// that asked for it, too) have been let go.
class PadCapture {
public:
    void start() { m_on = true; m_ready = false; }
    void cancel() { m_on = false; }
    bool on() const { return m_on; }
    // The button, or -1.
    int update(uint16_t pressed)
    {
        if (!m_on)
            return -1;
        if (!m_ready) {
            m_ready = pressed == 0;
            return -1;
        }
        for (int i = 0; i < PadMap::kButtons; ++i)
            if ((pressed >> i) & 1) {
                m_on = false;
                return i;
            }
        return -1;
    }

private:
    bool m_on = false;
    bool m_ready = false;
};

} // namespace emuji
