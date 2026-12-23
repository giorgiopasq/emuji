// SPDX-License-Identifier: GPL-3.0-or-later
#include "GameImporter.h"
#include "core/Background.h"
#include "core/Platform.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMap>
#include <QLoggingCategory>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QSaveFile>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QVariantMap>

#include <archive.h>
#include <archive_entry.h>

#include <algorithm>
#include <thread>

#include "core/DiscImage.h"
#include "core/SystemCatalog.h"

// Unit is filled positionally, its newer fields left to their defaults.
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"

Q_LOGGING_CATEGORY(lcImport, "emuji.import", QtInfoMsg)

namespace emuji {

namespace {

constexpr qint64 kMaxUnpacked = qint64(64) << 30; // nothing a game needs is larger (a PS3 Blu-ray is 50 GB)
constexpr int kMaxEntries = 100000;                // a PS3 game has some thousands of files
// Games compress a few times at most; a zip bomb by thousands. Past 4 GB,
// more than 20 times the archive's size is not a game.
constexpr qint64 kRatioFrom = qint64(4) << 30;
constexpr qint64 kMaxRatio = 20;

bool isArchive(const QString &path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    return ext == u"zip" || ext == u"7z" || ext == u"rar";
}

// Unpacks `archive` below `dir`. Paths that would leave `dir`, links and
// devices are skipped.
bool unpack(const QString &archivePath, const QString &dir, QString *error)
{
    struct archive *a = archive_read_new();
    archive_read_support_filter_all(a);
    archive_read_support_format_all(a);
    if (archive_read_open_filename(a, QFile::encodeName(archivePath).constData(), 1 << 16) != ARCHIVE_OK) {
        *error = QString::fromUtf8(archive_error_string(a));
        archive_read_free(a);
        return false;
    }
    const QString root = QDir::cleanPath(QDir(dir).absolutePath()) + u'/';
    const qint64 archiveSize = QFileInfo(archivePath).size();
    // Never fill the disk: 1 GB stays free. With less than that already,
    // nothing is unpacked; only when the system can't tell how much is free
    // (room < 0) does it go by the write errors alone.
    const QStorageInfo disk(dir);
    const qint64 avail = disk.isValid() && disk.isReady() ? disk.bytesAvailable() : -1;
    const qint64 room = avail < 0 ? -1 : std::max<qint64>(0, avail - (qint64(1) << 30));
    qint64 total = 0;
    int entries = 0;
    bool ok = true;
    struct archive_entry *entry = nullptr;
    QByteArray buffer(1 << 20, Qt::Uninitialized);
    while (ok) {
        const int r = archive_read_next_header(a, &entry);
        if (r == ARCHIVE_EOF)
            break;
        if (r < ARCHIVE_WARN) {
            *error = QString::fromUtf8(archive_error_string(a));
            ok = false;
            break;
        }
        if (++entries > kMaxEntries) {
            *error = QStringLiteral("archive with too many files");
            ok = false;
            break;
        }
        const QString name = QString::fromUtf8(archive_entry_pathname_utf8(entry) ? archive_entry_pathname_utf8(entry)
                                                                                    : archive_entry_pathname(entry));
        const QString target = QDir::cleanPath(QDir(dir).absoluteFilePath(name));
        if (name.isEmpty() || QDir::isAbsolutePath(name) || !(target + u'/').startsWith(root)
            || archive_entry_filetype(entry) != AE_IFREG) {
            archive_read_data_skip(a);
            continue;
        }
        QDir().mkpath(QFileInfo(target).absolutePath());
        QFile out(target);
        if (!out.open(QIODevice::WriteOnly)) {
            *error = out.errorString();
            ok = false;
            break;
        }
        for (;;) {
            const la_ssize_t n = archive_read_data(a, buffer.data(), size_t(buffer.size()));
            if (n == 0)
                break;
            if (n < 0) {
                *error = QString::fromUtf8(archive_error_string(a));
                ok = false;
                break;
            }
            total += n;
            if (total > kMaxUnpacked || (total > kRatioFrom && total > archiveSize * kMaxRatio)) {
                *error = QStringLiteral("archive too large");
                ok = false;
                break;
            }
            if (room >= 0 && total > room) {
                *error = QStringLiteral("not enough free disk space");
                ok = false;
                break;
            }
            if (out.write(buffer.constData(), n) != n) {
                *error = out.errorString();
                ok = false;
                break;
            }
        }
    }
    archive_read_free(a);
    return ok;
}

QStringList filesBelow(const QString &dir)
{
    QStringList out;
    QDirIterator it(dir, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
    while (it.hasNext())
        out << QDir::cleanPath(it.next());
    out.sort();
    return out;
}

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

QString safeName(QString name)
{
    static const QRegularExpression bad(QStringLiteral(R"([/\\:*?"<>|])"));
    name.replace(bad, QStringLiteral(" "));
    name = name.simplified();
    return name.isEmpty() ? QStringLiteral("Game") : name;
}

// One game to place: its main file (what the library opens) and every file
// it needs. `cue` holds a cue sheet Emuji writes for .bin files that came
// without one.
struct Unit {
    QString main;
    QStringList files;
    QString cueName;   // generated cue: its file name
    QString cueText;   // ... and contents (FILE names relative)
    QString title;
    bool fromArchive = false;
    QString folder;    // PS3 / PS Vita: the game's folder, moved whole
    bool refused = false; // a game folder we won't move (the home folder...)
};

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

// What is still being copied into the library is gathered in a folder
// <name>.emuji-part, which the library doesn't list; the game takes its real
// name only once complete (a rename, instant), so a copy cut short - Emuji
// closed, the power gone - never looks like a game already added.
// A folder is Emuji's by its mark, kMark inside it, never by its name: one
// of the user's that happens to end in .emuji-part is never listed as
// Emuji's, emptied or removed. What is being copied sits in its "data"
// subfolder, beside the mark.
const QString kPart = QStringLiteral(".emuji-part");
const QString kMark = QStringLiteral(".emuji-temporary");
// In a part folder: everything was gathered and is being moved into a game
// folder already there (see finishFolder).
const QString kMoving = QStringLiteral(".emuji-moving");

bool isOurs(const QString &dir)
{
    return QFileInfo(dir).isDir() && QFileInfo(QDir(dir).filePath(kMark)).isFile();
}

QString payload(const QString &part)
{
    return QDir(part).filePath(QStringLiteral("data"));
}

bool writeChecked(const QString &path, const QByteArray &bytes)
{
    QFile f(path);
    bool ok = f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(bytes) == bytes.size();
    ok = f.flush() && ok;
    f.close();
    return ok && f.error() == QFileDevice::NoError;
}

// Gone in an order that leaves the mark last: cut short, what is left is
// still known as Emuji's.
void dropPart(const QString &part)
{
    if (!isOurs(part))
        return;
    QDir(payload(part)).removeRecursively();
    for (const QString &name : QDir(part).entryList(QDir::Files | QDir::Hidden))
        if (name != kMark)
            QFile::remove(QDir(part).filePath(name));
    QFile::remove(QDir(part).filePath(kMark));
    QDir().rmdir(part);
}

// Byte for byte: a size alone doesn't say two files are the same.
bool sameContent(const QString &a, const QString &b)
{
    QFile fa(a), fb(b);
    if (!QFileInfo(a).isFile() || !QFileInfo(b).isFile() || fa.size() != fb.size() || !fa.open(QIODevice::ReadOnly)
        || !fb.open(QIODevice::ReadOnly))
        return false;
    while (!fa.atEnd()) {
        const QByteArray x = fa.read(1 << 20), y = fb.read(1 << 20);
        if (x.isEmpty() || x != y)
            return false;
    }
    return fb.atEnd();
}

// Part folders of Emuji 0.35.12 to 0.35.16 had no mark and kept the files
// at their top. The one kind that can be told from a folder of the user's
// is one with the note (a name only Emuji writes) beside a game folder of
// the same name: it is given the mark and today's layout, then finished
// like any other. One without the note can't be told apart: left alone.
// Cut short halfway (some files already in data/), it goes on from there
// the next time; the mark comes last, once nothing is left at the top -
// before that, Emuji's clean-up would throw away what is still there.
bool adoptLegacyPart(const QString &part)
{
    const QDir p(part);
    if (!QFileInfo(p.filePath(kMoving)).isFile() || !QFileInfo(part.chopped(kPart.size())).isDir())
        return false;
    if (!QDir().mkpath(payload(part)))
        return false;
    for (const QString &name : p.entryList(QDir::Files | QDir::Hidden)) {
        if (name == kMoving)
            continue;
        const QString to = QDir(payload(part)).filePath(name);
        // Already moved by an earlier try, the same bytes: this one is extra.
        if (QFileInfo::exists(to) && sameContent(p.filePath(name), to)) {
            QFile::remove(p.filePath(name));
            continue;
        }
        if (!QFile::rename(p.filePath(name), to))
            return false;
    }
    qCInfo(lcImport) << "Importazione interrotta di una versione precedente, la riprendo:" << part;
    return writeChecked(p.filePath(kMark), "emuji\n");
}

// A fresh part folder for <dest>, or empty when the name is taken by
// something that isn't Emuji's (left alone, the import stops).
QString makePart(const QString &dest)
{
    const QString part = dest + kPart;
    if (QFileInfo::exists(part)) {
        if (!isOurs(part)) {
            qCWarning(lcImport) << "C'è già qualcosa con quel nome, non di Emuji: non lo tocco" << part;
            return {};
        }
        // Half moved into the library and still to be finished: neither
        // reused nor dropped, whatever is imported now.
        if (QFileInfo::exists(QDir(part).filePath(kMoving))) {
            qCWarning(lcImport) << "Un'importazione precedente è ancora da completare: non la tocco" << part;
            return {};
        }
        dropPart(part);
    }
    if (!QDir().mkpath(payload(part)) || !writeChecked(QDir(part).filePath(kMark), "emuji\n")) {
        QDir(payload(part)).removeRecursively();
        QDir().rmdir(part);
        return {};
    }
    return part;
}

bool moveFile(const QString &from, const QString &to)
{
    if (QFile::rename(from, to))
        return true;
    // Another file system: copied into a part folder, then renamed into
    // place, then the original removed.
    const QString part = makePart(to);
    if (part.isEmpty())
        return false;
    const QString copy = QDir(payload(part)).filePath(QFileInfo(to).fileName());
    if (!QFile::copy(from, copy) || !QFile::rename(copy, to)) {
        dropPart(part);
        return false;
    }
    dropPart(part);
    QFile::remove(from);
    return true;
}

QVariantMap result(const QString &name, const QString &system, const QString &status, const QString &detail = {})
{
    return {{QStringLiteral("name"), name},
            {QStringLiteral("system"), system},
            {QStringLiteral("status"), status},
            {QStringLiteral("detail"), detail}};
}

// Places one recognised unit; "added" or "exists" or "error".
// Moves a folder: a rename on the same disk, else a copy that is removed
// again if it can't be finished; the original goes only once all is copied.
bool moveFolder(const QString &from, const QString &to)
{
    if (QDir().rename(from, to))
        return true;
    // Another file system: copied into a part folder, renamed when whole.
    const QString part = makePart(to);
    if (part.isEmpty())
        return false;
    const QString copy = QDir(payload(part)).filePath(QStringLiteral("folder"));
    const QDir src(from);
    bool ok = QDir().mkpath(copy);
    QDirIterator it(from, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (ok && it.hasNext()) {
        const QString f = it.next();
        const QString t = QDir(copy).filePath(src.relativeFilePath(f));
        ok = QDir().mkpath(QFileInfo(t).absolutePath()) && QFile::copy(f, t);
    }
    if (!ok || !QDir().rename(copy, to)) {
        dropPart(part);
        return false;
    }
    dropPart(part);
    QDir(from).removeRecursively();
    return true;
}

// A game of several files (a cue and its tracks): gathered in
// <folder>.emuji-part, which becomes <folder> once everything is in it (one
// rename). When <folder> is already there (another disc of the same game),
// the files go in one by one: first a note, kMoving, is written in the
// part folder, saying that everything is gathered. Cut short after it, the
// next import finishes the moves (finishMoves) instead of throwing the
// folder away, so no game is left half in the library. The file the
// library lists (the cue) goes in last.


bool finishMoves(const QString &part, const QString &dest, const QString &last = QString())
{
    const QDir p(payload(part));
    QStringList names = p.entryList(QDir::Files | QDir::Hidden);
    if (!last.isEmpty() && names.removeAll(last) > 0)
        names << last;
    for (const QString &name : std::as_const(names)) {
        const QString to = QDir(dest).filePath(name);
        // A move is a rename, so a file is never in both places after a cut.
        // One of that name already there is not taken for ours unless its
        // bytes are the same; otherwise everything stops, nothing removed.
        if (QFileInfo::exists(to)) {
            if (!sameContent(p.filePath(name), to)) {
                qCWarning(lcImport) << "C'è già un altro file con quel nome:" << to;
                return false;
            }
            QFile::remove(p.filePath(name));
            continue;
        }
        if (!QFile::rename(p.filePath(name), to))
            return false;
    }
    dropPart(part);
    return true;
}

bool finishFolder(const QString &part, const QString &dest, const QString &last)
{
    if (!QFileInfo::exists(dest)) {
        if (!QDir().rename(payload(part), dest))
            return false;
        dropPart(part);
        return true;
    }
    // The note keeps the name to move last, for finishing it later too.
    QSaveFile note(QDir(part).filePath(kMoving));
    const QByteArray l = last.toUtf8();
    if (!note.open(QIODevice::WriteOnly) || note.write(l) != l.size() || !note.commit())
        return false;
    return finishMoves(part, dest, last);
}

QVariantMap place(const Unit &u, const SystemDef &sys, const QString &gamesDir)
{
    const QString systemDir = QDir(gamesDir).filePath(safeName(sys.name));
    if (!u.folder.isEmpty()) {
        const QString dest = QDir(systemDir).filePath(safeName(u.title));
        const QString shown = QDir(gamesDir).relativeFilePath(dest);
        if (QFileInfo::exists(dest))
            return result(u.title, sys.name, QStringLiteral("exists"), shown);
        if (!QDir().mkpath(systemDir) || !moveFolder(u.folder, dest)) {
            qCWarning(lcImport) << "Non riesco a spostare la cartella" << u.folder << "in" << dest;
            return result(u.title, sys.name, QStringLiteral("error"), shown);
        }
        return result(u.title, sys.name, QStringLiteral("added"), shown);
    }
    const bool ownFolder = u.files.size() > 1 || !u.cueText.isEmpty();
    // A PSP folder game keeps its folder name, or the emulator can't tell
    // two EBOOT.PBP apart.
    const QString destDir = ownFolder ? QDir(systemDir).filePath(safeName(u.title)) : systemDir;
    const QString shown = QDir(gamesDir).relativeFilePath(destDir);

    QStringList targets;
    for (const QString &f : u.files)
        targets << QDir(destDir).filePath(QFileInfo(f).fileName());
    if (!u.cueText.isEmpty())
        targets << QDir(destDir).filePath(u.cueName);
    for (const QString &t : std::as_const(targets))
        if (QFileInfo::exists(t))
            return result(u.title, sys.name, QStringLiteral("exists"), shown);

    // One file goes straight in: moveFile is all or nothing. Several are
    // gathered in <folder>.emuji-part as second names of the originals (or
    // copies, on another disk), which stay where they are until the game is
    // complete: cut short at any point, nothing of the user's is lost, and
    // the half-gathered folder is never listed and goes at the next import.
    if (!QDir().mkpath(systemDir))
        return result(u.title, sys.name, QStringLiteral("error"), shown);
    const QString part = ownFolder ? makePart(destDir) : QString();
    if (ownFolder && part.isEmpty())
        return result(u.title, sys.name, QStringLiteral("error"), shown);
    const QString workDir = ownFolder ? payload(part) : destDir;
    auto undo = [&] {
        if (ownFolder)
            dropPart(part);
    };
    for (const QString &f : u.files) {
        const QString t = QDir(workDir).filePath(QFileInfo(f).fileName());
        const bool ok = ownFolder ? (platform::hardLink(f, t) || QFile::copy(f, t)) : moveFile(f, t);
        if (!ok) {
            qCWarning(lcImport) << "Non riesco a spostare" << f << "in" << destDir;
            undo();
            return result(u.title, sys.name, QStringLiteral("error"), shown);
        }
    }
    // A cue sheet written on Windows may name its files in another case
    // ("TEKKEN.BIN" for Tekken.bin): rewritten with the real names, or the
    // emulator wouldn't find them here.
    if (u.cueText.isEmpty() && QFileInfo(u.main).suffix().compare(u"cue", Qt::CaseInsensitive) == 0) {
        const QString cuePath = QDir(workDir).filePath(QFileInfo(u.main).fileName());
        QFile cue(cuePath);
        if (cue.open(QIODevice::ReadOnly)) {
            QString text = QString::fromUtf8(cue.readAll());
            cue.close();
            bool changed = false;
            static const QRegularExpression fileRe(QStringLiteral(R"re((FILE\s+"?)([^"\r\n]+?)("?\s+\S+\s*)$)re"),
                                                   QRegularExpression::CaseInsensitiveOption
                                                       | QRegularExpression::MultilineOption);
            QString fixed;
            qsizetype last = 0;
            auto it = fileRe.globalMatch(text);
            while (it.hasNext()) {
                const auto m = it.next();
                QString name = m.captured(2);
                for (const QString &f : u.files)
                    if (QFileInfo(f).fileName().compare(QFileInfo(name).fileName(), Qt::CaseInsensitive) == 0
                        && QFileInfo(f).fileName() != name) {
                        name = QFileInfo(f).fileName();
                        changed = true;
                    }
                fixed += text.mid(last, m.capturedStart() - last) + m.captured(1) + name + m.captured(3);
                last = m.capturedEnd();
            }
            fixed += text.mid(last);
            // A new file, not a write into this one: it may be a second name
            // of the user's own cue sheet (a hard link), still theirs.
            // Checked: a cue that couldn't be written stops the import here,
            // before the originals go.
            if (changed) {
                if (!QFile::remove(cuePath) || !writeChecked(cuePath, fixed.toUtf8())) {
                    qCWarning(lcImport) << "Non riesco a scrivere" << cuePath << cue.errorString();
                    undo();
                    return result(u.title, sys.name, QStringLiteral("error"), shown);
                }
            }
        }
    }
    if (!u.cueText.isEmpty()) {
        // Checked to the end (flush and close too), like the rewritten one.
        if (!writeChecked(QDir(workDir).filePath(u.cueName), u.cueText.toUtf8())) {
            qCWarning(lcImport) << "Non riesco a scrivere" << u.cueName;
            undo();
            return result(u.title, sys.name, QStringLiteral("error"), shown);
        }
    }
    if (ownFolder && !finishFolder(part, destDir, QFileInfo(u.cueText.isEmpty() ? u.main : u.cueName).fileName())) {
        qCWarning(lcImport) << "Non riesco a completare" << destDir;
        // With the note written, part of it may be in the library already:
        // the folder and its note stay, the next import finishes it.
        if (!QFileInfo::exists(QDir(part).filePath(kMoving)))
            undo();
        return result(u.title, sys.name, QStringLiteral("error"), shown);
    }
    // Complete in the library: now the originals go (they were moved).
    if (ownFolder)
        for (const QString &f : u.files)
            QFile::remove(f);
    qCInfo(lcImport) << "Aggiunto" << u.title << "(" << sys.id << ") in" << destDir;
    return result(u.title, sys.name, QStringLiteral("added"), shown);
}

// Files beside a game that nobody needs reported ("readme.txt" in an archive).
bool isClutter(const QString &path)
{
    static const QStringList clutter = {QStringLiteral("txt"), QStringLiteral("nfo"), QStringLiteral("url"), QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("png"),
                                        QStringLiteral("htm"), QStringLiteral("html"), QStringLiteral("pdf"), QStringLiteral("md"), QStringLiteral("sfv"), QStringLiteral("md5"),
                                        QStringLiteral("dat"), QStringLiteral("ini"), QStringLiteral("db")};
    return clutter.contains(QFileInfo(path).suffix().toLower());
}

// --- BIOS -----------------------------------------------------------------
// A console BIOS among the downloads goes to Bios/<folder>, under the name
// the system expects. Recognised by content, since downloads are often
// renamed: the emulators match a BIOS by its contents anyway.
struct Bios {
    QString systemId;   // "psx", "ps2"
    QString name;       // file name to give it
    QStringList extra;  // files that go with it (PS2: .nvm, .mec...)
};

Bios biosOf(const QString &path)
{
    const QFileInfo fi(path);
    const qint64 size = fi.size();
    // PS3 and PS Vita system software, as Sony serves it: PS3UPDAT.PUP,
    // PSP2UPDAT.PUP, PSP2UPDAT_PREINST.PUP, PSP2UPDAT_FONT.PUP. A PUP file
    // starts with "SCEUF".
    const QString upper = fi.fileName().toUpper();
    if (upper.endsWith(u".PUP")) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly) || !f.read(8).startsWith("SCEUF"))
            return {};
        // "PS3UPDAT (1).PUP": a browser's name for a second download.
        static const QRegularExpression name(QStringLiteral(R"(^(PS3UPDAT|PSP2UPDAT_PREINST|PSP2UPDAT_FONT|PSP2UPDAT)( ?\(\d+\))?\.PUP$)"));
        const auto m = name.match(upper);
        if (!m.hasMatch())
            return {};
        const QString base = m.captured(1) + QStringLiteral(".PUP");
        return {base == u"PS3UPDAT.PUP" ? QStringLiteral("ps3") : QStringLiteral("psvita"), base, {}};
    }
    if (size != 512 * 1024 && size != 4 * 1024 * 1024)
        return {};
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray data = f.readAll();
    const SystemDef *ps1 = SystemCatalog::instance().byId(QStringLiteral("psx"));
    // PS1: 512 KB; the PS3's ps1_rom.bin is a 4 MB one, known by its name.
    const bool ps1Name = ps1 && std::any_of(ps1->biosAnyOf.begin(), ps1->biosAnyOf.end(), [&](const QString &n) {
        return n.compare(fi.fileName(), Qt::CaseInsensitive) == 0;
    });
    if ((size == 512 * 1024 || ps1Name) && data.contains("Sony Computer Entertainment")) {
        if (ps1Name)
            return {QStringLiteral("psx"), fi.fileName().toLower(), {}};
        // "System ROM Version 4.1 12/16/97 E": A America, E Europe, J Japan.
        // Every PS1 BIOS has it; a disc image that merely mentions Sony doesn't.
        static const QRegularExpression version(QStringLiteral(R"(System ROM Version [0-9.]+ [0-9/]+ ([AEJ]))"));
        const auto m = version.match(QString::fromLatin1(data));
        if (!m.hasMatch())
            return {};
        const QChar region = m.captured(1).at(0);
        const QString name = region == u'E' ? QStringLiteral("scph5502.bin")
                           : region == u'J' ? QStringLiteral("scph5500.bin") : QStringLiteral("scph5501.bin");
        return {QStringLiteral("psx"), name, {}};
    }
    // PS2: 4 MB, the module table near the start: 16-byte entries, the first
    // "RESET", the next "ROMDIR".
    const qsizetype reset = size == 4 * 1024 * 1024 ? data.left(0x10000).indexOf(QByteArray("RESET\0", 6)) : -1;
    if (reset >= 0 && data.mid(reset + 16, 7) == QByteArray("ROMDIR\0", 7)) {
        Bios b{QStringLiteral("ps2"), fi.fileName(), {}};
        const QString base = fi.absolutePath() + u'/' + fi.completeBaseName();
        for (const char *ext : {".nvm", ".mec", ".rom1", ".rom2", ".erom", ".NVM", ".MEC", ".ROM1", ".ROM2", ".EROM"})
            if (QFileInfo::exists(base + QLatin1String(ext)))
                b.extra << base + QLatin1String(ext);
        return b;
    }
    return {};
}


// A .sbi on its own, for a PlayStation game already in the library: put
// beside the disc of the same name.
QVariantMap placeSbi(const QString &path, const QString &gamesDir)
{
    const QFileInfo sbi(path);
    const SystemDef *psx = SystemCatalog::instance().byId(QStringLiteral("psx"));
    if (!psx)
        return result(sbi.fileName(), {}, QStringLiteral("unknown"));
    const QString root = QDir(gamesDir).filePath(safeName(psx->name));
    QDirIterator it(root, {QStringLiteral("*.cue"), QStringLiteral("*.chd"), QStringLiteral("*.pbp"), QStringLiteral("*.ccd")},
                    QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QFileInfo disc(it.next());
        if (disc.completeBaseName().compare(sbi.completeBaseName(), Qt::CaseInsensitive) != 0)
            continue;
        const QString target = disc.absoluteDir().filePath(disc.completeBaseName() + QStringLiteral(".sbi"));
        const QString shown = QDir(gamesDir).relativeFilePath(disc.absolutePath());
        if (QFileInfo::exists(target))
            return result(disc.completeBaseName(), psx->name, QStringLiteral("exists"), shown);
        if (!moveFile(path, target))
            return result(disc.completeBaseName(), psx->name, QStringLiteral("error"), shown);
        return result(disc.completeBaseName(), psx->name, QStringLiteral("added"), shown);
    }
    return result(sbi.fileName(), {}, QStringLiteral("unknown"));
}

QVariantMap placeBios(const Bios &b, const QString &path, const QString &gamesDir)
{
    const SystemDef *sys = SystemCatalog::instance().byId(b.systemId);
    if (!sys || sys->biosFolder.isEmpty())
        return result(QFileInfo(path).fileName(), {}, QStringLiteral("unknown"));
    // Bios/ beside Games/, as the Emuji folder is laid out.
    const QString dir = QDir::cleanPath(QDir(gamesDir).absoluteFilePath(QStringLiteral("../Bios/")) + u'/' + sys->biosFolder);
    const QString shown = QStringLiteral("Bios/") + sys->biosFolder;
    const QString target = QDir(dir).filePath(b.name);
    if (!QDir().mkpath(dir))
        return result(b.name, sys->name, QStringLiteral("error"), shown);
    // Its companion files (PS2: .erom, .nvm…) go first, then the BIOS: one
    // that can't be moved stops it before the BIOS is there, so a later try
    // does it all again. They are completed when the BIOS is already there
    // too. One already there is kept as it is, never replaced: the .nvm is
    // where the console keeps its settings, so it differs from a fresh one
    // as soon as it's used.
    bool completed = false;
    for (const QString &e : b.extra) {
        const QString t = QDir(dir).filePath(QFileInfo(e).fileName());
        if (QFileInfo(t).isFile())
            continue;
        if (QFileInfo::exists(t) || !moveFile(e, t)) { // something else by that name: stop
            qCWarning(lcImport) << "Non riesco a spostare" << e << "->" << t;
            return result(b.name, sys->name, QStringLiteral("error"), shown);
        }
        completed = true;
    }
    // Something by the BIOS's name that isn't a file (a folder): an error,
    // not "already there".
    if (QFileInfo::exists(target) && !QFileInfo(target).isFile()) {
        qCWarning(lcImport) << "Al posto del BIOS c'è qualcos'altro:" << target;
        return result(b.name, sys->name, QStringLiteral("error"), shown);
    }
    if (QFileInfo::exists(target)) {
        if (completed)
            qCInfo(lcImport) << "BIOS" << sys->id << "già presente, completati i file che lo accompagnano";
        return result(b.name, sys->name, completed ? QStringLiteral("bios") : QStringLiteral("biosExists"), shown);
    }
    if (!moveFile(path, target))
        return result(b.name, sys->name, QStringLiteral("error"), shown);
    qCInfo(lcImport) << "BIOS" << sys->id << "->" << target;
    return result(b.name, sys->name, QStringLiteral("bios"), shown);
}

} // namespace

