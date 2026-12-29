// SPDX-License-Identifier: GPL-3.0-or-later
#include "LibraryModel.h"
#include "DiscGroups.h"
#include "CoverFetcher.h"
#include "GameIdentity.h"
#include "GameRemoval.h"
#include "LibraryScanner.h"
#include "UserNames.h"

#include "core/Background.h"
#include "core/SavesLock.h"
#include "core/SystemCatalog.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QMap>
#include <QPointer>
#include <QStandardPaths>
#include <QUrl>
#include <QVariantMap>

#include <algorithm>
#include <utility>

Q_LOGGING_CATEGORY(lcLibrary, "emuji.library", QtInfoMsg)

namespace emuji {

LibraryModel::LibraryModel(QObject *parent)
    : QAbstractListModel(parent)
    , m_covers(new CoverFetcher(this))
{
    connect(m_covers, &CoverFetcher::coverReady, this, &LibraryModel::onCoverReady);
    connect(m_covers, &CoverFetcher::titleReady, this, [this](const QString &path, const QString &title) {
        const int i = rowOf(path);
        if (i < 0)
            return;
        m_entries[i].officialTitle = title;
        Q_EMIT dataChanged(index(i), index(i), {DisplayTitleRole});
    });
    connect(m_covers, &CoverFetcher::fixesChanged, this, [this](const QStringList &systems) {
        for (int i = 0; i < m_entries.size(); ++i) {
            Entry &e = m_entries[i];
            if (!systems.contains(e.systemId) || e.customCover)
                continue;
            e.cover.clear();
            Q_EMIT dataChanged(index(i), index(i), {CoverRole});
            m_covers->request({e.path, e.systemId, e.gameId, e.identityPath});
        }
    });
}

void LibraryModel::markPlayed(const QString &gamePath, const QString &gameId)
{
    const SystemDef *sys = SystemCatalog::instance().forFile(gamePath);
    if (!sys)
        return;
    const QString id = gameId.isEmpty() ? QFileInfo(gamePath).completeBaseName() : gameId;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QJsonObject recent = names::read(names::File::Recent);
    recent.insert(sys->id + u'/' + id, now);
    names::write(names::File::Recent, recent);
    if (const int i = rowOf(gamePath); i >= 0) {
        m_entries[i].lastPlayed = now;
        Q_EMIT dataChanged(index(i), index(i), {LastPlayedRole});
    }
}

QVariantList LibraryModel::systems() const
{
    QHash<QString, int> counts;
    for (const Entry &e : m_entries)
        ++counts[e.systemId];
    QVariantList list;
    for (const SystemDef &s : SystemCatalog::instance().systems()) {
        if (s.extensions.isEmpty())
            continue; // no emulator yet (PS3, PS Vita)
        list << QVariantMap{{QStringLiteral("id"), s.id}, {QStringLiteral("name"), s.name},
                            {QStringLiteral("count"), counts.value(s.id)},
                            {QStringLiteral("experimental"), s.experimental}};
    }
    return list;
}

void LibraryModel::standStill()
{
    ++*m_generation;
    m_covers->cancelAll();
}

void LibraryModel::setCoverFetching(bool on)
{
    m_covers->setEnabled(on);
    if (on)
        requestCovers();
    else
        m_covers->cancelAll();
}

void LibraryModel::requestCovers()
{
    for (const Entry &e : std::as_const(m_entries)) {
        // No cover, or only an image that happened to be in the folder: the box.
        const bool onlyFolderImage = !e.customCover && !e.localCover.isEmpty() && !e.localCoverNamed
                                     && e.cover == fileUrl(e.localCover);
        if (e.cover.isEmpty() || onlyFolderImage)
            m_covers->request({e.path, e.systemId, e.gameId, e.identityPath});
        else if (e.officialTitle.isEmpty())
            m_covers->requestTitle({e.path, e.systemId, e.gameId, e.identityPath});
    }
}

QString LibraryModel::titleFor(const QString &gamePath) const
{
    const int i = rowOf(gamePath);
    return i >= 0 ? displayTitle(m_entries[i]) : QString();
}

void LibraryModel::renameGame(const QString &gamePath, const QString &title)
{
    const int i = rowOf(gamePath);
    if (i < 0)
        return;
    Entry &e = m_entries[i];
    const QString clean = title.simplified().left(200);
    QJsonObject titles = names::read(names::File::Titles);
    const QString key = e.systemId + u'/' + e.gameId;
    // The automatic name confirmed or typed back - as shown now, or as it
    // comes (another language) - is no name of the user's: the title keeps
    // following Emuji's rules and language.
    const QString official = e.officialTitle.isEmpty() ? cleanTitle(e.title) : e.officialTitle;
    if (clean.isEmpty() || clean == automaticTitle(e) || clean == official)
        titles.remove(key);
    else
        titles.insert(key, clean);
    names::write(names::File::Titles, titles);
    e.userTitle = titles.value(key).toString();
    Q_EMIT dataChanged(index(i), index(i), {DisplayTitleRole});
}

void LibraryModel::setSortName(const QString &gamePath, const QString &name)
{
    const int i = rowOf(gamePath);
    if (i < 0)
        return;
    Entry &e = m_entries[i];
    const QString clean = name.simplified().left(200);
    QJsonObject sortNames = names::read(names::File::SortAs);
    const QString key = e.systemId + u'/' + e.gameId;
    if (clean.isEmpty())
        sortNames.remove(key);
    else
        sortNames.insert(key, clean);
    names::write(names::File::SortAs, sortNames);
    e.sortName = sortNames.value(key).toString();
    Q_EMIT dataChanged(index(i), index(i), {DisplayTitleRole, SortKeyRole});
}

void LibraryModel::languageChanged()
{
    if (!m_entries.isEmpty())
        Q_EMIT dataChanged(index(0), index(int(m_entries.size()) - 1), {DisplayTitleRole, SortKeyRole});
}

QString LibraryModel::sortNameFor(const QString &gamePath) const
{
    const int i = rowOf(gamePath);
    return i >= 0 ? m_entries[i].sortName : QString();
}

bool LibraryModel::hasUserTitle(const QString &gamePath) const
{
    const int i = rowOf(gamePath);
    return i >= 0 && !m_entries[i].userTitle.isEmpty();
}

int LibraryModel::rowOf(const QString &path) const
{
    for (int i = 0; i < m_entries.size(); ++i)
        if (m_entries[i].path == path)
            return i;
    return -1;
}

void LibraryModel::retryCover(const QString &path)
{
    const int i = rowOf(path);
    if (i < 0)
        return;
    Entry &e = m_entries[i];
    if (!e.customCover)
        e.cover.clear();
    e.officialTitle.clear();
    Q_EMIT dataChanged(index(i), index(i), {CoverRole, DisplayTitleRole});
    m_covers->retry({e.path, e.systemId, e.gameId, e.identityPath});
}

bool LibraryModel::hasCover(const QString &path) const
{
    const int i = rowOf(path);
    return i < 0 || !m_entries[i].cover.isEmpty();
}

bool LibraryModel::setCustomCover(const QString &gamePath, const QUrl &image)
{
    const int i = rowOf(gamePath);
    if (i < 0)
        return false;
    Entry &e = m_entries[i];
    QImage img(image.isLocalFile() ? image.toLocalFile() : image.toString());
    if (img.isNull())
        return false;
    if (img.height() > 1024)
        img = img.scaledToHeight(1024, Qt::SmoothTransformation);
    const QString target = Paths::customCoverPath(e.systemId, e.gameId);
    QDir().mkpath(QFileInfo(target).absolutePath());
    if (!img.save(target, "PNG"))
        return false;
    e.customCover = true;
    // New URL each time so QML reloads the same file name.
    e.cover = fileUrl(target) + QStringLiteral("?v=") + QString::number(QDateTime::currentMSecsSinceEpoch());
    Q_EMIT dataChanged(index(i), index(i), {CoverRole, CustomCoverRole});
    return true;
}

void LibraryModel::resetCover(const QString &gamePath)
{
    const int i = rowOf(gamePath);
    if (i < 0)
        return;
    Entry &e = m_entries[i];
    QFile::remove(Paths::customCoverPath(e.systemId, e.gameId));
    e.customCover = false;
    e.cover = coverUrl(e, {});
    Q_EMIT dataChanged(index(i), index(i), {CoverRole, CustomCoverRole});
    if (e.cover.isEmpty())
        m_covers->retry({e.path, e.systemId, e.gameId, e.identityPath});
}

void LibraryModel::onCoverReady(const QString &path, const QString &cover, const QString &title)
{
    const int i = rowOf(path);
    if (i < 0)
        return;
    Entry &e = m_entries[i];
    if (!e.customCover) {
        // A downloaded box replaces an image that merely sat in the folder,
        // not one named for the game (unless that was just cleared by
        // "Look for the cover again").
        const bool namedShown = e.localCoverNamed && !e.cover.isEmpty();
        if (!cover.isEmpty() && !namedShown)
            e.cover = fileUrl(cover);
        else if (e.cover.isEmpty() && !e.localCover.isEmpty())
            e.cover = fileUrl(e.localCover);
    }
    if (!title.isEmpty())
        e.officialTitle = title;
    Q_EMIT dataChanged(index(i), index(i), {CoverRole, DisplayTitleRole});
}

LibraryModel::~LibraryModel()
{
    ++*m_generation; // results of a running scan are dropped
}

int LibraryModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_entries.size());
}

