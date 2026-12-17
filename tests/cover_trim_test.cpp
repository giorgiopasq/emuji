// SPDX-License-Identifier: GPL-3.0-or-later
// Covers through the "cover" image provider: white margins trimmed, the
// art itself (a white box) left alone, any file name reaching the file.
#include <QGuiApplication>
#include <QPainter>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#include <cstdio>

#include "library/CoverImageProvider.h"

using namespace emuji;

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    int bad = 0;
    auto check = [&bad](bool ok, const char *what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        bad += ok ? 0 : 1;
    };
    // A box with a white margin: 10 px around, art inside.
    QImage scan(200, 300, QImage::Format_ARGB32);
    scan.fill(Qt::white);
    QPainter(&scan).fillRect(10, 10, 180, 280, QColor(30, 60, 160));
    const QImage t = CoverImageProvider::trimmed(scan);
    check(t.size() == QSize(180, 280), "white margin trimmed on every side");
    // A box whose art is white at the top (a PS2 band): not a margin.
    QImage band(200, 300, QImage::Format_ARGB32);
    band.fill(QColor(30, 60, 160));
    QPainter(&band).fillRect(0, 0, 200, 60, Qt::white);
    check(CoverImageProvider::trimmed(band).size() == band.size(), "white art at the top left alone");
    // A thin strip on one side (FIFA 99's scan).
    QImage strip(512, 512, QImage::Format_ARGB32);
    strip.fill(QColor(200, 30, 30));
    QPainter(&strip).fillRect(510, 0, 2, 512, Qt::white);
    check(CoverImageProvider::trimmed(strip).size() == QSize(510, 512), "thin strip trimmed");

    // Through QML, as the library asks for it: a name with spaces and a %.
    QTemporaryDir dir;
    const QString file = dir.filePath(QStringLiteral("FIFA 99 (Italy) 100%.png"));
    scan.save(file);
    QQmlEngine engine;
    engine.addImageProvider(QStringLiteral("cover"), new CoverImageProvider);
    QQmlComponent c(&engine);
    c.setData("import QtQuick\nImage { asynchronous: true; property string cover;"
              " source: \"image://cover/\" + encodeURIComponent(cover) }",
              QUrl());
    QObject *img = c.createWithInitialProperties({{QStringLiteral("cover"), QUrl::fromLocalFile(file).toString()}});
    if (!img) {
        std::printf("FAIL %s\n", qPrintable(c.errorString()));
        return 1;
    }
    QTimer::singleShot(3000, &app, [&] {
        const int status = img->property("status").toInt();
        const QSize size(img->property("implicitWidth").toInt(), img->property("implicitHeight").toInt());
        check(status == 1 && size == QSize(180, 280), "QML: file found and trimmed");
        app.exit(bad ? 1 : 0);
    });
    return app.exec();
}
