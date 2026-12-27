// SPDX-License-Identifier: GPL-3.0-or-later
#include "LibraryScanner.h"
#include "CoverFetcher.h"
#include "DiscGroups.h"
#include "NaturalSort.h"
#include "UserNames.h"

#include "core/DiscImage.h"
#include "core/StateFile.h"
#include "core/SystemCatalog.h"

#include <QCryptographicHash>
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
    return fileUrl(state::picture(Paths::statePath(systemId, title), QStringLiteral("auto")));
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
// Every folder is read once and an image opened only if it may be a cover:
// with a picture beside each of two thousand games, going through all of them
// for each game took half a minute.
class LocalCovers
{
public:
    QString of(const LibraryEntry &e, bool ownFolder, bool *named)
    {
        static const QStringList names = {QStringLiteral("cover"), QStringLiteral("folder"), QStringLiteral("boxart"),
                                          QStringLiteral("front")};
        const QFileInfo game(e.identityPath.isEmpty() || QFileInfo(e.path).suffix() != u"m3u" ? e.path : e.identityPath);
        const Folder &folder = read(game.absolutePath());
        *named = true;
        for (const QString &i : folder.byName.value(game.completeBaseName().toLower()))
            if (readable(i))
                return i;
        *named = false;
        if (!ownFolder)
            return {};
        QString only;
        int count = 0;
        for (const QString &i : folder.images) {
            if (!readable(i))
                continue;
            if (names.contains(QFileInfo(i).completeBaseName().toLower())) {
                *named = true;
                return i;
            }
            only = i;
            ++count;
        }
        return count == 1 ? only : QString();
    }

private:
    struct Folder {
        QStringList images;
        QHash<QString, QStringList> byName; // lower case, without extension
    };
    const Folder &read(const QString &path)
    {
        const auto known = m_folders.constFind(path);
        if (known != m_folders.cend())
            return *known;
        static const QStringList kinds = {QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
                                          QStringLiteral("webp")};
        Folder folder;
        const QDir dir(path);
        for (const QString &name : dir.entryList(QDir::Files, QDir::Name | QDir::IgnoreCase)) {
            const QFileInfo f(name);
            if (!kinds.contains(f.suffix().toLower()))
                continue;
            folder.images << dir.absoluteFilePath(name);
            folder.byName[f.completeBaseName().toLower()] << folder.images.last();
        }
        return *m_folders.insert(path, folder);
    }
    static bool readable(const QString &image) { return QImageReader(image).canRead(); }

    QHash<QString, Folder> m_folders;
};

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

void makeIdsUnique(QVector<LibraryEntry> &found, const QString &root)
{
    // Names are compared as the least careful disk does (Windows: any case).
    auto key = [](const LibraryEntry &e) { return e.systemId + u'/' + e.gameId.toLower(); };
    auto clashing = [&] {
        QHash<QString, QList<int>> byId;
        for (int i = 0; i < found.size(); ++i)
            byId[key(found[i])] << i;
        QList<int> out;
        for (const QList<int> &same : std::as_const(byId))
            if (same.size() > 1)
                out << same;
        std::sort(out.begin(), out.end());
        return out;
    };
    auto foldersOf = [&](const LibraryEntry &e) {
        const QString dir = QDir(root).relativeFilePath(QFileInfo(e.discs.isEmpty() ? e.path : e.discs.first()).absolutePath());
        return dir == u"." ? QStringList() : dir.split(u'/', Qt::SkipEmptyParts);
    };
    // The folder in front: "Final Fantasy VII - disc1"; where that is the same
    // too, the one above it as well, and so on. A copy at the top of the Games
    // folder keeps the plain name.
    QHash<int, int> depth;
    for (;;) {
        bool longer = false;
        for (const int i : clashing()) {
            const QStringList folders = foldersOf(found[i]);
            if (depth.value(i) >= folders.size())
                continue;
            const int n = ++depth[i];
            found[i].gameId = folders.mid(folders.size() - n).join(QStringLiteral(" - ")) + QStringLiteral(" - ") + found[i].title;
            longer = true;
        }
        if (!longer)
            break;
    }
    // Names that are too long for a file, or still the same (one folder with
    // "Game.cso" and "Game.iso", "A - B/C" and "A/B - C"): a short mark made
    // from where the file is, so the same at every scan. The first by path
    // keeps the plain name, unless it is too long.
    auto mark = [&](LibraryEntry &e) {
        const QByteArray where = QDir(root).relativeFilePath(e.path).toUtf8();
        e.gameId = e.title.left(80).trimmed() + QStringLiteral(" - ")
                   + QString::fromLatin1(QCryptographicHash::hash(where, QCryptographicHash::Sha1).toHex().left(10));
    };
    for (LibraryEntry &e : found)
        if (e.gameId != e.title && e.gameId.toUtf8().size() > 180)
            mark(e);
    QHash<QString, int> first;
    for (const int i : clashing()) {
        const auto it = first.constFind(key(found[i]));
        if (it == first.cend() || found[i].path < found[*it].path)
            first.insert(key(found[i]), i);
    }
    for (const int i : clashing())
        if (first.value(key(found[i]), i) != i)
            mark(found[i]);
}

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
    const QString rootClean = QDir::cleanPath(folder);
    makeIdsUnique(found, rootClean);
    finishDiscGroups(found);
    const QJsonObject recent = names::read(names::File::Recent);
    const QJsonObject titles = names::read(names::File::Titles);
    const QJsonObject sortNames = names::read(names::File::SortAs);
    // Games per folder: a folder below the system's own that holds one
    // game is that game's folder (its images are its cover).
    QHash<QString, int> perFolder;
    for (const Entry &e : std::as_const(found))
        ++perFolder[QFileInfo(e.identityPath.isEmpty() ? e.path : e.identityPath).absolutePath()];
    LocalCovers localCovers;
    for (Entry &e : found) {
        e.lastPlayed = qint64(recent.value(e.systemId + u'/' + e.gameId).toDouble());
        e.userTitle = titles.value(e.systemId + u'/' + e.gameId).toString();
        e.sortName = sortNames.value(e.systemId + u'/' + e.gameId).toString();
        e.resumeImage = resumeImageFor(e.systemId, e.gameId);
        const QString dir = QFileInfo(e.identityPath.isEmpty() ? e.path : e.identityPath).absolutePath();
        const bool ownFolder = perFolder.value(dir) == 1
                               && QDir(rootClean).relativeFilePath(dir).count(u'/') >= 1;
        if (isInside(dir + u'/', rootClean) || dir == rootClean)
            e.localCover = localCovers.of(e, ownFolder, &e.localCoverNamed);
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
