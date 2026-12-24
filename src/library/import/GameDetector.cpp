// SPDX-License-Identifier: GPL-3.0-or-later
#include "GameDetector.h"

#include "core/DiscImage.h"
#include "core/SystemCatalog.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <algorithm>

// Unit is filled positionally, its newer fields left to their defaults.
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"

namespace emuji::importer {

namespace {

// A file named in a .cue / .m3u, found case-insensitively beside it (cue
// sheets written on Windows often differ in case from the files). Only in
// its folder or below: a downloaded cue naming "../../x" or "/home/..."
// would otherwise have that file moved into the library.
QString besides(const QString &listFile, const QString &name)
{
    const QDir dir = QFileInfo(listFile).absoluteDir();
    const QString root = QDir::cleanPath(dir.absolutePath()) + u'/';
    const QString direct = QDir::cleanPath(dir.absoluteFilePath(name));
    if (QDir::isAbsolutePath(name) || !direct.startsWith(root))
        return {};
    if (QFileInfo(direct).isFile())
        return direct;
    const QString wanted = QFileInfo(name).fileName();
    for (const QString &f : dir.entryList(QDir::Files))
        if (f.compare(wanted, Qt::CaseInsensitive) == 0)
            return dir.absoluteFilePath(f);
    return {};
}

QStringList m3uEntries(const QString &m3u)
{
    QFile f(m3u);
    QStringList out;
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text) || f.size() > (1 << 20))
        return out;
    while (!f.atEnd()) {
        const QString line = QString::fromUtf8(f.readLine()).trimmed().section(u'|', 0, 0);
        if (!line.isEmpty() && !line.startsWith(u'#'))
            if (const QString p = besides(m3u, line); !p.isEmpty())
                out << p;
    }
    return out;
}

// A raw CD image: 2352-byte sectors starting with the sync pattern. Returns
// the cue track type ("MODE2/2352"), or empty if it isn't one; a .bin of
// 2048-byte sectors is a plain data image ("MODE1/2048").
QString binTrackType(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray head = f.read(16);
    static const QByteArray sync = QByteArray::fromHex("00FFFFFFFFFFFFFFFFFFFF00");
    if (head.size() == 16 && head.startsWith(sync) && f.size() % 2352 == 0)
        return head.at(15) == 1 ? QStringLiteral("MODE1/2352") : QStringLiteral("MODE2/2352");
    if (f.size() > 0 && f.size() % 2048 == 0)
        return QStringLiteral("MODE1/2048");
    return {};
}

QString gameTitle(const QString &base)
{
    static const QRegularExpression disc(QStringLiteral(R"(\s*\((?:Disc|Disco|CD)\s*\d+\)\s*)"),
                                         QRegularExpression::CaseInsensitiveOption);
    QString t = base;
    t.remove(disc);
    int track = 0;
    t = withoutTrack(t, &track).trimmed();
    return t.isEmpty() ? base : t;
}

// Folders an import must never move whole, even if a game file sits
// directly in them: the user's home and its standard folders, and anything
// above them.
bool protectedFolder(const QString &dir)
{
    const QString clean = QDir::cleanPath(QFileInfo(dir).absoluteFilePath());
    if (clean.count(u'/') < 3) // "/", "/home", "/home/user"
        return true;
    for (auto loc : {QStandardPaths::HomeLocation, QStandardPaths::DownloadLocation, QStandardPaths::DesktopLocation,
                     QStandardPaths::DocumentsLocation, QStandardPaths::MusicLocation, QStandardPaths::MoviesLocation,
                     QStandardPaths::PicturesLocation})
        for (const QString &p : QStandardPaths::standardLocations(loc))
            if (QDir::cleanPath(p) == clean || QDir::cleanPath(p).startsWith(clean + u'/'))
                return true;
    return false;
}

// The folder of a PS3 or PS Vita game a file stands for, or empty:
// PS3_DISC.SFB (its folder), PS3_GAME/PARAM.SFO (the folder above), a Vita
// eboot.bin with sce_sys/param.sfo (its folder).
QString folderGameRoot(const QString &f, QString *title)
{
    const QFileInfo fi(f);
    QString root, sfo;
    if (fi.fileName().compare(u"PS3_DISC.SFB", Qt::CaseInsensitive) == 0) {
        root = fi.absolutePath();
        sfo = disc::ps3Sfo(f);
    } else if (fi.fileName().compare(u"PARAM.SFO", Qt::CaseInsensitive) == 0
               && fi.dir().dirName().compare(u"PS3_GAME", Qt::CaseInsensitive) == 0) {
        QDir up = fi.absoluteDir();
        up.cdUp();
        root = up.absolutePath();
        sfo = f;
    } else if (fi.fileName().compare(u"eboot.bin", Qt::CaseInsensitive) == 0 && !disc::vitaSfo(f).isEmpty()) {
        root = fi.absolutePath();
        sfo = disc::vitaSfo(f);
    }
    if (root.isEmpty())
        return {};
    if (title) {
        *title = sfo.isEmpty() ? QString() : disc::sfoText(sfo, "TITLE");
        if (title->isEmpty())
            *title = QDir(root).dirName();
    }
    return QDir::cleanPath(root);
}

