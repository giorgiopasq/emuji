// SPDX-License-Identifier: GPL-3.0-or-later
// importer_check: automatic checks of "Add games", run by ctest and the CI.
// Builds small fake games, BIOS files and archives in a temporary folder,
// imports them and checks where every file ended up. Exit code 0 = all good.
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextStream>
#include <QVariantMap>

#include "core/DiscImage.h"
#include "full_disk.h"

#include <archive.h>
#include <archive_entry.h>

#include "core/Platform.h"
#include "core/SystemCatalog.h"
#include "library/GameImporter.h"

using emuji::GameImporter;
using emuji::SystemCatalog;

namespace {

int failures = 0;
QTextStream out(stdout);

void check(bool ok, const QString &what)
{
    out << (ok ? "ok   " : "FAIL ") << what << "\n";
    out.flush();
    if (!ok)
        ++failures;
}

void write(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size())
        qFatal("cannot write %s", qPrintable(path));
}

// What Emuji leaves when cut short: a part folder with its mark.
void mark(const QString &part)
{
    write(part + QStringLiteral("/.emuji-temporary"), "emuji\n");
}

QByteArray read(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// A raw PlayStation data track: 2352-byte mode 2 sectors, "PLAYSTATION" in
// the volume descriptor (sector 16), as early discs without SYSTEM.CNF.
QByteArray ps1Track(int sectors = 300)
{
    QByteArray img;
    for (int i = 0; i < sectors; ++i) {
        QByteArray s(2352, '\0');
        const QByteArray sync = QByteArray::fromHex("00FFFFFFFFFFFFFFFFFFFF00");
        s.replace(0, sync.size(), sync);
        s[15] = 2;
        if (i == 16) {
            const QByteArray pvd = QByteArray("\x01" "CD001" "\x01\x00", 8) + "PLAYSTATION" + QByteArray(21, ' ');
            s.replace(24, pvd.size(), pvd);
        }
        img += s;
    }
    return img;
}

QByteArray ps1Bios(bool withVersion)
{
    QByteArray d(512 * 1024, '\0');
    d.replace(0x100, 27, "Sony Computer Entertainment");
    if (withVersion)
        d.replace(0x7ff00, 33, "System ROM Version 4.1 12/16/97 E");
    return d;
}

QByteArray ps2Bios(bool realTable)
{
    QByteArray d(4 * 1024 * 1024, '\0');
    if (realTable) {
        d.replace(0x2000, 6, QByteArray("RESET\0", 6));
        d.replace(0x2010, 7, QByteArray("ROMDIR\0", 7));
    } else {
        d.replace(0x2000, 5, "RESET");
        d.replace(0x5000, 6, "ROMDIR");
    }
    return d;
}

// A .zip with the given entries (name -> content).
void writeZip(const QString &path, const QList<QPair<QString, QByteArray>> &entries)
{
    archive *a = archive_write_new();
    archive_write_set_format_zip(a);
    if (archive_write_open_filename(a, QFile::encodeName(path).constData()) != ARCHIVE_OK)
        qFatal("cannot create %s", qPrintable(path));
    for (const auto &[name, data] : entries) {
        archive_entry *e = archive_entry_new();
        archive_entry_set_pathname(e, name.toUtf8().constData());
        archive_entry_set_size(e, data.size());
        archive_entry_set_filetype(e, AE_IFREG);
        archive_entry_set_perm(e, 0644);
        archive_write_header(a, e);
        archive_write_data(a, data.constData(), data.size());
        archive_entry_free(e);
    }
    archive_write_close(a);
    archive_write_free(a);
}

QVariantMap only(const QVariantList &results)
{
    return results.size() == 1 ? results.first().toMap() : QVariantMap();
}

QByteArray gbRom(char c) { return QByteArray(32768, c); }

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir tmp;
    if (!tmp.isValid())
        qFatal("no temporary folder");
    // The trash and the settings stay inside the test folder.
    qputenv("XDG_DATA_HOME", QFile::encodeName(tmp.filePath(QStringLiteral("xdg-data"))));
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(tmp.filePath(QStringLiteral("xdg-config"))));

    const QString root = tmp.path();
    const QString games = root + QStringLiteral("/Emuji/Games");
    const QString dl = root + QStringLiteral("/Downloads");
    QDir().mkpath(games);
    const QString psx = games + QStringLiteral("/PlayStation");

    // 1. A cue sheet naming files outside its folder moves nothing.
    write(root + QStringLiteral("/home/secret.txt"), "secret");
    write(dl + QStringLiteral("/evil/evil.cue"),
          QStringLiteral("FILE \"../../home/secret.txt\" BINARY\n  TRACK 01 MODE2/2352\n"
                         "FILE \"%1/home/secret.txt\" BINARY\n").arg(root).toUtf8());
    {
        const QVariantMap r = only(GameImporter::importNow({dl + QStringLiteral("/evil/evil.cue")}, games));
        check(r.value("status") == "unknown", "hostile cue: not a game");
        check(read(root + QStringLiteral("/home/secret.txt")) == "secret", "hostile cue: the file it names stays where it is");
        check(!QFileInfo::exists(psx + QStringLiteral("/secret.txt")), "hostile cue: nothing moved into the library");
    }

    // 2. A Windows cue sheet with names in another case: added, names fixed.
    write(dl + QStringLiteral("/Tekken.bin"), ps1Track());
    write(dl + QStringLiteral("/Tekken.cue"), "FILE \"TEKKEN.BIN\" BINARY\r\n  TRACK 01 MODE2/2352\r\n    INDEX 01 00:00:00\r\n");
    {
        const QVariantMap r = only(GameImporter::importNow({dl + QStringLiteral("/Tekken.cue")}, games));
        check(r.value("status") == "added" && r.value("system") == "PlayStation", "cue + bin: added to PlayStation");
        check(QFileInfo::exists(psx + QStringLiteral("/Tekken/Tekken.bin")), "cue + bin: in a folder of its own");
#if !defined(_WIN32) && !defined(__APPLE__) // names there don't care about case: the cue works as it is
        check(read(psx + QStringLiteral("/Tekken/Tekken.cue")).contains("FILE \"Tekken.bin\""), "cue + bin: name case fixed in the cue");
#endif
        check(!QFileInfo::exists(dl + QStringLiteral("/Tekken.bin")), "cue + bin: moved, not copied");
    }

    // 3. The same game again: reported, nothing overwritten.
    write(dl + QStringLiteral("/again/Tekken.bin"), "other content");
    write(dl + QStringLiteral("/again/Tekken.cue"), "FILE \"Tekken.bin\" BINARY\n  TRACK 01 MODE2/2352\n");
    {
        const QVariantMap r = only(GameImporter::importNow({dl + QStringLiteral("/again/Tekken.cue")}, games));
        check(r.value("status") != "added", "duplicate: not added again");
        check(read(psx + QStringLiteral("/Tekken/Tekken.bin")) == ps1Track(), "duplicate: the game in the library is untouched");
        check(QFileInfo::exists(dl + QStringLiteral("/again/Tekken.bin")), "duplicate: the new files stay in Downloads");
    }

    // 3c. Cut short while adding a disc to a game folder already there: the
    // note says everything was gathered, so the next import finishes it.
    {
        const QString game = psx + QStringLiteral("/Saga");
        mark(game + QStringLiteral(".emuji-part"));
        write(game + QStringLiteral("/Saga (Disc 1).bin"), ps1Track());
        write(game + QStringLiteral("/Saga (Disc 1).cue"), "FILE \"Saga (Disc 1).bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n");
        write(game + QStringLiteral("/Saga (Disc 2).bin"), ps1Track()); // moved before the cut
        write(game + QStringLiteral(".emuji-part/data/Saga (Disc 2).cue"), "FILE \"Saga (Disc 2).bin\" BINARY\n");
        write(game + QStringLiteral(".emuji-part/.emuji-moving"), "Saga (Disc 2).cue");
        write(dl + QStringLiteral("/unrelated.bin"), "x");
        GameImporter::importNow({dl + QStringLiteral("/unrelated.bin")}, games);
        check(QFileInfo::exists(game + QStringLiteral("/Saga (Disc 2).cue")) && QFileInfo::exists(game + QStringLiteral("/Saga (Disc 2).bin")),
              "cut short adding to a folder already there: finished at the next import");
        check(!QFileInfo::exists(game + QStringLiteral(".emuji-part")), "cut short adding to a folder already there: no leftover");
        // Finishing fails halfway (a folder in the way of the cue): what is
        // still to move and the note stay, and a later import finishes it.
        mark(game + QStringLiteral(".emuji-part"));
        write(game + QStringLiteral(".emuji-part/data/Saga (Disc 4).bin"), ps1Track());
        write(game + QStringLiteral(".emuji-part/data/Saga (Disc 4).cue"), "FILE \"Saga (Disc 4).bin\" BINARY\n");
        write(game + QStringLiteral(".emuji-part/.emuji-moving"), "Saga (Disc 4).cue");
        QDir().mkpath(game + QStringLiteral("/Saga (Disc 4).cue"));
        write(dl + QStringLiteral("/unrelated3.bin"), "x");
        GameImporter::importNow({dl + QStringLiteral("/unrelated3.bin")}, games);
        check(QFileInfo::exists(game + QStringLiteral("/Saga (Disc 4).bin")), "finishing fails halfway: what could move is in");
        check(QFileInfo::exists(game + QStringLiteral(".emuji-part/.emuji-moving"))
                  && QFileInfo::exists(game + QStringLiteral(".emuji-part/data/Saga (Disc 4).cue")),
              "finishing fails halfway: the note and the rest stay for another try");
        QDir(game + QStringLiteral("/Saga (Disc 4).cue")).removeRecursively();
        GameImporter::importNow({dl + QStringLiteral("/unrelated3.bin")}, games);
        check(QFileInfo::exists(game + QStringLiteral("/Saga (Disc 4).cue")) && !QFileInfo::exists(game + QStringLiteral(".emuji-part")),
              "finishing fails halfway: the next try completes it, nothing to do by hand");
        // A file of that name already there, same size, other bytes: not
        // taken for ours, neither one removed.
        write(game + QStringLiteral("/Saga (Disc 5).bin"), QByteArray(ps1Track()).replace(0, 1, "Z"));
        mark(game + QStringLiteral(".emuji-part"));
        write(game + QStringLiteral(".emuji-part/data/Saga (Disc 5).bin"), ps1Track());
        write(game + QStringLiteral(".emuji-part/.emuji-moving"), "");
        GameImporter::importNow({dl + QStringLiteral("/unrelated3.bin")}, games);
        check(read(game + QStringLiteral(".emuji-part/data/Saga (Disc 5).bin")) == ps1Track()
                  && read(game + QStringLiteral("/Saga (Disc 5).bin")).startsWith("Z"),
              "same name and size, other bytes: both kept, nothing taken for ours");
        QDir(game + QStringLiteral(".emuji-part")).removeRecursively();
        // Gathered but not noted: thrown away, the folder already there untouched.
        mark(psx + QStringLiteral("/Saga.emuji-part"));
        write(psx + QStringLiteral("/Saga.emuji-part/data/Saga (Disc 3).bin"), ps1Track());
        write(dl + QStringLiteral("/unrelated2.bin"), "x");
        GameImporter::importNow({dl + QStringLiteral("/unrelated2.bin")}, games);
        check(!QFileInfo::exists(game + QStringLiteral("/Saga (Disc 3).bin")) && !QFileInfo::exists(psx + QStringLiteral("/Saga.emuji-part")),
              "gathered without the note: thrown away, nothing half in the library");
    }

    // 3b. An import cut short (Emuji closed, power gone) leaves only a
    // <folder>.emuji-part: the game is not taken as already added, the next
    // import completes it and the leftover goes; the originals go only once
    // the game is whole in the library.
    mark(psx + QStringLiteral("/Crash.emuji-part"));
    write(psx + QStringLiteral("/Crash.emuji-part/data/Crash.bin"), "half");
    write(dl + QStringLiteral("/Crash.bin"), ps1Track());
    write(dl + QStringLiteral("/Crash.cue"), "FILE \"Crash.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n");
    {
        const QVariantMap r = only(GameImporter::importNow({dl + QStringLiteral("/Crash.cue")}, games));
        check(r.value("status") == "added", "after an import cut short: the game is added, not \"already there\"");
        check(read(psx + QStringLiteral("/Crash/Crash.bin")) == ps1Track(), "after an import cut short: the whole game");
        check(!QFileInfo::exists(psx + QStringLiteral("/Crash.emuji-part")), "after an import cut short: the leftover is gone");
        check(!QFileInfo::exists(dl + QStringLiteral("/Crash.bin")) && !QFileInfo::exists(dl + QStringLiteral("/Crash.cue")),
              "several files: the originals go once the game is whole");
    }

    // 3d. Folders of the user's that end in .emuji-part (no mark): never
    // emptied, removed or taken for a leftover, at the top of a system
    // folder or deeper, and an import whose part folder name is taken by
    // one of them stops instead of touching it.
    {
        write(psx + QStringLiteral("/Extra.emuji-part/notes.txt"), "mine");
        write(psx + QStringLiteral("/Some Game/Bonus.emuji-part/art.png"), "mine too");
        write(psx + QStringLiteral("/Mine.emuji-part/keep.txt"), "taken");
        write(dl + QStringLiteral("/Mine.bin"), ps1Track());
        write(dl + QStringLiteral("/Mine.cue"), "FILE \"Mine.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n");
        const QVariantMap r = only(GameImporter::importNow({dl + QStringLiteral("/Mine.cue")}, games));
        check(read(psx + QStringLiteral("/Extra.emuji-part/notes.txt")) == "mine"
                  && read(psx + QStringLiteral("/Some Game/Bonus.emuji-part/art.png")) == "mine too",
              "a user's folder named *.emuji-part survives an import");
        check(r.value("status") == "error" && read(psx + QStringLiteral("/Mine.emuji-part/keep.txt")) == "taken"
                  && QFileInfo::exists(dl + QStringLiteral("/Mine.bin")) && QFileInfo::exists(dl + QStringLiteral("/Mine.cue")),
              "the part folder's name taken by the user's: import stopped, theirs and the originals untouched");
        check(!QFileInfo::exists(psx + QStringLiteral("/Mine")), "the part folder's name taken: nothing half in the library");
    }

    // 3e. An import of 0.35.12-0.35.16 cut short while adding to a game folder
    // already there (no mark, files at the top, the note): finished now.
    {
        const QString game = psx + QStringLiteral("/Legacy");
        write(game + QStringLiteral("/Legacy (Disc 1).bin"), ps1Track());
        write(game + QStringLiteral(".emuji-part/Legacy (Disc 2).bin"), ps1Track());
        write(game + QStringLiteral(".emuji-part/.emuji-moving"), "");
        write(dl + QStringLiteral("/unrelated4.bin"), "x");
        GameImporter::importNow({dl + QStringLiteral("/unrelated4.bin")}, games);
        check(read(game + QStringLiteral("/Legacy (Disc 2).bin")) == ps1Track() && !QFileInfo::exists(game + QStringLiteral(".emuji-part")),
              "an import of an earlier version cut short (with its note): finished");
    }
    // 3f. A noted part folder that can't be finished yet is never reused or
    // dropped by a new import of the same game.
    {
        const QString game = psx + QStringLiteral("/Pending");
        write(game + QStringLiteral("/Pending (Disc 1).cue"), "FILE \"Pending (Disc 1).bin\" BINARY\n");
        write(game + QStringLiteral("/Pending (Disc 1).bin"), ps1Track());
        mark(game + QStringLiteral(".emuji-part"));
        write(game + QStringLiteral(".emuji-part/data/Pending (Disc 2).bin"), ps1Track());
        write(game + QStringLiteral(".emuji-part/.emuji-moving"), "");
        QDir().mkpath(game + QStringLiteral("/Pending (Disc 2).bin")); // in the way: finishing fails
        write(dl + QStringLiteral("/Pending (Disc 3).bin"), ps1Track());
        write(dl + QStringLiteral("/Pending (Disc 3).cue"), "FILE \"Pending (Disc 3).bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n");
        GameImporter::importNow({dl + QStringLiteral("/Pending (Disc 3).cue")}, games);
        check(QFileInfo::exists(game + QStringLiteral(".emuji-part/.emuji-moving"))
                  && read(game + QStringLiteral(".emuji-part/data/Pending (Disc 2).bin")) == ps1Track(),
              "a part folder still to finish: kept with its note through a new import of the same game");
        QDir(game + QStringLiteral("/Pending (Disc 2).bin")).removeRecursively();
        write(dl + QStringLiteral("/unrelated5.bin"), "x");
        GameImporter::importNow({dl + QStringLiteral("/unrelated5.bin")}, games);
        check(read(game + QStringLiteral("/Pending (Disc 2).bin")) == ps1Track() && !QFileInfo::exists(game + QStringLiteral(".emuji-part")),
              "a part folder still to finish: finished once the way is clear");
    }
    // 3g. An archive with a game and a file not recognised: the game is
    // added, the file reported by name, the archive stays where it was.
    {
        writeZip(dl + QStringLiteral("/mixed.zip"), {{QStringLiteral("Mixed.cue"), QByteArray("FILE \"Mixed.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n")},
                  {QStringLiteral("Mixed.bin"), ps1Track()},
                  {QStringLiteral("Mystery.xyz"), QByteArray("??")}});
        const QVariantList rs = GameImporter::importNow({dl + QStringLiteral("/mixed.zip")}, games);
        bool added = false, reported = false;
        for (const QVariant &v : rs) {
            const QVariantMap r = v.toMap();
            added |= r.value("status") == "added";
            reported |= r.value("status") == "unknown" && r.value("name").toString() == u"Mystery.xyz";
        }
        check(added && reported, "archive with a file not recognised: the game added, the file reported by name");
        check(QFileInfo::exists(dl + QStringLiteral("/mixed.zip")), "archive with a file not recognised: not deleted");
        check(!rs.isEmpty() && rs.first().toMap().value("archiveKept") == QStringLiteral("mixed.zip"), "archive with a file not recognised: said to be still there");
    }

    // Two entries of one name, and one that isn't a file: not all of it can be
    // here, so it stays.
    {
        writeZip(dl + QStringLiteral("/twice.zip"), {{QStringLiteral("Twice.gb"), gbRom('1')}, {QStringLiteral("Twice.gb"), gbRom('2')}});
        const QVariantList rs = GameImporter::importNow({dl + QStringLiteral("/twice.zip")}, games);
        check(QFileInfo::exists(dl + QStringLiteral("/twice.zip")), "archive with two files of one name: not deleted");
        check(read(games + QStringLiteral("/Game Boy/Twice.gb")) == gbRom('1') || read(games + QStringLiteral("/Game Boy/Twice/Twice.gb")) == gbRom('1'),
              "archive with two files of one name: the first added, not written over");
        writeZip(dl + QStringLiteral("/out.zip"), {{QStringLiteral("Outer.gb"), gbRom('3')}, {QStringLiteral("../Outside.gb"), gbRom('4')}});
        GameImporter::importNow({dl + QStringLiteral("/out.zip")}, games);
        check(QFileInfo::exists(dl + QStringLiteral("/out.zip")), "archive with a file that can't be unpacked: not deleted");
    }
