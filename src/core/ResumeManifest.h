// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - the resume point (auto.state) is only offered for the files it
// was made from.
//
// Next to auto.state the core host writes auto.manifest: every file of the
// game with its size and modification time. Files are the one launched, the
// ones a .m3u / .cue / .ccd refers to (recursively) and any .sbi / .sub with
// the same base name as one of them. Paths are relative to the folder of the
// launched file. A state whose manifest is missing or no longer matches is
// not resumed: loading a state into a different dump or a re-ripped disc can
// crash the core or corrupt the game.
#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace emuji::resume {

enum class Status {
    None,    // no auto.state
    Valid,   // auto.state made from these very files
    Changed, // auto.state present, manifest missing or different
};

// Absolute paths of every file the game is made of, launched file first.
QStringList gameFiles(const QString &launched);

// JSON manifest for these files.
QByteArray build(const QString &launched);

// Whether the resume point in `stateDir` may be used with `launched`.
Status check(const QString &stateDir, const QString &launched);

QString statePath(const QString &stateDir);    // <stateDir>/auto.state

// A state's name is a file name inside the game's state folder: one plain
// component, no separators, not "." or "..". Checked wherever a name
// crosses a boundary (IPC, the saves window).
bool isPlainName(const QString &name);
QString manifestPath(const QString &stateDir); // <stateDir>/auto.manifest

} // namespace emuji::resume
