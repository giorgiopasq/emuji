// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - games are identified by their content, saves keep the ROM's name.
//
// Every game gets a fingerprint (SHA-1 of the file, or of its size, start
// and end for very large disc images). <Emuji>/Saves/library.json maps each
// fingerprint to the system and the file name the game had last time. When
// the user renames a ROM, the saves, quick saves and chosen cover follow it
// to the new name, so they stay recognisable by name in the Saves folder.
//
// Whose saves they are is also written beside them, in "<name>.game", before
// the game first starts. It goes wherever they go (renamed, copied to another
// computer, restored from a backup) and is what counts when library.json is
// missing, damaged, out of reach, or says otherwise.
#pragma once

#include <QHash>
#include <QIODevice>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <tuple>
#include <utility>

namespace emuji {

// Content fingerprint; cached by path, size and dates.
QString gameFingerprint(const QString &path);
// The same without reading the file: empty unless it is known for the file as
// it is now.
QString knownFingerprint(const QString &path);
// Size and dates (the one no program can set, too, where the disk has it):
// another file at the same path has another.
QString fileStamp(const QString &path);
// A few pieces of the file are still what they were when its fingerprint was
// computed. Some disks keep only dates that a program can set, and all the
// ROMs of a collection often have the same one. If they aren't, the
// fingerprint is forgotten. True if there is none, or it can't be read.
bool stillTheSame(const QString &path);
// The one it had when last computed, even if the file is no longer there;
// empty if never.
QString lastFingerprint(const QString &path);
// The same from an open file of `size` bytes. Empty if it can't be read whole.
QString contentFingerprint(QIODevice &file, qint64 size);

class GameIndex {
public:
    struct Record {
        QString systemId;
        QString name; // ROM file name without extension
    };

    // Loads <saves root>/library.json.
    explicit GameIndex(const QString &savesRoot);

    // A game's saves moved from one name to another. `other`: they are not
    // the renamed game's, but others that were at its new name, set aside.
    struct Rename {
        QString systemId;
        QString from;
        QString to;
        bool other = false;
        bool empty = false; // there were no saves, only the name
    };
    // Reconciles the library with the index. `games` holds (fingerprint,
    // systemId, name) for every game currently in the Games folder. Returns
    // the moves completed, in order.
    //
    // Afterwards the files at a game's name are its own. If others are there
    // already, they go first, whole, to "<name> (other save)": nothing is
    // replaced, and no game wakes up with another's progress. The one that is
    // known to be theirs follows them in the index.
    //
    // What is to move is written in library.json before anything moves: a
    // crash, a file in use, a folder still syncing, and the next scan goes on
    // from there, never starting over with half a set at each name.
    QList<Rename> reconcile(const QList<std::tuple<QString, QString, QString>> &games);

    // The name of the saves of a game that isn't in the library (opened from
    // a file manager): the one it has, or `name` if no other game has it.
    QString nameFor(const QString &fingerprint, const QString &systemId, const QString &name);

    // A game is about to be played with the saves at `name`: written beside
    // them, and in the index, before it can write any. `Unwritable`: that
    // can't be written, while the saves could.
    enum class Claim { Done, Foreign, Unwritable };
    Claim claim(const QString &fingerprint, const QString &systemId, const QString &name);

    bool save() const;
    // The index is there but isn't ours to change: of a later Emuji, or it
    // can't be opened now. No save is moved.
    bool readOnly() const { return m_state == State::Later || m_state == State::Unreadable; }
    bool later() const { return m_state == State::Later; }
    // The saves at `name` are another content's, or on their way: this one
    // must not be played on them.
    bool blocked(const QString &fingerprint, const QString &systemId, const QString &name) const;
    // Sets of saves copied by reconcile() because the file they were made with
    // was replaced by another of the same name: (name, name of the copy).
    const QList<std::pair<QString, QString>> &copies() const { return m_copies; }
    // Whether what is saved at `name` is for this content: its own, or
    // nobody's and it is new to Emuji. Not by the name alone: a ROM just
    // renamed leaves its name, and for a moment its saves, to another one put
    // in its place.
    bool inPlace(const QString &fingerprint, const QString &systemId, const QString &name) const;
    // "<system>/<name>" of every game known.
    QSet<QString> names() const;
    // Saves on their way from or to this name.
    bool moving(const QString &systemId, const QString &name) const;
    // Every game known: fingerprint -> where its saves are.
    const QHash<QString, Record> &records() const { return m_records; }
    // The files of a game's saves in Saves/<system>, the one that says whose
    // they are included. (Quick saves and the chosen cover have folders.)
    QStringList gameFiles(const QString &systemId, const QString &name) const;
    bool hasSaves(const QString &systemId, const QString &name) const;
    // Whose they are, by what is written beside them; empty if nothing is.
    QString owner(const QString &systemId, const QString &name) const;
    // What "<name>.game" says.
    static QByteArray ownerText(const QString &fingerprint, bool guess = false);
    // Some files could not be moved yet.
    bool unfinished() const { return !m_moves.isEmpty(); }

private:
    QList<Rename> plan(const QList<std::tuple<QString, QString, QString>> &games);
    QList<Rename> runMoves();
    bool moveGameFiles(const Rename &r) const;
    QString freeName(const QString &systemId, const QString &name) const;

    QString ownerFile(const QString &systemId, const QString &name) const;
    bool foreign(const QString &fingerprint, const QString &systemId, const QString &name) const;
    void readOwners();
    void handOver(const QList<std::tuple<QString, QString, QString>> &games, const QHash<QString, Record> &before,
                  const QList<Rename> &moved);
    void dropCopy(const QString &systemId, const QString &kept) const;
    bool copyGameFiles(const QString &systemId, const QString &from, const QString &to) const;

    QString m_file;
    enum class State { Valid, Absent, Damaged, Unreadable, Later };
    mutable State m_state = State::Valid;
    QList<std::pair<QString, QString>> m_copies;
    QList<Rename> m_stuck; // to be done, and the index can't be written
    QString m_savesRoot;
    QHash<QString, Record> m_records; // where the saves are, or will be after m_moves
    QList<Rename> m_moves;
};

} // namespace emuji
