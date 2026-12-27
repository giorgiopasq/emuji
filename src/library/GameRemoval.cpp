// SPDX-License-Identifier: GPL-3.0-or-later
#include "GameRemoval.h"
#include "DiscGroups.h"
#include "LibraryScanner.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>

namespace emuji {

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

// For games that are folders: what in there is the game itself, whatever its
// files are called. Empty for games that are files.
QStringList gameFolders(const LibraryEntry &e)
{
    const QFileInfo fi(e.path);
    QDir dir = fi.absoluteDir();
    auto isDir = [&dir](const char *name) { return dir.dirName().compare(QLatin1String(name), Qt::CaseInsensitive) == 0; };
    if (fi.completeBaseName().compare(u"EBOOT", Qt::CaseInsensitive) == 0 && fi.suffix().compare(u"PBP", Qt::CaseInsensitive) == 0)
        return {dir.absolutePath()}; // PSP, PS1 for PSP
    if (e.systemId == u"psvita") {
        if (isDir("sce_sys"))
            dir.cdUp();
        return QFileInfo::exists(dir.filePath(QStringLiteral("sce_sys"))) ? QStringList{dir.absolutePath()} : QStringList();
    }
    if (e.systemId != u"ps3" || fi.suffix().compare(u"iso", Qt::CaseInsensitive) == 0 || fi.suffix().compare(u"pkg", Qt::CaseInsensitive) == 0)
        return {};
    if (isDir("USRDIR"))
        dir.cdUp();
    const bool disc = isDir("PS3_GAME") || !QFileInfo::exists(dir.filePath(QStringLiteral("PARAM.SFO")));
    if (!disc)
        return {dir.absolutePath()}; // from the hard disk (NPEB...)
    if (isDir("PS3_GAME"))
        dir.cdUp();
    QStringList out;
    for (const QFileInfo &in : dir.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot))
        if (in.fileName().startsWith(u"PS3_", Qt::CaseInsensitive) || in.suffix().compare(u"SFB", Qt::CaseInsensitive) == 0)
            out << in.absoluteFilePath();
    return out;
}

// Left by the system in any folder.
bool isLitter(const QString &name)
{
    static const QStringList known{QStringLiteral("thumbs.db"), QStringLiteral("desktop.ini"), QStringLiteral(".ds_store"),
                                   QStringLiteral(".directory")};
    return known.contains(name.toLower());
}

// Everything in `dir` that is not in `own` (files, and folders whole).
void strangers(const QString &dir, const QStringList &own, QStringList &out)
{
    for (const QFileInfo &fi : QDir(dir).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name)) {
        const QString path = QDir::cleanPath(fi.absoluteFilePath());
        if (own.contains(path) || isLitter(fi.fileName()))
            continue;
        if (fi.isDir() && !fi.isSymLink())
            strangers(path, own, out);
        else
            out << path;
    }
}

} // namespace

RemovalPlan planRemoval(const LibraryEntry &e, const QVector<LibraryEntry> &library, const QString &root, bool withExtras)
{
    RemovalPlan plan;
    // The game's files: the file itself, or the discs of a multi-disc game
    // (and the playlist, when it is the user's), with the tracks of each cue.
    QStringList discs;
    const QString clean = QDir::cleanPath(e.path);
    if (QFileInfo(clean).suffix().compare(u"m3u", Qt::CaseInsensitive) == 0) {
        discs = readPlaylist(clean);
        if (isInside(clean, root))
            discs << clean;
        else
            plan.emujiPlaylist = clean;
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
        if (!isInside(f, root)) {
            plan.outside = true;
            return plan;
        }

    // Every other game's files, so that a folder shared with them stays.
    QStringList others;
    for (const LibraryEntry &o : std::as_const(library)) {
        if (o.path == e.path)
            continue;
        others << QDir::cleanPath(o.path);
        if (!o.identityPath.isEmpty())
            others << QDir::cleanPath(o.identityPath);
        if (QFileInfo(o.path).suffix().compare(u"m3u", Qt::CaseInsensitive) == 0)
            others << readPlaylist(o.path);
    }
    for (const QString &o : QStringList(others)) // and the tracks of their discs
        if (o.endsWith(u".cue", Qt::CaseInsensitive) || o.endsWith(u".ccd", Qt::CaseInsensitive))
            others << cueTracks(o);
    auto holdsOthers = [&others](const QString &dir) {
        return std::any_of(others.cbegin(), others.cend(), [&dir](const QString &o) { return isInside(o, dir); });
    };

    // The game's own files: those above, the parts of a disc image of the same
    // name beside each, its cover, its folders. Never a disc that another
    // playlist lists too, nor anything else of the same name: a manual, notes,
    // the save of another emulator are the user's.
    static const QStringList parts{QStringLiteral("cue"), QStringLiteral("ccd"), QStringLiteral("img"), QStringLiteral("sub"),
                                   QStringLiteral("sbi"), QStringLiteral("mds"), QStringLiteral("mdf"), QStringLiteral("toc"),
                                   QStringLiteral("bin")};
    QStringList own;
    for (const QString &f : std::as_const(files)) {
        own << f;
        const QFileInfo fi(f);
        for (const QFileInfo &sib : fi.absoluteDir().entryInfoList(QDir::Files | QDir::Hidden))
            if (parts.contains(sib.suffix().toLower()) && sib.completeBaseName().compare(fi.completeBaseName(), Qt::CaseInsensitive) == 0)
                own << QDir::cleanPath(sib.absoluteFilePath());
    }
    if (!e.localCover.isEmpty())
        own << QDir::cleanPath(e.localCover);
    for (const QString &folder : gameFolders(e))
        if (isInside(folder, root) && !holdsOthers(folder) && QDir(root).relativeFilePath(folder).contains(u'/'))
            own << QDir::cleanPath(folder);
    own.removeDuplicates();
    own.erase(std::remove_if(own.begin(), own.end(), [&](const QString &o) { return others.contains(o) || !isInside(o, root); }),
              own.end());

    // For each disc, the highest folder (below the system's own folder,
    // "Games/PlayStation") that holds this game only: a PS3 game, a cue
    // with its tracks, a folder the importer made. It goes whole if there is
    // nothing else in it; otherwise only what is the game's.
    QStringList &targets = plan.targets;
    for (const QString &d : std::as_const(discs)) {
        const QStringList parts = QDir(root).relativeFilePath(QFileInfo(d).absolutePath()).split(u'/');
        for (int k = 2; k <= parts.size(); ++k) {
            const QString dir = root + u'/' + parts.mid(0, k).join(u'/');
            if (holdsOthers(dir))
                continue;
            QStringList found;
            strangers(dir, own, found);
            if (found.isEmpty() || withExtras)
                targets << dir;
            plan.extras << found;
            break;
        }
    }
    plan.extras.removeDuplicates();
    for (const QString &f : std::as_const(own))
        if (std::none_of(targets.cbegin(), targets.cend(), [&f](const QString &t) { return f == t || isInside(f, t); }))
            targets << f;
    targets.removeDuplicates();
    targets.erase(std::remove_if(targets.begin(), targets.end(),
                                 [&targets](const QString &t) {
                                     return std::any_of(targets.cbegin(), targets.cend(),
                                                        [&t](const QString &o) { return isInside(t, o); });
                                 }),
                  targets.end());
    return plan;
}

} // namespace emuji
