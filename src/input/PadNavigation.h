// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - menus with a controller: the d-pad (or left stick) and a few
// buttons turned into the keys the interface already answers to.
//
//   d-pad / left stick  arrows (held: repeats)
//   south (A / Cross)   confirm (Return, or Space if nothing takes Return)
//   east  (B / Circle)  back (Esc)
//   L1 / R1             previous / next area (Shift+Tab / Tab)
//
// Used by the app (library, settings: no game running) and by the game
// process while a game is paused (its pause menu), which sends the keys on.
#pragma once

#include <cstdint>
#include <vector>

#include <Qt>

namespace emuji {

class PadNavigation {
public:
    enum Bit : uint32_t {
        Up = 1u << 0,
        Down = 1u << 1,
        Left = 1u << 2,
        Right = 1u << 3,
        Confirm = 1u << 4,
        Back = 1u << 5,
        Prev = 1u << 6,
        Next = 1u << 7,
    };

    // Keys to send for this poll: buttons just pressed, and arrows held
    // long enough to repeat. `ms` is a monotonic clock.
    std::vector<int> update(uint32_t bits, int64_t ms)
    {
        std::vector<int> keys;
        const uint32_t pressed = bits & ~m_last;
        static constexpr struct { uint32_t bit; int key; } kMap[] = {
            {Up, Qt::Key_Up}, {Down, Qt::Key_Down}, {Left, Qt::Key_Left}, {Right, Qt::Key_Right},
            {Confirm, Qt::Key_Return}, {Back, Qt::Key_Escape}, {Prev, Qt::Key_Backtab}, {Next, Qt::Key_Tab},
        };
        for (const auto &m : kMap)
            if (pressed & m.bit)
                keys.push_back(m.key);
        // One held direction repeats: after 400 ms, every 110 ms.
        const uint32_t arrows = bits & (Up | Down | Left | Right);
        if (arrows != (m_last & (Up | Down | Left | Right)))
            m_repeatAt = ms + 400;
        else if (arrows && ms >= m_repeatAt) {
            for (const auto &m : kMap)
                if (arrows & m.bit & (Up | Down | Left | Right))
                    keys.push_back(m.key);
            m_repeatAt = ms + 110;
        }
        m_last = bits;
        return keys;
    }

    void reset() { m_last = ~0u; } // nothing counts as pressed until released

private:
    uint32_t m_last = 0;
    int64_t m_repeatAt = 0;
};

} // namespace emuji
