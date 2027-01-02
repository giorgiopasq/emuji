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
#include <QThread>
#include <QStandardPaths>
#include <QTemporaryFile>

#include <algorithm>
#include <utility>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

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
#ifdef _WIN32
    // What was just written may be open for a moment in somebody else's hands
    // (an antivirus, the indexer, a cloud's program), and can't be renamed then.
    constexpr int tries = 10;
#else
    constexpr int tries = 1;
#endif
    for (int i = 0; i < tries; ++i) {
        if (i > 0)
            QThread::msleep(100);
        if (QDir().rename(from, to))
            return true;
        if (!QFileInfo::exists(from) || isThere(to))
            break; // waiting won't help
    }
    qCWarning(lcIdentity) << "Could not move" << from << "to" << to << ": trying again at the next scan";
    return false;
}

} // namespace

// When the file was last put where it is, or changed in any way: set by the
// system alone. 0 where the disk doesn't keep it.
static qint64 changeTime(const QFileInfo &fi)
{
#ifdef _WIN32
    const HANDLE h = CreateFileW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(fi.absoluteFilePath()).utf16()), FILE_READ_ATTRIBUTES,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    FILE_BASIC_INFO info{};
    const bool ok = GetFileInformationByHandleEx(h, FileBasicInfo, &info, sizeof info);
    CloseHandle(h);
    return ok ? qint64(info.ChangeTime.QuadPart / 10000) : 0;
#else
    return fi.metadataChangeTime().toMSecsSinceEpoch();
#endif
}

QString fileStamp(const QString &path)
{
    const QFileInfo fi(path);
    return fi.exists() ? QStringLiteral("%1 %2 %3").arg(fi.size()).arg(fi.lastModified().toMSecsSinceEpoch()).arg(changeTime(fi)) : QString();
}

// Nine pieces of 4 KB from start to end: read in a moment even from a disc
// image, and different in two different games.
static QString sampleOf(const QString &path)
{
    constexpr qint64 piece = 4096, pieces = 9;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash h(QCryptographicHash::Sha1);
    const qint64 last = qMax<qint64>(0, f.size() - piece);
    for (qint64 i = 0; i < pieces; ++i) {
        if (!f.seek(last * i / (pieces - 1)))
            return {};
        const QByteArray data = f.read(piece);
        if (data.size() != qMin(piece, f.size()))
            return {};
        h.addData(data);
    }
    return QString::fromLatin1(h.result().toHex());
}

// What the cache has is for the file as it is now. (Entries until 0.38.3 have
// no "ctime": they may be of another file of the same size and date, and what
// is written beside the saves must be true. Those files are read again.)
static bool cached(const QJsonObject &c, const QFileInfo &fi)
{
    return fi.exists() && !c.value(QStringLiteral("fp")).toString().isEmpty() && c.value(QStringLiteral("size")).toInteger(-1) == fi.size()
           && c.value(QStringLiteral("mtime")).toInteger() == fi.lastModified().toMSecsSinceEpoch()
           && c.value(QStringLiteral("ctime")).toInteger(-1) == changeTime(fi);
}

bool stillTheSame(const QString &path)
{
    {
        QMutexLocker lock(&g_cacheMutex);
        loadCache();
        if (g_cache.value(path).toObject().value(QStringLiteral("sample")).toString().isEmpty())
            return true;
    }
    const QString now = sampleOf(path);
    if (now.isEmpty())
        return true;
    QMutexLocker lock(&g_cacheMutex);
    const QJsonObject c = g_cache.value(path).toObject();
    if (c.value(QStringLiteral("sample")).toString() == now)
        return true;
    g_cache.insert(path, QJsonObject());
    g_cacheDirty = true;
    return false;
}

QString knownFingerprint(const QString &path)
{
    const QFileInfo fi(path);
    QMutexLocker lock(&g_cacheMutex);
    loadCache();
    const QJsonObject c = g_cache.value(path).toObject();
    return cached(c, fi) ? c.value(QStringLiteral("fp")).toString() : QString();
}

