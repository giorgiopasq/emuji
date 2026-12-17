// SPDX-License-Identifier: GPL-3.0-or-later
#include "InputManager.h"

#include <SDL3/SDL.h>

#include <QCoreApplication>
#include <QLoggingCategory>
#include <Qt>

#include "libretro.h"
#include "input/PadNavigation.h"

Q_LOGGING_CATEGORY(lcInput, "emuji.input", QtInfoMsg)

namespace emuji {

namespace {

// libretro uses the SNES layout: B bottom, A right, Y left, X top.
// SDL3 names buttons by position, so the mapping is positional and works
// the same on PlayStation, Xbox, 8BitDo and Nintendo-style pads.
struct ButtonMap {
    SDL_GamepadButton sdl;
    unsigned retro;
};

constexpr ButtonMap kButtons[] = {
    {SDL_GAMEPAD_BUTTON_SOUTH, RETRO_DEVICE_ID_JOYPAD_B},
    {SDL_GAMEPAD_BUTTON_EAST, RETRO_DEVICE_ID_JOYPAD_A},
    {SDL_GAMEPAD_BUTTON_WEST, RETRO_DEVICE_ID_JOYPAD_Y},
    {SDL_GAMEPAD_BUTTON_NORTH, RETRO_DEVICE_ID_JOYPAD_X},
    {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, RETRO_DEVICE_ID_JOYPAD_L},
    {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, RETRO_DEVICE_ID_JOYPAD_R},
    {SDL_GAMEPAD_BUTTON_LEFT_STICK, RETRO_DEVICE_ID_JOYPAD_L3},
    {SDL_GAMEPAD_BUTTON_RIGHT_STICK, RETRO_DEVICE_ID_JOYPAD_R3},
    {SDL_GAMEPAD_BUTTON_START, RETRO_DEVICE_ID_JOYPAD_START},
    {SDL_GAMEPAD_BUTTON_BACK, RETRO_DEVICE_ID_JOYPAD_SELECT},
    {SDL_GAMEPAD_BUTTON_DPAD_UP, RETRO_DEVICE_ID_JOYPAD_UP},
    {SDL_GAMEPAD_BUTTON_DPAD_DOWN, RETRO_DEVICE_ID_JOYPAD_DOWN},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, RETRO_DEVICE_ID_JOYPAD_LEFT},
    {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, RETRO_DEVICE_ID_JOYPAD_RIGHT},
};

constexpr int16_t kTriggerThreshold = 8000;
constexpr int16_t kStickToDpadThreshold = 16000;

} // namespace

InputManager::InputManager() = default;

InputManager::~InputManager()
{
    shutdownGamepads();
}

bool InputManager::initGamepads()
{
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    // Rich DualSense/DualShock support (rumble, lightbar) via HIDAPI.
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4, "1");
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        qCWarning(lcInput) << "SDL gamepad non disponibile:" << SDL_GetError();
        return false;
    }
    m_sdlReady = true;

    int count = 0;
    if (SDL_JoystickID *ids = SDL_GetGamepads(&count)) {
        for (int i = 0; i < count; ++i)
            openPad(ids[i]);
        SDL_free(ids);
    }
    return true;
}

void InputManager::shutdownGamepads()
{
    for (auto &p : m_pads)
        if (p.pad)
            SDL_CloseGamepad(p.pad);
    m_pads.clear();
    if (m_sdlReady) {
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        m_sdlReady = false;
    }
}

void InputManager::openPad(uint32_t instanceId)
{
    for (const auto &p : m_pads)
        if (p.id == instanceId)
            return;
    if (int(m_pads.size()) >= kMaxPorts)
        return;
    SDL_Gamepad *pad = SDL_OpenGamepad(instanceId);
    if (!pad)
        return;
    Pad p;
    p.pad = pad;
    p.id = instanceId;
    m_pads.push_back(p);
    const QString name = QString::fromUtf8(SDL_GetGamepadName(pad));
    qCInfo(lcInput) << "Controller collegato:" << name << "-> giocatore" << m_pads.size();
    if (m_connectionHandler)
        m_connectionHandler(QCoreApplication::translate("InputManager", "%1 connected (player %2)").arg(name).arg(m_pads.size()));
}

void InputManager::closePad(uint32_t instanceId)
{
    for (auto it = m_pads.begin(); it != m_pads.end(); ++it) {
        if (it->id == instanceId) {
            const QString name = QString::fromUtf8(SDL_GetGamepadName(it->pad));
            SDL_CloseGamepad(it->pad);
            m_pads.erase(it);
            if (m_connectionHandler)
                m_connectionHandler(QCoreApplication::translate("InputManager", "%1 disconnected").arg(name));
            return;
        }
    }
}

