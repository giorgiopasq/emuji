// SPDX-License-Identifier: GPL-3.0-or-later
#include "input/PadButtons.h"

#include <SDL3/SDL.h>

#include <QCoreApplication>

#include "libretro.h"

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

} // namespace

uint16_t padButtons(SDL_Gamepad *pad)
{
    uint16_t b = 0;
    for (const auto &m : kButtons)
        if (SDL_GetGamepadButton(pad, m.sdl))
            b |= uint16_t(1u << m.retro);
    if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > kTriggerThreshold)
        b |= 1u << RETRO_DEVICE_ID_JOYPAD_L2;
    if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > kTriggerThreshold)
        b |= 1u << RETRO_DEVICE_ID_JOYPAD_R2;
    return b;
}

PadLook PadLook::of(SDL_Gamepad *pad)
{
    PadLook look;
    switch (SDL_GetGamepadType(pad)) {
    case SDL_GAMEPAD_TYPE_PS3:
        look.family = PlayStation;
        look.menu = QStringLiteral("Start");
        look.view = QStringLiteral("Select");
        break;
    case SDL_GAMEPAD_TYPE_PS4:
        look.family = PlayStation;
        look.menu = QStringLiteral("Options");
        look.view = QStringLiteral("Share");
        break;
    case SDL_GAMEPAD_TYPE_PS5:
        look.family = PlayStation;
        look.menu = QStringLiteral("Options");
        look.view = QStringLiteral("Create");
        break;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
        look.family = Nintendo;
        look.menu = QStringLiteral("+");
        look.view = QStringLiteral("−");
        break;
    case SDL_GAMEPAD_TYPE_XBOX360:
        look.menu = QStringLiteral("Start");
        look.view = QStringLiteral("Back");
        break;
    default: break;
    }
    const SDL_GamepadButton order[] = {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH};
    for (int i = 0; i < 4; ++i) {
        switch (SDL_GetGamepadButtonLabel(pad, order[i])) {
        case SDL_GAMEPAD_BUTTON_LABEL_A: look.face[i] = QStringLiteral("A"); break;
        case SDL_GAMEPAD_BUTTON_LABEL_B: look.face[i] = QStringLiteral("B"); break;
        case SDL_GAMEPAD_BUTTON_LABEL_X: look.face[i] = QStringLiteral("X"); break;
        case SDL_GAMEPAD_BUTTON_LABEL_Y: look.face[i] = QStringLiteral("Y"); break;
        case SDL_GAMEPAD_BUTTON_LABEL_CROSS: look.face[i] = QStringLiteral("✕"); break;
        case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE: look.face[i] = QStringLiteral("○"); break;
        case SDL_GAMEPAD_BUTTON_LABEL_SQUARE: look.face[i] = QStringLiteral("□"); break;
        case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE: look.face[i] = QStringLiteral("△"); break;
        default: break;
        }
    }
    return look;
}

QString PadLook::name(int button) const
{
    auto of = [this](const char *xbox, const char *ps, const char *nintendo) {
        return QString::fromLatin1(family == PlayStation ? ps : family == Nintendo ? nintendo : xbox);
    };
    const QString dpad = QCoreApplication::translate("PadLook", "D-pad") + u' ';
    switch (button) {
    case RETRO_DEVICE_ID_JOYPAD_B: return face.at(0);
    case RETRO_DEVICE_ID_JOYPAD_A: return face.at(1);
    case RETRO_DEVICE_ID_JOYPAD_Y: return face.at(2);
    case RETRO_DEVICE_ID_JOYPAD_X: return face.at(3);
    case RETRO_DEVICE_ID_JOYPAD_UP: return dpad + u'↑';
    case RETRO_DEVICE_ID_JOYPAD_DOWN: return dpad + u'↓';
    case RETRO_DEVICE_ID_JOYPAD_LEFT: return dpad + u'←';
    case RETRO_DEVICE_ID_JOYPAD_RIGHT: return dpad + u'→';
    case RETRO_DEVICE_ID_JOYPAD_L: return of("LB", "L1", "L");
    case RETRO_DEVICE_ID_JOYPAD_R: return of("RB", "R1", "R");
    case RETRO_DEVICE_ID_JOYPAD_L2: return of("LT", "L2", "ZL");
    case RETRO_DEVICE_ID_JOYPAD_R2: return of("RT", "R2", "ZR");
    case RETRO_DEVICE_ID_JOYPAD_L3: return of("LS", "L3", "LS");
    case RETRO_DEVICE_ID_JOYPAD_R3: return of("RS", "R3", "RS");
    case RETRO_DEVICE_ID_JOYPAD_START: return menu;
    case RETRO_DEVICE_ID_JOYPAD_SELECT: return view;
    default: return QStringLiteral("—");
    }
}

} // namespace emuji
