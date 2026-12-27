// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - the resume point (auto.state) is only offered for the files it
// was made from.
//
// In the note of auto.state (StateFile.h), and beside it in auto.manifest for
// older versions of Emuji, the core host writes a manifest: every file of the
// game with its size and modification time. Files are the one launched, the
// ones a .m3u / .cue / .ccd refers to (recursively) and any .sbi / .sub with
// the same base name as one of them. Paths are relative to the folder of the
// launched file. A state whose manifest is missing or no longer matches is
// not resumed: loading a state into a different dump or a re-ripped disc can
// crash the core or corrupt the game.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <condition_variable>
#include <mutex>
#include <thread>

namespace emuji::resume {

enum class Status {
    None,    // no auto.state
    Valid,   // auto.state made from these very files
    Changed, // auto.state present, manifest missing or different
    OtherCore, // made by another version of the emulator (when it is known)
};

// Which emulator makes a state, as noted beside it: the name and version it
// reports ("SwanStation 1.0.0 c79458a"). Some report a release only
// ("bsnes 115"): then the source commit, when Emuji installed the emulator
// and so knows it, is added ("bsnes 115 f9344df"). Not the file's hash: a
// rebuild of the same source reads the same states.
QString coreTag(const QString &name, const QString &version, const QString &commit);
// The two notes can be the same emulator. One without a commit (made before
// Emuji noted it) says nothing about it: taken as the same, as it was.
bool sameCore(const QString &made, const QString &now);

// Absolute paths of every file the game is made of, launched file first.
QStringList gameFiles(const QString &launched);

// The content of a game's files in short, for the manifest. Read while the game
// runs, slowly, so as not to disturb it, and never on closing: a disc in
// twenty tracks takes seconds, and from a slow disk longer than a game is
// given to close. What the last manifest knows of files that haven't changed
// isn't read again. A file not read yet has none: it is then known by size and
// date alone, until a later session.
class Prints
{
public:
    Prints(const QString &launched, const QString &stateDir, int delayMs = 20000, int pauseMs = 250);
    ~Prints();
    Prints(const Prints &) = delete;
    Prints &operator=(const Prints &) = delete;
    QString of(const QString &path, qint64 size, qint64 mtime) const; // empty: not known (yet)
    void wait(); // for all of them (tests)

private:
    struct Known {
        qint64 size, mtime;
        QString print;
    };
    bool pause(int ms); // false: stopping
    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_stop = false;
    QHash<QString, Known> m_known;
    std::thread m_thread;
};

// JSON manifest for these files, and the emulator that made the state
// ("SwanStation 1.0.0 c79458a": its name and version as it reports them).
// Without `prints` the files are read now.
QByteArray build(const QString &launched, const QString &core = {}, const Prints *prints = nullptr);

// What goes in the note of a state: who made it and, for the resume point,
// the manifest and the disc in the console (-1: a game on one disc).
QJsonObject noteFor(const QString &core, const QByteArray &manifest = {}, int disc = -1);

// Whether the resume point in `stateDir` may be used with `launched`, and
// with `core` when given: a state from another version of an emulator may
// crash it, or the game, later on.
Status check(const QString &stateDir, const QString &launched, const QString &core = {});

QString statePath(const QString &stateDir);    // <stateDir>/auto.state

// Which emulator made a state ("auto": the resume point). Empty: not noted
// (older).
QString madeBy(const QString &stateDir, const QString &name);

// The resume point becomes save `name` of the game, called `title` in the
// saves window: before a new one takes its place without having come from it.
bool setAside(const QString &stateDir, const QString &name, const QString &title);

// A resume point ("auto") or one left by starting over ("before-...") becomes
// a save that nothing replaces or tidies up. Its new name; empty: any other
// state, which is already so, or it could not be done.
QString keepForGood(const QString &stateDir, const QString &name);
QString newStateName(const char *prefix); // <prefix><date>-<random>
QString slotName(int slot);               // "slot1"; below zero "auto"

// The folder of the playlists Emuji writes for multi-disc games. They name
// discs elsewhere, by full path: only for these are such files part of the
// game. (A user's list counts only inside its own folder.)
void setOwnLists(const QString &dir);

// A state's name is a file name inside the game's state folder: one plain
// component, no separators, not "." or "..". Checked wherever a name
// crosses a boundary (IPC, the saves window).
bool isPlainName(const QString &name);
QString manifestPath(const QString &stateDir); // <stateDir>/auto.manifest

} // namespace emuji::resume
