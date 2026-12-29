// SPDX-License-Identifier: GPL-3.0-or-later
// The controller's buttons as the player wants them: on a virtual controller,
// from the button to what the emulator and Emuji's menus read.
#include <SDL3/SDL.h>

#include <QGuiApplication>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>

#include <cstdio>

#include "app/Settings.h"
#include "input/GamepadNavigator.h"
#include "input/InputManager.h"
#include "libretro.h"

using namespace emuji;

static int bad = 0;
static void check(bool ok, const char *what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    bad += ok ? 0 : 1;
}

// A controller of a kind, whose buttons are pressed from here.
struct VirtualPad {
    SDL_JoystickID id = 0;
    SDL_Joystick *joystick = nullptr;
    VirtualPad(SDL_GamepadType type, Uint16 vendor, Uint16 product)
    {
        SDL_VirtualJoystickDesc d;
        SDL_INIT_INTERFACE(&d);
        d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        d.vendor_id = vendor;
        d.product_id = product;
        d.naxes = SDL_GAMEPAD_AXIS_COUNT;
        d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        d.name = "Test controller";
        Q_UNUSED(type)
        id = SDL_AttachVirtualJoystick(&d);
        joystick = SDL_OpenJoystick(id);
        SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768);
        SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -32768);
    }
    ~VirtualPad()
    {
        SDL_CloseJoystick(joystick);
        SDL_DetachVirtualJoystick(id);
    }
    void press(SDL_GamepadButton b, bool on = true) { SDL_SetJoystickVirtualButton(joystick, b, on); }
    void trigger(SDL_GamepadAxis a, int v) { SDL_SetJoystickVirtualAxis(joystick, a, Sint16(v)); }
};

