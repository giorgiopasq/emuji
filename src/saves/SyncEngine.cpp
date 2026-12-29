// SPDX-License-Identifier: GPL-3.0-or-later
#include "SyncEngine.h"

#include "core/SystemCatalog.h"
#include "core/WriteWhole.h"
#include "library/GameIdentity.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QRegularExpression>
#include <QSet>
#include <QSysInfo>
#include <QTemporaryDir>

#include <algorithm>

Q_LOGGING_CATEGORY(lcSync, "emuji.sync", QtInfoMsg)

namespace emuji::sync {

static QString memoryDir() { return Paths::appDataDir() + QStringLiteral("/sync"); }

Memory::Memory(const QString &place)
    : m_file(memoryDir() + u'/' + QString::fromLatin1(QCryptographicHash::hash(place.toUtf8(), QCryptographicHash::Sha256).toHex().left(16)) + QStringLiteral(".json"))
{
    QFile f(m_file);
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    for (auto it = o.begin(); it != o.end(); ++it)
        m_common.insert(it.key(), it.value().toString());
}

void Memory::set(const QString &what, const QString &value)
{
    if (m_common.value(what) == value)
        return;
    m_common.insert(what, value);
    save();
}

bool Memory::save()
{
    QJsonObject o;
    for (auto it = m_common.cbegin(); it != m_common.cend(); ++it)
        o.insert(it.key(), it.value());
    QDir().mkpath(memoryDir());
    return writeWhole(m_file, QJsonDocument(o).toJson(QJsonDocument::Compact));
}

void Memory::forgetAll() { QDir(memoryDir()).removeRecursively(); }

// Digits, in the names. Enough: revisions are only compared with those of the
// same game, a few at a time, never with all of them (64 bits: one chance in
// billions of billions that two different ones look the same). What is
// received is checked against its whole sum, inside the archive. No defence
// against who forges them: the server is the user's, behind their password.
static constexpr int kParent = 12, kHash = 16;

QString setName(const QString &systemId, const QString &key)
{
    return systemId + (key.startsWith(u"console:") ? QStringLiteral("-console-") : QStringLiteral("-game-")) + sets::shortKey(systemId, key);
}

QString fileName(const QString &setName, int number, const QString &parentHash, const QString &hash)
{
    return setName + QStringLiteral(".%1.").arg(number, 5, 10, QChar(u'0')) + parentHash.left(kParent).leftJustified(kParent, u'0') + u'.' + hash.left(kHash) + QStringLiteral(".zip");
}

QList<Revision> revisions(const QHash<QString, WebDav::Entry> &files)
{
    static const QRegularExpression name(QStringLiteral("^([a-z0-9]+-(?:game|console)-[0-9a-f]{24})\\.(\\d{5,9})\\.([0-9a-f]{12})\\.([0-9a-f]{16})\\.zip$"));
    QList<Revision> out;
    for (auto it = files.cbegin(); it != files.cend(); ++it)
        if (const auto m = name.match(it.key()); m.hasMatch())
            out.append({it.key(), m.captured(1), m.captured(2).toInt(), m.captured(3), m.captured(4)});
    std::sort(out.begin(), out.end(), [](const Revision &a, const Revision &b) { return a.file < b.file; }); // the same on every computer
    return out;
}

namespace {

bool isHash(const QString &shortened, const QString &hash) { return !hash.isEmpty() && hash.startsWith(shortened); }

struct Run {
    WebDav &server;
    Memory &memory;
    const Scope &scope;
    const std::atomic<bool> *stop;
    QHash<QString, WebDav::Entry> there; // the server's folder, as last seen
    QTemporaryDir work;
    Outcome out;
    int n = 0;

    bool stopped()
    {
        if (!stop || !*stop)
            return false;
        out.error = WebDav::Error::Stopped;
        return true;
    }

    // Only what stops everything stops the rest.
    bool serverFailed(const QString &name)
    {
        const auto e = server.error();
        if (server.code() != 0)
            out.code = server.code();
        if (e == WebDav::Error::Other) {
            out.problems << name + QStringLiteral(": ") + server.detail();
            return false;
        }
        out.error = e;
        out.detail = server.detail();
        return true;
    }

