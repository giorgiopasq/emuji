// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - a controller's buttons, by position (RETRO_DEVICE_ID_JOYPAD_*), and
// what is written on them.
#pragma once

#include <QString>
#include <QStringList>

#include <cstdint>

struct SDL_Gamepad;

namespace emuji {

// Those pressed now, triggers included; the sticks aren't buttons.
uint16_t padButtons(SDL_Gamepad *pad);

struct PadLook {
    enum Family { Xbox, PlayStation, Nintendo } family = Xbox;
    QString menu = QStringLiteral("Menu"), view = QStringLiteral("View");      // Start, Select
    QStringList face{QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("X"), QStringLiteral("Y")}; // bottom, right, left, top
    bool operator==(const PadLook &) const = default;

    static PadLook of(SDL_Gamepad *pad);
    QString name(int button) const;
};

} // namespace emuji