void InputManager::poll()
{
    if (!m_sdlReady)
        return;

    SDL_PumpEvents();
    SDL_Event ev;
    while (SDL_PeepEvents(&ev, 1, SDL_GETEVENT, SDL_EVENT_GAMEPAD_ADDED, SDL_EVENT_GAMEPAD_REMOVED) > 0) {
        if (ev.type == SDL_EVENT_GAMEPAD_ADDED)
            openPad(ev.gdevice.which);
        else if (ev.type == SDL_EVENT_GAMEPAD_REMOVED)
            closePad(ev.gdevice.which);
    }
    // Drop everything else so the queue does not grow.
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);

    for (auto &p : m_pads) {
        uint16_t b = 0;
        for (const auto &m : kButtons)
            if (SDL_GetGamepadButton(p.pad, m.sdl))
                b |= uint16_t(1u << m.retro);
        if (SDL_GetGamepadAxis(p.pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > kTriggerThreshold)
            b |= 1u << RETRO_DEVICE_ID_JOYPAD_L2;
        if (SDL_GetGamepadAxis(p.pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > kTriggerThreshold)
            b |= 1u << RETRO_DEVICE_ID_JOYPAD_R2;

        p.axes[0][0] = SDL_GetGamepadAxis(p.pad, SDL_GAMEPAD_AXIS_LEFTX);
        p.axes[0][1] = SDL_GetGamepadAxis(p.pad, SDL_GAMEPAD_AXIS_LEFTY);
        p.axes[1][0] = SDL_GetGamepadAxis(p.pad, SDL_GAMEPAD_AXIS_RIGHTX);
        p.axes[1][1] = SDL_GetGamepadAxis(p.pad, SDL_GAMEPAD_AXIS_RIGHTY);

        // The left stick read as a d-pad: always for Emuji's menus, for the
        // game only where the system has no stick (setStickToDpad).
        uint16_t stick = 0;
        if (p.axes[0][0] < -kStickToDpadThreshold) stick |= 1u << RETRO_DEVICE_ID_JOYPAD_LEFT;
        if (p.axes[0][0] > kStickToDpadThreshold) stick |= 1u << RETRO_DEVICE_ID_JOYPAD_RIGHT;
        if (p.axes[0][1] < -kStickToDpadThreshold) stick |= 1u << RETRO_DEVICE_ID_JOYPAD_UP;
        if (p.axes[0][1] > kStickToDpadThreshold) stick |= 1u << RETRO_DEVICE_ID_JOYPAD_DOWN;
        p.buttons = b;
        p.stickDpad = stick;

        // Guide (PS / Xbox / Home) toggles the pause overlay.
        const bool guide = SDL_GetGamepadButton(p.pad, SDL_GAMEPAD_BUTTON_GUIDE);
        if (guide && !p.guideWasDown && m_hotkeyHandler)
            m_hotkeyHandler(Hotkey::TogglePause);
        p.guideWasDown = guide;
        // Select + Start together: the same, for systems (Windows' Game Bar,
        // Steam) that keep the guide button for themselves.
        const bool startSelect = (b & (1u << RETRO_DEVICE_ID_JOYPAD_START)) && (b & (1u << RETRO_DEVICE_ID_JOYPAD_SELECT));
        if (startSelect && !p.startSelectWasDown && m_hotkeyHandler)
            m_hotkeyHandler(Hotkey::TogglePause);
        p.startSelectWasDown = startSelect;

        // libretro rumble is a level, SDL rumble is a timed pulse: keep refreshing it.
        if ((p.rumble[0] || p.rumble[1]) && ++p.rumbleRefresh >= 6) {
            SDL_RumbleGamepad(p.pad, p.rumble[0], p.rumble[1], 200);
            p.rumbleRefresh = 0;
        }
    }
}

int16_t InputManager::state(unsigned port, unsigned device, unsigned index, unsigned id) const
{
    const unsigned base = device & RETRO_DEVICE_MASK;

    if (base == RETRO_DEVICE_JOYPAD) {
        uint32_t bits = 0;
        if (port < m_pads.size())
            bits |= m_pads[port].buttons | (m_stickToDpad ? m_pads[port].stickDpad : 0u);
        if (port == 0)
            bits |= m_keyboard.load(std::memory_order_relaxed);
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK)
            return static_cast<int16_t>(bits & 0xFFFF);
        return (bits >> id) & 1u ? 1 : 0;
    }

    if (base == RETRO_DEVICE_ANALOG) {
        // Arrow keys on the left stick, where asked (port 0, as the keyboard).
        if (m_keyboardStick && port == 0 && index == RETRO_DEVICE_INDEX_ANALOG_LEFT && id <= RETRO_DEVICE_ID_ANALOG_Y) {
            const uint32_t keys = m_keyboard.load(std::memory_order_relaxed);
            auto has = [keys](unsigned b) { return (keys >> b) & 1u; };
            const int dir = id == RETRO_DEVICE_ID_ANALOG_X
                                ? int(has(RETRO_DEVICE_ID_JOYPAD_RIGHT)) - int(has(RETRO_DEVICE_ID_JOYPAD_LEFT))
                                : int(has(RETRO_DEVICE_ID_JOYPAD_DOWN)) - int(has(RETRO_DEVICE_ID_JOYPAD_UP));
            if (dir != 0)
                return static_cast<int16_t>(dir * 0x7FFF);
        }
        if (port >= m_pads.size())
            return 0;
        if (index == RETRO_DEVICE_INDEX_ANALOG_BUTTON) {
            // Analog triggers for cores that ask (e.g. PS2)
            if (id == RETRO_DEVICE_ID_JOYPAD_L2)
                return static_cast<int16_t>(SDL_GetGamepadAxis(m_pads[port].pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
            if (id == RETRO_DEVICE_ID_JOYPAD_R2)
                return static_cast<int16_t>(SDL_GetGamepadAxis(m_pads[port].pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
            return (m_pads[port].buttons >> id) & 1u ? 0x7FFF : 0;
        }
        if (index > RETRO_DEVICE_INDEX_ANALOG_RIGHT || id > RETRO_DEVICE_ID_ANALOG_Y)
            return 0;
        return m_pads[port].axes[index][id];
    }

    if (base == RETRO_DEVICE_POINTER && port == 0 && index == 0) {
        switch (id) {
        case RETRO_DEVICE_ID_POINTER_X: return static_cast<int16_t>(m_pointerX.load());
        case RETRO_DEVICE_ID_POINTER_Y: return static_cast<int16_t>(m_pointerY.load());
        case RETRO_DEVICE_ID_POINTER_PRESSED: return m_pointerPressed.load() ? 1 : 0;
        case RETRO_DEVICE_ID_POINTER_COUNT: return m_pointerPressed.load() ? 1 : 0;
        default: return 0;
        }
    }
    return 0;
}

uint32_t InputManager::navigationBits() const
{
    uint32_t nav = 0;
    for (const auto &p : m_pads) {
        const uint32_t all = p.buttons | p.stickDpad;
        auto has = [&](unsigned id) { return (all >> id) & 1u; };
        if (has(RETRO_DEVICE_ID_JOYPAD_UP)) nav |= PadNavigation::Up;
        if (has(RETRO_DEVICE_ID_JOYPAD_DOWN)) nav |= PadNavigation::Down;
        if (has(RETRO_DEVICE_ID_JOYPAD_LEFT)) nav |= PadNavigation::Left;
        if (has(RETRO_DEVICE_ID_JOYPAD_RIGHT)) nav |= PadNavigation::Right;
        if (has(RETRO_DEVICE_ID_JOYPAD_B)) nav |= PadNavigation::Confirm; // south
        if (has(RETRO_DEVICE_ID_JOYPAD_A)) nav |= PadNavigation::Back;    // east
        if (has(RETRO_DEVICE_ID_JOYPAD_L)) nav |= PadNavigation::Prev;
        if (has(RETRO_DEVICE_ID_JOYPAD_R)) nav |= PadNavigation::Next;
    }
    return nav;
}

void InputManager::rumble(unsigned port, uint16_t strong, uint16_t weak)
{
    if (port >= m_pads.size())
        return;
    auto &p = m_pads[port];
    if (p.rumble[0] == strong && p.rumble[1] == weak)
        return;
    p.rumble[0] = strong;
    p.rumble[1] = weak;
    p.rumbleRefresh = 0;
    SDL_RumbleGamepad(p.pad, strong, weak, 200);
}

void InputManager::setKey(int qtKey, bool pressed)
{
    const uint32_t bit = m_keyMap.value(qtKey, 0);
    if (!bit)
        return;
    if (pressed)
        m_keyboard.fetch_or(bit);
    else
        m_keyboard.fetch_and(~bit);
}

void InputManager::setPointer(int x, int y, bool pressed)
{
    m_pointerX.store(x);
    m_pointerY.store(y);
    m_pointerPressed.store(pressed);
}

} // namespace emuji
