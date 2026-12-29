// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - the interface with a controller. With no game running, the app
// reads the controllers itself (SDL3) and turns them into keys for the
// focused control (PadNavigation); during a game the game process owns the
// controllers and sends the keys of its pause menu (sendKey).
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <vector>

#include "input/PadButtons.h"
#include "input/PadMap.h"
#include "input/PadNavigation.h"

struct SDL_Gamepad;

namespace emuji {

class GamepadNavigator : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")
    // Reading the controllers (no game running, window in front).
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    // A controller was used last (shows focus, console-style hints).
    Q_PROPERTY(bool padUsed READ padUsed NOTIFY padUsedChanged)
    // Controllers connected when last read (with no game running): what a
    // game about to start will find. Kept while a game owns them.
    Q_PROPERTY(int controllers READ controllers NOTIFY controllersChanged)
    // What is written on the buttons of the controller used last.
    Q_PROPERTY(int look READ look NOTIFY lookChanged) // changes with the names
public:
    explicit GamepadNavigator(QObject *parent = nullptr);
    ~GamepadNavigator() override;

    bool active() const { return m_active; }
    void setActive(bool on);
    bool padUsed() const { return m_padUsed; }
    int controllers() const { return m_controllers; }

    int look() const { return m_lookCount; }
    Q_INVOKABLE QString buttonName(int button) const { return m_look.name(button); }
    // The next button pressed goes to captured() and not to the menus.
    Q_INVOKABLE void capture(bool on);

    // A key for the focused control, as the keyboard would send it.
    Q_INVOKABLE void sendKey(int key);

Q_SIGNALS:
    void activeChanged();
    void padUsedChanged();
    void controllersChanged();
    void lookChanged();
    void captured(int button);

private:
    void poll();
    void openAll();
    void closeAll();
    void countPads();

    bool m_active = false;
    bool m_sdl = false;
    bool m_padUsed = false;
    int m_controllers = 0;
    std::vector<std::pair<uint32_t, SDL_Gamepad *>> m_pads;
    PadNavigation m_nav;
    PadCapture m_capture;
    PadLook m_look;
    int m_lookCount = 0;
    void setLook(SDL_Gamepad *pad);
    QTimer m_timer;
    QElapsedTimer m_clock;
};

} // namespace emuji
