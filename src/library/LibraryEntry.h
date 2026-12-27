// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - one game of the library, and the names it goes by.
#pragma once

#include <QString>
#include <QStringList>

namespace emuji {

struct LibraryEntry {
    QString title;  // file name without extension
    QString gameId; // name used for saves: the title, or "<folder> - <title>" if titles collide
    QString path;
    QString systemId;
    QString systemName;
    QString resumeImage;
    QString cover;
    QString officialTitle;
    bool customCover = false;
    qint64 lastPlayed = 0;
    int discCount = 1;
    int discNumber = 0;
    QString identityPath; // file that identifies the game (first disc of a group); empty = path
    QStringList discs;    // the discs of a set Emuji put together, in order
    QStringList discNames; // and the names their saves had, each by itself
    QString localCover;   // an image beside the game (its own folder), or empty
    bool localCoverNamed = false; // named for the game (wins over the downloaded box)
    QString userTitle;    // the name the user gave the game, or empty
    QString sortName;     // the user's "Sort as", or empty
};

// The user's "Sort as", else the game's place in its series
// (data/series.json), else its title.
QString sortKey(const LibraryEntry &e);
// The title Emuji gives a game by itself (no name of the user's).
QString automaticTitle(const LibraryEntry &e);
// Title shown for a game: the user's, the database's, else the file
// name without its release tags ("Final Fantasy XIII (Europe) (En,Fr)").
QString displayTitle(const LibraryEntry &e);
QString cleanTitle(const QString &fileTitle);

} // namespace emuji
