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
#include <QSysInfo>
#include <QTemporaryDir>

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
        m_common.insert(it.key(), {it.value().toObject().value(QStringLiteral("etag")).toString(), it.value().toObject().value(QStringLiteral("hash")).toString()});
}

void Memory::set(const QString &file, const Common &c)
{
    m_common.insert(file, c);
    save();
}

bool Memory::save()
{
    QJsonObject o;
    for (auto it = m_common.cbegin(); it != m_common.cend(); ++it)
        o.insert(it.key(), QJsonObject{{QStringLiteral("etag"), it->etag}, {QStringLiteral("hash"), it->hash}});
    QDir().mkpath(memoryDir());
    return writeWhole(m_file, QJsonDocument(o).toJson(QJsonDocument::Compact));
}

void Memory::forgetAll() { QDir(memoryDir()).removeRecursively(); }

// "psx-game-<24 digits>.zip": what it is, for who doesn't have it.
QString fileName(const sets::Set &set)
{
    return set.systemId + (set.isGame() ? QStringLiteral("-game-") : QStringLiteral("-console-")) + sets::shortKey(set.systemId, set.key)
           + QStringLiteral(".zip");
}

namespace {

struct Run {
    WebDav &server;
    Memory &memory;
    const Scope &scope;
    const std::atomic<bool> *stop;
    QTemporaryDir work;
    Outcome out;
    int n = 0;

    // Only what stops everything stops the rest.
    bool serverFailed(const QString &name)
    {
        const auto e = server.error();
        if (e == WebDav::Error::Other) {
            out.problems << name + QStringLiteral(": ") + server.detail();
            return false;
        }
        out.error = e;
        out.detail = server.detail();
        return true;
    }

    // False: nothing more can be done.
    bool send(sets::Set set, const QString &file, const QString &etag)
    {
        const QString local = work.filePath(QString::number(++n));
        QString why;
        set.computer = QSysInfo::machineHostName();
        if (!sets::pack({set}, local, &why, stop)) {
            out.problems << set.name + QStringLiteral(": ") + why;
            return true;
        }
        bool changed = false;
        WebDav::Entry now;
        const bool ok = server.put(file, local, etag, &changed, &now);
        QFile::remove(local);
        if (!ok)
            return changed ? true : !serverFailed(set.name); // (changed: looked at again next time)
        memory.set(file, {now.etag, set.hash});
        ++out.sent;
        qCInfo(lcSync).noquote() << "Sent:" << set.systemId << set.name;
        return true;
    }

    bool one(const sets::Set *local, const QString &file, const WebDav::Entry *there)
    {
        sets::Set here = local ? *local : sets::Set();
        if (local && !sets::measure(&here)) {
            out.problems << here.name + QStringLiteral(": can't be read");
            return true;
        }
        if (!there)
            return !local || send(here, file, {});
        const auto common = memory.of(file);
        const bool changedThere = common.etag.isEmpty() || common.etag != there->etag;
        const bool changedHere = local && (common.hash.isEmpty() || common.hash != here.hash);
        if (!changedThere && local)
            return !changedHere || send(here, file, there->etag);

        const QString copy = work.filePath(QString::number(++n));
        if (!server.get(file, copy))
            return !serverFailed(here.name.isEmpty() ? file : here.name);
        QString why;
        const auto sets = sets::list(copy, &why);
        if (!sets || sets->size() != 1 || fileName(sets->first()) != file) {
            // Not touched: a later Emuji's, or damaged.
            out.problems << (here.name.isEmpty() ? file : here.name) + QStringLiteral(": on the server, ") + (why.isEmpty() ? QStringLiteral("damaged") : why);
            return true;
        }
        const sets::Set remote = sets->first();
        const sets::Local met = sets::meet(remote);
        auto take = [&] {
            QString error;
            if (!sets::restore(copy, {remote}, &error)) {
                out.problems << remote.name + QStringLiteral(": ") + error;
                return;
            }
            memory.set(file, {there->etag, remote.hash});
            ++out.received;
            qCInfo(lcSync).noquote() << "Received:" << remote.systemId << remote.name;
        };
        if (met.meeting == sets::Meeting::Same) {
            memory.set(file, {there->etag, remote.hash});
        } else if (met.meeting == sets::Meeting::New || (!common.hash.isEmpty() && met.set.hash == common.hash)) {
            take();
        } else if (!common.hash.isEmpty() && remote.hash == common.hash) {
            return send(met.set, file, there->etag); // (only its mark had changed)
        } else {
            // Both have changed. A console's storage has no moment at which to
            // ask whose it is: the last played.
            Choice choice = scope.choice;
            if (!remote.isGame())
                choice = remote.saved() > met.set.saved() ? Choice::There : Choice::Here;
            if (choice == Choice::There) {
                take();
            } else if (choice == Choice::Here) {
                if (!sets::keepPacked(copy, remote)) {
                    out.problems << remote.name + QStringLiteral(": could not be kept among the previous versions");
                    return true;
                }
                return send(met.set, file, there->etag);
            } else {
                out.conflicts.append({met.set, remote, file});
            }
        }
        QFile::remove(copy);
        return true;
    }
};

} // namespace