#ifdef __linux__
    {
        // Smaller than a write's buffer: the error comes only at the end.
        writeZip(dl + QStringLiteral("/fulldisk.zip"), {{QStringLiteral("Short.gb"), QByteArray(12000, 's')}});
        {
            FullDisk full(8192);
            GameImporter::importNow({dl + QStringLiteral("/fulldisk.zip")}, games);
        }
        check(QFileInfo::exists(dl + QStringLiteral("/fulldisk.zip")), "disk full while unpacking: the archive stays");
    }
#endif

    // 3g-bis. A new game beside one whose name is taken (it may be another
    // version): the archive, the only copy of that one, stays.
    {
        const QByteArray cue("FILE \"%.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n");
        writeZip(dl + QStringLiteral("/pair.zip"), {{QStringLiteral("Mixed.cue"), QByteArray(cue).replace("%", "Mixed")},
                  {QStringLiteral("Mixed.bin"), ps1Track(301)},
                  {QStringLiteral("Newcomer.cue"), QByteArray(cue).replace("%", "Newcomer")},
                  {QStringLiteral("Newcomer.bin"), ps1Track()}});
        GameImporter::importNow({dl + QStringLiteral("/pair.zip")}, games);
        check(QFileInfo::exists(psx + QStringLiteral("/Newcomer/Newcomer.cue")) && QFileInfo::exists(dl + QStringLiteral("/pair.zip")),
              "archive with a game already there by name: the other added, the archive kept");
    }

    // 3h. An archive with a game and a BIOS that can't be placed (its folder
    // taken by a file): the archive stays where it was.
    {
        const QString biosDir = root + QStringLiteral("/Emuji/Bios");
        QDir().mkpath(biosDir);
        write(biosDir + QStringLiteral("/ps1"), "in the way");
        writeZip(dl + QStringLiteral("/withbios.zip"),
                 {{QStringLiteral("Biosgame.cue"), QByteArray("FILE \"Biosgame.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n")},
                  {QStringLiteral("Biosgame.bin"), ps1Track()},
                  {QStringLiteral("scph.bin"), ps1Bios(true)}});
        const QVariantList rs = GameImporter::importNow({dl + QStringLiteral("/withbios.zip")}, games);
        bool added = false, biosFailed = false;
        for (const QVariant &v : rs) {
            added |= v.toMap().value("status") == "added";
            biosFailed |= v.toMap().value("status") == "error";
        }
        check(added && biosFailed && QFileInfo::exists(dl + QStringLiteral("/withbios.zip")),
              "archive with a BIOS that can't be placed: the game added, the archive kept");
        QFile::remove(biosDir + QStringLiteral("/ps1"));
    }
    // 3j. A PS2 BIOS whose companion file can't be moved: nothing placed,
    // the archive kept; the next try places it all. With the BIOS already
    // there, missing companions are completed and one already there kept.
    {
        QByteArray ps2(4 * 1024 * 1024, '\0');
        ps2.replace(0x2000, 6, QByteArray("RESET\0", 6));
        ps2.replace(0x2010, 7, QByteArray("ROMDIR\0", 7));
        const QString ps2Dir = root + QStringLiteral("/Emuji/Bios/ps2");
        QDir().mkpath(ps2Dir + QStringLiteral("/SCPH-70004.nvm")); // in the way
        writeZip(dl + QStringLiteral("/ps2bios.zip"), {{QStringLiteral("SCPH-70004.bin"), ps2},
                                                       {QStringLiteral("SCPH-70004.nvm"), QByteArray("nvm")},
                                                       {QStringLiteral("SCPH-70004.mec"), QByteArray("mec")}});
        GameImporter::importNow({dl + QStringLiteral("/ps2bios.zip")}, games);
        check(!QFileInfo::exists(ps2Dir + QStringLiteral("/SCPH-70004.bin")) && QFileInfo::exists(dl + QStringLiteral("/ps2bios.zip")),
              "PS2 BIOS with a companion that can't be moved: the BIOS not placed, the archive kept");
        QDir(ps2Dir + QStringLiteral("/SCPH-70004.nvm")).removeRecursively();
        GameImporter::importNow({dl + QStringLiteral("/ps2bios.zip")}, games);
        check(read(ps2Dir + QStringLiteral("/SCPH-70004.bin")) == ps2 && read(ps2Dir + QStringLiteral("/SCPH-70004.nvm")) == "nvm"
                  && read(ps2Dir + QStringLiteral("/SCPH-70004.mec")) == "mec",
              "PS2 BIOS, tried again: the BIOS and its companions placed");
        QFile::remove(ps2Dir + QStringLiteral("/SCPH-70004.mec"));
        write(ps2Dir + QStringLiteral("/SCPH-70004.nvm"), "used: the console's settings");
        writeZip(dl + QStringLiteral("/ps2bios2.zip"), {{QStringLiteral("SCPH-70004.bin"), ps2},
                                                        {QStringLiteral("SCPH-70004.nvm"), QByteArray("nvm")},
                                                        {QStringLiteral("SCPH-70004.mec"), QByteArray("mec")}});
        GameImporter::importNow({dl + QStringLiteral("/ps2bios2.zip")}, games);
        check(read(ps2Dir + QStringLiteral("/SCPH-70004.mec")) == "mec"
                  && read(ps2Dir + QStringLiteral("/SCPH-70004.nvm")) == "used: the console's settings",
              "PS2 BIOS already there: a missing companion completed, the used .nvm kept");
    }

    // 3k. A .sbi in an archive with no game of its own: reported, and the
    // archive kept even though the game beside it was added.
    {
        writeZip(dl + QStringLiteral("/withsbi.zip"),
                 {{QStringLiteral("Sbigame.cue"), QByteArray("FILE \"Sbigame.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n")},
                  {QStringLiteral("Sbigame.bin"), ps1Track()},
                  {QStringLiteral("Nobody.sbi"), QByteArray("SBI\0", 4)}});
        const QVariantList rs = GameImporter::importNow({dl + QStringLiteral("/withsbi.zip")}, games);
        bool added = false;
        for (const QVariant &v : rs)
            added |= v.toMap().value("status") == "added";
        check(added && QFileInfo::exists(dl + QStringLiteral("/withsbi.zip")),
              "archive with a .sbi of no game in the library: the game added, the archive kept");
    }
    // 3l. A folder where the BIOS should go: an error, not "already there".
    {
        QByteArray ps2(4 * 1024 * 1024, '\0');
        ps2.replace(0x2000, 6, QByteArray("RESET\0", 6));
        ps2.replace(0x2010, 7, QByteArray("ROMDIR\0", 7));
        QDir().mkpath(root + QStringLiteral("/Emuji/Bios/ps2/SCPH-77777.bin"));
        write(dl + QStringLiteral("/SCPH-77777.bin"), ps2);
        const QVariantMap r = only(GameImporter::importNow({dl + QStringLiteral("/SCPH-77777.bin")}, games));
        check(r.value("status") == "error" && QFileInfo(dl + QStringLiteral("/SCPH-77777.bin")).isFile(),
              "a folder in the BIOS's place: an error, the file left where it was");
    }

    // 3i. Taking over a part folder of 0.35.12-0.35.16 cut short halfway
    // (one file already in data/, one still at the top, no mark yet): the
    // next import goes on from there and finishes it.
    {
        const QString game = psx + QStringLiteral("/Halfway");
        write(game + QStringLiteral("/Halfway (Disc 1).bin"), ps1Track());
        write(game + QStringLiteral(".emuji-part/data/Halfway (Disc 2).bin"), ps1Track());
        write(game + QStringLiteral(".emuji-part/Halfway (Disc 3).bin"), ps1Track(301));
        write(game + QStringLiteral(".emuji-part/.emuji-moving"), "");
        write(dl + QStringLiteral("/unrelated6.bin"), "x");
        GameImporter::importNow({dl + QStringLiteral("/unrelated6.bin")}, games);
        check(read(game + QStringLiteral("/Halfway (Disc 2).bin")) == ps1Track()
                  && read(game + QStringLiteral("/Halfway (Disc 3).bin")) == ps1Track(301)
                  && !QFileInfo::exists(game + QStringLiteral(".emuji-part")),
              "taking over an earlier version's part folder, cut short halfway: finished");
    }

    // 4. Tracks without a cue, in a zip with an entry trying to leave the folder.
    writeZip(dl + QStringLiteral("/game.zip"),
             {{QStringLiteral("Game (Track 01).bin"), ps1Track()},
              {QStringLiteral("Game (Track 02).bin"), QByteArray(2352 * 100, '\0')},
              {QStringLiteral("../../escaped.txt"), "x"},
              {QStringLiteral("readme.txt"), "hi"}});
    {
        const QVariantList rs = GameImporter::importNow({dl + QStringLiteral("/game.zip")}, games);
        bool added = false;
        for (const QVariant &v : rs)
            added |= v.toMap().value("status") == "added";
        check(added, "zip: game added");
        const QByteArray cue = read(psx + QStringLiteral("/Game/Game.cue"));
        check(cue.contains("TRACK 01 MODE2/2352") && cue.contains("TRACK 02 AUDIO"), "zip: cue written with data and audio tracks");
        check(QFileInfo::exists(psx + QStringLiteral("/Game/Game (Track 02).bin")), "zip: audio track beside the cue");
        bool escaped = false;
        for (const QString &p : {root + QStringLiteral("/escaped.txt"), root + QStringLiteral("/Emuji/escaped.txt"), dl + QStringLiteral("/escaped.txt"), QDir::tempPath() + QStringLiteral("/escaped.txt")})
            escaped |= QFileInfo::exists(p);
        check(!escaped, "zip: an entry with ../ is not written outside");
        check(!QFileInfo::exists(dl + QStringLiteral("/game.zip")), "zip: archive deleted");
        check(QDir(root).entryList({QStringLiteral("*.zip")}, QDir::Files).isEmpty() && [&] { QDirIterator it(root, {QStringLiteral("game*.zip")}, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories); return !it.hasNext(); }(),
              "zip: for good, not in the trash either");
        check(!rs.isEmpty() && rs.first().toMap().value("archiveDeleted") == QStringLiteral("game.zip"), "zip: and it is said");
    }

    // 5. A cue sheet whose files are missing is not a game.
    write(dl + QStringLiteral("/empty.cue"), "FILE \"missing.bin\" BINARY\n  TRACK 01 MODE2/2352\n");
    check(only(GameImporter::importNow({dl + QStringLiteral("/empty.cue")}, games)).value("status") == "unknown",
          "cue without its files: not a game");

    // 6. A .bin that isn't a disc stays where it is.
    write(dl + QStringLiteral("/random.bin"), QByteArray(2048 * 10, 'z'));
    check(only(GameImporter::importNow({dl + QStringLiteral("/random.bin")}, games)).value("status") == "unknown",
          "random .bin: not a game");
    check(QFileInfo::exists(dl + QStringLiteral("/random.bin")), "random .bin: left in place");

    // 7. BIOS files: real ones to Bios/, look-alikes left alone.
    const QString bios = root + QStringLiteral("/Emuji/Bios");
    write(dl + QStringLiteral("/ps1-real.bin"), ps1Bios(true));
    write(dl + QStringLiteral("/ps1-fake.bin"), ps1Bios(false));
    write(dl + QStringLiteral("/ps2-real.bin"), ps2Bios(true));
    write(dl + QStringLiteral("/ps2-fake.bin"), ps2Bios(false));
    check(only(GameImporter::importNow({dl + QStringLiteral("/ps1-real.bin")}, games)).value("status") == "bios"
              && QFileInfo::exists(bios + QStringLiteral("/ps1/scph5502.bin")),
          "PS1 BIOS: European one named scph5502.bin");
    check(only(GameImporter::importNow({dl + QStringLiteral("/ps1-fake.bin")}, games)).value("status") == "unknown",
          "PS1 look-alike (no version string): not a BIOS");
    check(only(GameImporter::importNow({dl + QStringLiteral("/ps2-real.bin")}, games)).value("status") == "bios"
              && QFileInfo::exists(bios + QStringLiteral("/ps2/ps2-real.bin")),
          "PS2 BIOS: to Bios/ps2");
    check(only(GameImporter::importNow({dl + QStringLiteral("/ps2-fake.bin")}, games)).value("status") == "unknown",
          "PS2 look-alike (no module table): not a BIOS");

    // 8. PS3 and PS Vita: games are folders, moved whole; firmware to Bios/.
    auto sfo = [](const QByteArray &title, const QByteArray &id) {
        // A PARAM.SFO with TITLE and TITLE_ID (utf8 strings).
        QList<QPair<QByteArray, QByteArray>> entries{{"TITLE", title}, {"TITLE_ID", id}};
        QByteArray keys, data, table;
        for (const auto &[k, v] : entries) {
            const QByteArray val = v + '\0';
            auto put16 = [&table](quint16 x) { table.append(char(x & 0xff)).append(char(x >> 8)); };
            auto put32 = [&table](quint32 x) { for (int i = 0; i < 4; ++i) table.append(char((x >> (8 * i)) & 0xff)); };
            put16(quint16(keys.size()));
            put16(0x0204);
            put32(quint32(val.size()));
            put32(quint32(val.size()));
            put32(quint32(data.size()));
            keys += k + '\0';
            data += val;
        }
        const quint32 keyOff = 20 + quint32(table.size()), dataOff = keyOff + quint32(keys.size());
        QByteArray head("\0PSF", 4);
        for (quint32 x : {0x101u, keyOff, dataOff, quint32(entries.size())})
            for (int i = 0; i < 4; ++i)
                head.append(char((x >> (8 * i)) & 0xff));
        return head + table + keys + data;
    };
    const QString ps3dir = dl + QStringLiteral("/Demo PS3 dump");
    write(ps3dir + QStringLiteral("/PS3_DISC.SFB"), QByteArray(".SFB") + QByteArray(0x200, '\0'));
    write(ps3dir + QStringLiteral("/PS3_GAME/PARAM.SFO"), sfo("Demo Game", "BLES00001"));
    write(ps3dir + QStringLiteral("/PS3_GAME/USRDIR/EBOOT.BIN"), QByteArray("SCE\0") + QByteArray(2048 * 10, 'e'));
    write(ps3dir + QStringLiteral("/PS3_GAME/USRDIR/data/track.bin"), QByteArray(2352 * 10, 'd'));
    check(SystemCatalog::instance().forFile(ps3dir + QStringLiteral("/PS3_DISC.SFB")) == SystemCatalog::instance().byId(QStringLiteral("ps3")),
          "PS3: PS3_DISC.SFB stands for the game");
    check(!SystemCatalog::instance().forFile(ps3dir + QStringLiteral("/PS3_GAME/USRDIR/data/track.bin"))
              && !SystemCatalog::instance().forFile(ps3dir + QStringLiteral("/PS3_GAME/PARAM.SFO")),
          "PS3: files inside the game folder are not games of their own");
    {
        const QVariantMap r = only(GameImporter::importNow({ps3dir}, games));
        const QString dest = games + QStringLiteral("/PlayStation 3/Demo Game");
        check(r.value("status") == "added" && QFileInfo::exists(dest + QStringLiteral("/PS3_GAME/USRDIR/data/track.bin"))
                  && QFileInfo::exists(dest + QStringLiteral("/PS3_DISC.SFB")),
              "PS3 folder: moved whole, named by its PARAM.SFO");
        check(!QFileInfo::exists(ps3dir), "PS3 folder: gone from Downloads");
    }
    const QString vitadir = dl + QStringLiteral("/PCSE00001");
    write(vitadir + QStringLiteral("/eboot.bin"), QByteArray("SCE\0") + QByteArray(4096, 'v'));
    write(vitadir + QStringLiteral("/sce_sys/param.sfo"), sfo("Vita Demo", "PCSE00001"));
    write(vitadir + QStringLiteral("/sce_module/libc.suprx"), QByteArray(1024, 'm'));
    {
        const QVariantMap r = only(GameImporter::importNow({vitadir + QStringLiteral("/eboot.bin")}, games));
        check(r.value("status") == "added" && r.value("system") == "PlayStation Vita"
                  && QFileInfo::exists(games + QStringLiteral("/PlayStation Vita/Vita Demo/sce_module/libc.suprx")),
              "Vita folder (eboot.bin picked): moved whole, named by its param.sfo");
    }
