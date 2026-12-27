// SPDX-License-Identifier: GPL-3.0-or-later
#include "GameIdentity.h"
#include "core/WriteWhole.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QMutex>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>
#include <utility>

Q_LOGGING_CATEGORY(lcIdentity, "emuji.identity", QtInfoMsg)

namespace emuji {

namespace {

constexpr qint64 kWholeFileLimit = 512LL * 1024 * 1024;
constexpr qint64 kPartialChunk = 16LL * 1024 * 1024;

QString cacheFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)
        + QStringLiteral("/emuji/fingerprints.json");
}

// path -> {size, mtime, fp}; shared by scans, saved after each one.
QMutex g_cacheMutex;
QJsonObject g_cache;
bool g_cacheLoaded = false;
bool g_cacheDirty = false;

void loadCache()
{
    if (g_cacheLoaded)
        return;
    QFile f(cacheFile());
    if (f.open(QIODevice::ReadOnly))
        g_cache = QJsonDocument::fromJson(f.readAll()).object();
    g_cacheLoaded = true;
}

} // namespace

QString contentFingerprint(QIODevice &f, qint64 size)
{
    QCryptographicHash h(QCryptographicHash::Sha1);
    if (size <= kWholeFileLimit) {
        if (!h.addData(&f))
            return {};
        return QString::fromLatin1(h.result().toHex());
    }
    // Large disc images: size + first and last 16 MB. Fast, and in practice
    // unique; marked "p:" so it is never confused with a full hash.
    h.addData(QByteArray::number(size));
    const QByteArray first = f.read(kPartialChunk);
    if (first.size() != kPartialChunk || !f.seek(size - kPartialChunk))
        return {}; // a read error: not identified now, tried again next time
    const QByteArray last = f.read(kPartialChunk);
    if (last.size() != kPartialChunk)
        return {};
    h.addData(first);
    h.addData(last);
    return QStringLiteral("p:") + QString::fromLatin1(h.result().toHex());
}

namespace {

// The file or folder is there, spelled exactly so. (On disks that ignore the
// case, "zelda" is found at "Zelda" too: renaming one to the other is not
// finding something in the way.)
bool isThere(const QString &path)
{
    const QFileInfo fi(path);
    return fi.exists() && fi.absoluteDir().entryList(QDir::AllEntries | QDir::Hidden | QDir::System).contains(fi.fileName());
}

bool move(const QString &from, const QString &to)
{
    QDir().mkpath(QFileInfo(to).absolutePath());
    if (QDir().rename(from, to))
        return true;
    qCWarning(lcIdentity) << "Could not move" << from << "to" << to << ": trying again at the next scan";
    return false;
}

} // namespace

QString fileStamp(const QString &path)
{
    const QFileInfo fi(path);
    return fi.exists() ? QStringLiteral("%1 %2").arg(fi.size()).arg(fi.lastModified().toMSecsSinceEpoch()) : QString();
}

QString knownFingerprint(const QString &path)
{
    const QFileInfo fi(path);
    QMutexLocker lock(&g_cacheMutex);
    loadCache();
    const QJsonObject c = g_cache.value(path).toObject();
    const bool same = fi.exists() && c.value(QStringLiteral("size")).toInteger(-1) == fi.size()
                      && c.value(QStringLiteral("mtime")).toInteger() == fi.lastModified().toMSecsSinceEpoch();
    return same ? c.value(QStringLiteral("fp")).toString() : QString();
}

QString gameFingerprint(const QString &path)
{
    const QFileInfo fi(path);
    const qint64 size = fi.size();
    const qint64 mtime = fi.lastModified().toMSecsSinceEpoch();
    {
        QMutexLocker lock(&g_cacheMutex);
        loadCache();
        const QJsonObject c = g_cache.value(path).toObject();
        if (c.value(QStringLiteral("size")).toInteger() == size && c.value(QStringLiteral("mtime")).toInteger() == mtime)
            return c.value(QStringLiteral("fp")).toString();
    }
    QFile f(path);
    const QString fp = f.open(QIODevice::ReadOnly) ? contentFingerprint(f, size) : QString();
    if (fp.isEmpty())
        return {};
    QMutexLocker lock(&g_cacheMutex);
    g_cache.insert(path, QJsonObject{{QStringLiteral("size"), size}, {QStringLiteral("mtime"), mtime},
                                     {QStringLiteral("fp"), fp}});
    g_cacheDirty = true;
    return fp;
}

