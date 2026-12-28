// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - how sharp a console's picture is drawn, chosen without asking.
//
// Three things decide: the screen (more detail than it shows is wasted), the
// graphics card (what it can surely do) and, from then on, how the game really
// ran on this computer: slowed down, it is drawn with less detail the next
// time; with plenty of room left, with more. Never in the middle of a game.
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <utility>

namespace emuji::picture {

enum class Gpu { Software, Integrated, Discrete };
// By the name the driver gives ("AMD Radeon 890M (radeonsi, ...)").
Gpu gpuClass(const QString &renderer);

// A system's "resolution" in systems.json.
struct Steps {
    QByteArray key;  // the emulator's option
    int lines = 0;   // of the console's own picture
    QList<std::pair<double, QByteArray>> values; // times the console's own, the option's value; rising
    double integrated = 1, discrete = 1; // where to start from, at most
    bool isValid() const { return !key.isEmpty() && lines > 0 && !values.isEmpty(); }
};

// What earlier sessions of a game have said.
struct Learned {
    double scale = 0;   // 0: nothing yet
    double ceiling = 0; // too much for this computer; 0: none known
    double slowness = 0; // of the session that made it go down
    bool settled = false; // less detail didn't help: it isn't the picture that is heavy
};

// The index in steps.values. `screenLines`: height of the screen in pixels, 0 if unknown.
int choose(const Steps &steps, Gpu gpu, int screenLines, const Learned &learned);

// Ten seconds of play at a time: how fast it went (1: right), how much of the
// time the emulator needed (1: all of it).
class Session
{
public:
    void add(double speed, double load);
    // What to remember after having played with `used`; the same as before when
    // it was too short to tell.
    Learned lesson(const Steps &steps, int used, int screenLines, const Learned &before) const;

private:
    int m_count = 0, m_slow = 0;
    double m_speed = 0, m_load = 0;
};

// Kept on this computer, for each game and graphics card. With another version
// of the emulator (`core`) what was too much may not be any more: it goes on
// from the same detail, and finds out again.
Learned recall(const QString &game, const QString &gpu, const QString &core);
void remember(const QString &game, const QString &gpu, const QString &core, const Learned &learned);

} // namespace emuji::picture