#ifndef _WIN32
    // A game file right in the home folder: the home folder is never moved.
    // (Windows takes the home folder from the system, not from HOME.)
    write(root + QStringLiteral("/home/PS3_DISC.SFB"), QByteArray(".SFB") + QByteArray(0x200, '\0'));
    write(root + QStringLiteral("/home/PS3_GAME/PARAM.SFO"), sfo("Stray", "BLES00002"));
    qputenv("HOME", QFile::encodeName(root + QStringLiteral("/home")));
    qputenv("USERPROFILE", QFile::encodeName(QDir::toNativeSeparators(root + QStringLiteral("/home")))); // Windows
    {
        const QVariantMap r = only(GameImporter::importNow({root + QStringLiteral("/home/PS3_DISC.SFB")}, games));
        check(r.value("status") == "unknown" && QFileInfo::exists(root + QStringLiteral("/home/PS3_DISC.SFB"))
                  && QFileInfo::exists(root + QStringLiteral("/home/secret.txt")),
              "PS3 game file in the home folder: nothing moved");
    }
    {
        // An EBOOT.PBP straight in the home folder: only it (and the files a
        // PSP game keeps beside it) go, not everything else there.
        const QByteArray param = sfo("Loose PSP", "ULES00001");
        QByteArray pbp("\0PBP\x00\x00\x01\x00", 8);
        for (int i = 0; i < 8; ++i) {
            const quint32 off = i == 0 ? 40 : 40 + quint32(param.size());
            pbp.append(reinterpret_cast<const char *>(&off), 4);
        }
        pbp += param + QByteArray(4096, 'e');
        write(root + QStringLiteral("/home/EBOOT.PBP"), pbp);
        write(root + QStringLiteral("/home/DOCUMENT.DAT"), "manual");
        write(root + QStringLiteral("/home/notes.txt"), "mine");
        const QVariantMap r = only(GameImporter::importNow({root + QStringLiteral("/home/EBOOT.PBP")}, games));
        check(r.value("status") == "added", "EBOOT.PBP in the home folder: added");
        check(QFileInfo::exists(root + QStringLiteral("/home/notes.txt")) && QFileInfo::exists(root + QStringLiteral("/home/secret.txt")),
              "EBOOT.PBP in the home folder: the other files stay");
        check(!QFileInfo::exists(root + QStringLiteral("/home/DOCUMENT.DAT")), "EBOOT.PBP in the home folder: its DOCUMENT.DAT goes with it");
    }
