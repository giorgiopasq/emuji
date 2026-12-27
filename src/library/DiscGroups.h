// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - games on several discs: one entry in the library, played through a
// playlist.
#pragma once

#include "LibraryEntry.h"

#include <QStringList>
#include <QVector>

namespace emuji {

// Files listed by an .m3u playlist (paths relative to the playlist).
QStringList readPlaylist(const QString &path);
// The discs of each set become one entry.
void groupDiscs(QVector<LibraryEntry> &found);
// Once every game has its gameId: each set gets its playlist and its memory
// card, both named after it.
void finishDiscGroups(QVector<LibraryEntry> &found);
// The PlayStation 2 card a set had until 0.38.0, when its name depended on
// where the Emuji folder was: the newest of them is copied to the name it has
// now. None is touched, and nothing is done if there is one already.
void adoptOldCards(const LibraryEntry &e, const QVector<LibraryEntry> &library);

} // namespace emuji
