// SPDX-License-Identifier: GPL-3.0-or-later
// Rename a ROM: its saves, quick saves and chosen cover must follow it.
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
    QGuiApplication app(argc, argv);
    const QString root = QDir::tempPath() + QStringLiteral("/emuji-rename-test");
    QDir(root).removeRecursively();
    const QString games = root + QStringLiteral("/Games"), saves = root + QStringLiteral("/Saves");
    touch(games + QStringLiteral("/Old Name.gb"), QByteArray(32768, 'g'));
    touch(games + QStringLiteral("/Other.gb"), QByteArray(32768, 'o'));
    touch(saves + QStringLiteral("/gb/Old Name.srm"));
    touch(saves + QStringLiteral("/gb/Old Name_1.mcd"));
    touch(saves + QStringLiteral("/gb/Old Name Plus.srm")); // must NOT move
    touch(saves + QStringLiteral("/gb/States/Old Name/auto.state"));
    touch(saves + QStringLiteral("/gb/Covers/Old Name.png"));
    Paths::configure(saves, {});

    LibraryModel model;
    model.setCoverFetching(false);
    int step = 0;
    int renamed = 0;
    bool waited = false;
    QObject::connect(&model, &LibraryModel::gamesRenamed, &app, [&](int n) { renamed = n; });
    auto next = [&] {
        if (step == 0) { // first scan: indexes the games
            step = 1;
            QTimer::singleShot(1500, &app, [&] {
                QFile::rename(games + QStringLiteral("/Old Name.gb"), games + QStringLiteral("/New Name.gb"));
                model.setPlaying(true); // a game is running: nothing moves under it
                model.rescan(games);
            });
        } else if (step == 1) {
            step = 2;
            QTimer::singleShot(1500, &app, [&] {
                waited = renamed == 0 && QFileInfo::exists(saves + QStringLiteral("/gb/Old Name.srm"));
                std::printf("%s while a game runs, saves stay where they are\n", waited ? "ok  " : "FAIL");
                model.setPlaying(false);
            });
            QTimer::singleShot(2500, &app, [&] {
                const QStringList expect = {
                    QStringLiteral("/gb/New Name.srm"), QStringLiteral("/gb/New Name_1.mcd"),
                    QStringLiteral("/gb/Old Name Plus.srm"), QStringLiteral("/gb/States/New Name/auto.state"),
                    QStringLiteral("/gb/Covers/New Name.png"), QStringLiteral("/library.json")};
                bool ok = renamed == 1 && waited;
                for (const QString &e : expect) {
                    const bool there = QFileInfo::exists(saves + e);
                    std::printf("%s %s\n", there ? "ok  " : "MISS", qPrintable(e));
                    ok = ok && there;
                }
                const bool oldGone = !QFileInfo::exists(saves + QStringLiteral("/gb/Old Name.srm"));
                std::printf("old save gone: %d, renamed signal: %d\n", oldGone, renamed);
                app.exit(ok && oldGone ? 0 : 1);
            });
        }
    };
    QObject::connect(&model, &LibraryModel::scanningChanged, &app, [&] {
        if (!model.scanning())
            next();
    });
    model.rescan(games);
    return app.exec();
}
