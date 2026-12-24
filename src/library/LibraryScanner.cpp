// SPDX-License-Identifier: GPL-3.0-or-later
#include "LibraryScanner.h"
#include "CoverFetcher.h"
#include "DiscGroups.h"
#include "NaturalSort.h"
#include "UserNames.h"

#include "core/DiscImage.h"
#include "core/SystemCatalog.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QRegularExpression>
#include <QUrl>

#include <algorithm>

namespace emuji {

bool isInside(const QString &path, const QString &dir)
{
    return path.startsWith(dir + u'/', Qt::CaseInsensitive);
}

QString fileUrl(const QString &path)
{
    return path.isEmpty() ? QString() : QUrl::fromLocalFile(path).toString();
}

QString resumeImageFor(const QString &systemId, const QString &title)
{
    // Do not create folders just to look: check the path directly.
    const QString png = Paths::statePath(systemId, title) + QStringLiteral("/auto.png");
    return QFileInfo::exists(png) ? QUrl::fromLocalFile(png).toString() : QString();
}

QString coverUrl(const LibraryEntry &e, const QString &custom)
{
    if (QFileInfo::exists(custom))
        return fileUrl(custom);
    if (!e.localCover.isEmpty() && e.localCoverNamed)
        return fileUrl(e.localCover);
    if (const QString box = CoverFetcher::cachedCover(e.systemId, e.gameId); !box.isEmpty())
        return fileUrl(box);
    return fileUrl(e.localCover);
}

namespace {

// A cover the user put beside the game. Named for it: an image with the
// game's own name ("Ys VIII.jpg" by "Ys VIII.iso") or, in a folder that holds
// this game only, "cover" / "folder" / "boxart" / "front": it wins over the
// downloaded box. Merely there: the only image in the game's own folder
// (often whatever came in the archive with the game): used only when no box
// was downloaded. Only images Qt can actually read count.
QString localCoverFor(const LibraryEntry &e, bool ownFolder, bool *named)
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

// Still being copied in by the importer: inside a folder ending in
// .emuji-part that carries Emuji's mark, or the note of an import of
// 0.35.12-0.35.16 cut short (names only Emuji writes). A folder of the
// user's with that ending and neither is listed as usual.
bool stillImporting(const QString &path)
{
    if (!path.contains(u".emuji-part"))
        return false;
    const QStringList parts = path.split(u'/');
    for (qsizetype i = 0; i + 1 < parts.size(); ++i) {
        const QString dir = parts.mid(0, i + 1).join(u'/');
        if (parts[i].endsWith(u".emuji-part")
            && (QFileInfo::exists(dir + QStringLiteral("/.emuji-temporary"))
                || QFileInfo::exists(dir + QStringLiteral("/.emuji-moving"))))
            return true;
    }
    return false;
}

// The title of a PS3 or PS Vita game, safe as a file name; may be empty.
QString folderGameTitle(const SystemDef &sys, const QFileInfo &fi)
{
    const QString ext = fi.suffix().toLower();
    const QString sfo = sys.id == u"ps3" ? disc::ps3Sfo(fi.filePath()) : disc::vitaSfo(fi.filePath());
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
    return t;
}

} // namespace

std::optional<QVector<LibraryEntry>> scanLibrary(const QString &folder, const QStringList &skip,
                                                 const std::function<bool()> &cancelled)
{
    using Entry = LibraryEntry;
    QVector<Entry> found;
    QStringList skipClean;
    for (const QString &s : skip)
        skipClean << QDir::cleanPath(s) + u'/';

    if (!folder.isEmpty()) {
        QDirIterator it(folder, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            if (cancelled())
                return std::nullopt;
            const QString path = it.next();
            if (std::any_of(skipClean.begin(), skipClean.end(),
                            [&](const QString &s) { return path.startsWith(s); }))
                continue;
            if (stillImporting(path))
                continue;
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
                if (const QString t = folderGameTitle(*sys, fi); !t.isEmpty())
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
    const QJsonObject recent = names::read(names::File::Recent);
    const QJsonObject titles = names::read(names::File::Titles);
    const QJsonObject sortNames = names::read(names::File::SortAs);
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
    return found;
}

} // namespace emuji
