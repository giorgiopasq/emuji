// SPDX-License-Identifier: GPL-3.0-or-later
// Library housekeeping: removing a game (to the trash or for good), a game
// moved into another folder found again, a cover image beside the game used.
#include <QDir>
#include <QFile>
#include <QLocale>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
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
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(root + QStringLiteral("/home/.config")));
    qputenv("XDG_CACHE_HOME", QFile::encodeName(root + QStringLiteral("/home/.cache")));
    QGuiApplication app(argc, argv);
    const QString games = root + QStringLiteral("/Games"), saves = root + QStringLiteral("/Saves");
    touch(games + QStringLiteral("/Game Boy/Zelda.gb"), QByteArray(32768, 'z'));
    touch(games + QStringLiteral("/Game Boy/Zelda.txt"));            // same name: the user's, stays
    touch(games + QStringLiteral("/Game Boy/Mario.gb"), QByteArray(32768, 'm'));
    touch(games + QStringLiteral("/Game Boy/Pokemon Ultra Sun.gb"), QByteArray(32768, 'p')); // a title shown in Emuji's language
    touch(games + QStringLiteral("/NES/Metroid/Metroid.nes"), QByteArray(40976, 'n'));
    touch(games + QStringLiteral("/NES/Kid Icarus/Kid Icarus.nes"), QByteArray(40976, 'k'));
    touch(games + QStringLiteral("/GBA/Pack/One.gba"), QByteArray(65536, '1'));
    touch(games + QStringLiteral("/GBA/Pack/Two.gba"), QByteArray(65536, '2'));
    touch(saves + QStringLiteral("/gb/Zelda.srm"));
    touch(games + QStringLiteral("/Game Boy/Tetris/Tetris.gb"), QByteArray(32768, 't'));
    auto picture = [](const QString &path) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QImage img(40, 60, QImage::Format_RGB32);
        img.fill(Qt::darkBlue);
        img.save(path);
    };
    picture(games + QStringLiteral("/Game Boy/Tetris/my scan.jpg"));   // the only image in its own folder
    touch(games + QStringLiteral("/Game Boy/Kirby.gb"), QByteArray(32768, 'k'));
    picture(games + QStringLiteral("/Game Boy/Kirby.png"));            // same name, beside it
    // A downloaded box and an image that merely came with the game: the box.
    touch(games + QStringLiteral("/Game Boy/Zelda DX/Zelda DX.gb"), QByteArray(32768, 'd'));
    picture(games + QStringLiteral("/Game Boy/Zelda DX/whatever.png"));
    // An image Qt cannot read (a broken or unsupported file): never the cover.
    touch(games + QStringLiteral("/Game Boy/Wario/Wario.gb"), QByteArray(32768, 'w'));
    touch(games + QStringLiteral("/Game Boy/Wario/box.webp"), "not really an image");
    Paths::configure(saves, {});

    LibraryModel model;
    // (after the model: a new cover cache starts empty)
    picture(root + QStringLiteral("/home/.cache/emuji/covers/gb/Zelda DX.png"));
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
        static bool partChecked = false;
        if (!partChecked) {
            partChecked = true;
            check(coverOf(games + QStringLiteral("/Game Boy/Half.emuji-part/data/Half.gb")) == u"(not in the library)",
                  "a game still being copied in (.emuji-part) is not listed");
            check(coverOf(games + QStringLiteral("/Game Boy/My.emuji-parts/Own.gb")) != u"(not in the library)",
                  "a folder of the user's with .emuji-part inside its name is listed");
            check(coverOf(games + QStringLiteral("/Game Boy/Old.emuji-part/Old.gb")) != u"(not in the library)",
                  "a folder of the user's named *.emuji-part (no mark of Emuji's) is listed");
        }
        if (step == 0) {
            step = 1;
            check(coverOf(games + QStringLiteral("/Game Boy/Tetris/Tetris.gb")).endsWith(u"my%20scan.jpg")
                      || coverOf(games + QStringLiteral("/Game Boy/Tetris/Tetris.gb")).endsWith(u"my scan.jpg"),
                  "cover: the only image in the game's own folder");
            check(coverOf(games + QStringLiteral("/Game Boy/Kirby.gb")).endsWith(u"Kirby.png"), "cover: image of the same name");
            check(!coverOf(games + QStringLiteral("/Game Boy/Mario.gb")).contains(u"Kirby"), "cover: not another game's image");
            check(coverOf(games + QStringLiteral("/Game Boy/Wario/Wario.gb")).isEmpty(), "cover: an unreadable image is not used");
#ifdef __linux__ // (elsewhere no variable says where the covers go)
            check(coverOf(games + QStringLiteral("/Game Boy/Zelda DX/Zelda DX.gb")).endsWith(u"covers/gb/Zelda DX.png"),
                  "cover: the downloaded box over an image that came with the game");
#endif
            // Names: release tags off the file name; the user's own name kept.
            check(LibraryModel::cleanTitle(QStringLiteral("Final Fantasy XIII (Europe, Australia) (En,Fr,De,Es,It)"))
                      == u"Final Fantasy XIII", "title: release tags dropped");
            check(LibraryModel::cleanTitle(QStringLiteral("Final Fantasy XIII.dec")) == u"Final Fantasy XIII"
                      && LibraryModel::cleanTitle(QStringLiteral("Game (Decrypted)")) == u"Game"
                      && LibraryModel::cleanTitle(QStringLiteral("Codec")) == u"Codec",
                  "title: what dumping tools add dropped, words left alone");
            const QString kirby = games + QStringLiteral("/Game Boy/Kirby.gb");
            model.renameGame(kirby, QStringLiteral("Kirby's Dream Land"));
            check(model.titleFor(kirby) == u"Kirby's Dream Land" && model.hasUserTitle(kirby), "title: renamed by the user");
            model.renameGame(kirby, QString());
            check(model.titleFor(kirby) == u"Kirby" && !model.hasUserTitle(kirby), "title: empty gives the automatic name back");
            model.renameGame(kirby, QStringLiteral("Kirby's Dream Land"));
            // The automatic name, shown in Emuji's language, confirmed in
            // Rename unchanged: not a name of the user's, so it still follows
            // the language.
            {
                const QString pokemon = games + QStringLiteral("/Game Boy/Pokemon Ultra Sun.gb");
                QLocale::setDefault(QLocale(QStringLiteral("it_IT")));
                model.languageChanged();
                check(model.titleFor(pokemon) == u"Pokemon Ultrasole", "title: shown in Emuji's language (Italian)");
                model.renameGame(pokemon, QStringLiteral("Pokemon Ultrasole"));
                check(!model.hasUserTitle(pokemon), "title: the shown name confirmed unchanged is not the user's");
                QLocale::setDefault(QLocale(QStringLiteral("en_US")));
                model.languageChanged();
                check(model.titleFor(pokemon) == u"Pokemon Ultra Sun", "title: still follows the language after that");
            }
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
        QTimer::singleShot(500, &app, [&] {
            auto there = [&games](const char *p) { return QFileInfo::exists(games + u'/' + QLatin1String(p)); };
            check(model.removeGame(games + QStringLiteral("/Game Boy/Zelda.gb"), games).isEmpty(), "loose game removed");
            check(!there("Game Boy/Zelda.gb") && there("Game Boy/Zelda.txt"), "its file gone, the notes of the same name still there");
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
#ifdef __linux__ // (a Mac's is the user's, and nobody may look into it)
            check(trash.exists(QStringLiteral("Zelda.gb")) && trash.exists(QStringLiteral("Metroid")), "in the trash");
#endif
            app.exit(bad ? 1 : 0);
        });
    });
    picture(games + QStringLiteral("/Game Boy/Half.emuji-part/data/unused.png")); // makes the folder
    {
        QFile mark(games + QStringLiteral("/Game Boy/Half.emuji-part/.emuji-temporary"));
        mark.open(QIODevice::WriteOnly);
        mark.write("emuji\n");
    }
    {
        QFile half(games + QStringLiteral("/Game Boy/Half.emuji-part/data/Half.gb"));
        half.open(QIODevice::WriteOnly);
        half.write("half");
    }
    {
        QDir().mkpath(games + QStringLiteral("/Game Boy/Old.emuji-part"));
        QFile old(games + QStringLiteral("/Game Boy/Old.emuji-part/Old.gb"));
        old.open(QIODevice::WriteOnly);
        old.write("old");
        old.close();
        QDir().mkpath(games + QStringLiteral("/Game Boy/My.emuji-parts"));
        QFile own(games + QStringLiteral("/Game Boy/My.emuji-parts/Own.gb"));
        own.open(QIODevice::WriteOnly);
        own.write("own");
    }
    model.rescan(games);
    return app.exec();
}
