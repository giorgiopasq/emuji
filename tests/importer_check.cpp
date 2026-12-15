// SPDX-License-Identifier: GPL-3.0-or-later
// importer_check: automatic checks of "Add games", run by ctest and the CI.
// Builds small fake games, BIOS files and archives in a temporary folder,
// imports them and checks where every file ended up. Exit code 0 = all good.
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextStream>
#include <QVariantMap>

#include <archive.h>
#include <archive_entry.h>

#include "library/GameImporter.h"

using emuji::GameImporter;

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
        check(read(psx + QStringLiteral("/Tekken/Tekken.cue")).contains("FILE \"Tekken.bin\""), "cue + bin: name case fixed in the cue");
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
        check(!QFileInfo::exists(dl + QStringLiteral("/game.zip")), "zip: archive gone to the trash");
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

    out << (failures ? QStringLiteral("%1 check(s) failed\n").arg(failures) : QStringLiteral("all checks passed\n"));
    return failures ? 1 : 0;
}
