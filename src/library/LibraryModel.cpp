// SPDX-License-Identifier: GPL-3.0-or-later
#include "LibraryModel.h"
#include "NaturalSort.h"
#include "core/Background.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QJsonObject>
#include <QImageReader>
#include <QMap>
#include <QSaveFile>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QDirIterator>
#include <QRegularExpression>
#include <QTextStream>
#include <QFileInfo>
#include <QPointer>
#include <QSet>
#include <QStandardPaths>
#include <QUrl>
#include <QVariantMap>

#include <algorithm>
#include <thread>

#include "CoverFetcher.h"
#include "GameIdentity.h"
#include "core/DiscImage.h"
#include "core/SystemCatalog.h"

namespace emuji {

Q_LOGGING_CATEGORY(lcLibrary, "emuji.library", QtInfoMsg)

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

namespace {

// A cover the user put beside the game. Named for it: an image with the
// game's own name ("Ys VIII.jpg" by "Ys VIII.iso") or, in a folder that holds
// this game only, "cover" / "folder" / "boxart" / "front": it wins over the
// downloaded box. Merely there: the only image in the game's own folder
// (often whatever came in the archive with the game): used only when no box
// was downloaded. Only images Qt can actually read count.
QString localCoverFor(const LibraryModel::Entry &e, bool ownFolder, bool *named)
{
    *named = false;
    static const QStringList kinds = {QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
                                      QStringLiteral("webp")};
    static const QStringList names = {QStringLiteral("cover"), QStringLiteral("folder"), QStringLiteral("boxart"),
                                      QStringLiteral("front")};
    const QFileInfo game(e.identityPath.isEmpty() || QFileInfo(e.path).suffix() != u"m3u" ? e.path : e.identityPath);
    QStringList images;
    for (const QFileInfo &f : game.absoluteDir().entryInfoList(QDir::Files))
        if (kinds.contains(f.suffix().toLower()) && QImageReader(f.absoluteFilePath()).canRead())
            images << f.absoluteFilePath();
    *named = true;
    for (const QString &i : std::as_const(images))
        if (QFileInfo(i).completeBaseName().compare(game.completeBaseName(), Qt::CaseInsensitive) == 0)
            return i;
    if (!ownFolder) {
        *named = false;
        return {};
    }
    for (const QString &i : std::as_const(images))
        if (names.contains(QFileInfo(i).completeBaseName().toLower()))
            return i;
    *named = false;
    return images.size() == 1 ? images.first() : QString();
}

QString coverUrl(const LibraryModel::Entry &e, const QString &custom)
{
    if (QFileInfo::exists(custom))
        return fileUrl(custom);
    if (!e.localCover.isEmpty() && e.localCoverNamed)
        return fileUrl(e.localCover);
    if (const QString box = CoverFetcher::cachedCover(e.systemId, e.gameId); !box.isEmpty())
        return fileUrl(box);
    return fileUrl(e.localCover);
}

} // namespace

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

// Saves/recent.json: {"<system>/<gameId>": msecs}. Lives with the saves, so
// "Recently played" follows you to other computers.
QString LibraryModel::recentFile()
{
    return Paths::dataRoot() + QStringLiteral("/recent.json");
}

static QJsonObject readRecent()
{
    QFile f(LibraryModel::recentFileForRead());
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}

static void writeRecent(const QJsonObject &o)
{
    QSaveFile f(LibraryModel::recentFileForRead());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

void LibraryModel::markPlayed(const QString &gamePath, const QString &gameId)
{
    const SystemDef *sys = SystemCatalog::instance().forFile(gamePath);
    if (!sys)
        return;
    const QString id = gameId.isEmpty() ? QFileInfo(gamePath).completeBaseName() : gameId;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QJsonObject recent = readRecent();
    recent.insert(sys->id + u'/' + id, now);
    writeRecent(recent);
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

QString LibraryModel::cleanTitle(const QString &fileTitle)
{
    // "Final Fantasy XIII (Europe, Australia) (En,Fr,De,Es,It)" -> "Final Fantasy XIII"
    static const QRegularExpression tags(QStringLiteral(R"(\s*[\(\[][^\)\]]*[\)\]])"));
    QString t = stripDumpSuffix(fileTitle);
    t.remove(tags);
    t = stripDumpSuffix(t.trimmed());
    t = t.simplified();
    // "Legend of Zelda, The - A Link to the Past" -> "The Legend of Zelda - A Link to the Past"
    static const QRegularExpression article(QStringLiteral(R"(^(.*?), (The|A|An)( - .*|$))"));
    if (const auto m = article.match(t); m.hasMatch())
        t = m.captured(2) + u' ' + m.captured(1) + m.captured(3);
    return t.isEmpty() ? fileTitle : t;
}

QString LibraryModel::sortKey(const Entry &e)
{
    if (!e.sortName.isEmpty())
        return e.sortName;
    const QString title = displayTitle(e);
    const QString series = seriesKey(title);
    return series.isEmpty() ? title : series;
}

QString LibraryModel::displayTitle(const Entry &e)
{
    if (!e.userTitle.isEmpty())
        return e.userTitle;
    return automaticTitle(e);
}

QString LibraryModel::automaticTitle(const Entry &e)
{
    // A game inside a compilation shown as that game, a cartridge with every
    // language in Emuji's (data/series.json).
    return shownTitle(e.officialTitle.isEmpty() ? cleanTitle(e.title) : e.officialTitle);
}

static QString titlesFile()
{
    return Paths::dataRoot() + QStringLiteral("/titles.json");
}

static QJsonObject readTitles()
{
    QFile f(titlesFile());
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}

void LibraryModel::renameGame(const QString &gamePath, const QString &title)
{
    const int i = rowOf(gamePath);
    if (i < 0)
        return;
    Entry &e = m_entries[i];
    const QString clean = title.simplified().left(200);
    QJsonObject titles = readTitles();
    const QString key = e.systemId + u'/' + e.gameId;
    // The automatic name confirmed or typed back - as shown now, or as it
    // comes (another language) - is no name of the user's: the title keeps
    // following Emuji's rules and language.
    const QString official = e.officialTitle.isEmpty() ? cleanTitle(e.title) : e.officialTitle;
    if (clean.isEmpty() || clean == automaticTitle(e) || clean == official)
        titles.remove(key);
    else
        titles.insert(key, clean);
    QDir().mkpath(Paths::dataRoot());
    QSaveFile f(titlesFile());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(titles).toJson());
        f.commit();
    }
    e.userTitle = titles.value(key).toString();
    Q_EMIT dataChanged(index(i), index(i), {DisplayTitleRole});
}

static QString sortNamesFile()
{
    return Paths::dataRoot() + QStringLiteral("/sort-names.json");
}

static QJsonObject readSortNames()
{
    QFile f(sortNamesFile());
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}

void LibraryModel::setSortName(const QString &gamePath, const QString &name)
{
    const int i = rowOf(gamePath);
    if (i < 0)
        return;
    Entry &e = m_entries[i];
    const QString clean = name.simplified().left(200);
    QJsonObject names = readSortNames();
    const QString key = e.systemId + u'/' + e.gameId;
    if (clean.isEmpty())
        names.remove(key);
    else
        names.insert(key, clean);
    QDir().mkpath(Paths::dataRoot());
    QSaveFile f(sortNamesFile());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(names).toJson());
        f.commit();
    }
    e.sortName = names.value(key).toString();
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