QVariant LibraryModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_entries.size())
        return {};
    const Entry &e = m_entries.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
    case TitleRole: return e.title;
    case GameIdRole: return e.gameId;
    case LastPlayedRole: return e.lastPlayed;
    case PathRole: return e.path;
    case SystemIdRole: return e.systemId;
    case SystemNameRole: return e.systemName;
    case ResumeImageRole: return e.resumeImage;
    case CoverRole: return e.cover;
    case DisplayTitleRole: return displayTitle(e);
    case CustomCoverRole: return e.customCover;
    case DiscCountRole: return e.discCount;
    case DiscNumberRole: return e.discNumber;
    case SortKeyRole: return sortKey(e);
    default: return {};
    }
}

QHash<int, QByteArray> LibraryModel::roleNames() const
{
    return {
        {TitleRole, "title"},
        {PathRole, "path"},
        {SystemIdRole, "systemId"},
        {SystemNameRole, "systemName"},
        {ResumeImageRole, "resumeImage"},
        {CoverRole, "cover"},
        {DisplayTitleRole, "displayTitle"},
        {CustomCoverRole, "customCover"},
        {GameIdRole, "gameId"},
        {LastPlayedRole, "lastPlayed"},
        {DiscCountRole, "discCount"},
        {DiscNumberRole, "discNumber"},
    };
}