QString lastFingerprint(const QString &path)
{
    QMutexLocker lock(&g_cacheMutex);
    loadCache();
    return g_cache.value(path).toObject().value(QStringLiteral("fp")).toString();
}

static void saveFingerprintCache()
{
    QMutexLocker lock(&g_cacheMutex);
    // Forget files that no longer exist, so the cache does not grow forever.
    for (auto it = g_cache.begin(); it != g_cache.end();) {
        if (!QFileInfo::exists(it.key())) {
            it = g_cache.erase(it);
            g_cacheDirty = true;
        } else {
            ++it;
        }
    }
    if (!g_cacheDirty)
        return;
    QDir().mkpath(QFileInfo(cacheFile()).absolutePath());
    if (writeWhole(cacheFile(), QJsonDocument(g_cache).toJson(QJsonDocument::Compact)))
        g_cacheDirty = false;
}

// Of library.json. Raised only when an older Emuji would damage what it means.
static constexpr int kVersion = 1;

GameIndex::GameIndex(const QString &savesRoot)
    : m_file(QDir(savesRoot).filePath(QStringLiteral("library.json")))
    , m_savesRoot(savesRoot)
{
    QFile f(m_file);
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    m_later = root.value(QStringLiteral("version")).toInt(1) > kVersion;
    if (m_later)
        qCWarning(lcIdentity) << m_file << "was written by a later Emuji: left as it is, and no save is moved";
    for (const QJsonValue &v : root.value(QStringLiteral("moves")).toArray()) {
        const QJsonObject o = v.toObject();
        m_moves.append({o.value(QStringLiteral("system")).toString(), o.value(QStringLiteral("from")).toString(),
                        o.value(QStringLiteral("to")).toString(), o.value(QStringLiteral("other")).toBool()});
    }
    const QJsonObject games = root.value(QStringLiteral("games")).toObject();
    for (auto it = games.begin(); it != games.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        m_records.insert(it.key(), {o.value(QStringLiteral("system")).toString(), o.value(QStringLiteral("name")).toString()});
    }
}

bool GameIndex::save() const
{
    saveFingerprintCache();
    if (m_later)
        return true;
    QJsonObject games;
    for (auto it = m_records.begin(); it != m_records.end(); ++it)
        games.insert(it.key(), QJsonObject{{QStringLiteral("system"), it->systemId}, {QStringLiteral("name"), it->name}});
    QJsonObject root{{QStringLiteral("version"), kVersion}, {QStringLiteral("games"), games}};
    if (!m_moves.isEmpty()) {
        QJsonArray moves;
        for (const Rename &r : m_moves)
            moves.append(QJsonObject{{QStringLiteral("system"), r.systemId}, {QStringLiteral("from"), r.from},
                                     {QStringLiteral("to"), r.to}, {QStringLiteral("other"), r.other}});
        root.insert(QStringLiteral("moves"), moves);
    }
    QDir().mkpath(m_savesRoot);
    return writeWhole(m_file, QJsonDocument(root).toJson());
}

QSet<QString> GameIndex::names() const
{
    QSet<QString> out;
    for (const Record &r : m_records)
        out.insert(r.systemId + u'/' + r.name);
    return out;
}

bool GameIndex::moving(const QString &systemId, const QString &name) const
{
    return std::any_of(m_moves.cbegin(), m_moves.cend(), [&](const Rename &r) {
        return r.systemId == systemId && (r.from.compare(name, Qt::CaseInsensitive) == 0 || r.to.compare(name, Qt::CaseInsensitive) == 0);
    });
}

bool GameIndex::inPlace(const QString &fingerprint, const QString &systemId, const QString &name) const
{
    if (fingerprint.isEmpty() || moving(systemId, name))
        return false;
    const auto known = m_records.constFind(fingerprint);
    if (known != m_records.cend())
        return known->systemId == systemId && known->name == name;
    return std::none_of(m_records.cbegin(), m_records.cend(), [&](const Record &r) {
        return r.systemId == systemId && r.name.compare(name, Qt::CaseInsensitive) == 0;
    });
}

QString GameIndex::nameFor(const QString &fingerprint, const QString &systemId, const QString &name)
{
    const auto known = m_records.constFind(fingerprint);
    if (known != m_records.cend() && known->systemId == systemId)
        return known->name;
    if (fingerprint.isEmpty())
        return name;
    const bool taken = std::any_of(m_records.cbegin(), m_records.cend(), [&](const Record &r) {
        return r.systemId == systemId && r.name.compare(name, Qt::CaseInsensitive) == 0;
    });
    const QString own = taken ? name.left(80).trimmed() + QStringLiteral(" - ") + fingerprint.right(10) : name;
    m_records.insert(fingerprint, {systemId, own});
    return own;
}