namespace {

// "(Disc 2)", "[CD 2]", "Disk 2 of 4", "Disco 2"... in a file name.
const QRegularExpression &discTag()
{
    static const QRegularExpression re(
        QStringLiteral(R"(\s*[\(\[]?\b(?:disc|disk|cd|disco|disque)\s*(\d{1,2})(?:\s*(?:of|di|de|sur)\s*\d{1,2})?[\)\]]?)"),
        QRegularExpression::CaseInsensitiveOption);
    return re;
}

// Files listed by an .m3u playlist (paths relative to the playlist).
QStringList readPlaylist(const QString &path)
{
    QStringList files;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return files;
    const QDir dir = QFileInfo(path).absoluteDir();
    QTextStream in(&f);
    while (!in.atEnd()) {
        const QString line = in.readLine().trimmed();
        if (line.isEmpty() || line.startsWith(u'#'))
            continue;
        files << QDir::cleanPath(dir.absoluteFilePath(line.section(u'|', 0, 0)));
    }
    return files;
}

void writeIfChanged(const QString &path, const QByteArray &content)
{
    QFile old(path);
    if (old.open(QIODevice::ReadOnly) && old.readAll() == content)
        return;
    old.close();
    QSaveFile f(path);
    if (f.open(QIODevice::WriteOnly) && f.write(content) == content.size())
        f.commit();
}

// "Final Fantasy IX (Europe) (Disc 1) [SLES-02965]" -> "Final Fantasy IX (Europe)":
// the name shared by every disc of a set.
QString setName(QString name)
{
    if (const QRegularExpressionMatch m = discTag().match(name); m.hasMatch())
        name.remove(m.capturedStart(), m.capturedLength());
    // Game codes some collections add to each disc's name.
    static const QRegularExpression code(QStringLiteral(R"(\s*[\(\[]\s*[A-Z]{4}[-_ ]?\d{3}\.?\d{2}\s*[\)\]])"),
                                         QRegularExpression::CaseInsensitiveOption);
    name.remove(code);
    return name.simplified();
}

struct DiscInfo {
    bool standalone = false; // the database lists it as a game of its own
    int number = 0;          // disc number, 0 if unknown
    QString setKey;          // what the discs of one set share
};

// What a disc is, from its file name and, for PlayStation, from the game code
// on the disc checked against the database (Redump). The database wins:
// "Final Fantasy Origins (Disc 2)" is "Final Fantasy Origins - Final
// Fantasy II (Europe)", a separate game, and a disc named "FF9 CD2 [ITA]"
// is still disc 2 of Final Fantasy IX (Italy).
DiscInfo discInfo(const LibraryModel::Entry &e)
{
    DiscInfo d;
    if (const QRegularExpressionMatch m = discTag().match(e.title); m.hasMatch()) {
        d.number = m.captured(1).toInt();
        d.setKey = setName(e.title).toLower();
    }
    static const QSet<QString> coded = {QStringLiteral("psx"), QStringLiteral("ps2"), QStringLiteral("gc"),
                                        QStringLiteral("wii")};
    if (!coded.contains(e.systemId))
        return d;
    const QStringList names = CoverFetcher::namesForSerial(e.systemId, disc::gameCode(e.path));
    if (names.isEmpty())
        return d; // unknown: trust the file name
    int datNumber = -1;
    QString datSet;
    for (const QString &n : names) {
        const QRegularExpressionMatch m = discTag().match(n);
        if (!m.hasMatch())
            continue;
        datSet = setName(n).toLower();
        const int k = m.captured(1).toInt();
        datNumber = (datNumber < 0 || datNumber == k) ? k : 0; // US sets share one code
    }
    if (datSet.isEmpty()) {
        d.standalone = true;
        return d;
    }
    d.setKey = datSet;
    if (d.number == 0 && datNumber > 0)
        d.number = datNumber;
    return d;
}

// The folder a set lives in. Discs kept in a folder each ("Disc 1/",
// "Final Fantasy IX (Disc 2)/") belong to the folder above.
QString setFolder(const QString &path)
{
    QDir dir = QFileInfo(path).absoluteDir();
    if (discTag().match(dir.dirName()).hasMatch() && dir.cdUp())
        return dir.absolutePath();
    return QFileInfo(path).absolutePath();
}

// One game per multi-disc set.
// - A playlist (.m3u) the user keeps in the Games folder is the game; the
//   discs it lists are hidden.
// - Otherwise discs named alike ("... (Disc 1)", "... (Disc 2)") in the same
//   folder become one game, played through a playlist Emuji writes in its
//   own data (the Games folder is never written to). Its saves use the name
//   without the disc number, so the memory card is shared by all discs, as
//   on the console; a card saved before from one disc is carried over.
void groupDiscs(QVector<LibraryModel::Entry> &found)
{
    using Entry = LibraryModel::Entry;

    QSet<QString> listed;
    for (Entry &e : found) {
        if (QFileInfo(e.path).suffix().compare(u"m3u", Qt::CaseInsensitive) != 0)
            continue;
        const QStringList files = readPlaylist(e.path);
        for (const QString &f : files)
            listed.insert(f);
        e.discCount = qMax(1, int(files.size()));
        if (!files.isEmpty())
            e.identityPath = files.first();
    }
    if (!listed.isEmpty())
        found.erase(std::remove_if(found.begin(), found.end(),
                                   [&](const Entry &e) { return listed.contains(QDir::cleanPath(e.path)); }),
                    found.end());

    struct Disc { int number; int index; QString strictKey; };
    // Discs are matched loosely first: title without region or other tags,
    // so a disc known to the database ("Final Fantasy VII (Europe)") joins
    // one that is only known by its file name ("Final Fantasy VII (Disc 1)",
    // a .chd, a patched disc). Only if that gives two discs with the same
    // number (two editions in one folder) are they told apart by region.
    QHash<QString, QList<Disc>> loose; // system/folder/title -> discs
    for (int i = 0; i < found.size(); ++i) {
        Entry &e = found[i];
        const SystemDef *sys = SystemCatalog::instance().byId(e.systemId);
        if (!sys || !sys->extensions.contains(QStringLiteral("m3u")))
            continue; // the system's emulators can't take a disc list
        if (QFileInfo(e.path).suffix().compare(u"m3u", Qt::CaseInsensitive) == 0)
            continue;
        const DiscInfo d = discInfo(e);
        if (d.standalone || d.number <= 0 || d.setKey.isEmpty())
            continue;
        const QString where = e.systemId + u'\n' + setFolder(e.path) + u'\n';
        QString title = normalizeTitle(d.setKey);
        if (title.isEmpty())
            title = d.setKey;
        loose[where + title].append({d.number, i, where + d.setKey});
        qCInfo(lcLibrary) << "Disco" << d.number << e.path << "->" << d.setKey;
    }
    QList<QList<Disc>> sets;
    for (auto it = loose.cbegin(); it != loose.cend(); ++it) {
        QSet<int> numbers;
        for (const Disc &d : it.value())
            numbers.insert(d.number);
        if (numbers.size() == it.value().size()) {
            sets << it.value();
            continue;
        }
        QHash<QString, QList<Disc>> strict;
        for (const Disc &d : it.value())
            strict[d.strictKey].append(d);
        for (auto s = strict.cbegin(); s != strict.cend(); ++s)
            sets << s.value();
    }

    QSet<int> drop;
    QVector<Entry> groups;
    for (QList<Disc> &discs : sets) {
        std::sort(discs.begin(), discs.end(), [](const Disc &a, const Disc &b) { return a.number < b.number; });
        if (discs.size() < 2) {
            found[discs.first().index].discNumber = discs.first().number;
            continue;
        }
        const Entry &first = found.at(discs.first().index);
        QString base = setName(first.title);
        if (base.isEmpty())
            base = first.title;

        Entry g = first;
        g.title = base;
        g.gameId = base;
        g.discCount = int(discs.size());
        g.discNumber = 0;
        g.identityPath = first.path;
        QByteArray list;
        for (const Disc &d : discs) {
            list += found.at(d.index).path.toUtf8() + '\n';
            drop.insert(d.index);
        }
        // Named after the folder too: two sets with the same name in
        // different folders get different lists.
        const QString key = QString::fromLatin1(
            QCryptographicHash::hash(QFileInfo(first.path).absolutePath().toUtf8(), QCryptographicHash::Sha1)
                .toHex().left(8));
        g.path = QDir(Paths::playlistDir(g.systemId)).filePath(base + u'-' + key + QStringLiteral(".m3u"));
        writeIfChanged(g.path, list);

        // Memory card: the set shares one; start from the newest a disc had.
        const QString saveDir = Paths::saveDir(g.systemId);
        const QString sram = QDir(saveDir).filePath(g.gameId + QStringLiteral(".srm"));
        if (!QFileInfo::exists(sram)) {
            QFileInfo newest;
            for (const Disc &d : discs) {
                const QFileInfo fi(QDir(saveDir).filePath(found.at(d.index).gameId + QStringLiteral(".srm")));
                if (fi.exists() && (!newest.exists() || fi.lastModified() > newest.lastModified()))
                    newest = fi;
            }
            if (newest.exists())
                QFile::copy(newest.absoluteFilePath(), sram);
        }
        groups << g;
    }
    if (drop.isEmpty())
        return;
    QVector<Entry> kept;
    for (int i = 0; i < found.size(); ++i)
        if (!drop.contains(i))
            kept << found.at(i);
    kept += groups;
    found = std::move(kept);
}

} // namespace