static QString identityOf(const LibraryEntry &e)
{
    return e.identityPath.isEmpty() ? e.path : e.identityPath;
}

void LibraryModel::findMovedGame(const QString &path, const QString &gameId, const QString &gamesDir)
{
    const int row = rowOf(path);
    m_lost = {};
    m_lost.wanted = true;
    if (row >= 0) {
        const Entry &e = m_entries.at(row);
        m_lost = {e.systemId, gameId.isEmpty() ? e.gameId : gameId, lastFingerprint(identityOf(e)), true};
    }
    rescan(gamesDir);
}

QString LibraryModel::gameIdFor(const QString &path) const
{
    const int row = rowOf(path);
    if (row >= 0)
        return m_entries.at(row).gameId;
    const SystemDef *system = SystemCatalog::instance().forFile(path);
    const QString base = QFileInfo(path).completeBaseName();
    if (!system)
        return base;
    GameIndex index(Paths::dataRoot());
    const QString name = index.nameFor(gameFingerprint(path), system->id, base);
    index.save();
    return name;
}

QString LibraryModel::systemOf(const QString &path) const
{
    if (const int row = rowOf(path); row >= 0)
        return m_entries.at(row).systemId;
    const SystemDef *system = SystemCatalog::instance().forFile(path);
    return system ? system->id : QString();
}