QList<GameIndex::Rename> GameIndex::reconcile(const QList<std::tuple<QString, QString, QString>> &games)
{
    if (m_later)
        return {};
    // First what was left halfway.
    QList<Rename> done = runMoves();
    const auto records = m_records;
    const auto moves = m_moves;
    if (!plan(games).isEmpty()) {
        if (!save()) {
            // Not even the index can be written: nothing moves.
            qCWarning(lcIdentity) << "Could not write" << m_file << ": no save moved";
            m_records = records;
            m_moves = moves;
            return done;
        }
        done += runMoves();
    }
    return done;
}

QList<GameIndex::Rename> GameIndex::plan(const QList<std::tuple<QString, QString, QString>> &games)
{
    // Who has each name right now, per system.
    QMultiHash<QString, QString> holders;
    for (const auto &[fp, sys, name] : games)
        holders.insert(sys + u'/' + name, fp);
    const auto before = m_records;
    // Which names have saves once the moves planned so far are done.
    QHash<QString, bool> after;
    auto saved = [&](const QString &sys, const QString &name) {
        const auto known = after.constFind(sys + u'/' + name);
        return known != after.cend() ? *known : hasSaves(sys, name);
    };
    QList<Rename> renames;
    auto add = [&](const Rename &r) {
        after.insert(r.systemId + u'/' + r.to, saved(r.systemId, r.from));
        after.insert(r.systemId + u'/' + r.from, false);
        renames << r;
    };
    for (const auto &[fp, sys, name] : games) {
        if (fp.isEmpty())
            continue;
        auto it = m_records.find(fp);
        if (it == m_records.end()) {
            m_records.insert(fp, {sys, name});
            continue;
        }
        if (it->name == name && it->systemId == sys)
            continue;
        if (it->systemId != sys) {
            *it = {sys, name};
            continue;
        }
        const QString from = it->name;
        const QStringList there = holders.values(sys + u'/' + from);
        // Another copy under the recorded name is still here: keep the record
        // as it is, so it does not flip between copies from scan to scan.
        if (there.contains(fp))
            continue;
        if (!there.isEmpty()) {
            // Another game has the old name. If it had it already, so are the
            // saves; if it came from another name (two names swapped) or Emuji
            // has never seen it, they are this one's: the game they were made
            // with is here, and known. One that couldn't be read is perhaps
            // this very game: no telling, next time.
            bool its = false, unknown = false;
            for (const QString &other : there) {
                const auto r = before.constFind(other);
                unknown = unknown || other.isEmpty();
                its = its || (r != before.constEnd() && r->systemId == sys && r->name == from);
            }
            if (its)
                *it = {sys, name};
            if (its || unknown)
                continue;
        }
        // Two different games at the new name share its saves: not ours to split.
        const QStringList same = holders.values(sys + u'/' + name);
        if (std::any_of(same.cbegin(), same.cend(), [&fp = fp](const QString &o) { return o != fp; }))
            continue;

        // Saves at the new name that aren't this game's. Those of a game Emuji
        // knows always go aside; those of nobody only if this game has its
        // own (otherwise the user gave the game its name to use them).
        QStringList owners;
        for (auto r = m_records.cbegin(); r != m_records.cend(); ++r)
            if (r.key() != fp && r->systemId == sys && r->name == name)
                owners << r.key();
        const bool saves = saved(sys, name);
        if (!owners.isEmpty() || (saves && saved(sys, from))) {
            const Rename aside{sys, name, freeName(sys, name), true, !saves};
            add(aside);
            for (const QString &o : std::as_const(owners))
                m_records[o].name = aside.to;
        }
        add({sys, from, name});
        m_records[fp] = {sys, name};
    }
    // A move left unfinished, to a name that changes again: what remains of it
    // goes straight to the new one, once that is clear.
    QList<Rename> unfinished;
    unfinished.swap(m_moves);
    for (const Rename &r : std::as_const(renames)) {
        bool rest = false;
        for (qsizetype i = 0; i < unfinished.size();) {
            if (unfinished[i].systemId == r.systemId && unfinished[i].to == r.from) {
                Rename m = unfinished.takeAt(i);
                m.to = r.to;
                m_moves << m;
                rest = true;
            } else {
                ++i;
            }
        }
        if (!rest || hasSaves(r.systemId, r.from))
            m_moves << r;
    }
    m_moves = unfinished + m_moves;
    return renames;
}