namespace {

// Track files a .cue / .ccd names (Redump: "Game (Track 2).bin"), beside it.
QStringList cueTracks(const QString &cue)
{
    QStringList out;
    QFile f(cue);
    if (!f.open(QIODevice::ReadOnly) || f.size() > (1 << 20))
        return out;
    static const QRegularExpression fileRe(QStringLiteral(R"re(^\s*FILE\s+"?([^"]+?)"?\s+\S+\s*$)re"),
                                           QRegularExpression::CaseInsensitiveOption);
    const QDir dir = QFileInfo(cue).absoluteDir();
    for (const QByteArray &line : f.readAll().split('\n')) {
        const auto m = fileRe.match(QString::fromUtf8(line).trimmed());
        if (!m.hasMatch())
            continue;
        const QString name = QFileInfo(m.captured(1)).fileName(); // no paths out of the folder
        for (const QString &e : dir.entryList(QDir::Files))
            if (e.compare(name, Qt::CaseInsensitive) == 0)
                out << dir.absoluteFilePath(e);
    }
    return out;
}

bool isInside(const QString &path, const QString &dir)
{
    return path.startsWith(dir + u'/', Qt::CaseInsensitive);
}

} // namespace

QString LibraryModel::movedGame(const QString &oldPath, const QString &gameId) const
{
    // After a rescan: the same game (same saves name, or same file name),
    // now somewhere else in the Games folder.
    const QFileInfo old(oldPath);
    for (const Entry &e : m_entries) {
        if (QDir::cleanPath(e.path) == QDir::cleanPath(oldPath) || !QFileInfo::exists(e.path))
            continue;
        const QFileInfo now(e.path);
        if (now.suffix().compare(old.suffix(), Qt::CaseInsensitive) != 0)
            continue;
        if ((!gameId.isEmpty() && e.gameId == gameId) || now.fileName() == old.fileName())
            return e.path;
    }
    return {};
}

bool LibraryModel::fileExists(const QString &path) const
{
    return QFileInfo::exists(path);
}

QString LibraryModel::removeGame(const QString &gamePath, const QString &gamesDir, bool permanently)
{
    const int row = rowOf(gamePath);
    if (row < 0)
        return tr("This game is no longer in the library.");
    const Entry e = m_entries.at(row);
    const QString root = QDir::cleanPath(QDir(gamesDir).absolutePath());

    // The game's files: the file itself, or the discs of a multi-disc game
    // (and the playlist, when it is the user's), with the tracks of each cue.
    QStringList discs;
    QString emujiPlaylist; // written by Emuji in its own data: just deleted
    const QString clean = QDir::cleanPath(e.path);
    if (QFileInfo(clean).suffix().compare(u"m3u", Qt::CaseInsensitive) == 0) {
        discs = readPlaylist(clean);
        if (isInside(clean, root))
            discs << clean;
        else
            emujiPlaylist = clean;
    } else {
        discs << clean;
    }
    QStringList files = discs;
    for (const QString &d : discs) {
        const QString suffix = QFileInfo(d).suffix().toLower();
        if (suffix == u"cue" || suffix == u"ccd")
            files << cueTracks(d);
    }
    for (QString &f : files)
        f = QDir::cleanPath(f);
    files.removeDuplicates();
    for (const QString &f : std::as_const(files))
        if (!isInside(f, root))
            return tr("Only games in the Games folder can be removed.");

    // Every other game's files, so that a folder shared with them stays.
    QStringList others;
    for (const Entry &o : std::as_const(m_entries)) {
        if (o.path == e.path)
            continue;
        others << QDir::cleanPath(o.path);
        if (!o.identityPath.isEmpty())
            others << QDir::cleanPath(o.identityPath);
        if (QFileInfo(o.path).suffix().compare(u"m3u", Qt::CaseInsensitive) == 0)
            others << readPlaylist(o.path);
    }
    auto holdsOthers = [&others](const QString &dir) {
        return std::any_of(others.cbegin(), others.cend(), [&dir](const QString &o) { return isInside(o, dir); });
    };

    // For each disc, the highest folder (below the system's own folder,
    // "Games/PlayStation") that holds this game only: a PS3 game, a cue
    // with its tracks, a folder the importer made. A file loose in the
    // system's folder goes alone, with the files of the same name beside it
    // (its .sbi, its .cue).
    QStringList targets;
    for (const QString &d : std::as_const(discs)) {
        const QStringList parts = QDir(root).relativeFilePath(QFileInfo(d).absolutePath()).split(u'/');
        QString chosen;
        for (int k = 2; k <= parts.size(); ++k) {
            const QString dir = root + u'/' + parts.mid(0, k).join(u'/');
            if (!holdsOthers(dir)) {
                chosen = dir;
                break;
            }
        }
        if (!chosen.isEmpty()) {
            targets << chosen;
            continue;
        }
        targets << d;
        const QFileInfo fi(d);
        for (const QFileInfo &sib : fi.absoluteDir().entryInfoList(QDir::Files))
            if (sib.completeBaseName().compare(fi.completeBaseName(), Qt::CaseInsensitive) == 0
                && !others.contains(QDir::cleanPath(sib.absoluteFilePath())))
                targets << QDir::cleanPath(sib.absoluteFilePath());
    }
    for (const QString &f : std::as_const(files))
        if (std::none_of(targets.cbegin(), targets.cend(),
                         [&f](const QString &t) { return f == t || isInside(f, t); }))
            targets << f;
    targets.removeDuplicates();
    targets.erase(std::remove_if(targets.begin(), targets.end(),
                                 [&targets](const QString &t) {
                                     return std::any_of(targets.cbegin(), targets.cend(),
                                                        [&t](const QString &o) { return isInside(t, o); });
                                 }),
                  targets.end());

    // Deleted for good, if the user chose so.
    if (permanently) {
        QStringList failed;
        for (const QString &t : std::as_const(targets)) {
            const QFileInfo fi(t);
            if (!fi.exists() && !fi.isSymLink())
                continue;
            const bool ok = fi.isDir() && !fi.isSymLink() ? QDir(t).removeRecursively() : QFile::remove(t);
            if (ok)
                qCInfo(lcLibrary) << "Gioco eliminato:" << t;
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
            qCInfo(lcLibrary) << "Gioco nel cestino:" << t;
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
    const int generation = ++*m_generation;
    m_scanning = true;
    Q_EMIT scanningChanged();

    QPointer<LibraryModel> self(this);
    auto gen = m_generation;
    background::run([self, gen, generation, folder, skip] {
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
                // Still being copied in by the importer: inside a folder
                // ending in .emuji-part that carries Emuji's mark. A folder
                // of the user's with that name (no mark) is listed as usual.
                if (path.contains(u".emuji-part")) {
                    const QStringList parts = path.split(u'/');
                    bool importing = false;
                    for (qsizetype i = 0; i + 1 < parts.size() && !importing; ++i)
                        if (parts[i].endsWith(u".emuji-part"))
                            // Emuji's mark, or the note of an import of 0.35.12-0.35.16
                            // cut short (a name only Emuji writes).
                            importing = QFileInfo::exists(parts.mid(0, i + 1).join(u'/') + QStringLiteral("/.emuji-temporary"))
                                        || QFileInfo::exists(parts.mid(0, i + 1).join(u'/') + QStringLiteral("/.emuji-moving"));
                    if (importing)
                        continue;
                }
                const QFileInfo fi = it.fileInfo();
                const SystemDef *sys = SystemCatalog::instance().forFile(path);
                if (!sys)
                    continue;
                Entry e;
                e.title = fi.completeBaseName();
                // PSP digital games are folders holding an EBOOT.PBP: the folder names the game.
                if (e.title.compare(u"EBOOT", Qt::CaseInsensitive) == 0 && sys->id != u"psvita")
                    e.title = fi.dir().dirName();
                // PS3 and PS Vita games are folders: the title from their PARAM.SFO,
                // else the folder's name (PS3_GAME/PARAM.SFO: the folder above).
                if (sys->id == u"ps3" || sys->id == u"psvita") {
                    const QString ext = fi.suffix().toLower();
                    const QString sfo = sys->id == u"ps3" ? disc::ps3Sfo(path) : disc::vitaSfo(path);
                    QString t = sfo.isEmpty() ? QString() : disc::sfoText(sfo, "TITLE");
                    if (t.isEmpty() && (ext == u"sfb" || ext == u"bin"))
                        t = fi.dir().dirName();
                    if (t.isEmpty() && ext == u"sfo") {
                        QDir up = fi.absoluteDir();
                        up.cdUp();
                        t = up.dirName();
                    }
                    // The title becomes a file and folder name (saves,
                    // covers): nothing a path could be made of.
                    static const QRegularExpression unsafe(QStringLiteral(R"([/\\:*?"<>|\x00-\x1f])"));
                    t.replace(unsafe, QStringLiteral(" "));
                    t = t.simplified();
                    while (t.startsWith(u'.') || t.endsWith(u'.'))
                        t = (t.startsWith(u'.') ? t.mid(1) : t.chopped(1)).trimmed();
                    static const QRegularExpression reserved(QStringLiteral(R"(^(CON|PRN|AUX|NUL|COM\d|LPT\d)$)"),
                                                             QRegularExpression::CaseInsensitiveOption);
                    if (reserved.match(t).hasMatch())
                        t += u'_';
                    if (!t.isEmpty())
                        e.title = t.left(120);
                }
                e.path = fi.absoluteFilePath();
                e.systemId = sys->id;
                e.systemName = sys->name;
                e.gameId = e.title;
                found << e;
            }
        }
        groupDiscs(found);
        // Same file name for different games of a system (two "disc1.chd" in
        // different folders): saves would clash, so those get the folder name
        // in front: "Final Fantasy VII - disc1". A copy at the top of the
        // Games folder keeps the plain name.
        QHash<QString, int> titleCount;
        for (const Entry &e : std::as_const(found))
            ++titleCount[e.systemId + u'/' + e.title];
        const QString rootClean = QDir::cleanPath(folder);
        for (Entry &e : found) {
            if (titleCount.value(e.systemId + u'/' + e.title) < 2)
                continue;
            const QDir dir = QFileInfo(e.path).absoluteDir();
            if (QDir::cleanPath(dir.absolutePath()) != rootClean)
                e.gameId = dir.dirName() + QStringLiteral(" - ") + e.title;
        }
        const QJsonObject recent = readRecent();
        const QJsonObject titles = readTitles();
        const QJsonObject sortNames = readSortNames();
        // Games per folder: a folder below the system's own that holds one
        // game is that game's folder (its images are its cover).
        QHash<QString, int> perFolder;
        for (const Entry &e : std::as_const(found))
            ++perFolder[QFileInfo(e.identityPath.isEmpty() ? e.path : e.identityPath).absolutePath()];
        for (Entry &e : found) {
            e.lastPlayed = qint64(recent.value(e.systemId + u'/' + e.gameId).toDouble());
            e.userTitle = titles.value(e.systemId + u'/' + e.gameId).toString();
            e.sortName = sortNames.value(e.systemId + u'/' + e.gameId).toString();
            e.resumeImage = resumeImageFor(e.systemId, e.gameId);
            const QString dir = QFileInfo(e.identityPath.isEmpty() ? e.path : e.identityPath).absolutePath();
            const bool ownFolder = perFolder.value(dir) == 1
                                   && QDir(rootClean).relativeFilePath(dir).count(u'/') >= 1;
            if (isInside(dir + u'/', rootClean) || dir == rootClean)
                e.localCover = localCoverFor(e, ownFolder, &e.localCoverNamed);
            const QString custom = Paths::customCoverPath(e.systemId, e.gameId);
            e.customCover = QFileInfo::exists(custom);
            e.cover = coverUrl(e, custom);
            e.officialTitle = CoverFetcher::cachedTitle(e.systemId, e.gameId);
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
            return naturalCompare(sortKey(a), sortKey(b)) < 0;
        });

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
                           && a.userTitle == b.userTitle && a.localCover == b.localCover;
                };
                const bool unchanged = self->m_entries.size() == found.size()
                                       && std::equal(found.cbegin(), found.cend(), self->m_entries.cbegin(), same);
                if (!unchanged) {
                    self->beginResetModel();
                    self->m_entries = std::move(found);
                    self->endResetModel();
                }
                self->m_scanning = false;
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
                    qCInfo(lcLibrary).noquote() << "Libreria:" << self->m_entries.size() << "giochi"
                                                << (unchanged ? "(invariata)" : "") << "- copertine:" << parts.join(QStringLiteral(", "));
                }
                Q_EMIT self->scanningChanged();
                if (unchanged)
                    return;
                Q_EMIT self->countChanged();
                self->requestCovers();
                self->identifyGames(generation);
            },
            Qt::QueuedConnection);
    });
}

