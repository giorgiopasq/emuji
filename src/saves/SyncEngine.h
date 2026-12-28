// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - the saves here and on a WebDAV server made the same.
//
// One file on the server for each set of saves. For each, this computer
// remembers what the two had in common last time: so it knows which side has
// changed since, and only when both have is there something to ask. Nothing
// is ever lost to it: what gives way goes among the previous versions.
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
    struct Common {
        QString etag, hash;
    };
    // `place`: the server, the user and the Saves folder; another one, and
    // there is nothing in common yet.
    explicit Memory(const QString &place);
    Common of(const QString &file) const { return m_common.value(file); }
    void set(const QString &file, const Common &c);
    void drop(const QString &file) { m_common.remove(file); }
    bool save();
    static void forgetAll();

private:
    QString m_file;
    QHash<QString, Common> m_common;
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
    bool ok() const { return error == WebDav::Error::None; }
};

Outcome run(WebDav &server, Memory &memory, const Scope &scope, const std::atomic<bool> *stop);

// The name of a set's file on the server.
QString fileName(const sets::Set &set);

} // namespace emuji::sync