#endif
    // .pkg: the PS3 / PSP-Vita type in its header.
    write(dl + QStringLiteral("/game.pkg"), QByteArray("\x7FPKG\x00\x01\x00\x01", 8) + QByteArray(4096, 'p'));
    check(only(GameImporter::importNow({dl + QStringLiteral("/game.pkg")}, games)).value("system") == "PlayStation 3",
          "PS3 .pkg: added to PlayStation 3");
    // Firmware as Sony serves it.
    write(dl + QStringLiteral("/PS3UPDAT.PUP"), QByteArray("SCEUF\0\0\0") + QByteArray(4096, 'f'));
    write(dl + QStringLiteral("/PSP2UPDAT.PUP"), QByteArray("SCEUF\0\0\0") + QByteArray(4096, 'g'));
    write(dl + QStringLiteral("/PS3UPDAT (1).PUP"), QByteArray("SCEUF\0\0\0") + QByteArray(64, 'h'));
    check(only(GameImporter::importNow({dl + QStringLiteral("/PS3UPDAT.PUP")}, games)).value("status") == "bios"
              && QFileInfo::exists(bios + QStringLiteral("/ps3/PS3UPDAT.PUP")),
          "PS3 firmware: to Bios/ps3");
    check(only(GameImporter::importNow({dl + QStringLiteral("/PSP2UPDAT.PUP")}, games)).value("status") == "bios"
              && QFileInfo::exists(bios + QStringLiteral("/psvita/PSP2UPDAT.PUP")),
          "PS Vita firmware: to Bios/psvita");
    check(only(GameImporter::importNow({dl + QStringLiteral("/PS3UPDAT (1).PUP")}, games)).value("status") == "biosExists",
          "PS3UPDAT (1).PUP: recognised, the one in Bios/ kept");
    {
        // The core finds the firmware in its system folder (the console's
        // storage, in the user's save folder), linked to Bios/.
        qputenv("EMUJI_DATA_DIR", QFile::encodeName(root + QStringLiteral("/Emuji")));
        const emuji::SystemDef *ps3 = SystemCatalog::instance().byId(QStringLiteral("ps3"));
        const emuji::SystemDef *vita = SystemCatalog::instance().byId(QStringLiteral("psvita"));
        check(emuji::SystemCatalog::biosProblem(*ps3).isEmpty(), "PS3: firmware present, no warning");
        check(emuji::SystemCatalog::biosProblem(*vita).contains(QStringLiteral("PSP2UPDAT_PREINST.PUP")),
              "PS Vita: the missing PSP2UPDAT_PREINST.PUP is named");
        const QString sys = emuji::Paths::systemDir(*ps3);
        const QString link = sys + QStringLiteral("/PS3UPDAT.PUP");
        check(sys == root + QStringLiteral("/Emuji/ps3")
                  && emuji::platform::linkTarget(link) == bios + QStringLiteral("/ps3/PS3UPDAT.PUP")
                  && read(link) == read(bios + QStringLiteral("/ps3/PS3UPDAT.PUP")),
              "PS3: system folder in the saves, firmware linked from Bios/");
        const QString vsys = emuji::Paths::systemDir(*vita);
        check(!emuji::platform::linkTarget(vsys + QStringLiteral("/vita3k/PSP2UPDAT.PUP")).isEmpty()
                  && !QFileInfo::exists(vsys + QStringLiteral("/vita3k/PSP2UPDAT_FONT.PUP")),
              "PS Vita: firmware linked into vita3k/, only what is there");
    }

    {
        // 3DS: a cartridge dump (NCSD, game partition at 0x4000) and a .cxi;
        // the product code read, encryption told apart.
        auto ncch = [](bool decrypted) {
            QByteArray h(0x200, '\0');
            h.replace(0x100, 4, "NCCH");
            h.replace(0x150, 10, "CTR-P-BZLP");
            h[0x18F] = char(decrypted ? 0x04 : 0x00);
            return h;
        };
        QByteArray cci(0x4000, '\0');
        cci.replace(0x100, 4, "NCSD");
        cci[0x120] = char(0x20); // 0x20 media units of 0x200 bytes: 0x4000
        write(dl + QStringLiteral("/zelda.cci"), cci + ncch(true));
        write(dl + QStringLiteral("/zelda-enc.3ds"), cci + ncch(false));
        write(dl + QStringLiteral("/game.cxi"), ncch(true));
        const auto d = emuji::disc::ctrHeader(dl + QStringLiteral("/zelda.cci"));
        check(d.valid && !d.encrypted && d.productCode == u"CTR-P-BZLP", "3DS: decrypted dump, product code read");
        check(emuji::disc::ctrHeader(dl + QStringLiteral("/zelda-enc.3ds")).encrypted, "3DS: encrypted dump recognised");
        check(emuji::disc::ctrHeader(dl + QStringLiteral("/game.cxi")).productCode == u"CTR-P-BZLP", "3DS: .cxi read");
        check(!emuji::disc::ctrHeader(dl + QStringLiteral("/random.bin")).valid, "3DS: other files are not 3DS games");
        check(SystemCatalog::instance().forFile(dl + QStringLiteral("/zelda.cci")) == SystemCatalog::instance().byId(QStringLiteral("3ds")),
              "3DS: .cci belongs to the 3DS");
    }

    {
        // Libraries by bare name, as Emuji asks for the Vulkan driver: on
        // Windows a wrong flag made every such load fail, and Vulkan was
        // never offered to PS3 and Vita games (0.33.5).
#ifdef _WIN32
        const char *system = "kernel32.dll";
        const QString full = QStringLiteral("C:/Windows/System32/kernel32.dll");
#elif defined(__APPLE__)
        const char *system = "libSystem.B.dylib";
        const QString full;
#else
        const char *system = "libc.so.6";
        const QString full;
#endif
        void *lib = emuji::platform::openLibrary(QString::fromLatin1(system));
        check(lib != nullptr, "system library by bare name");
        emuji::platform::closeLibrary(lib);
        if (!full.isEmpty()) {
            void *byPath = emuji::platform::openLibrary(full);
            check(byPath != nullptr, "system library by full path");
            emuji::platform::closeLibrary(byPath);
        }
    }

    // Emuji's language reaches the emulators of these systems through their
    // own option: each must have a value for every language Emuji offers.
    for (const char *id : {"nds", "3ds", "gc", "wii", "psp", "ps3", "psvita"}) {
        const emuji::SystemDef *sys = emuji::SystemCatalog::instance().byId(QString::fromLatin1(id));
        bool complete = sys && !sys->languageKey.isEmpty();
        for (const char *lang : {"en", "it", "fr", "de", "es"})
            complete = complete && !sys->languageValues.value(QString::fromLatin1(lang)).isEmpty();
        check(complete, QStringLiteral("language option for %1 covers every language").arg(QLatin1String(id)));
    }

