// SPDX-License-Identifier: GPL-3.0-or-later
// Remove a game from the library: its files (its own folder, when it has
// one) go to the trash; other games, their folders and the saves stay.
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QTimer>

#include <cstdio>

#include "core/SystemCatalog.h"
#include "library/LibraryModel.h"

using namespace emuji;

static void touch(const QString &path, const QByteArray &data = "x")
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    f.open(QIODevice::WriteOnly);
    f.write(data);
}

int main(int argc, char **argv)
{
    const QString root = QDir::tempPath() + QStringLiteral("/emuji-remove-test");
    QDir(root).removeRecursively();
    // The trash of this test: in its own home.
    qputenv("HOME", QFile::encodeName(root + QStringLiteral("/home")));
    qputenv("XDG_DATA_HOME", QFile::encodeName(root + QStringLiteral("/home/.local/share")));
    QGuiApplication app(argc, argv);
    const QString games = root + QStringLiteral("/Games"), saves = root + QStringLiteral("/Saves");
    touch(games + QStringLiteral("/Game Boy/Zelda.gb"), QByteArray(32768, 'z'));
    touch(games + QStringLiteral("/Game Boy/Zelda.txt"));            // same name: goes with it
    touch(games + QStringLiteral("/Game Boy/Mario.gb"), QByteArray(32768, 'm'));
    touch(games + QStringLiteral("/NES/Metroid/Metroid.nes"), QByteArray(40976, 'n'));
    touch(games + QStringLiteral("/NES/Metroid/manual.pdf"));
    touch(games + QStringLiteral("/NES/Kid Icarus/Kid Icarus.nes"), QByteArray(40976, 'k'));
    touch(games + QStringLiteral("/GBA/Pack/One.gba"), QByteArray(65536, '1'));
    touch(games + QStringLiteral("/GBA/Pack/Two.gba"), QByteArray(65536, '2'));
    touch(saves + QStringLiteral("/gb/Zelda.srm"));
    Paths::configure(saves, {});

    LibraryModel model;
    model.setCoverFetching(false);
    bool done = false;
    QObject::connect(&model, &LibraryModel::scanningChanged, &app, [&] {
        if (model.scanning() || done)
            return;
        done = true;
        QTimer::singleShot(500, &app, [&] {
            int bad = 0;
            auto check = [&bad](bool ok, const char *what) {
                std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
                bad += ok ? 0 : 1;
            };
            auto there = [&games](const char *p) { return QFileInfo::exists(games + u'/' + QLatin1String(p)); };
            check(model.removeGame(games + QStringLiteral("/Game Boy/Zelda.gb"), games).isEmpty(), "loose game removed");
            check(!there("Game Boy/Zelda.gb") && !there("Game Boy/Zelda.txt"), "its file and the one of the same name gone");
            check(there("Game Boy/Mario.gb"), "the other game in the folder stays");
            check(model.removeGame(games + QStringLiteral("/NES/Metroid/Metroid.nes"), games).isEmpty()
                      && !there("NES/Metroid") && there("NES"), "game in its own folder: the folder goes, NES/ stays");
            check(model.removeGame(games + QStringLiteral("/GBA/Pack/One.gba"), games).isEmpty()
                      && !there("GBA/Pack/One.gba") && there("GBA/Pack/Two.gba"), "shared folder: only that game goes");
            check(model.removeGame(games + QStringLiteral("/NES/Kid Icarus/Kid Icarus.nes"), games, true).isEmpty()
                      && !there("NES/Kid Icarus")
                      && !QFileInfo::exists(root + QStringLiteral("/home/.local/share/Trash/files/Kid Icarus")),
                  "deleted for good: gone, not in the trash");
            check(!model.removeGame(root + QStringLiteral("/elsewhere.gb"), games).isEmpty(), "unknown path refused");
            check(QFileInfo::exists(saves + QStringLiteral("/gb/Zelda.srm")), "saves stay");
            const QDir trash(root + QStringLiteral("/home/.local/share/Trash/files"));
            check(trash.exists(QStringLiteral("Zelda.gb")) && trash.exists(QStringLiteral("Metroid")), "in the trash");
            app.exit(bad ? 1 : 0);
        });
    });
    model.rescan(games);
    return app.exec();
}