bool LibraryModel::gameReady(const QString &path) const
{
    const int row = rowOf(path);
    if (row < 0)
        return true;
    // By the file as it is now: the library may not have noticed yet that
    // there is another one in its place.
    const Entry &e = m_entries.at(row);
    const QString file = identityOf(e);
    if (!stillTheSame(file))
        return false;
    return m_settled.value(file) == fileStamp(file)
           || GameIndex(Paths::dataRoot()).inPlace(knownFingerprint(file), e.systemId, e.gameId);
}

QString LibraryModel::claimGame(const QString &path, const QString &gameId)
{
    // (In use by another Emuji: Emulator::start() says so.)
    if (!saves::claim(Paths::dataRoot()))
        return {};
    const int row = rowOf(path);
    const SystemDef *system = SystemCatalog::instance().forFile(path);
    const QString systemId = row >= 0 ? m_entries.at(row).systemId : system ? system->id : QString();
    if (systemId.isEmpty())
        return {};
    const QString file = row >= 0 ? identityOf(m_entries.at(row)) : path;
    GameIndex index(Paths::dataRoot());
    switch (index.claim(gameFingerprint(file), systemId, gameId.isEmpty() ? QFileInfo(path).completeBaseName() : gameId)) {
    case GameIndex::Claim::Done: return {};
    case GameIndex::Claim::Foreign: return whyNot(path, index.later());
    case GameIndex::Claim::Unwritable: break;
    }
    return tr("The game was not started: Emuji could not write which game its saves are of. Check that this folder can be written: %1").arg(savesFolder(path));
}

QString LibraryModel::whyNot(const QString &path, bool later) const
{
    return later ? tr("The game was not started: its saves were last used by a newer version of Emuji. Update Emuji, then start the game again.")
                 : tr("The game was not started: the saves of another game are still under its name and could not be moved. Check that this folder can be written: %1").arg(savesFolder(path));
}

QString LibraryModel::savesFolder(const QString &path) const
{
    const SystemDef *system = SystemCatalog::instance().forFile(path);
    return QDir::toNativeSeparators(system ? Paths::saveDir(system->id) : Paths::dataRoot());
}

void LibraryModel::prepareGame(const QString &path)
{
    if (gameReady(path)) {
        Q_EMIT gamePrepared(path);
        return;
    }
    m_toPrepare.insert(path);
    // This one first: in a large library just added, the others can take
    // minutes. New to Emuji, it has no saves to wait for.
    const Entry e = m_entries.at(rowOf(path));
    QPointer<LibraryModel> self(this);
    background::run([self, e, path] {
        const QString fp = gameFingerprint(identityOf(e));
        QMetaObject::invokeMethod(qApp, [self, e, path, fp] {
            if (!self || !self->m_toPrepare.contains(path))
                return;
            if (GameIndex(Paths::dataRoot()).inPlace(fp, e.systemId, e.gameId)) {
                self->m_toPrepare.remove(path);
                Q_EMIT self->gamePrepared(path);
            } else if (!self->m_scanning && !self->m_identifying) {
                // Another game than the one the last scan saw here: whose
                // saves these are is for a new one to say.
                self->m_identifyAgain = true;
                self->rescan(self->m_folder, self->m_skip);
            }
        }, Qt::QueuedConnection);
    });
}

