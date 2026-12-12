// SPDX-License-Identifier: GPL-3.0-or-later
#include "LibraryModel.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QDirIterator>
#include <QFileInfo>
#include <QPointer>
#include <QUrl>

#include <algorithm>
#include <thread>

#include "CoverFetcher.h"
#include "GameIdentity.h"
#include "core/SystemCatalog.h"

namespace emuji {

namespace {

QString resumeImageFor(const QString &systemId, const QString &title)
{
    // Do not create folders just to look: check the path directly.
    const QString png = Paths::statePath(systemId, title) + QStringLiteral("/auto.png");
    return QFileInfo::exists(png) ? QUrl::fromLocalFile(png).toString() : QString();
}

} // namespace

static QString fileUrl(const QString &path)
{
    return path.isEmpty() ? QString() : QUrl::fromLocalFile(path).toString();
}

LibraryModel::LibraryModel(QObject *parent)
    : QAbstractListModel(parent)
    , m_covers(new CoverFetcher(this))
{
    connect(m_covers, &CoverFetcher::coverReady, this, &LibraryModel::onCoverReady);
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
    for (const Entry &e : std::as_const(m_entries))
        if (e.cover.isEmpty())
            m_covers->request({e.path, e.systemId, e.title});
}

void LibraryModel::retryCover(const QString &path)
{
    for (int i = 0; i < m_entries.size(); ++i) {
        Entry &e = m_entries[i];
        if (e.path != path)
            continue;
        if (!e.customCover)
            e.cover.clear();
        e.officialTitle.clear();
        Q_EMIT dataChanged(index(i), index(i), {CoverRole, DisplayTitleRole});
        m_covers->retry({e.path, e.systemId, e.title});
        return;
    }
}

bool LibraryModel::setCustomCover(const QString &gamePath, const QUrl &image)
{
    for (int i = 0; i < m_entries.size(); ++i) {
        Entry &e = m_entries[i];
        if (e.path != gamePath)
            continue;
        QImage img(image.isLocalFile() ? image.toLocalFile() : image.toString());
        if (img.isNull())
            return false;
        if (img.height() > 1024)
            img = img.scaledToHeight(1024, Qt::SmoothTransformation);
        const QString target = Paths::customCoverPath(e.systemId, e.title);
        QDir().mkpath(QFileInfo(target).absolutePath());
        if (!img.save(target, "PNG"))
            return false;
        e.customCover = true;
        // New URL each time so QML reloads the same file name.
        e.cover = fileUrl(target) + QStringLiteral("?v=") + QString::number(QDateTime::currentMSecsSinceEpoch());
        Q_EMIT dataChanged(index(i), index(i), {CoverRole, CustomCoverRole});
        return true;
    }
    return false;
}

void LibraryModel::resetCover(const QString &gamePath)
{
    for (int i = 0; i < m_entries.size(); ++i) {
        Entry &e = m_entries[i];
        if (e.path != gamePath)
            continue;
        QFile::remove(Paths::customCoverPath(e.systemId, e.title));
        e.customCover = false;
        e.cover = fileUrl(CoverFetcher::cachedCover(e.systemId, e.title));
        Q_EMIT dataChanged(index(i), index(i), {CoverRole, CustomCoverRole});
        if (e.cover.isEmpty())
            m_covers->retry({e.path, e.systemId, e.title});
        return;
    }
}

void LibraryModel::onCoverReady(const QString &path, const QString &cover, const QString &title)
{
    for (int i = 0; i < m_entries.size(); ++i) {
        Entry &e = m_entries[i];
        if (e.path != path)
            continue;
        if (!e.customCover)
            e.cover = fileUrl(cover);
        if (!title.isEmpty())
            e.officialTitle = title;
        Q_EMIT dataChanged(index(i), index(i), {CoverRole, DisplayTitleRole});
        return;
    }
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
    case PathRole: return e.path;
    case SystemIdRole: return e.systemId;
    case SystemNameRole: return e.systemName;
    case ResumeImageRole: return e.resumeImage;
    case CoverRole: return e.cover;
    case DisplayTitleRole: return e.officialTitle.isEmpty() ? e.title : e.officialTitle;
    case CustomCoverRole: return e.customCover;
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
    };
}