    // Left there, it does no harm: tried again at every sync.
    void drop(const QString &file)
    {
        if (server.remove(file))
            there.remove(file);
    }

    // One set, `local` here (null: none). False: nothing more can be done.
    bool one(const QString &name, const sets::Set *local)
    {
        sets::Set here = local ? *local : sets::Set();
        const QString shown = here.name.isEmpty() ? name : here.name;
        if (local && !sets::measure(&here)) {
            out.problems << shown + QStringLiteral(": can't be read");
            return true;
        }
        QSet<QString> unusable; // damaged, or of a later Emuji: neither taken nor removed
        // Every step changes something here or there, then all is looked at
        // again; two computers at once settle in a few.
        for (int step = 0; step < 8; ++step) {
            if (stopped())
                return false;
            const QString common = memory.of(name);
            QList<Revision> all;
            for (const Revision &r : revisions(there))
                if (r.set == name && !unusable.contains(r.file))
                    all.append(r);
            // Those that nobody has gone on from.
            QList<Revision> heads;
            for (const Revision &r : std::as_const(all)) {
                const bool passed = std::any_of(all.cbegin(), all.cend(), [&r](const Revision &o) { return o.number > r.number && r.hash.startsWith(o.parent); });
                const bool twice = std::any_of(heads.cbegin(), heads.cend(), [&r](const Revision &h) { return h.hash == r.hash; });
                if (!passed && !twice)
                    heads.append(r);
            }

            const auto mine = std::find_if(heads.cbegin(), heads.cend(), [&](const Revision &r) { return isHash(r.hash, here.hash); });
            const bool sent = mine != heads.cend();
            QList<Revision> others;
            for (const Revision &r : std::as_const(heads))
                if (!isHash(r.hash, here.hash) && !isHash(r.hash, common))
                    others.append(r);
            if (others.isEmpty()) {
                if (here.files.isEmpty()) {
                    // The saves of here are gone, those of there are the last known:
                    // they come back. A disk replaced, or a folder deleted by
                    // mistake, must not empty the server (the settings say so).
                    if (heads.isEmpty())
                        return true;
                    others = heads;
                } else if (sent) {
                    memory.set(name, here.hash);
                    for (const Revision &r : std::as_const(all)) // what these go on from
                        if (r.file != mine->file)
                            drop(r.file);
                    return true;
                } else {
                    if (!send(here, name, common))
                        return !serverFailed(shown);
                    continue;
                }
            }

            // Somebody has gone on from what this computer knows, or from
            // something else.
            const Revision other = others.first();
            const QString copy = work.filePath(QString::number(++n));
            if (!server.get(other.file, copy)) {
                ++out.notReceived;
                return !serverFailed(shown);
            }
            QString why;
            const auto inside = sets::list(copy, &why);
            if (!inside || inside->size() != 1 || setName(inside->first().systemId, inside->first().key) != name || !isHash(other.hash, inside->first().hash)) {
                out.problems << shown + QStringLiteral(": on the server, ") + (why.isEmpty() ? QStringLiteral("damaged") : why);
                ++out.notReceived;
                unusable.insert(other.file);
                continue;
            }
            const sets::Set remote = inside->first();
            const bool changedHere = !here.files.isEmpty() && here.hash != common;
            Choice choice = Choice::There;
            if (changedHere || sent) {
                // A console's storage has no moment at which to ask whose it
                // is: the last played.
                choice = remote.isGame() ? scope.choice : remote.saved() > here.saved() ? Choice::There : Choice::Here;
            }
            if (choice == Choice::Ask) {
                out.conflicts.append({here, remote, other.file});
                return true;
            }
            if (choice == Choice::Here) {
                if (!sets::keepPacked(copy, remote)) {
                    out.problems << remote.name + QStringLiteral(": could not be kept among the previous versions");
                    return true;
                }
                // Those of here are there first, then the others go.
                if (!sent && !send(here, name, remote.hash))
                    return !serverFailed(shown);
                drop(other.file);
                continue;
            }
            QString error;
            if (!sets::restore(copy, {remote}, &error)) {
                out.problems << remote.name + QStringLiteral(": ") + error;
                ++out.notReceived;
                return true;
            }
            QFile::remove(copy);
            ++out.received;
            qCInfo(lcSync).noquote() << "Received:" << remote.systemId << remote.name;
            // (Those of before are among the previous versions of here.)
            if (sent)
                drop(mine->file);
            memory.set(name, remote.hash);
            here = sets::meet(remote).set;
            if (here.hash != remote.hash)
                return true; // changed already, or not whole: next time
        }
        out.problems << shown + QStringLiteral(": still changing on the server");
        return true;
    }