void LibraryModel::identificationDone()
{
    m_identifying = false;
    if (m_lost.wanted) {
        const Lost lost = m_lost;
        m_lost = {};
        const Entry *found = nullptr;
        for (const Entry &e : std::as_const(m_entries))
            if (!lost.fingerprint.isEmpty() && e.systemId == lost.systemId && lastFingerprint(identityOf(e)) == lost.fingerprint
                && QFileInfo::exists(e.path) && (!found || e.gameId == lost.gameId))
                found = &e;
        Q_EMIT movedGameFound(found ? found->path : QString(), found ? found->gameId : QString());
    }
    const QSet<QString> waiting = std::exchange(m_toPrepare, {});
    const GameIndex index(Paths::dataRoot());
    for (const QString &path : waiting) {
        const int row = rowOf(path);
        if (row >= 0 && !m_settled.contains(identityOf(m_entries.at(row))))
            Q_EMIT savesNotReady(path, whyNot(path, index.later()));
        else
            Q_EMIT gamePrepared(path);
    }
    Q_EMIT identified();
}

bool LibraryModel::fileExists(const QString &path) const
{
    return QFileInfo::exists(path);
}

QStringList LibraryModel::removalExtras(const QString &gamePath, const QString &gamesDir) const
{
    const int row = rowOf(gamePath);
    if (row < 0)
        return {};
    const QDir root(QDir::cleanPath(QDir(gamesDir).absolutePath()));
    QStringList out = planRemoval(m_entries.at(row), m_entries, root.path()).extras;
    for (QString &path : out)
        path = root.relativeFilePath(path);
    return out;
}

QString LibraryModel::removeGame(const QString &gamePath, const QString &gamesDir, bool permanently, bool withExtras)
{
    const int row = rowOf(gamePath);
    if (row < 0)
        return tr("This game is no longer in the library.");
    const Entry e = m_entries.at(row);
    const QString root = QDir::cleanPath(QDir(gamesDir).absolutePath());

    const RemovalPlan plan = planRemoval(e, m_entries, root, withExtras);
    if (plan.outside)
        return tr("Only games in the Games folder can be removed.");
    const QStringList &targets = plan.targets;
    const QString &emujiPlaylist = plan.emujiPlaylist;

    // Deleted for good, if the user chose so.
    if (permanently) {
        QStringList failed;
        for (const QString &t : std::as_const(targets)) {
            const QFileInfo fi(t);
            if (!fi.exists() && !fi.isSymLink())
                continue;
            const bool ok = fi.isDir() && !fi.isSymLink() ? QDir(t).removeRecursively() : QFile::remove(t);
            if (ok)
                qCInfo(lcLibrary) << "Game deleted:" << t;
            else
                failed << fi.fileName();
        }
        if (!emujiPlaylist.isEmpty() && failed.isEmpty())
            QFile::remove(emujiPlaylist);
        if (!failed.isEmpty())
            return tr("These files could not be deleted: %1").arg(failed.join(QStringLiteral(", ")));
        return {};
    }

    // Otherwise to the trash: a mistake can be undone.
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
    // Qt needs the home trash to exist already: without it, it would put
    // the files in a "files" folder of the current directory.
    {
        const QString trash = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/Trash");
        QDir().mkpath(trash + QStringLiteral("/files"));
        QDir().mkpath(trash + QStringLiteral("/info"));
    }
#endif
    QStringList failed;
    for (const QString &t : std::as_const(targets)) {
        if (!QFileInfo::exists(t))
            continue;
        if (QFile::moveToTrash(t))
            qCInfo(lcLibrary) << "Game moved to the trash:" << t;
        else
            failed << QFileInfo(t).fileName();
    }
    if (!emujiPlaylist.isEmpty() && failed.isEmpty())
        QFile::remove(emujiPlaylist);
    if (!failed.isEmpty())
        return tr("These files could not be moved to the trash: %1").arg(failed.join(QStringLiteral(", ")));
    return {};
}