GameImporter::GameImporter(QObject *parent)
    : QObject(parent)
{
}

GameImporter::~GameImporter() = default;

QUrl GameImporter::downloadsFolder() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    return QUrl::fromLocalFile(QFileInfo::exists(dir) ? dir : QDir::homePath());
}

QStringList GameImporter::nameFilters() const
{
    QStringList exts{QStringLiteral("*.zip"), QStringLiteral("*.7z"), QStringLiteral("*.rar"), QStringLiteral("*.bin"),
                     QStringLiteral("*.img"), QStringLiteral("*.pup"), QStringLiteral("*.sbi")};
    for (const SystemDef &s : SystemCatalog::instance().systems())
        for (const QString &e : s.extensions)
            exts << QStringLiteral("*.") + e;
    exts.removeDuplicates();
    return {tr("Games and archives (%1)").arg(exts.join(u' ')), tr("All files (*)")};
}

QVariantMap GameImporter::addBios(const QUrl &file, const QString &systemId, const QString &gamesDir)
{
    const QString path = file.isLocalFile() ? file.toLocalFile() : file.toString();
    const Bios b = biosOf(path);
    if (b.systemId != systemId)
        return {{QStringLiteral("status"), QStringLiteral("wrong")}, {QStringLiteral("name"), QFileInfo(path).fileName()}};
    return placeBios(b, path, gamesDir);
}

