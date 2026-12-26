// SPDX-License-Identifier: GPL-3.0-or-later
#include "GameIdentity.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QMutex>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>

#include <tuple>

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

QString compute(const QString &path, qint64 size)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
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

// False only when there was something to move and it didn't: a file in use, a
// folder still syncing. Worth another try. With something at the new name
// already, both stay where they are: neither may replace the other.
bool moveIfFree(const QString &from, const QString &to)
{
    if (!QFileInfo::exists(from))
        return true;
    if (QFileInfo::exists(to)) {
        qCWarning(lcIdentity) << "Non spostato:" << from << "- c'e' gia'" << to;
        return true;
    }
    QDir().mkpath(QFileInfo(to).absolutePath());
    if (QDir().rename(from, to))
        return true;
    qCWarning(lcIdentity) << "Non riesco a spostare" << from << "in" << to << ": riprovo alla prossima scansione";
    return false;
}

} // namespace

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
    const QString fp = compute(path, size);
    if (fp.isEmpty())
        return {};
    QMutexLocker lock(&g_cacheMutex);
    g_cache.insert(path, QJsonObject{{QStringLiteral("size"), size}, {QStringLiteral("mtime"), mtime},
                                     {QStringLiteral("fp"), fp}});
    g_cacheDirty = true;
    return fp;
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
    QSaveFile f(cacheFile());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(g_cache).toJson(QJsonDocument::Compact));
        if (f.commit())
            g_cacheDirty = false;
    }
}

GameIndex::GameIndex(const QString &savesRoot)
    : m_file(QDir(savesRoot).filePath(QStringLiteral("library.json")))
    , m_savesRoot(savesRoot)
{
    QFile f(m_file);
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject games = QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("games")).toObject();
    for (auto it = games.begin(); it != games.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        m_records.insert(it.key(), {o.value(QStringLiteral("system")).toString(), o.value(QStringLiteral("name")).toString()});
    }
}

bool GameIndex::save() const
{
    saveFingerprintCache();
    QJsonObject games;
    for (auto it = m_records.begin(); it != m_records.end(); ++it)
        games.insert(it.key(), QJsonObject{{QStringLiteral("system"), it->systemId}, {QStringLiteral("name"), it->name}});
    QDir().mkpath(m_savesRoot);
    QSaveFile f(m_file);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(QJsonObject{{QStringLiteral("version"), 1}, {QStringLiteral("games"), games}}).toJson());
    return f.commit();
}

QList<GameIndex::Rename> GameIndex::reconcile(const QList<std::tuple<QString, QString, QString>> &games)
{
    // Names present right now, per system: a rename is only a rename if the
    // old name is gone (otherwise the user just has two copies).
    QSet<QString> present;
    for (const auto &[fp, sys, name] : games)
        present.insert(sys + u'/' + name);

    QList<Rename> renames;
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
        // Another copy under the recorded name is still here: keep the record
        // as it is, so it does not flip between copies from scan to scan.
        if (it->systemId == sys && present.contains(sys + u'/' + it->name))
            continue;
        if (it->systemId == sys) {
            const Rename r{sys, it->name, name};
            // Not all of it moved: the record keeps the old name, so that the
            // next scan finds the rename again and moves the rest.
            if (!moveGameFiles(r))
                continue;
            renames << r;
            qCInfo(lcIdentity) << "Rinominato" << r.from << "->" << r.to;
        }
        *it = {sys, name};
    }
    return renames;
}

bool GameIndex::moveGameFiles(const Rename &r) const
{
    // Saves/<system>/<name>.* and the PlayStation memory cards the core names
    // <name>_1.mcd. Only those: "Saga_1.srm" is the save of a game called "Saga_1".
    bool ok = true;
    const QDir saves(QDir(m_savesRoot).filePath(r.systemId));
    const QRegularExpression companion(QStringLiteral("^%1(\\.[^.]+|_\\d+\\.mcd)$").arg(QRegularExpression::escape(r.from)));
    const QStringList files = saves.entryList(QDir::Files);
    for (const QString &file : files) {
        const auto m = companion.match(file);
        if (!m.hasMatch())
            continue;
        const QString suffix = file.mid(r.from.size()); // "_1.mcd" or ".srm"
        ok = moveIfFree(saves.filePath(file), saves.filePath(r.to + suffix)) && ok;
    }
    ok = moveIfFree(saves.filePath(QStringLiteral("States/") + r.from), saves.filePath(QStringLiteral("States/") + r.to)) && ok;
    ok = moveIfFree(saves.filePath(QStringLiteral("Covers/") + r.from + QStringLiteral(".png")),
               saves.filePath(QStringLiteral("Covers/") + r.to + QStringLiteral(".png"))) && ok;

    // Automatic covers in the cache: downloaded again if they don't move.
    const QDir cache(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)
                     + QStringLiteral("/emuji/covers/") + r.systemId);
    for (const char *ext : {".png", ".title", ".none"})
        moveIfFree(cache.filePath(r.from + QLatin1String(ext)), cache.filePath(r.to + QLatin1String(ext)));
    return ok;
}

} // namespace emuji