void LibraryModel::rescan(const QString &folder, const QStringList &skip)
{
    m_folder = folder;
    m_skip = skip;
    const int generation = ++*m_generation;
    m_scanning = true;
    Q_EMIT scanningChanged();

    QPointer<LibraryModel> self(this);
    auto gen = m_generation;
    background::run([self, gen, generation, folder, skip] {
        auto scanned = scanLibrary(folder, skip, [&] { return gen->load() != generation; });
        if (!scanned)
            return;
        QVector<Entry> found = std::move(*scanned);
        QMetaObject::invokeMethod(
            qApp,
            [self, gen, generation, found = std::move(found)]() mutable {
                if (!self || gen->load() != generation)
                    return;
                // Nothing moved (a rescan when Emuji comes back to the front):
                // keep the model as it is, so the grid keeps its place.
                auto same = [](const Entry &a, const Entry &b) {
                    return a.path == b.path && a.gameId == b.gameId && a.systemId == b.systemId
                           && a.cover == b.cover && a.customCover == b.customCover
                           && a.officialTitle == b.officialTitle && a.resumeImage == b.resumeImage
                           && a.lastPlayed == b.lastPlayed && a.discCount == b.discCount
                           && a.discNumber == b.discNumber && a.title == b.title
                           && a.userTitle == b.userTitle && a.sortName == b.sortName
                           && a.localCover == b.localCover;
                };
                const bool unchanged = self->m_entries.size() == found.size()
                                       && std::equal(found.cbegin(), found.cend(), self->m_entries.cbegin(), same);
                if (!unchanged) {
                    self->beginResetModel();
                    self->m_entries = std::move(found);
                    self->endResetModel();
                }
                self->m_scanning = false;
                self->m_scanned = true;
                // For bug reports: what the scan found, and how many covers.
                {
                    QMap<QString, QPair<int, int>> perSystem; // games, with a cover
                    for (const Entry &e : std::as_const(self->m_entries)) {
                        auto &n = perSystem[e.systemId];
                        ++n.first;
                        n.second += e.cover.isEmpty() ? 0 : 1;
                    }
                    QStringList parts;
                    for (auto it = perSystem.cbegin(); it != perSystem.cend(); ++it)
                        parts << QStringLiteral("%1 %2/%3").arg(it.key()).arg(it.value().second).arg(it.value().first);
                    qCInfo(lcLibrary).noquote() << "Library:" << self->m_entries.size() << "games"
                                                << (unchanged ? "(unchanged)" : "") << "- covers:" << parts.join(QStringLiteral(", "));
                }
                Q_EMIT self->scanningChanged();
                // Nothing new, but the names may still have to be looked at:
                // this scan has stopped the look that followed the last one.
                if (unchanged) {
                    if (self->m_identifying || self->m_identifyAgain)
                        self->identifyGames(generation);
                    else
                        self->identificationDone();
                    return;
                }
                Q_EMIT self->countChanged();
                self->requestCovers();
                self->identifyGames(generation);
            },
            Qt::QueuedConnection);
    });
}