bool GameImporter::biosPresent(const QString &systemId) const
{
    const SystemDef *sys = SystemCatalog::instance().byId(systemId);
    return sys && SystemCatalog::biosProblem(*sys).isEmpty();
}

QStringList GameImporter::biosNameFilters() const
{
    return {tr("BIOS and system software (%1)").arg(QStringLiteral("*.bin *.rom *.pup *.zip *.7z")), tr("All files (*)")};
}

QVariantList GameImporter::importNow(const QStringList &paths, const QString &gamesDir,
                                     const std::function<void(const QString &)> &progress)
{
    // What a previous import left when it was cut short: copies never
    // finished (*.emuji-part, never listed) and unpacked archives
    // (.emuji-import-*, beside the Games folder). One import runs at a time.
    {
        // Looked for only where Emuji makes them (Games/<system>/), and
        // only folders with Emuji's mark: anything else is the user's.
        QStringList stale;
        for (const QFileInfo &sysDir : QDir(gamesDir).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
            for (const QFileInfo &p : QDir(sysDir.absoluteFilePath())
                                          .entryInfoList({QStringLiteral("*") + kPart}, QDir::Dirs | QDir::Hidden))
                if (isOurs(p.absoluteFilePath()) || adoptLegacyPart(p.absoluteFilePath()))
                    stale << p.absoluteFilePath();
        for (const QString &p : std::as_const(stale)) {
            const QString dest = p.chopped(kPart.size());
            if (QFileInfo::exists(QDir(p).filePath(kMoving)) && QFileInfo(dest).isDir()) {
                qCInfo(lcImport) << "Completo un'importazione interrotta:" << dest;
                QFile note(QDir(p).filePath(kMoving));
                const QString last = note.open(QIODevice::ReadOnly) ? QString::fromUtf8(note.readAll()) : QString();
                note.close();
                if (!finishMoves(p, dest, last))
                    qCWarning(lcImport) << "Non riesco ancora a completarla: resta per la prossima volta" << p;
                continue; // never thrown away once noted
            }
            qCInfo(lcImport) << "Tolgo una copia rimasta a metà:" << p;
            dropPart(p);
        }
        const QDir root(QDir(gamesDir).absoluteFilePath(QStringLiteral("..")));
        for (const QFileInfo &d : root.entryInfoList({QStringLiteral(".emuji-import-*")}, QDir::Dirs | QDir::Hidden))
            if (d.lastModified().secsTo(QDateTime::currentDateTime()) > 3600
                && QFileInfo(QDir(d.absoluteFilePath()).filePath(kMark)).isFile())
                QDir(d.absoluteFilePath()).removeRecursively();
    }

    QVariantList results;
    QDir().mkpath(gamesDir);
    for (const QString &input : paths) {
        const QFileInfo fi(input);
        if (!fi.exists())
            continue;
        if (isArchive(input)) {
            if (progress)
                progress(tr("Unpacking %1…").arg(fi.fileName()));
            // Beside the Games folder: the same disk (moving is instant) and
            // out of the library's sight.
            QTemporaryDir tmp(QDir(gamesDir).absoluteFilePath(QStringLiteral("../.emuji-import-XXXXXX")));
            QString error;
            // Marked as Emuji's: only marked ones are cleaned up later.
            if (!tmp.isValid() || !writeChecked(QDir(tmp.path()).filePath(kMark), "emuji\n")
                || !unpack(input, tmp.path(), &error)) {
                qCWarning(lcImport) << "Archivio non estratto:" << input << error;
                results << result(fi.fileName(), {}, QStringLiteral("error"), error);
                continue;
            }
            int added = 0, failed = 0;
            const qsizetype reported = results.size(); // what earlier inputs gave
            QVariantList unknown;
            // One place says what each outcome means for the archive: added
            // (a game, a BIOS, a .sbi), or left behind (an error, or nothing
            // it belongs to) - which keeps the archive. "exists" is neither.
            auto tally = [&](const QVariantMap &r) {
                const QString st = r.value(QStringLiteral("status")).toString();
                added += st == u"added" || st == u"bios";
                failed += st == u"error" || st == u"unknown";
                results << r;
            };
            QStringList inside = filesBelow(tmp.path());
            inside.removeAll(QDir::cleanPath(QDir(tmp.path()).filePath(kMark))); // listed on Windows
            for (const QString &f : QStringList(inside)) {
                const Bios b = biosOf(f);
                if (b.systemId.isEmpty())
                    continue;
                tally(placeBios(b, f, gamesDir));
                inside.removeAll(f);
                for (const QString &e : b.extra)
                    inside.removeAll(e);
            }
            for (const Unit &u : unitsOf(inside, true)) {
                const SystemDef *sys = systemOf(u);
                if (!sys && QFileInfo(u.main).suffix().compare(u"sbi", Qt::CaseInsensitive) == 0) {
                    tally(placeSbi(u.main, gamesDir));
                    continue;
                }
                if (!sys) {
                    if (!isClutter(u.main))
                        unknown << result(QFileInfo(u.main.isEmpty() ? u.files.value(0) : u.main).fileName(), {}, QStringLiteral("unknown"));
                    continue;
                }
                if (progress)
                    progress(tr("Adding %1…").arg(u.title));
                tally(place(u, *sys, gamesDir));
            }
            // Each file not recognised is reported by name, and the archive
            // goes to the trash only when nothing in it was left behind.
            results += unknown;
            if (added > 0 && (failed > 0 || !unknown.isEmpty())) {
                qCInfo(lcImport) << "Archivio lasciato dov'era: non tutto quello che contiene è stato aggiunto" << input;
            } else if (added > 0) {
                // The game is in the library now; the archive goes to the
                // trash, where it can still be taken back.
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
                // Qt needs the home trash to exist, or it uses ./files.
                QDir().mkpath(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/Trash/files"));
                QDir().mkpath(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/Trash/info"));
#endif
                if (!QFile::moveToTrash(input))
                    qCInfo(lcImport) << "Archivio lasciato dov'era:" << input;
            } else if (results.size() == reported) {
                results << result(fi.fileName(), {}, QStringLiteral("unknown"));
            }
            continue;
        }
        QStringList files = fi.isDir() ? filesBelow(input) : QStringList{QDir::cleanPath(fi.absoluteFilePath())};
        for (const QString &f : QStringList(files)) {
            const Bios b = biosOf(f);
            if (b.systemId.isEmpty())
                continue;
            results << placeBios(b, f, gamesDir);
            files.removeAll(f);
            for (const QString &e : b.extra)
                files.removeAll(e);
        }
        if (files.isEmpty())
            continue;
        // A .cue picked alone takes its .bin files along; a .bin picked alone
        // finds its cue (or the other tracks) beside it.
        QStringList set = files;
        if (!fi.isDir()) {
            const QString ext = fi.suffix().toLower();
            if (ext == u"bin" || ext == u"img") {
                int track = 0;
                const QString disc = withoutTrack(fi.completeBaseName(), &track);
                for (const QString &f : fi.absoluteDir().entryList(QDir::Files)) {
                    const QFileInfo o(fi.absoluteDir().filePath(f));
                    int t = 0;
                    const QString suf = o.suffix().toLower();
                    if ((suf == u"cue" || suf == u"ccd") && cueFiles(o.absoluteFilePath()).contains(fi.absoluteFilePath()))
                        set << o.absoluteFilePath();
                    else if (suf == u"bin" && withoutTrack(o.completeBaseName(), &t) == disc)
                        set << o.absoluteFilePath();
                }
                set.removeDuplicates();
            }
        }
        for (const Unit &u : unitsOf(set, false)) {
            const SystemDef *sys = systemOf(u);
            if (!sys && QFileInfo(u.main).suffix().compare(u"sbi", Qt::CaseInsensitive) == 0) {
                results << placeSbi(u.main, gamesDir);
                continue;
            }
            if (!sys) {
                results << result(QFileInfo(u.main.isEmpty() ? u.files.value(0) : u.main).fileName(), {}, QStringLiteral("unknown"));
                continue;
            }
            if (progress)
                progress(tr("Adding %1…").arg(u.title));
            results << place(u, *sys, gamesDir);
        }
    }
    return results;
}

void GameImporter::importFiles(const QList<QUrl> &urls, const QString &gamesDir)
{
    if (m_busy || urls.isEmpty())
        return;
    QStringList paths;
    for (const QUrl &u : urls)
        if (u.isLocalFile())
            paths << u.toLocalFile();
    m_busy = true;
    Q_EMIT busyChanged();
    QPointer<GameImporter> self(this);
    background::run([self, paths, gamesDir] {
        auto progress = [self](const QString &text) {
            QMetaObject::invokeMethod(qApp, [self, text] {
                if (self) {
                    self->m_status = text;
                    Q_EMIT self->statusChanged();
                }
            }, Qt::QueuedConnection);
        };
        const QVariantList results = importNow(paths, gamesDir, progress);
        QMetaObject::invokeMethod(qApp, [self, results] {
            if (!self)
                return;
            self->m_busy = false;
            self->m_status.clear();
            Q_EMIT self->statusChanged();
            Q_EMIT self->busyChanged();
            Q_EMIT self->finished(results);
        }, Qt::QueuedConnection);
    });
}

} // namespace emuji