void LibraryModel::rescan(const QString &folder, const QStringList &skip)
{
    const int generation = ++*m_generation;
    m_scanning = true;
    Q_EMIT scanningChanged();

    QPointer<LibraryModel> self(this);
    auto gen = m_generation;
    std::thread([self, gen, generation, folder, skip] {
        QVector<Entry> found;
        QStringList skipClean;
        for (const QString &s : skip)
            skipClean << QDir::cleanPath(s) + u'/';

        if (!folder.isEmpty()) {
            QDirIterator it(folder, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                if (gen->load() != generation)
                    return;
                const QString path = it.next();
                if (std::any_of(skipClean.begin(), skipClean.end(),
                                [&](const QString &s) { return path.startsWith(s); }))
                    continue;
                const QFileInfo fi = it.fileInfo();
                const SystemDef *sys = SystemCatalog::instance().byExtension(fi.suffix());
                if (!sys)
                    continue;
                Entry e;
                e.title = fi.completeBaseName();
                e.path = fi.absoluteFilePath();
                e.systemId = sys->id;
                e.systemName = sys->name;
                e.resumeImage = resumeImageFor(sys->id, e.title);
                const QString custom = Paths::customCoverPath(sys->id, e.title);
                e.customCover = QFileInfo::exists(custom);
                e.cover = fileUrl(e.customCover ? custom : CoverFetcher::cachedCover(sys->id, e.title));
                e.officialTitle = CoverFetcher::cachedTitle(sys->id, e.title);
                found << e;
            }
        }
        // Grouped by system (catalog order), then alphabetically.
        const auto &systems = SystemCatalog::instance().systems();
        auto systemIndex = [&](const QString &id) {
            for (int i = 0; i < systems.size(); ++i)
                if (systems[i].id == id)
                    return i;
            return int(systems.size());
        };
        std::sort(found.begin(), found.end(), [&](const Entry &a, const Entry &b) {
            const int sa = systemIndex(a.systemId), sb = systemIndex(b.systemId);
            if (sa != sb)
                return sa < sb;
            const QString ta = a.officialTitle.isEmpty() ? a.title : a.officialTitle;
            const QString tb = b.officialTitle.isEmpty() ? b.title : b.officialTitle;
            return QString::localeAwareCompare(ta, tb) < 0;
        });

        QMetaObject::invokeMethod(
            qApp,
            [self, gen, generation, found = std::move(found)]() mutable {
                if (!self || gen->load() != generation)
                    return;
                self->beginResetModel();
                self->m_entries = std::move(found);
                self->endResetModel();
                self->m_scanning = false;
                Q_EMIT self->scanningChanged();
                Q_EMIT self->countChanged();
                self->requestCovers();
                self->identifyGames(generation);
            },
            Qt::QueuedConnection);
    }).detach();
}

void LibraryModel::identifyGames(int generation)
{
    // Fingerprints in the background, then the index on this thread.
    QList<std::tuple<QString, QString, QString>> games; // path, system, name
    for (const Entry &e : std::as_const(m_entries))
        games.append({e.path, e.systemId, e.title});
    QPointer<LibraryModel> self(this);
    auto gen = m_generation;
    std::thread([self, gen, generation, games] {
        QList<std::tuple<QString, QString, QString>> identified; // fingerprint, system, name
        for (const auto &[path, sys, name] : games) {
            if (gen->load() != generation)
                return;
            identified.append({gameFingerprint(path), sys, name});
        }
        QMetaObject::invokeMethod(qApp, [self, gen, generation, identified] {
            if (!self || gen->load() != generation)
                return;
            GameIndex index(Paths::dataRoot());
            const auto renames = index.reconcile(identified);
            index.save();
            if (!renames.isEmpty())
                self->applyRenames(renames.size());
        }, Qt::QueuedConnection);
    }).detach();
}

void LibraryModel::applyRenames(int count)
{
    // Saves moved to the new names: refresh what the cards show.
    for (int i = 0; i < m_entries.size(); ++i) {
        Entry &e = m_entries[i];
        e.resumeImage = resumeImageFor(e.systemId, e.title);
        const QString custom = Paths::customCoverPath(e.systemId, e.title);
        e.customCover = QFileInfo::exists(custom);
        e.cover = fileUrl(e.customCover ? custom : CoverFetcher::cachedCover(e.systemId, e.title));
        e.officialTitle = CoverFetcher::cachedTitle(e.systemId, e.title);
    }
    Q_EMIT dataChanged(index(0), index(int(m_entries.size()) - 1));
    Q_EMIT gamesRenamed(count);
}

void LibraryModel::refreshResumeImages()
{
    for (int i = 0; i < m_entries.size(); ++i) {
        Entry &e = m_entries[i];
        const QString img = resumeImageFor(e.systemId, e.title);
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