void LibraryModel::identifyGames(int generation)
{
    m_identifying = true;
    // Fingerprints in the background, then the index on this thread.
    QList<std::tuple<QString, QString, QString>> games; // path, system, name
    for (const Entry &e : std::as_const(m_entries))
        games.append({identityOf(e), e.systemId, e.gameId});
    QPointer<LibraryModel> self(this);
    auto gen = m_generation;
    background::run([self, gen, generation, games] {
        QList<std::tuple<QString, QString, QString>> identified; // fingerprint, system, name
        QHash<QString, QString> settled;
        for (const auto &[path, sys, name] : games) {
            if (gen->load() != generation)
                return;
            settled.insert(path, fileStamp(path)); // before it is read
            identified.append({gameFingerprint(path), sys, name});
        }
        QMetaObject::invokeMethod(qApp, [self, gen, generation, identified, games, settled]() mutable {
            if (!self || gen->load() != generation)
                return;
            // Never under a running game: it would write its save, on closing,
            // over the one just brought to its name.
            if (self->m_playing) {
                self->m_identifyLater = true; // (still "identifying")
                return;
            }
            // Nor under one that another Emuji is running.
            if (!saves::claim(Paths::dataRoot())) {
                self->m_identifyAgain = true;
                for (const QString &path : std::exchange(self->m_toPrepare, {}))
                    Q_EMIT self->savesInUse(path);
                self->identificationDone();
                return;
            }
            GameIndex index(Paths::dataRoot());
            const auto renames = index.reconcile(identified);
            const bool saved = index.save();
            for (qsizetype i = 0; i < games.size(); ++i)
                if (const auto &[fp, sys, name] = identified.at(i); index.blocked(fp, sys, name))
                    settled.remove(std::get<0>(games.at(i)));
            self->m_settled = settled;
            // A file that couldn't be read, saves that couldn't be moved.
            self->m_identifyAgain = !saved || index.unfinished()
                                    || std::any_of(identified.cbegin(), identified.cend(),
                                                   [](const auto &g) { return std::get<0>(g).isEmpty(); });
            if (!renames.isEmpty()) {
                // When played and the user's names follow the saves.
                QList<names::Rename> moved;
                for (const auto &r : renames)
                    moved.append({r.systemId, r.from, r.to});
                names::rename(moved);
            }
            for (const Entry &e : std::as_const(self->m_entries))
                adoptOldCards(e, self->m_entries);
            if (!renames.isEmpty())
                self->applyRenames(int(std::count_if(renames.cbegin(), renames.cend(), [](const auto &r) { return !r.other; })));
            for (const auto &r : renames)
                // (Two games that swapped names pass from there, and go on.)
                if (r.other && !r.empty
                    && std::none_of(renames.cbegin(), renames.cend(),
                                    [&r](const auto &next) { return next.systemId == r.systemId && next.from == r.to; }))
                    Q_EMIT self->savesSetAside(r.from, r.to);
            for (const auto &[name, kept] : index.copies())
                Q_EMIT self->savesSetAside(name, kept);
            self->identificationDone();
        }, Qt::QueuedConnection);
    });
}

void LibraryModel::applyRenames(int count)
{
    // Saves moved to the new names: refresh what the cards show.
    const QJsonObject recent = names::read(names::File::Recent);
    const QJsonObject titles = names::read(names::File::Titles);
    const QJsonObject sortNames = names::read(names::File::SortAs);
    for (Entry &e : m_entries) {
        e.resumeImage = resumeImageFor(e.systemId, e.gameId);
        const QString custom = Paths::customCoverPath(e.systemId, e.gameId);
        e.customCover = QFileInfo::exists(custom);
        e.cover = coverUrl(e, custom);
        e.officialTitle = CoverFetcher::cachedTitle(e.systemId, e.gameId);
        e.lastPlayed = qint64(recent.value(e.systemId + u'/' + e.gameId).toDouble());
        e.userTitle = titles.value(e.systemId + u'/' + e.gameId).toString();
        e.sortName = sortNames.value(e.systemId + u'/' + e.gameId).toString();
    }
    if (!m_entries.isEmpty())
        Q_EMIT dataChanged(index(0), index(int(m_entries.size()) - 1));
    if (count > 0)
        Q_EMIT gamesRenamed(count);
}

void LibraryModel::setPlaying(bool playing)
{
    m_playing = playing;
    if (!playing && m_identifyLater) {
        m_identifyLater = false;
        identifyGames(m_generation->load());
    }
}

void LibraryModel::refreshResumeImages()
{
    for (int i = 0; i < m_entries.size(); ++i) {
        Entry &e = m_entries[i];
        const QString img = resumeImageFor(e.systemId, e.gameId);
        // Same path, new content: force QML to reload by changing the URL.
        const QString withStamp = img.isEmpty() ? img
            : img + QStringLiteral("?t=") + QString::number(QFileInfo(QUrl(img).toLocalFile()).lastModified().toMSecsSinceEpoch());
        if (withStamp != e.resumeImage) {
            e.resumeImage = withStamp;
            Q_EMIT dataChanged(index(i), index(i), {ResumeImageRole});
        }
    }
}

} // namespace emuji
