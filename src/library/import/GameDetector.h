// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - "Add games": which games a set of files makes (a cue and its
// tracks, a playlist and its discs, a PS3 folder...) and for which system,
// told from their content. Reads only: nothing is moved here.
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace emuji {
struct SystemDef;
}

namespace emuji::importer {

// One game to place: its main file (what the library opens) and every file
// it needs. `cue` holds a cue sheet Emuji writes for .bin files that came
// without one.
struct Unit {
    QString main;
    QStringList files;
    QString cueName;   // generated cue: its file name
    QString cueText;   // ... and contents (FILE names relative)
    QString title;
    bool fromArchive = false;
    QString folder;    // PS3 / PS Vita: the game's folder, moved whole
    bool refused = false; // a game folder we won't move (the home folder...)
};

// Every readable file below `dir`, sorted.
QStringList filesBelow(const QString &dir);
// The files a cue sheet names that are there, beside it or below.
QStringList cueFiles(const QString &cue);
// "Game (Disc 1) (Track 02)" -> "Game (Disc 1)"; track number in *track.
QString withoutTrack(const QString &base, int *track);
// A name every file system takes.
QString safeName(QString name);
// The games in these files.
QList<Unit> unitsOf(const QStringList &files, bool fromArchive);
// The system of a unit, from its content; null when it isn't a known game.
const SystemDef *systemOf(const Unit &u);
// Files beside a game that nobody needs reported ("readme.txt").
bool isClutter(const QString &path);

} // namespace emuji::importer