void LibraryModel::identifyGames(int generation)
{
    // Fingerprints in the background, then the index on this thread.
    QList<std::tuple<QString, QString, QString>> games; // path, system, name
    for (const Entry &e : std::as_const(m_entries))
        games.append({e.identityPath.isEmpty() ? e.path : e.identityPath, e.systemId, e.gameId});
    QPointer<LibraryModel> self(this);
    auto gen = m_generation;
    background::run([self, gen, generation, games] {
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
            if (!renames.isEmpty()) {
                QJsonObject recent = readRecent();
                for (const auto &r : renames) {
                    const QString from = r.systemId + u'/' + r.from;
                    if (recent.contains(from)) {
                        recent.insert(r.systemId + u'/' + r.to, recent.value(from));
                        recent.remove(from);
                    }
                }
                writeRecent(recent);
                // The user's names (shown and "Sort as") follow the saves.
                for (const QString &file : {titlesFile(), sortNamesFile()}) {
                    QFile in(file);
                    QJsonObject names = in.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(in.readAll()).object()
                                                                     : QJsonObject();
                    in.close();
                    bool moved = false;
                    for (const auto &r : renames) {
                        const QString from = r.systemId + u'/' + r.from;
                        if (names.contains(from)) {
                            names.insert(r.systemId + u'/' + r.to, names.value(from));
                            names.remove(from);
                            moved = true;
                        }
                    }
                    if (moved) {
                        QSaveFile f(file);
                        if (f.open(QIODevice::WriteOnly)) {
                            f.write(QJsonDocument(names).toJson());
                            f.commit();
                        }
                    }
                }
            }
            if (!renames.isEmpty())
                self->applyRenames(renames.size());
        }, Qt::QueuedConnection);
    });
}

void LibraryModel::applyRenames(int count)
{
    // Saves moved to the new names: refresh what the cards show.
    const QJsonObject recent = readRecent();
    const QJsonObject titles = readTitles();
    const QJsonObject sortNames = readSortNames();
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
    Q_EMIT gamesRenamed(count);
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
