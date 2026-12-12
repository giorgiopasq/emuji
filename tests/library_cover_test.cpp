// SPDX-License-Identifier: GPL-3.0-or-later
// Library smoke test: scans a folder, sets a custom cover, resets it.
// Usage: library_cover_test <games folder> <saves folder> <image>
#include <QCoreApplication>
#include <QFileInfo>
#include <QGuiApplication>
#include <QTimer>
#include <QUrl>

#include <cstdio>

#include "core/SystemCatalog.h"
#include "library/LibraryModel.h"

using namespace emuji;

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    if (argc < 4)
        return 2;
    Paths::configure(QString::fromLocal8Bit(argv[2]), {});
    LibraryModel model;
    model.setCoverFetching(false);
    QObject::connect(&model, &LibraryModel::scanningChanged, &app, [&] {
        if (model.scanning())
            return;
        if (model.rowCount() == 0) {
            std::printf("FAIL: no games\n");
            app.exit(1);
            return;
        }
        const QModelIndex i = model.index(0);
        const QString path = model.data(i, LibraryModel::PathRole).toString();
        const bool ok = model.setCustomCover(path, QUrl::fromLocalFile(QString::fromLocal8Bit(argv[3])));
        const QString cover = model.data(i, LibraryModel::CoverRole).toString();
        const bool custom = model.data(i, LibraryModel::CustomCoverRole).toBool();
        std::printf("set=%d custom=%d cover=%s\n", ok, custom, qPrintable(cover));
        const QString file = QUrl(cover).toLocalFile();
        std::printf("file exists=%d\n", QFileInfo::exists(file));
        model.resetCover(path);
        std::printf("after reset: custom=%d exists=%d\n", model.data(i, LibraryModel::CustomCoverRole).toBool(),
                    QFileInfo::exists(file));
        app.exit(ok && custom && !model.data(i, LibraryModel::CustomCoverRole).toBool() && !QFileInfo::exists(file) ? 0 : 1);
    });
    model.rescan(QString::fromLocal8Bit(argv[1]));
    return app.exec();
}