int main(int argc, char **argv)
{
    QTemporaryDir tmp;
    qputenv("HOME", tmp.path().toUtf8());
    qputenv("XDG_CONFIG_HOME", (tmp.path() + QStringLiteral("/conf")).toUtf8());
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("emuji-test"));
    QCoreApplication::setApplicationName(QStringLiteral("pad"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.path() + QStringLiteral("/conf"));
    const QString nintendo = QStringLiteral("nintendo"), ps = QStringLiteral("playstation");

    // --- the choices
    Settings settings;
    check(settings.padMap(nintendo) == PadMap() && settings.padMap(ps) == PadMap(), "nothing chosen: every button is itself");
    settings.setPadBinding(nintendo, QStringLiteral("a"), RETRO_DEVICE_ID_JOYPAD_B);
    PadMap m = settings.padMap(nintendo);
    check(m.from[RETRO_DEVICE_ID_JOYPAD_A] == RETRO_DEVICE_ID_JOYPAD_B && m.from[RETRO_DEVICE_ID_JOYPAD_B] == RETRO_DEVICE_ID_JOYPAD_A,
          "a button in use: the two actions swap");
    check(settings.padMap(ps) == PadMap(), "the other consoles' are as they were");
    settings.setPadBinding(nintendo, QStringLiteral("fastforward"), RETRO_DEVICE_ID_JOYPAD_R3);
    m = settings.padMap(nintendo);
    check(m.fastForward == RETRO_DEVICE_ID_JOYPAD_R3 && m.from[RETRO_DEVICE_ID_JOYPAD_R3] == -1, "fast forward takes a button: its action has none");
    settings.setPadBinding(nintendo, QStringLiteral("r3"), RETRO_DEVICE_ID_JOYPAD_R3);
    m = settings.padMap(nintendo);
    check(m.fastForward == -1 && m.from[RETRO_DEVICE_ID_JOYPAD_R3] == RETRO_DEVICE_ID_JOYPAD_R3, "and gives it back");
    settings.setPadBinding(nintendo, QStringLiteral("fastforward"), RETRO_DEVICE_ID_JOYPAD_R3);
    settings.setPadBinding(nintendo, QStringLiteral("x"), RETRO_DEVICE_ID_JOYPAD_L2);
    m = settings.padMap(nintendo);
    check(PadMap::fromText(m.toText()) == m, "the same on the other side of the channel");
    check(PadMap::fromText("1,2,x") == PadMap() && PadMap::fromText(QByteArray("99,").repeated(16) + "0") == PadMap() && PadMap::fromText("") == PadMap(),
          "nonsense: every button is itself");

    // --- in a game
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    if (!SDL_Init(SDL_INIT_GAMEPAD)) {
        std::printf("FAIL SDL: %s\n", SDL_GetError());
        return 1;
    }
    {
        VirtualPad pad(SDL_GAMEPAD_TYPE_XBOXONE, 0x045e, 0x02ea);
        InputManager in;
        int pauses = 0;
        in.setHotkeyHandler([&](InputManager::Hotkey) { ++pauses; });
        in.initGamepads();
        in.poll();
        auto button = [&](unsigned id) { return in.state(0, RETRO_DEVICE_JOYPAD, 0, id) != 0; };
        auto analog = [&](unsigned id) { return in.state(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_BUTTON, id); };
        pad.press(SDL_GAMEPAD_BUTTON_SOUTH);
        in.poll();
        check(button(RETRO_DEVICE_ID_JOYPAD_B) && !button(RETRO_DEVICE_ID_JOYPAD_A), "nothing chosen: the bottom button is the bottom one");
        in.setPadMap(m);
        in.poll();
        check(button(RETRO_DEVICE_ID_JOYPAD_A) && !button(RETRO_DEVICE_ID_JOYPAD_B), "swapped: the game reads the other one");
        check((in.navigationBits() & PadNavigation::Confirm) && !(in.navigationBits() & PadNavigation::Back), "the menus still take the bottom one as yes");
        pad.press(SDL_GAMEPAD_BUTTON_SOUTH, false);
        pad.trigger(SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 0);
        in.poll();
        check(button(RETRO_DEVICE_ID_JOYPAD_X) && !button(RETRO_DEVICE_ID_JOYPAD_L2), "a trigger as a button");
        check(analog(RETRO_DEVICE_ID_JOYPAD_X) > 8000 && analog(RETRO_DEVICE_ID_JOYPAD_X) < 0x7FFF && analog(RETRO_DEVICE_ID_JOYPAD_L2) == 0,
              "with how far it is pressed");
        pad.trigger(SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768);
        pad.press(SDL_GAMEPAD_BUTTON_NORTH);
        in.poll();
        check(button(RETRO_DEVICE_ID_JOYPAD_L2) && analog(RETRO_DEVICE_ID_JOYPAD_L2) == 0x7FFF, "a button as a trigger: all the way");
        pad.press(SDL_GAMEPAD_BUTTON_NORTH, false);
        check(!in.fastForward(), "fast forward: not held");
        pad.press(SDL_GAMEPAD_BUTTON_RIGHT_STICK);
        in.poll();
        check(in.fastForward() && !button(RETRO_DEVICE_ID_JOYPAD_R3), "fast forward: held, and the game doesn't see it");
        pad.press(SDL_GAMEPAD_BUTTON_RIGHT_STICK, false);

        // Start and Select given to something else: the way out is the same.
        PadMap odd = m;
        odd.from[RETRO_DEVICE_ID_JOYPAD_START] = odd.from[RETRO_DEVICE_ID_JOYPAD_SELECT] = -1;
        in.setPadMap(odd);
        in.poll();
        pauses = 0;
        pad.press(SDL_GAMEPAD_BUTTON_START);
        pad.press(SDL_GAMEPAD_BUTTON_BACK);
        in.poll();
        check(pauses == 1, "Start + Select open the menu whatever was chosen");
        pad.press(SDL_GAMEPAD_BUTTON_START, false);
        pad.press(SDL_GAMEPAD_BUTTON_BACK, false);
        pad.press(SDL_GAMEPAD_BUTTON_GUIDE);
        in.poll();
        check(pauses == 2, "and so does the guide button");
        in.shutdownGamepads();
    }

    // --- choosing, in Emuji
    auto spin = [&](int ms) {
        for (int i = 0; i < ms / 5; ++i) {
            QCoreApplication::processEvents();
            QThread::msleep(5);
        }
    };
    struct Kind { Uint16 vendor, product; const char *south, *east, *l2, *start; const char *what; };
    for (const Kind &k : {Kind{0x054c, 0x0ce6, "✕", "○", "L2", "Options", "DualSense"}, Kind{0x045e, 0x02ea, "A", "B", "LT", "Menu", "Xbox"},
                          Kind{0x057e, 0x2009, "B", "A", "ZL", "+", "Switch Pro"}}) {
        VirtualPad pad(SDL_GAMEPAD_TYPE_STANDARD, k.vendor, k.product);
        GamepadNavigator nav;
        QList<int> got;
        QObject::connect(&nav, &GamepadNavigator::captured, [&](int b) { got << b; });
        nav.setActive(true);
        spin(60);
        std::printf("     %s: %s %s %s %s\n", k.what, qPrintable(nav.buttonName(RETRO_DEVICE_ID_JOYPAD_B)), qPrintable(nav.buttonName(RETRO_DEVICE_ID_JOYPAD_A)),
                    qPrintable(nav.buttonName(RETRO_DEVICE_ID_JOYPAD_L2)), qPrintable(nav.buttonName(RETRO_DEVICE_ID_JOYPAD_START)));
        check(nav.buttonName(RETRO_DEVICE_ID_JOYPAD_B) == QString::fromUtf8(k.south) && nav.buttonName(RETRO_DEVICE_ID_JOYPAD_A) == QString::fromUtf8(k.east)
                  && nav.buttonName(RETRO_DEVICE_ID_JOYPAD_L2) == QLatin1String(k.l2) && nav.buttonName(RETRO_DEVICE_ID_JOYPAD_START) == QLatin1String(k.start),
              "the names written on it");
        pad.press(SDL_GAMEPAD_BUTTON_SOUTH); // still held: it chose the row
        spin(60);
        nav.capture(true);
        spin(60);
        check(got.isEmpty(), "the button that asked isn't the answer");
        pad.press(SDL_GAMEPAD_BUTTON_SOUTH, false);
        spin(60);
        pad.press(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
        spin(60);
        check(got == QList<int>{RETRO_DEVICE_ID_JOYPAD_L}, "the next one is");
        pad.press(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, false);
        spin(30);
        pad.press(SDL_GAMEPAD_BUTTON_EAST);
        spin(60);
        check(got.size() == 1, "and only that one");
    }
    SDL_Quit();
    std::printf("%s\n", bad ? "FAILED" : "all good");
    return bad ? 1 : 0;
}
