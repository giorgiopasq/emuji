// SPDX-License-Identifier: GPL-3.0-or-later
// Moving (or copying) the Emuji folder must not leave an emulator pointed at
// the old place: RPCS3's vfs.yml goes before a PS3 start (the core writes it
// again with the folder it is given), Vita3K's storage_location.txt is made
// to name the folder in use (or it would move "its" data from the old copy
// over the new one).
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <cstdio>

#include "core/SystemCatalog.h"

using namespace emuji;

namespace {

void write(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    f.open(QIODevice::WriteOnly);
    f.write(data);
}

QByteArray read(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

bool copyTree(const QString &from, const QString &to)
{
    QDir().mkpath(to);
    for (const QFileInfo &e : QDir(from).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden)) {
        const QString target = to + u'/' + e.fileName();
        if (e.isDir() && !e.isSymLink()) {
            if (!copyTree(e.absoluteFilePath(), target))
                return false;
        } else if (!QFile::copy(e.absoluteFilePath(), target)) {
            return false;
        }
    }
    return true;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    int bad = 0;
    auto check = [&bad](bool ok, const char *what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        bad += ok ? 0 : 1;
    };
    QTemporaryDir tmp;
    qputenv("XDG_DATA_HOME", QFile::encodeName(tmp.filePath(QStringLiteral("xdg"))));
    const SystemDef *ps3 = SystemCatalog::instance().byId(QStringLiteral("ps3"));
    const SystemDef *vita = SystemCatalog::instance().byId(QStringLiteral("psvita"));
    if (!ps3 || !vita)
        return 2;

    // The folder where it was first: both emulators have written their paths.
    const QString oldRoot = tmp.filePath(QStringLiteral("Old/Emuji"));
    Paths::configure(oldRoot + QStringLiteral("/Saves"), oldRoot + QStringLiteral("/Bios"));
    const QString oldPs3 = Paths::systemDir(*ps3);
    const QString oldVita = Paths::systemDir(*vita);
    write(oldPs3 + QStringLiteral("/rpcs3/config/vfs.yml"),
          "$(EmulatorDir): " + oldPs3.toUtf8() + "/rpcs3/\n/dev_hdd0/: $(EmulatorDir)dev_hdd0/\n");
    write(oldPs3 + QStringLiteral("/rpcs3/dev_hdd0/home/00000001/savedata/GAME/SAVE.DAT"), "save");
    write(oldVita + QStringLiteral("/vita3k/storage_location.txt"), oldVita.toUtf8() + "/vita3k\n");
    write(oldVita + QStringLiteral("/vita3k/ux0/user/00/savedata/PCSB00000/save.bin"), "newer save");

    // Copied elsewhere, the old folder left behind (the worst case), and
    // Emuji told where it is now (Settings: Change...).
    const QString newRoot = tmp.filePath(QStringLiteral("Synced/Emuji"));
    check(copyTree(oldRoot, newRoot), "the folder copied");
    Paths::configure(newRoot + QStringLiteral("/Saves"), newRoot + QStringLiteral("/Bios"));
    const QString newPs3 = Paths::systemDir(*ps3);
    const QString newVita = Paths::systemDir(*vita);
    check(newPs3 != oldPs3 && newPs3.startsWith(newRoot), "PS3's folder is in the new place");

    Paths::prepareStart(*ps3);
    check(!QFileInfo::exists(newPs3 + QStringLiteral("/rpcs3/config/vfs.yml")),
          "PS3: the vfs.yml naming the old place is gone before the start");
    check(read(newPs3 + QStringLiteral("/rpcs3/dev_hdd0/home/00000001/savedata/GAME/SAVE.DAT")) == "save",
          "PS3: the saves are untouched");
    check(QFileInfo::exists(oldPs3 + QStringLiteral("/rpcs3/config/vfs.yml")), "PS3: nothing touched in the old folder");

    Paths::prepareStart(*vita);
    check(read(newVita + QStringLiteral("/vita3k/storage_location.txt")) == newVita.toUtf8() + "/vita3k\n",
          "Vita: the storage note names the folder in use, exactly as the core is given it");
    check(read(newVita + QStringLiteral("/vita3k/ux0/user/00/savedata/PCSB00000/save.bin")) == "newer save",
          "Vita: the saves are untouched");
    check(read(oldVita + QStringLiteral("/vita3k/storage_location.txt")) == oldVita.toUtf8() + "/vita3k\n",
          "Vita: nothing touched in the old folder");

    // A first start, nothing written yet: the note is made, nothing fails.
    const QString freshRoot = tmp.filePath(QStringLiteral("Fresh/Emuji"));
    Paths::configure(freshRoot + QStringLiteral("/Saves"), freshRoot + QStringLiteral("/Bios"));
    Paths::prepareStart(*ps3);
    Paths::prepareStart(*vita);
    check(read(Paths::systemDir(*vita) + QStringLiteral("/vita3k/storage_location.txt"))
              == Paths::systemDir(*vita).toUtf8() + "/vita3k\n",
          "first start: the note is written");
    return bad ? 1 : 0;
}
