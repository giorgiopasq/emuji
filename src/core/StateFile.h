// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - the file of a saved state (<name>.state).
//
// One file says everything that must be true together: the state, and a note
// at its end with the emulator that made it, the game files it belongs to
// (resume point), the disc in the console and which picture is its own. A
// file is replaced whole or not at all, so there is no moment - a crash
// between two files, a sync client halfway through - in which a state goes
// under the note of another. The files beside it (.core, auto.manifest, disc,
// .png) are for older versions of Emuji, which read them, and for show: when
// the state has its note, nothing in them is believed.
#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>

namespace emuji::state {

// The file's content: compressed, with the note. `png` is the picture that
// goes beside it (may be empty). Empty if it can't be made.
QByteArray pack(const QByteArray &raw, QJsonObject note, const QByteArray &png);
// The state in a file, as the emulator made it. Files from before are read
// too. Empty: not there, or damaged.
QByteArray read(const QString &path);
// Its note; empty for a state from before 0.37.3.
QJsonObject note(const QString &path);
// A state that has, or had, a note that can't be read: what is beside it is
// not to be asked instead.
bool damaged(const QString &path);
// The picture of state `name`, or empty: none, or it is another state's.
QString picture(const QString &stateDir, const QString &name);

} // namespace emuji::state