Outcome run(WebDav &server, Memory &memory, const Scope &scope, const std::atomic<bool> *stop)
{
    Run r{server, memory, scope, stop, {}, {}, 0};
    QHash<QString, WebDav::Entry> there;
    if (!server.list(&there, true)) {
        r.out.error = server.error();
        r.out.detail = server.detail();
        return r.out;
    }
    const bool one = !scope.systemId.isEmpty();
    // What an Emuji closed while sending left halfway: removed when it has
    // been there, unchanged, for a day (it may be another computer, sending now).
    if (!one) {
        static const QRegularExpression part(QStringLiteral("^[a-z0-9]+-(game|console)-[0-9a-f]{24}\\.zip\\.[0-9a-f]{8}\\.part$"));
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        for (auto it = there.cbegin(); it != there.cend(); ++it) {
            if (!part.match(it.key()).hasMatch())
                continue;
            const auto seen = memory.of(it.key());
            if (seen.etag != it->etag)
                memory.set(it.key(), {it->etag, QString::number(now)});
            else if (now - seen.hash.toLongLong() > 24 * 3600 && server.remove(it.key()))
                memory.drop(it.key());
        }
    }
    QList<sets::Set> here = sets::all(scope.systemId);
    if (one)
        here.removeIf([&](const sets::Set &s) { return s.isGame() && s.key != QStringLiteral("game:") + scope.fingerprint; });
    // The small things first: a server that stops halfway has most of them.
    std::stable_sort(here.begin(), here.end(), [](const sets::Set &a, const sets::Set &b) { return a.size() < b.size(); });
    QSet<QString> done;
    auto go = [&] {
        if (!stop || !*stop)
            return true;
        r.out.error = WebDav::Error::Stopped;
        return false;
    };
    for (const sets::Set &s : std::as_const(here)) {
        if (s.key.startsWith(u"name:"))
            continue; // whose they are isn't known yet: when the game is played
        const QString file = fileName(s);
        done.insert(file);
        const auto entry = there.constFind(file);
        if (!go() || !r.one(&s, file, entry == there.cend() ? nullptr : &*entry))
            return r.out;
    }
    // What only the server has: for the games this Emuji has seen, and the
    // consoles' storages. The others are there when their game comes.
    QSet<QString> wanted;
    if (one) {
        wanted.insert(fileName(sets::Set{scope.systemId, QStringLiteral("game:") + scope.fingerprint, {}, {}, {}, {}, {}, 0, {}, {}}));
    } else {
        const GameIndex index(Paths::dataRoot());
        for (auto it = index.records().cbegin(); it != index.records().cend(); ++it)
            wanted.insert(fileName(sets::Set{it->systemId, QStringLiteral("game:") + it.key(), {}, {}, {}, {}, {}, 0, {}, {}}));
    }
    static const QRegularExpression ours(QStringLiteral("^([a-z0-9]+)-(game|console)-[0-9a-f]{24}\\.zip$"));
    for (auto it = there.cbegin(); it != there.cend(); ++it) {
        const auto m = ours.match(it.key());
        if (!m.hasMatch() || done.contains(it.key()) || (one && m.captured(1) != scope.systemId)
            || (m.captured(2) == u"game" && !wanted.contains(it.key())))
            continue;
        if (!go() || !r.one(nullptr, it.key(), &*it))
            return r.out;
    }
    return r.out;
}

} // namespace emuji::sync
