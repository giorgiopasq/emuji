// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - removing a game: which files and folders are its own.
#pragma once

#include "LibraryEntry.h"

#include <QStringList>
#include <QVector>

namespace emuji {

struct RemovalPlan {
    bool outside = false;  // it isn't in the Games folder: nothing may go
    QStringList targets;   // files, and folders that hold this game only
    QString emujiPlaylist; // written by Emuji in its own data: just deleted
};

// Looks only; `gamesRoot` is the Games folder, clean and absolute.
RemovalPlan planRemoval(const LibraryEntry &e, const QVector<LibraryEntry> &library, const QString &gamesRoot);

} // namespace emuji
