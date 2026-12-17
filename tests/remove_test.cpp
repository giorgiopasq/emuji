// SPDX-License-Identifier: GPL-3.0-or-later
// Library housekeeping: removing a game (to the trash or for good), a game
// moved into another folder found again, a cover image beside the game used.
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
    touch(games + QStringLiteral("/Game Boy/Tetris/Tetris.gb"), QByteArray(32768, 't'));
    touch(games + QStringLiteral("/Game Boy/Tetris/my scan.jpg"));   // the only image in its own folder
    touch(games + QStringLiteral("/Game Boy/Kirby.gb"), QByteArray(32768, 'k'));
    touch(games + QStringLiteral("/Game Boy/Kirby.png"));            // same name, beside it
    Paths::configure(saves, {});

    LibraryModel model;
    model.setCoverFetching(false);
    int step = 0;
    int bad = 0;
    auto check = [&bad](bool ok, const char *what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        bad += ok ? 0 : 1;
    };
    auto coverOf = [&model](const QString &path) {
        for (int i = 0; i < model.rowCount(); ++i)
            if (model.data(model.index(i), LibraryModel::PathRole).toString() == path)
                return model.data(model.index(i), LibraryModel::CoverRole).toString();
        return QStringLiteral("(not in the library)");
    };
    QObject::connect(&model, &LibraryModel::scanningChanged, &app, [&] {
        if (model.scanning())
            return;
        if (step == 0) {
            step = 1;
            check(coverOf(games + QStringLiteral("/Game Boy/Tetris/Tetris.gb")).endsWith(u"my%20scan.jpg")
                      || coverOf(games + QStringLiteral("/Game Boy/Tetris/Tetris.gb")).endsWith(u"my scan.jpg"),
                  "cover: the only image in the game's own folder");
            check(coverOf(games + QStringLiteral("/Game Boy/Kirby.gb")).endsWith(u"Kirby.png"), "cover: image of the same name");
            check(!coverOf(games + QStringLiteral("/Game Boy/Mario.gb")).contains(u"Kirby"), "cover: not another game's image");
            // Names: release tags off the file name; the user's own name kept.
            check(LibraryModel::cleanTitle(QStringLiteral("Final Fantasy XIII (Europe, Australia) (En,Fr,De,Es,It)"))
                      == u"Final Fantasy XIII", "title: release tags dropped");
            const QString kirby = games + QStringLiteral("/Game Boy/Kirby.gb");
            model.renameGame(kirby, QStringLiteral("Kirby's Dream Land"));
            check(model.titleFor(kirby) == u"Kirby's Dream Land" && model.hasUserTitle(kirby), "title: renamed by the user");
            model.renameGame(kirby, QString());
            check(model.titleFor(kirby) == u"Kirby" && !model.hasUserTitle(kirby), "title: empty gives the automatic name back");
            model.renameGame(kirby, QStringLiteral("Kirby's Dream Land"));
            // Moved into a folder of its own behind Emuji's back.
            QDir().mkpath(games + QStringLiteral("/Game Boy/Mario"));
            QFile::rename(games + QStringLiteral("/Game Boy/Mario.gb"), games + QStringLiteral("/Game Boy/Mario/Mario.gb"));
            model.rescan(games);
            return;
        }
        if (step != 1)
            return;
        step = 2;
        check(model.titleFor(games + QStringLiteral("/Game Boy/Kirby.gb")) == u"Kirby's Dream Land",
              "title: the user's name survives a rescan");
        check(model.movedGame(games + QStringLiteral("/Game Boy/Mario.gb"), QStringLiteral("Mario"))
                  == games + QStringLiteral("/Game Boy/Mario/Mario.gb"), "moved game found in its new folder");
        QTimer::singleShot(500, &app, [&] {
            auto there = [&games](const char *p) { return QFileInfo::exists(games + u'/' + QLatin1String(p)); };
            check(model.removeGame(games + QStringLiteral("/Game Boy/Zelda.gb"), games).isEmpty(), "loose game removed");
            check(!there("Game Boy/Zelda.gb") && !there("Game Boy/Zelda.txt"), "its file and the one of the same name gone");
            check(there("Game Boy/Mario/Mario.gb"), "the other game stays");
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
