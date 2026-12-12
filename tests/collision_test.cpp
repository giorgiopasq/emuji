// SPDX-License-Identifier: GPL-3.0-or-later
// Two different games with the same file name in different folders get
// "<folder> - <name>" save names; the saves of the one that was there first
// follow it to its new name.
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
    const QString root = QDir::tempPath() + QStringLiteral("/emuji-collision-test");
    QDir(root).removeRecursively();
    const QString games = root + QStringLiteral("/Games"), saves = root + QStringLiteral("/Saves");
    touch(games + QStringLiteral("/Final Fantasy VII/disc1.gb"), QByteArray(4096, 'f'));
    touch(saves + QStringLiteral("/gb/disc1.srm"), "ff7 save");
    Paths::configure(saves, {});

    LibraryModel model;
    model.setCoverFetching(false);
    int step = 0;
    QObject::connect(&model, &LibraryModel::scanningChanged, &app, [&] {
        if (model.scanning())
            return;
        if (step == 0) {
            step = 1;
            QTimer::singleShot(1000, &app, [&] {
                touch(games + QStringLiteral("/Metal Gear Solid/disc1.gb"), QByteArray(4096, 'm'));
                model.rescan(games);
            });
        } else {
            QTimer::singleShot(1000, &app, [&] {
                QStringList ids;
                for (int i = 0; i < model.rowCount(); ++i)
                    ids << model.data(model.index(i), LibraryModel::GameIdRole).toString();
                std::printf("ids: %s\n", qPrintable(ids.join(QStringLiteral(" | "))));
                const bool moved = QFileInfo::exists(saves + QStringLiteral("/gb/Final Fantasy VII - disc1.srm"));
                const bool oldGone = !QFileInfo::exists(saves + QStringLiteral("/gb/disc1.srm"));
                const bool ok = ids.contains(QStringLiteral("Final Fantasy VII - disc1"))
                    && ids.contains(QStringLiteral("Metal Gear Solid - disc1")) && moved && oldGone;
                std::printf("ff7 save moved: %d, old name gone: %d\n", moved, oldGone);
                app.exit(ok ? 0 : 1);
            });
        }
    });
    model.rescan(games);
    return app.exec();
}