QString cueFor(const QStringList &bins, QString *firstType)
{
    QString text;
    for (int i = 0; i < bins.size(); ++i) {
        const QString name = QFileInfo(bins[i]).fileName();
        text += QStringLiteral("FILE \"%1\" BINARY\n").arg(name);
        if (i == 0) {
            text += QStringLiteral("  TRACK 01 %1\n    INDEX 01 00:00:00\n").arg(*firstType);
        } else {
            // Redump's layout: two seconds of pregap at the start of each audio file.
            text += QStringLiteral("  TRACK %1 AUDIO\n    INDEX 00 00:00:00\n    INDEX 01 00:02:00\n")
                        .arg(i + 1, 2, 10, QLatin1Char('0'));
        }
    }
    return text;
}

} // namespace

QStringList filesBelow(const QString &dir)
{
    QStringList out;
    QDirIterator it(dir, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
    while (it.hasNext())
        out << QDir::cleanPath(it.next());
    out.sort();
    return out;
}

QStringList cueFiles(const QString &cue)
{
    QFile f(cue);
    QStringList out;
    if (!f.open(QIODevice::ReadOnly) || f.size() > (1 << 20))
        return out;
    static const QRegularExpression fileRe(QStringLiteral(R"re(^\s*FILE\s+"?([^"]+?)"?\s+\S+\s*$)re"),
                                           QRegularExpression::CaseInsensitiveOption);
    for (const QByteArray &line : f.readAll().split('\n')) {
        const auto m = fileRe.match(QString::fromUtf8(line).trimmed());
        if (m.hasMatch())
            if (const QString p = besides(cue, m.captured(1)); !p.isEmpty())
                out << p;
    }
    return out;
}

// "Game (Disc 1) (Track 02)" -> "Game (Disc 1)"; track number in *track.
QString withoutTrack(const QString &base, int *track)
{
    static const QRegularExpression re(QStringLiteral(R"(^(.*?)\s*\(Track\s*(\d+)\)$)"),
                                       QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(base);
    if (!m.hasMatch()) {
        *track = 0;
        return base;
    }
    *track = m.captured(2).toInt();
    return m.captured(1);
}

QString safeName(QString name)
{
    static const QRegularExpression bad(QStringLiteral(R"([/\\:*?"<>|])"));
    name.replace(bad, QStringLiteral(" "));
    name = name.simplified();
    return name.isEmpty() ? QStringLiteral("Game") : name;
}

QList<Unit> unitsOf(const QStringList &files, bool fromArchive)
{
    QList<Unit> units;
    QSet<QString> taken;
    auto lower = [](const QString &p) { return QFileInfo(p).suffix().toLower(); };

    // PS3 and PS Vita games: whole folders. The file that stands for the
    // game (PS3_DISC.SFB first, as it is above PS3_GAME/PARAM.SFO).
    QStringList ordered = files;
    std::sort(ordered.begin(), ordered.end(), [](const QString &a, const QString &b) { return a.count(u'/') < b.count(u'/'); });
    QStringList roots;
    for (const QString &f : std::as_const(ordered)) {
        QString title;
        const QString root = folderGameRoot(f, &title);
        if (root.isEmpty()
            || std::any_of(roots.begin(), roots.end(), [&](const QString &r) { return root == r || root.startsWith(r + u'/'); }))
            continue;
        if (protectedFolder(root)) {
            // Not moved, and not taken apart either: reported, left alone.
            Unit u{f, {f}, {}, {}, title, fromArchive};
            u.refused = true;
            taken.insert(f);
            units << u;
            continue;
        }
        roots << root;
        Unit u{f, filesBelow(root), {}, {}, title, fromArchive, root};
        for (const QString &x : std::as_const(u.files))
            taken.insert(x);
        units << u;
    }
    // Lists first: what they name belongs to them.
    for (const QString &f : files)
        if (lower(f) == u"m3u" && !taken.contains(f)) {
            Unit u{f, {f}, {}, {}, gameTitle(QFileInfo(f).completeBaseName()), fromArchive};
            for (const QString &e : m3uEntries(f)) {
                u.files << e;
                if (QFileInfo(e).suffix().compare(u"cue", Qt::CaseInsensitive) == 0)
                    u.files << cueFiles(e);
            }
            u.files.removeDuplicates();
            for (const QString &x : std::as_const(u.files))
                taken.insert(x);
            units << u;
        }
    for (const QString &f : files) {
        if (taken.contains(f))
            continue;
        const QString ext = lower(f);
        if (ext == u"cue") {
            Unit u{f, {f}, {}, {}, gameTitle(QFileInfo(f).completeBaseName()), fromArchive};
            u.files << cueFiles(f);
            for (const QString &x : std::as_const(u.files))
                taken.insert(x);
            units << u;
        } else if (ext == u"ccd") {
            Unit u{f, {f}, {}, {}, gameTitle(QFileInfo(f).completeBaseName()), fromArchive};
            const QString base = QFileInfo(f).absolutePath() + u'/' + QFileInfo(f).completeBaseName();
            for (const char *x : {".img", ".sub"})
                if (QFileInfo::exists(base + QLatin1String(x)))
                    u.files << base + QLatin1String(x);
            for (const QString &x : std::as_const(u.files))
                taken.insert(x);
            units << u;
        }
    }
    // PSP games in a folder: EBOOT.PBP and what sits beside it.
    for (const QString &f : files) {
        if (taken.contains(f) || QFileInfo(f).fileName().compare(u"EBOOT.PBP", Qt::CaseInsensitive) != 0)
            continue;
        const QDir dir = QFileInfo(f).absoluteDir();
        Unit u{f, {f}, {}, {}, dir.dirName(), fromArchive};
        // The PBP's own folder (NPUZ00001/...): what sits beside it goes with
        // it, other games and archives excepted. In a folder like Downloads
        // only the PBP and the files a PSP game keeps beside it go.
        static const QStringList companions{QStringLiteral("DOCUMENT.DAT"), QStringLiteral("KEYS.BIN"),
                                            QStringLiteral("PARAM.SFO"), QStringLiteral("ICON0.PNG"),
                                            QStringLiteral("ICON1.PMF"), QStringLiteral("PIC0.PNG"),
                                            QStringLiteral("PIC1.PNG"), QStringLiteral("SND0.AT3")};
        const bool shared = protectedFolder(dir.absolutePath());
        if (shared) {
            const QString title = disc::pbpTitle(f);
            u.title = title.isEmpty() ? QStringLiteral("PSP game") : title;
        }
        static const QStringList notCompanions{QStringLiteral("zip"), QStringLiteral("7z"), QStringLiteral("rar"),
                                               QStringLiteral("bin"), QStringLiteral("img"), QStringLiteral("cue"),
                                               QStringLiteral("pup"), QStringLiteral("sbi")};
        for (const QString &x : dir.entryList(QDir::Files)) {
            const QString path = dir.absoluteFilePath(x);
            if (path == f || taken.contains(path))
                continue;
            if (shared ? !companions.contains(x, Qt::CaseInsensitive)
                       : (notCompanions.contains(QFileInfo(x).suffix().toLower())
                          || SystemCatalog::instance().forFile(path) != nullptr))
                continue;
            u.files << path;
        }
        for (const QString &x : std::as_const(u.files))
            taken.insert(x);
        units << u;
    }
    // .bin without a cue: grouped by disc ("(Track 02)" goes with its disc),
    // and a cue written for them.
    QMap<QString, QMap<int, QString>> discs;
    for (const QString &f : files) {
        if (taken.contains(f) || lower(f) != u"bin")
            continue;
        int track = 0;
        const QString key = QFileInfo(f).absolutePath() + u'/' + withoutTrack(QFileInfo(f).completeBaseName(), &track);
        discs[key][track] = f;
    }
    for (auto it = discs.begin(); it != discs.end(); ++it) {
        QStringList bins;
        for (const QString &b : it.value())
            bins << b;
        QString type = binTrackType(bins.first());
        if (type.isEmpty())
            continue; // not a disc image: left to the rest
        // A cue sheet can't name a file with a double quote in it.
        if (std::any_of(bins.begin(), bins.end(), [](const QString &b) { return QFileInfo(b).fileName().contains(u'"'); }))
            continue;
        Unit u;
        u.files = bins;
        u.cueName = QFileInfo(it.key()).fileName() + QStringLiteral(".cue");
        u.cueText = cueFor(bins, &type);
        u.title = gameTitle(QFileInfo(it.key()).fileName());
        u.fromArchive = fromArchive;
        for (const QString &x : std::as_const(bins))
            taken.insert(x);
        units << u;
    }
    // LibCrypt data (.sbi, PAL PlayStation discs) travels with its disc:
    // same folder, same name as the cue, chd, pbp or ccd.
    for (const QString &f : files) {
        if (taken.contains(f) || lower(f) != u"sbi")
            continue;
        const QFileInfo sbi(f);
        for (Unit &u : units) {
            QStringList names = u.files;
            names << u.main;
            bool match = false;
            for (const QString &n : std::as_const(names)) {
                const QFileInfo d(n);
                match = match || (d.absolutePath() == sbi.absolutePath()
                                  && d.completeBaseName().compare(sbi.completeBaseName(), Qt::CaseInsensitive) == 0
                                  && d.suffix().compare(u"sbi", Qt::CaseInsensitive) != 0);
            }
            if (!u.cueName.isEmpty())
                match = match || QFileInfo(u.cueName).completeBaseName().compare(sbi.completeBaseName(), Qt::CaseInsensitive) == 0;
            if (match) {
                u.files << f;
                taken.insert(f);
                break;
            }
        }
    }
    // Everything else, one file a game.
    for (const QString &f : files)
        if (!taken.contains(f))
            units << Unit{f, {f}, {}, {}, gameTitle(QFileInfo(f).completeBaseName()), fromArchive};
    return units;
}

// The system of a unit, from its content. A generated cue is written in a
// temporary folder, naming the files where they are, to be looked at.
const SystemDef *systemOf(const Unit &u)
{
    if (u.refused)
        return nullptr;
    // A cue sheet or playlist whose files aren't there is no game.
    const QString ext = QFileInfo(u.main).suffix().toLower();
    if ((ext == u"cue" || ext == u"m3u") && u.files.size() < 2)
        return nullptr;
    if (u.cueText.isEmpty())
        return SystemCatalog::instance().forFile(u.main);
    QTemporaryDir tmp;
    if (!tmp.isValid())
        return nullptr;
    QString text = u.cueText;
    for (const QString &b : u.files)
        text.replace(u'"' + QFileInfo(b).fileName() + u'"', u'"' + b + u'"');
    const QString cue = tmp.filePath(u.cueName);
    QFile f(cue);
    if (!f.open(QIODevice::WriteOnly) || f.write(text.toUtf8()) < 0)
        return nullptr;
    f.close();
    // Only a disc recognised for what it is: the library's fallback (an
    // unknown .cue is a PlayStation disc) is for cue sheets the user has;
    // this one is ours, and any .bin of the right size would pass.
    if (const QString id = disc::detectSystem(cue); !id.isEmpty()) {
        const SystemDef *sys = SystemCatalog::instance().byId(id);
        return sys && sys->extensions.contains(QStringLiteral("cue")) ? sys : nullptr;
    }
    // Early PlayStation discs have no SYSTEM.CNF (they boot PSX.EXE), but
    // every one says "PLAYSTATION" in its volume descriptor (sector 16).
    QFile bin(u.files.first());
    const QString type = binTrackType(u.files.first());
    const qint64 sector = type.endsWith(u"2048") ? 2048 : 2352;
    const qint64 data = type == u"MODE1/2048" ? 0 : type == u"MODE1/2352" ? 16 : 24;
    if (bin.open(QIODevice::ReadOnly) && bin.seek(16 * sector + data)) {
        const QByteArray pvd = bin.read(40);
        if (pvd.mid(1, 5) == "CD001" && pvd.mid(8, 11) == "PLAYSTATION")
            return SystemCatalog::instance().byId(QStringLiteral("psx"));
    }
    return nullptr;
}

// Files beside a game that nobody needs reported ("readme.txt" in an archive).
bool isClutter(const QString &path)
{
    static const QStringList clutter = {QStringLiteral("txt"), QStringLiteral("nfo"), QStringLiteral("url"), QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("png"),
                                        QStringLiteral("htm"), QStringLiteral("html"), QStringLiteral("pdf"), QStringLiteral("md"), QStringLiteral("sfv"), QStringLiteral("md5"),
                                        QStringLiteral("dat"), QStringLiteral("ini"), QStringLiteral("db")};
    return clutter.contains(QFileInfo(path).suffix().toLower());
}

} // namespace emuji::importer
