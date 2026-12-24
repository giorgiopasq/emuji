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

} // namespace

RemovalPlan planRemoval(const LibraryEntry &e, const QVector<LibraryEntry> &library, const QString &root)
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
    auto holdsOthers = [&others](const QString &dir) {
        return std::any_of(others.cbegin(), others.cend(), [&dir](const QString &o) { return isInside(o, dir); });
    };

    // For each disc, the highest folder (below the system's own folder,
    // "Games/PlayStation") that holds this game only: a PS3 game, a cue
    // with its tracks, a folder the importer made. A file loose in the
    // system's folder goes alone, with the files of the same name beside it
    // (its .sbi, its .cue).
    QStringList &targets = plan.targets;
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
    return plan;
}

} // namespace emuji
