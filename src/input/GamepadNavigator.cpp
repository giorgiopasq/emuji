// SPDX-License-Identifier: GPL-3.0-or-later
#include "input/GamepadNavigator.h"

#include <SDL3/SDL.h>

#include <QCoreApplication>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLoggingCategory>
#include <QWindow>

Q_LOGGING_CATEGORY(lcPadNav, "emuji.padnav", QtInfoMsg)

namespace emuji {

namespace {
constexpr int16_t kStick = 16000;
}

GamepadNavigator::GamepadNavigator(QObject *parent) : QObject(parent)
{
    m_timer.setInterval(16);
    connect(&m_timer, &QTimer::timeout, this, &GamepadNavigator::poll);
    m_clock.start();
}

GamepadNavigator::~GamepadNavigator()
{
    closeAll();
}

void GamepadNavigator::setActive(bool on)
{
    if (on == m_active)
        return;
    m_active = on;
    if (on) {
        openAll();
        m_nav.reset(); // a button held while switching doesn't count
        m_timer.start();
    } else {
        m_timer.stop();
        // The game process opens the controllers: the app lets them go.
        closeAll();
    }
    Q_EMIT activeChanged();
}

void GamepadNavigator::openAll()
{
    if (!m_sdl) {
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "0");
        m_sdl = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
        if (!m_sdl) {
            qCWarning(lcPadNav) << "SDL gamepad not available:" << SDL_GetError();
            return;
        }
    }
    int count = 0;
    if (SDL_JoystickID *ids = SDL_GetGamepads(&count)) {
        for (int i = 0; i < count; ++i)
            if (SDL_Gamepad *pad = SDL_OpenGamepad(ids[i]))
                m_pads.push_back({ids[i], pad});
        SDL_free(ids);
    }
    countPads();
}

void GamepadNavigator::capture(bool on)
{
    if (on)
        m_capture.start();
    else
        m_capture.cancel();
    m_nav.reset();
}

void GamepadNavigator::setLook(SDL_Gamepad *pad)
{
    const PadLook look = PadLook::of(pad);
    if (look == m_look)
        return;
    m_look = look;
    ++m_lookCount;
    Q_EMIT lookChanged();
}

void GamepadNavigator::countPads()
{
    if (m_pads.size() == 1 || (!m_pads.empty() && m_controllers == 0))
        setLook(m_pads.front().second);
    if (int(m_pads.size()) != m_controllers) {
        m_controllers = int(m_pads.size());
        Q_EMIT controllersChanged();
    }
}

void GamepadNavigator::closeAll()
{
    for (auto &p : m_pads)
        SDL_CloseGamepad(p.second);
    m_pads.clear();
    if (m_sdl) {
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        m_sdl = false;
    }
}

void GamepadNavigator::poll()
{
    if (!m_sdl)
        return;
    SDL_PumpEvents();
    SDL_Event ev;
    while (SDL_PeepEvents(&ev, 1, SDL_GETEVENT, SDL_EVENT_GAMEPAD_ADDED, SDL_EVENT_GAMEPAD_REMOVED) > 0) {
        if (ev.type == SDL_EVENT_GAMEPAD_ADDED) {
            if (SDL_Gamepad *pad = SDL_OpenGamepad(ev.gdevice.which))
                m_pads.push_back({ev.gdevice.which, pad});
        } else {
            for (auto it = m_pads.begin(); it != m_pads.end(); ++it)
                if (it->first == ev.gdevice.which) {
                    SDL_CloseGamepad(it->second);
                    m_pads.erase(it);
                    break;
                }
        }
    }
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    countPads();

    uint32_t bits = 0;
    uint16_t pressed = 0;
    for (const auto &p : m_pads) {
        SDL_Gamepad *g = p.second;
        if (const uint16_t b = padButtons(g)) {
            pressed |= b;
            setLook(g);
        }
        auto btn = [g](SDL_GamepadButton b) { return SDL_GetGamepadButton(g, b); };
        const int16_t x = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX);
        const int16_t y = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTY);
        if (btn(SDL_GAMEPAD_BUTTON_DPAD_UP) || y < -kStick) bits |= PadNavigation::Up;
        if (btn(SDL_GAMEPAD_BUTTON_DPAD_DOWN) || y > kStick) bits |= PadNavigation::Down;
        if (btn(SDL_GAMEPAD_BUTTON_DPAD_LEFT) || x < -kStick) bits |= PadNavigation::Left;
        if (btn(SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || x > kStick) bits |= PadNavigation::Right;
        if (btn(SDL_GAMEPAD_BUTTON_SOUTH)) bits |= PadNavigation::Confirm;
        if (btn(SDL_GAMEPAD_BUTTON_EAST)) bits |= PadNavigation::Back;
        if (btn(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER)) bits |= PadNavigation::Prev;
        if (btn(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) bits |= PadNavigation::Next;
    }
    if (m_capture.on()) {
        const int button = m_capture.update(pressed);
        m_nav.reset(); // the one pressed isn't for the menu
        if (button >= 0)
            Q_EMIT captured(button);
        return;
    }
    for (const int key : m_nav.update(bits, m_clock.elapsed()))
        sendKey(key);
}

void GamepadNavigator::sendKey(int key)
{
    QWindow *window = QGuiApplication::focusWindow();
    if (!window)
        return;
    if (!m_padUsed) {
        m_padUsed = true;
        Q_EMIT padUsedChanged();
    }
    const Qt::KeyboardModifiers mods = key == Qt::Key_Backtab ? Qt::ShiftModifier : Qt::NoModifier;
    QKeyEvent press(QEvent::KeyPress, key, mods);
    QCoreApplication::sendEvent(window, &press);
    QKeyEvent release(QEvent::KeyRelease, key, mods);
    QCoreApplication::sendEvent(window, &release);
    // Buttons, switches and boxes answer Space, lists and grids Return:
    // a confirm nobody took goes again as Space.
    if (key == Qt::Key_Return && !press.isAccepted()) {
        QKeyEvent spacePress(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
        QCoreApplication::sendEvent(window, &spacePress);
        QKeyEvent spaceRelease(QEvent::KeyRelease, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
        QCoreApplication::sendEvent(window, &spaceRelease);
    }
}

} // namespace emuji
