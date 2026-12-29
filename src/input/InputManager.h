// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - input: SDL3 gamepads (plug and play) + keyboard + pointer.
//
// Gamepad state is read only on the emulation thread. Keyboard and pointer
// state are written by the GUI thread into atomics and read by the
// emulation thread.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <vector>

#include <QHash>
#include <QString>

#include "input/PadMap.h"

struct SDL_Gamepad;

namespace emuji {

class InputManager {
public:
    static constexpr int kMaxPorts = 4;

    enum class Hotkey { TogglePause, SaveState, LoadState };

    InputManager();
    ~InputManager();

    // --- emulation thread ---
    bool initGamepads();
    void shutdownGamepads();
    void poll(); // pump SDL, handle hotplug, snapshot state
    int16_t state(unsigned port, unsigned device, unsigned index, unsigned id) const;
    void rumble(unsigned port, uint16_t strong, uint16_t weak);
    // All pads together as PadNavigation bits (menus while paused).
    uint32_t navigationBits() const;
    // The buttons as the player wants them in games.
    void setPadMap(const PadMap &map) { m_padMap = map; }
    // Those pressed on any controller, as they are.
    uint16_t pressedButtons() const;
    bool fastForward() const { return m_padMap.isFastForward(pressedButtons()); }
    void setHotkeyHandler(std::function<void(Hotkey)> h) { m_hotkeyHandler = std::move(h); }
    void setConnectionHandler(std::function<void(const QString &)> h) { m_connectionHandler = std::move(h); }

    // --- GUI thread ---
    // Qt key code, pressed?
    void setKey(int qtKey, bool pressed);
    // Qt key -> joypad bits (RETRO_DEVICE_ID_JOYPAD_*). GUI thread only.
    void setKeyMap(const QHash<int, uint32_t> &map) { m_keyMap = map; clearKeys(); }
    void clearKeys() { m_keyboard.store(0); }
    // Keyboard joypad bits as a whole (sent between processes).
    uint32_t keyboardBits() const { return m_keyboard.load(); }
    void setKeyboardBits(uint32_t bits) { m_keyboard.store(bits); }
    // The arrow keys also tilt the left stick (3DS Circle Pad): for systems
    // whose games are steered with the stick, keyboard players included.
    void setKeyboardStick(bool on) { m_keyboardStick = on; }
    // The left stick also presses the d-pad: for systems without a stick
    // (Game Boy, NES, PS1 digital pad...). Off where games read the stick
    // and use the d-pad for something else (Ys VIII on the Vita: its menus).
    void setStickToDpad(bool on) { m_stickToDpad = on; }
    // Pointer in libretro coordinates (-0x7fff..0x7fff), pressed?
    void setPointer(int x, int y, bool pressed);

private:
    struct Pad {
        SDL_Gamepad *pad = nullptr;
        uint32_t id = 0;
        uint16_t buttons = 0;          // RETRO_DEVICE_ID_JOYPAD_* bitmask, by position
        uint16_t game = 0;             // the same after m_padMap
        uint16_t stickDpad = 0;        // the left stick read as a d-pad
        int16_t axes[2][2] = {};       // [stick L/R][x/y]
        bool guideWasDown = false;
        bool startSelectWasDown = false; // Select + Start: pause, where the system keeps the guide button
        uint16_t rumble[2] = {};       // strong, weak (libretro keeps it until changed)
        int rumbleRefresh = 0;
    };

    void openPad(uint32_t instanceId);
    void closePad(uint32_t instanceId);

    PadMap m_padMap;
    std::vector<Pad> m_pads; // index == libretro port
    bool m_sdlReady = false;

    std::atomic<uint32_t> m_keyboard{0};
    bool m_keyboardStick = false;
    bool m_stickToDpad = true;
    QHash<int, uint32_t> m_keyMap;
    std::atomic<int32_t> m_pointerX{0};
    std::atomic<int32_t> m_pointerY{0};
    std::atomic<bool> m_pointerPressed{false};

    std::function<void(Hotkey)> m_hotkeyHandler;
    std::function<void(const QString &)> m_connectionHandler;
};

} // namespace emuji