QList<GameIndex::Rename> GameIndex::runMoves()
{
    QList<Rename> done;
    QSet<QString> waiting; // names that a move not finished leaves half done
    for (qsizetype i = 0; i < m_moves.size();) {
        const Rename r = m_moves.at(i);
        const QString from = r.systemId + u'/' + r.from, to = r.systemId + u'/' + r.to;
        if (waiting.contains(from) || waiting.contains(to) || !moveGameFiles(r)) {
            waiting << from << to;
            ++i;
            continue;
        }
        m_moves.removeAt(i);
        done << r;
        qCInfo(lcIdentity) << (r.other ? "Saves of another game set aside:" : "Renamed") << r.from << "->" << r.to;
        // Written down before the next one begins: done twice, "Taken goes
        // aside" would take aside what has just come to Taken.
        if (!save())
            break;
    }
    return done;
}

QStringList GameIndex::gameFiles(const QString &systemId, const QString &name) const
{
    // Saves/<system>/<name>.* and the PlayStation memory cards the core names
    // <name>_1.mcd. Only those: "Saga_1.srm" is the save of a game called "Saga_1".
    // And the PlayStation 2 cards of sets of discs until 0.38.0 (adoptOldCards).
    const QRegularExpression own(QStringLiteral("^%1(\\.[^.]+|_\\d+\\.mcd|-[0-9a-f]{8}\\.ps2)$").arg(QRegularExpression::escape(name)));
    return QDir(QDir(m_savesRoot).filePath(systemId)).entryList(QDir::Files).filter(own);
}

bool GameIndex::hasSaves(const QString &systemId, const QString &name) const
{
    return !gameFiles(systemId, name).isEmpty()
           || isThere(m_savesRoot + u'/' + systemId + QStringLiteral("/States/") + name);
}

QString GameIndex::freeName(const QString &systemId, const QString &name) const
{
    for (int n = 1;; ++n) {
        const QString free = name + (n == 1 ? QStringLiteral(" (other save)") : QStringLiteral(" (other save %1)").arg(n));
        const bool recorded = std::any_of(m_records.cbegin(), m_records.cend(),
                                          [&](const Record &r) { return r.systemId == systemId && r.name == free; });
        const bool expected = std::any_of(m_moves.cbegin(), m_moves.cend(),
                                          [&](const Rename &r) { return r.systemId == systemId && r.to == free; });
        if (!recorded && !expected && !hasSaves(systemId, free)
            && !isThere(m_savesRoot + u'/' + systemId + QStringLiteral("/Covers/") + free + QStringLiteral(".png")))
            return free;
    }
}

bool GameIndex::moveGameFiles(const Rename &r) const
{
    const QDir saves(QDir(m_savesRoot).filePath(r.systemId));
    QList<std::pair<QString, QString>> all; // folder, what follows the game's name
    for (const QString &file : gameFiles(r.systemId, r.from))
        all.append({QString(), file.mid(r.from.size())}); // "_1.mcd" or ".srm"
    all.append({QStringLiteral("States/"), QString()});
    all.append({QStringLiteral("Covers/"), QStringLiteral(".png")});

    bool ok = true;
    QString aside;
    for (const auto &[folder, rest] : std::as_const(all)) {
        const QString from = saves.filePath(folder + r.from + rest), to = saves.filePath(folder + r.to + rest);
        if (!isThere(from))
            continue;
        // Here since the move was planned (the game was played under its new
        // name before its saves could follow), or a cover alone.
        if (isThere(to)) {
            if (aside.isEmpty())
                aside = freeName(r.systemId, r.to);
            qCWarning(lcIdentity) << "There is already" << to << ": kept as" << aside;
            if (!move(to, saves.filePath(folder + aside + rest))) {
                ok = false;
                continue;
            }
        }
        ok = move(from, to) && ok;
    }

    // Automatic covers in the cache: downloaded again if they don't move.
    const QDir cache(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)
                     + QStringLiteral("/emuji/covers/") + r.systemId);
    for (const char *ext : {".png", ".title", ".none"}) {
        const QString from = cache.filePath(r.from + QLatin1String(ext)), to = cache.filePath(r.to + QLatin1String(ext));
        if (isThere(from) && !isThere(to))
            QDir().rename(from, to);
    }
    return ok;
}

} // namespace emuji
