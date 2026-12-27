// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - what is in the Games folder: every game with its system, names,
// saves name and cover, in the order the library shows them. Runs off the
// main thread.
#pragma once

#include "LibraryEntry.h"

#include <QStringList>
#include <QVector>

#include <functional>
#include <optional>

namespace emuji {

// Gives every game its own gameId (the name of its saves): two different
// files of a system never share one, wherever they are below `root`.
void makeIdsUnique(QVector<LibraryEntry> &found, const QString &root);

// The games below `folder`, except in the `skip` folders; nothing when
// cancelled() said so meanwhile.
std::optional<QVector<LibraryEntry>> scanLibrary(const QString &folder, const QStringList &skip,
                                                 const std::function<bool()> &cancelled);

// `path` is below `dir`.
bool isInside(const QString &path, const QString &dir);
QString fileUrl(const QString &path);
// The picture of where the game was left, or empty.
QString resumeImageFor(const QString &systemId, const QString &gameId);
// The cover to show: the user's (`custom`), one named for the game beside
// it, the downloaded box, else an image that sits in its folder.
QString coverUrl(const LibraryEntry &e, const QString &custom);

} // namespace emuji