#ifdef __linux__
    // The disk fills up just when the cue sheet is written: the game isn't
    // added, the library has no trace of it, and the files it was made of are
    // where they were. With room again, the same import works.
    {
        const QString from = dl + QStringLiteral("/full");
        const QString made = from + QStringLiteral("/Full One.bin");
        write(made, ps1Track());
        const QString cue = from + QStringLiteral("/Full Two.cue");
        const QByteArray sheet = "FILE \"FULL TWO.BIN\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n";
        write(cue, sheet);
        write(from + QStringLiteral("/Full Two.bin"), ps1Track());
        const struct { QString file, name; const char *what; } cases[] = {
            {made, QStringLiteral("Full One"), "a cue sheet made by Emuji"},
            {cue, QStringLiteral("Full Two"), "a cue sheet corrected by Emuji"}};
        for (const auto &c : cases) {
            QVariantMap r;
            {
                const FullDisk full(20); // room for Emuji's mark, not for a cue sheet
                r = only(GameImporter::importNow({c.file}, games));
            }
            check(r.value("status") == "error", QStringLiteral("full disk, %1: reported").arg(QLatin1String(c.what)));
            check(QDir(psx).entryList({c.name + u'*'}, QDir::AllEntries | QDir::Hidden).isEmpty(),
                  QStringLiteral("full disk, %1: nothing left in the library").arg(QLatin1String(c.what)));
            check(read(from + u'/' + c.name + QStringLiteral(".bin")) == ps1Track() && read(cue) == sheet,
                  QStringLiteral("full disk, %1: the originals are untouched").arg(QLatin1String(c.what)));
            r = only(GameImporter::importNow({c.file}, games));
            check(r.value("status") == "added" && QFileInfo::exists(psx + u'/' + c.name + u'/' + c.name + QStringLiteral(".cue")),
                  QStringLiteral("full disk, %1: works when there is room again").arg(QLatin1String(c.what)));
        }
    }
#endif

    out << (failures ? QStringLiteral("%1 check(s) failed\n").arg(failures) : QStringLiteral("all checks passed\n"));
    return failures ? 1 : 0;
}