    bool send(sets::Set set, const QString &name, const QString &parent)
    {
        const QString local = work.filePath(QString::number(++n));
        QString why;
        set.computer = QSysInfo::machineHostName();
        if (!sets::pack({set}, local, &why, stop)) {
            // (Not the server's fault, but said in the same way.)
            server.setError(stop && *stop ? WebDav::Error::Stopped : WebDav::Error::Other, why);
            return false;
        }
        int number = 0;
        for (const Revision &r : revisions(there))
            if (r.set == name)
                number = std::max(number, r.number);
        const bool ok = server.put(fileName(name, number + 1, parent, set.hash), local, &there);
        QFile::remove(local);
        if (!ok) {
            ++out.notSent;
            return false;
        }
        memory.set(name, set.hash);
        ++out.sent;
        qCInfo(lcSync).noquote() << "Sent:" << set.systemId << set.name;
        return true;
    }
};

} // namespace

Outcome run(WebDav &server, Memory &memory, const Scope &scope, const std::atomic<bool> *stop)
{
    Run r{server, memory, scope, stop, {}, {}, {}, 0};
    if (!server.list(&r.there, true)) {
        r.out.error = server.error();
        r.out.detail = server.detail();
        r.out.code = server.code();
        return r.out;
    }
    const bool one = !scope.systemId.isEmpty();
    // What an Emuji closed while sending left halfway: removed when it has
    // been there, unchanged, for a day (it may be another computer, sending now).
    // (".part": those of 0.40.0.)
    if (!one) {
        static const QRegularExpression part(QStringLiteral("^[a-z0-9]+-(game|console)-[0-9a-f.]+\\.zip\\.[0-9a-f]{8}\\.(?:part|upload)$"));
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const auto files = r.there;
        for (auto it = files.cbegin(); it != files.cend(); ++it) {
            if (!part.match(it.key()).hasMatch())
                continue;
            const QString seen = memory.of(it.key()), since = QString::number(it->size) + u' ';
            if (!seen.startsWith(since))
                memory.set(it.key(), since + QString::number(now));
            else if (now - seen.mid(since.size()).toLongLong() > 24 * 3600 && server.remove(it.key()))
                memory.drop(it.key());
        }
    }
    QList<sets::Set> here = sets::all(scope.systemId);
    const QString game = QStringLiteral("game:") + scope.fingerprint;
    if (one)
        here.removeIf([&](const sets::Set &s) { return s.isGame() && s.key != game; });
    // The small things first: a server that stops halfway has most of them.
    std::stable_sort(here.begin(), here.end(), [](const sets::Set &a, const sets::Set &b) { return a.size() < b.size(); });
    QSet<QString> done;
    for (const sets::Set &s : std::as_const(here)) {
        if (s.key.startsWith(u"name:"))
            continue; // whose they are isn't known yet: when the game is played
        const QString name = setName(s.systemId, s.key);
        done.insert(name);
        if (!r.one(name, &s))
            return r.out;
    }
    // What only the server has: for the games this Emuji has seen, and the
    // consoles' storages. The others are there when their game comes.
    QSet<QString> wanted;
    if (one) {
        wanted.insert(setName(scope.systemId, game));
    } else {
        const GameIndex index(Paths::dataRoot());
        for (auto it = index.records().cbegin(); it != index.records().cend(); ++it)
            wanted.insert(setName(it->systemId, QStringLiteral("game:") + it.key()));
    }
    for (const Revision &rev : revisions(QHash<QString, WebDav::Entry>(r.there))) {
        if (done.contains(rev.set) || (one && rev.set.section(u'-', 0, 0) != scope.systemId)
            || (rev.set.section(u'-', 1, 1) == u"game" && !wanted.contains(rev.set)))
            continue;
        done.insert(rev.set);
        if (!r.one(rev.set, nullptr))
            return r.out;
    }
    return r.out;
}

} // namespace emuji::sync
