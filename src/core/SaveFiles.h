// SPDX-License-Identifier: GPL-3.0-or-later
// Writing what a player can't get back: a save is replaced whole or not at all.
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

namespace emuji::saves {

struct File {
    QString path;
    QByteArray data;
};

// Files that only make sense together (a state, which emulator made it, its
// picture). All of them are written beside the old ones first, and only when
// every one is on disk do they take their places, in the order given: a full
// disk leaves the old set as it was. Put first the file whose place, taken
// alone, does no harm.
bool writeTogether(const QList<File> &files);

// Keeps `content` beside `path` as "<path>-<size>" ("Game.srm-32768"),
// never over a copy already there. True when a copy exists.
bool keepCopy(const QString &path, const QByteArray &content);

} // namespace emuji::saves
