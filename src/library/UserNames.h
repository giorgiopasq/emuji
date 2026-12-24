// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - what the user's games are called and when they were played, kept
// beside the saves (Saves/*.json, "<system>/<gameId>" -> value) so that it
// follows them to other computers.
#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>

namespace emuji::names {

enum class File {
    Recent, // recent.json: when last played, in ms
    Titles, // titles.json: the name the user gave the game
    SortAs, // sort-names.json: the name used only for the order
};

QJsonObject read(File file);
bool write(File file, const QJsonObject &names);

struct Rename {
    QString systemId, from, to;
};
// Games that changed name: in every file, their entry follows them.
void rename(const QList<Rename> &renames);

} // namespace emuji::names
