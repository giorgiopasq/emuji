// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - the saves here and on a WebDAV server made the same.
//
// On the server nothing is ever written over. Saves that change are sent as a
// new file, a revision, named after its content and the one it goes on from;
// only then the one it goes on from is removed. Two computers that send at the
// same moment leave two revisions that go on from the same one: whoever looks
// next sees both, and asks. No lock, no condition a server might not know.
//
// This computer remembers the last revision that the two sides had in common:
// so it knows which side has changed since. Nothing is ever lost to a sync:
// what gives way goes among the previous versions.
#pragma once

#include "SaveSets.h"
#include "WebDav.h"

#include <QHash>
#include <QList>
#include <QString>

#include <atomic>

namespace emuji::sync {

// What both sides had: kept on this computer, not among the saves (another
// computer that shares the folder has its own).
class Memory
{
public:
    // `place`: the server, the user and the Saves folder; another one, and
    // there is nothing in common yet.
    explicit Memory(const QString &place);
    // `what`: a set (setName()), or something else to remember.
    QString of(const QString &what) const { return m_common.value(what); }
    void set(const QString &what, const QString &value);
    void drop(const QString &what) { m_common.remove(what); }
    bool save();
    static void forgetAll();

private:
    QString m_file;
    QHash<QString, QString> m_common;
};

struct Conflict {
    sets::Set here, there;
    QString file; // on the server
    bool valid() const { return !file.isEmpty(); }
};

enum class Choice { Ask, Here, There };

struct Scope {
    // Empty: everything. Otherwise one game, and its console's storage.
    QString systemId, name, fingerprint;
    Choice choice = Choice::Ask; // for a conflict of that game
};

struct Outcome {
    WebDav::Error error = WebDav::Error::None;
    QString detail;
    int sent = 0, received = 0;
    QList<Conflict> conflicts;
    QStringList problems; // sets that could not be synced, and why
    int settled = 0; // sets that are the same here and there
    int code = 0; // the last error the server answered with
    // The server takes none of the saves: trying again won't help.
    bool nothingPasses() const { return ok() && code != 0 && settled == 0 && sent == 0 && received == 0; }
    bool ok() const { return error == WebDav::Error::None; }
};

Outcome run(WebDav &server, Memory &memory, const Scope &scope, const std::atomic<bool> *stop);

// "psx-game-<24 digits>": a set on the server, whatever its revision.
QString setName(const QString &systemId, const QString &key);
struct Revision {
    QString file, set;
    int number = 0; // one more than any seen when it was sent: going back to an
                    // earlier content is not going round in a circle
    QString parent, hash; // the first digits of the contents' sums
};
QString fileName(const QString &setName, int number, const QString &parentHash, const QString &hash);
// The revisions among the files of the server's folder.
QList<Revision> revisions(const QHash<QString, WebDav::Entry> &files);

} // namespace emuji::sync
