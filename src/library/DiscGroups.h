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

} // namespace emuji