QString gameFingerprint(const QString &path)
{
    const QFileInfo fi(path);
    const qint64 size = fi.size();
    const qint64 mtime = fi.lastModified().toMSecsSinceEpoch(), ctime = changeTime(fi);
    {
        QMutexLocker lock(&g_cacheMutex);
        loadCache();
        const QJsonObject c = g_cache.value(path).toObject();
        if (cached(c, fi))
            return c.value(QStringLiteral("fp")).toString();
    }
    QFile f(path);
    const QString fp = f.open(QIODevice::ReadOnly) ? contentFingerprint(f, size) : QString();
    if (fp.isEmpty())
        return {};
    const QString sample = sampleOf(path);
    QMutexLocker lock(&g_cacheMutex);
    g_cache.insert(path, QJsonObject{{QStringLiteral("size"), size}, {QStringLiteral("mtime"), mtime}, {QStringLiteral("ctime"), ctime},
                                     {QStringLiteral("sample"), sample}, {QStringLiteral("fp"), fp}});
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
// "<name>.game", beside the saves: whose they are.
static const QString kOwner = QStringLiteral(".game");

GameIndex::GameIndex(const QString &savesRoot)
    : m_file(QDir(savesRoot).filePath(QStringLiteral("library.json")))
    , m_savesRoot(savesRoot)
{
    QFile f(m_file);
    if (!f.open(QIODevice::ReadOnly)) {
        m_state = QFileInfo::exists(m_file) ? State::Unreadable : State::Absent;
        if (m_state == State::Unreadable)
            qCWarning(lcIdentity) << m_file << "can't be read now: left as it is, and no save is moved";
        readOwners();
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    // The version first: what a later Emuji keeps in there may be nothing like this.
    const QJsonValue version = root.value(QStringLiteral("version"));
    if (f.error() != QFile::NoError) {
        m_state = State::Unreadable;
    } else if (!version.isUndefined() && version != QJsonValue(kVersion)) {
        m_state = State::Later;
        qCWarning(lcIdentity) << m_file << "was written by a later Emuji: left as it is, and no save is moved";
    } else if (!root.value(QStringLiteral("games")).isObject()) {
        m_state = State::Damaged;
        qCWarning(lcIdentity) << m_file << "is damaged: made again from what is written beside the saves";
    }
    if (m_state != State::Valid)
        readOwners();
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
    if (readOnly())
        return m_state == State::Later; // (one out of reach is tried again)
    if (m_state == State::Damaged) {
        // For who wants to look into it; the one from before goes.
        const QString kept = m_file + QStringLiteral(".damaged");
        QFile::remove(kept);
        QFile::copy(m_file, kept);
    }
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
    if (!writeWhole(m_file, QJsonDocument(root).toJson()))
        return false;
    m_state = State::Valid;
    return true;
}

QString GameIndex::ownerFile(const QString &systemId, const QString &name) const
{
    return m_savesRoot + u'/' + systemId + u'/' + name + kOwner;
}

static QString readOwner(const QString &file)
{
    QFile f(file);
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.read(4096)).object().value(QStringLiteral("game")).toString() : QString();
}

// `guess`: they were found at its name, and nothing said whose they were (saves
// from another emulator, an index lost). They follow the game like any other,
// and are copied before it is first played on them.
QByteArray GameIndex::ownerText(const QString &fingerprint, bool guess)
{
    QJsonObject o{{QStringLiteral("version"), 1}, {QStringLiteral("game"), fingerprint}};
    if (guess)
        o.insert(QStringLiteral("guess"), true);
    return QJsonDocument(o).toJson();
}

static bool isGuess(const QString &file)
{
    QFile f(file);
    return f.open(QIODevice::ReadOnly) && QJsonDocument::fromJson(f.read(4096)).object().value(QStringLiteral("guess")).toBool();
}

QString GameIndex::owner(const QString &systemId, const QString &name) const
{
    return readOwner(ownerFile(systemId, name));
}

// By what is written beside them; by the index for those from before 0.38.4.
bool GameIndex::foreign(const QString &fingerprint, const QString &systemId, const QString &name) const
{
    if (!hasSaves(systemId, name))
        return false;
    if (const QString known = owner(systemId, name); !known.isEmpty())
        return known != fingerprint;
    if (m_state == State::Unreadable)
        return true; // the index may say whose, and can't be asked
    const auto own = m_records.constFind(fingerprint);
    if (own != m_records.cend() && own->systemId == systemId && own->name == name)
        return false;
    return std::any_of(m_records.cbegin(), m_records.cend(), [&](const Record &r) {
        return r.systemId == systemId && r.name.compare(name, Qt::CaseInsensitive) == 0;
    });
}

bool GameIndex::blocked(const QString &fingerprint, const QString &systemId, const QString &name) const
{
    return moving(systemId, name) || foreign(fingerprint, systemId, name);
}

GameIndex::Claim GameIndex::claim(const QString &fingerprint, const QString &systemId, const QString &name)
{
    if (fingerprint.isEmpty())
        return foreign(fingerprint, systemId, name) ? Claim::Foreign : Claim::Done;
    if (blocked(fingerprint, systemId, name))
        return Claim::Foreign;
    const QString file = ownerFile(systemId, name), its = owner(systemId, name);
    const auto known = m_records.constFind(fingerprint);
    const bool sure = its.isEmpty() ? known != m_records.cend() && known->systemId == systemId && known->name == name : !isGuess(file);
    if (!sure && hasSaves(systemId, name)) {
        const QString kept = freeName(systemId, name);
        if (!copyGameFiles(systemId, name, kept)) {
            dropCopy(systemId, kept);
            return Claim::Unwritable;
        }
        qCInfo(lcIdentity) << "Nothing said whose the saves of" << name << "are: a copy is kept as" << kept;
    }
    bool written = sure && its == fingerprint;
    if (!written) {
        QDir().mkpath(m_savesRoot + u'/' + systemId);
        written = writeWhole(file, ownerText(fingerprint));
    }
    if (!m_records.contains(fingerprint) && !readOnly()) {
        m_records.insert(fingerprint, {systemId, name});
        written = save() || written;
    }
    if (written)
        return Claim::Done;
    // A folder where nothing can be written (or a full disk): the game can be
    // played, it says itself that it isn't saved, and no save is left without
    // its owner. But if a save could be written, not this way.
    QTemporaryFile probe(m_savesRoot + u'/' + systemId + QStringLiteral("/.probe-XXXXXX"));
    const QByteArray text = ownerText(fingerprint);
    const bool writable = probe.open() && probe.write(text) == text.size() && probe.flush();
    qCWarning(lcIdentity) << "Whose saves these are could not be written:" << file << writable;
    return writable ? Claim::Unwritable : Claim::Done;
}

// Half a copy is no use.
void GameIndex::dropCopy(const QString &systemId, const QString &kept) const
{
    for (const QString &file : gameFiles(systemId, kept))
        QFile::remove(m_savesRoot + u'/' + systemId + u'/' + file);
    QDir(m_savesRoot + u'/' + systemId + QStringLiteral("/States/") + kept).removeRecursively();
}

// Saves whose game the index doesn't know, or has where there are none: it was
// lost, or they come from another computer.
void GameIndex::readOwners()
{
    struct Found {
        QString systemId, name, fingerprint;
    };
    QList<Found> all;
    const QDir root(m_savesRoot);
    for (const QString &sys : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        for (const QString &file : QDir(root.filePath(sys)).entryList({u'*' + kOwner}, QDir::Files, QDir::Name))
            if (const QString fp = readOwner(root.filePath(sys) + u'/' + file); !fp.isEmpty())
                all.append({sys, file.chopped(kOwner.size()), fp});
    // Two sets of one game: those set aside come last.
    std::stable_partition(all.begin(), all.end(), [](const Found &f) { return !f.name.contains(u" (other save"); });
    for (const Found &f : std::as_const(all)) {
        const auto known = m_records.find(f.fingerprint);
        if (known == m_records.end())
            m_records.insert(f.fingerprint, {f.systemId, f.name});
        else if (known->systemId == f.systemId && known->name != f.name && !hasSaves(known->systemId, known->name)
                 && hasSaves(f.systemId, f.name))
            known->name = f.name;
    }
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
    auto touches = [&](const Rename &r) {
        return r.systemId == systemId && (r.from.compare(name, Qt::CaseInsensitive) == 0 || r.to.compare(name, Qt::CaseInsensitive) == 0);
    };
    return std::any_of(m_moves.cbegin(), m_moves.cend(), touches) || std::any_of(m_stuck.cbegin(), m_stuck.cend(), touches);
}

bool GameIndex::inPlace(const QString &fingerprint, const QString &systemId, const QString &name) const
{
    if (fingerprint.isEmpty() || moving(systemId, name))
        return false;
    if (hasSaves(systemId, name)) {
        const QString its = owner(systemId, name);
        if (its.isEmpty() ? m_state == State::Unreadable : its != fingerprint)
            return false;
    }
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
    const bool taken = foreign(fingerprint, systemId, name)
                       || std::any_of(m_records.cbegin(), m_records.cend(), [&](const Record &r) {
                              return r.systemId == systemId && r.name.compare(name, Qt::CaseInsensitive) == 0;
                          });
    const QString own = taken ? name.left(80).trimmed() + QStringLiteral(" - ") + fingerprint.right(10) : name;
    if (!hasSaves(systemId, own) || !owner(systemId, own).isEmpty()) // (else claim() has to know that it is a guess)
        m_records.insert(fingerprint, {systemId, own});
    return own;
}

QList<GameIndex::Rename> GameIndex::reconcile(const QList<std::tuple<QString, QString, QString>> &games)
{
    m_copies.clear();
    m_stuck.clear();
    // What can't be done now: those games wait, the others are played.
    auto stuck = [this](const QHash<QString, Record> &records, const QList<Rename> &moves, const QList<Rename> &planned) {
        m_records = records;
        m_moves = moves;
        std::copy_if(planned.cbegin(), planned.cend(), std::back_inserter(m_stuck),
                     [this](const Rename &r) { return hasSaves(r.systemId, r.from); });
    };
    if (readOnly()) {
        const auto records = m_records;
        const auto moves = m_moves;
        stuck(records, moves, plan(games));
        return {};
    }
    // First what was left halfway.
    QList<Rename> done = runMoves();
    if (m_moves.isEmpty())
        readOwners();
    const auto records = m_records;
    const auto moves = m_moves;
    if (const QList<Rename> planned = plan(games); !planned.isEmpty()) {
        if (!save()) {
            // Not even the index can be written: nothing moves.
            qCWarning(lcIdentity) << "Could not write" << m_file << ": no save moved";
            stuck(records, moves, planned);
            return done;
        }
        done += runMoves();
    }
    handOver(games, records, done);
    return done;
}

// Every set of saves of the library with its owner beside it. A file replaced
// by another of the same name, and that is nowhere else in the library, leaves
// its saves to the new one: a translation, a corrected copy, another revision
// go on from there. But they may be two different games: what there was is
// copied first, and still belongs to the one from before.
void GameIndex::handOver(const QList<std::tuple<QString, QString, QString>> &games, const QHash<QString, Record> &before,
                         const QList<Rename> &moved)
{
    QHash<QString, QSet<QString>> holders;
    for (const auto &[fp, sys, name] : games)
        holders[sys + u'/' + name].insert(fp);
    bool changed = false;
    for (const auto &[fp, sys, name] : games) {
        if (fp.isEmpty() || holders.value(sys + u'/' + name).size() > 1 || moving(sys, name) || !hasSaves(sys, name))
            continue;
        QString from = owner(sys, name);
        if (from == fp)
            continue;
        if (from.isEmpty() && !before.contains(fp))
            for (auto r = before.cbegin(); from.isEmpty() && r != before.cend(); ++r)
                if (r->systemId == sys && r->name == name)
                    from = r.key();
        const auto own = m_records.constFind(fp);
        if (from.isEmpty()) {
            if (own == m_records.cend() || own->systemId != sys || own->name != name)
                continue;
            const auto was = before.constFind(fp);
            const bool sure = (was != before.cend() && was->systemId == sys && was->name == name)
                              || std::any_of(moved.cbegin(), moved.cend(), [&sys = sys, &name = name](const Rename &r) {
                                     return !r.other && !r.empty && r.systemId == sys && r.to == name;
                                 });
            QFile f(ownerFile(sys, name)); // (written once for all the saves there are: no waiting for the disk)
            const QByteArray text = ownerText(fp, !sure);
            if ((!f.open(QIODevice::WriteOnly) || f.write(text) != text.size()) && !sure) {
                m_records.remove(fp); // the index alone would make it sure
                changed = true;
            }
            continue;
        }
        const QString kept = freeName(sys, name);
        if (!copyGameFiles(sys, name, kept) || !writeWhole(ownerFile(sys, kept), ownerText(from))) {
            dropCopy(sys, kept); // (those at the name are as they were)
            qCWarning(lcIdentity) << "The saves of" << name << "are of another file, and could not be copied";
            continue;
        }
        if (!writeWhole(ownerFile(sys, name), ownerText(fp)))
            continue;
        const auto old = m_records.find(from);
        if (old == m_records.end() || (old->systemId == sys && old->name == name))
            m_records.insert(from, {sys, kept});
        m_records.insert(fp, {sys, name});
        m_copies.append({name, kept});
        changed = true;
        qCInfo(lcIdentity) << "Another file has the name" << name << "- a copy of the saves is kept as" << kept;
    }
    if (changed)
        save();
}

bool GameIndex::copyGameFiles(const QString &systemId, const QString &from, const QString &to) const
{
    const QString folder = m_savesRoot + u'/' + systemId + u'/';
    for (const QString &file : gameFiles(systemId, from))
        if (file != from + kOwner && !QFile::copy(folder + file, folder + to + file.mid(from.size())))
            return false;
    const QString states = folder + QStringLiteral("States/");
    if (!QFileInfo(states + from).isDir())
        return true;
    if (!QDir().mkpath(states + to))
        return false;
    for (const QString &file : QDir(states + from).entryList(QDir::Files | QDir::Hidden))
        if (!QFile::copy(states + from + u'/' + file, states + to + u'/' + file))
            return false;
    return true;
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
        add({sys, from, name, false, !saved(sys, from)});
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
    const QStringList files = gameFiles(systemId, name);
    if (std::any_of(files.cbegin(), files.cend(), [&](const QString &f) { return f != name + kOwner; }))
        return true;
    // (Its folder is made when the game starts, whatever comes of it.)
    const QString states = m_savesRoot + u'/' + systemId + QStringLiteral("/States/") + name;
    return isThere(states) && !QDir(states).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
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
    // Without saves of its own, what is beside them speaks for nothing: not
    // for those it finds at its new name.
    if (!hasSaves(r.systemId, r.from) && hasSaves(r.systemId, r.to))
        QFile::remove(ownerFile(r.systemId, r.from));
    QList<std::pair<QString, QString>> all; // folder, what follows the game's name
    for (const QString &file : gameFiles(r.systemId, r.from))
        if (file != r.from + kOwner)
            all.append({QString(), file.mid(r.from.size())}); // "_1.mcd" or ".srm"
    all.append({QStringLiteral("States/"), QString()});
    all.append({QStringLiteral("Covers/"), QStringLiteral(".png")});
    all.append({QString(), kOwner}); // last: until then nothing says that the set is whole
    // A game that was only opened leaves nothing worth keeping.
    if (!hasSaves(r.systemId, r.to)) {
        QFile::remove(ownerFile(r.systemId, r.to));
        QDir().rmdir(saves.filePath(QStringLiteral("States/") + r.to));
    }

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
