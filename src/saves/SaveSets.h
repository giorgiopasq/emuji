// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - the saves of a game as one thing: found, packed, put back.
//
// A set is what belongs together: a game's save files, quick saves and chosen
// cover, or, for the consoles whose emulator keeps a storage of its own (PSP,
// PS3, PS Vita, 3DS, Wii, GameCube), one save of that storage. Its key is the
// same on every computer (the game's fingerprint, or the place in the storage),
// whatever the file of the game is called there.
//
// One kind of archive for everything: a zip that opens without Emuji, with the
// files as they are in the Saves folder and "emuji-saves.json", first, that
// says what they are. An export has every set, a previous version or a file on
// the sync server has one.
#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <optional>

namespace emuji::sets {

struct File {
    // What it is, without the game's name: "save.srm", "save_1.mcd",
    // "state/auto.state", "cover.png"; for a console's storage, the path in it.
    QString as;
    QString path; // on disk, or in the archive
    qint64 size = 0;
    QString sha1;
    qint64 date = 0; // ms
};

struct Set {
    QString systemId;
    QString key;  // "game:<fingerprint>", "console:<path>", or "name:<name>" when nothing says whose they are
    QString name; // the game's name in Saves, or the last part of the path
    QList<File> files;
    QString hash;     // of the content; empty until measured
    QString title;    // the user's own names for the game
    QString sortName;
    qint64 played = 0;
    QString playedAs; // previous versions of a console's storage: the game that was being played
    QString computer; // sync: where it was made

    bool isGame() const { return !key.startsWith(u"console:"); }
    qint64 saved() const; // the newest file, ms
    qint64 size() const;
};

// Every set in the Saves folder; one system's, if given.
QList<Set> all(const QString &systemId = {});
// The set of one game (no files: it has no saves). `fingerprint` may be empty.
Set ofGame(const QString &systemId, const QString &name, const QString &fingerprint);
// Reads the files: their sums and the set's. False if one can't be read.
bool measure(Set *set);

// Writes an archive, whole or not at all. The sets are measured if they aren't.
bool pack(QList<Set> sets, const QString &file, QString *error, const std::atomic<bool> *stop = nullptr);
// What is in an archive, checked: only what belongs in a Saves folder is let
// through. Nothing if it isn't one of Emuji's.
std::optional<QList<Set>> list(const QString &file, QString *error);

// What putting a set of an archive in place would mean.
enum class Meeting { New, Same, Different };
struct Local {
    Meeting meeting = Meeting::New;
    Set set; // what is here now, at its place
};
Local meet(const Set &incoming);

// Puts sets of an archive in place of those here. What is replaced is first
// kept as a previous version. Each set changes whole or not at all: cut short
// halfway, finishPending() completes it.
bool restore(const QString &archive, const QList<Set> &wanted, QString *error);
// Replacements cut short by a crash: completed. False if some still can't be.
bool finishPending();

// --- previous versions -------------------------------------------------------
struct Version {
    QString file;
    Set set;
    QDateTime made;
};
// Keeps a copy of a set, unless the last one kept is the same.
bool keepVersion(Set set, QString *error = nullptr);
// One that is already packed (a set of another computer that lost).
bool keepPacked(const QString &archive, const Set &set);
QList<Version> versions(const QString &systemId, const QString &name, const QString &fingerprint);

// Short, the same everywhere, fit for a file name.
QString shortKey(const QString &systemId, const QString &key);

} // namespace emuji::sets
