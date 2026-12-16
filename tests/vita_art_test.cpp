// SPDX-License-Identifier: GPL-3.0-or-later
// PS3 / PS Vita covers from the game's own art: scans a folder with cover
// fetching on and prints each game's cover once the fetcher settles.
// Usage: vita_art_test <games folder> <saves folder>
#include <QGuiApplication>
#include <QTimer>

#include <cstdio>

#include "core/SystemCatalog.h"
#include "library/LibraryModel.h"

using namespace emuji;

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    if (argc < 3)
        return 2;
    Paths::configure(QString::fromLocal8Bit(argv[2]), {});
    LibraryModel model;
    model.setCoverFetching(true);
    model.rescan(QString::fromLocal8Bit(argv[1]));
    QTimer::singleShot(60000, &app, [&] {
        int missing = 0;
        for (int i = 0; i < model.rowCount(); ++i) {
            const QString cover = model.data(model.index(i), LibraryModel::CoverRole).toString();
            std::printf("%s: %s\n", qPrintable(model.data(model.index(i), LibraryModel::PathRole).toString()),
                        qPrintable(cover));
            missing += cover.isEmpty();
        }
        app.exit(model.rowCount() && !missing ? 0 : 1);
    });
    return app.exec();
}
