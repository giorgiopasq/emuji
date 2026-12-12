// SPDX-License-Identifier: GPL-3.0-or-later
// sharpen_test <frame> <width> <amount> <out.png>
// Enlarges a 480x272 frame the way a game shows it (bilinear) and runs
// Emuji's sharpening shader over it, then saves what the window shows.
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QQuickView>
#include <QTemporaryDir>
#include <QTimer>

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    if (argc < 5)
        return 2;
    const int w = QString::fromLocal8Bit(argv[2]).toInt();
    const int h = w * 272 / 480;
    const QString amount = QString::fromLocal8Bit(argv[3]);
    const QString qml = QStringLiteral(R"(
import QtQuick
Image {
    width: %1; height: %2
    source: "file://%3"
    smooth: true
    layer.enabled: %4 > 0
    layer.effect: ShaderEffect {
        property vector2d texel: Qt.vector2d(1 / width, 1 / height)
        property real radius: Math.max(1, width / 480 * 0.5)
        property real amount: %4
        fragmentShader: "qrc:/emuji/shaders/sharpen.frag.qsb"
    }
}
)").arg(w).arg(h).arg(QString::fromLocal8Bit(argv[1]), amount);

    QTemporaryDir dir;
    const QString file = dir.filePath(QStringLiteral("t.qml"));
    QFile f(file);
    if (!f.open(QIODevice::WriteOnly))
        return 3;
    f.write(qml.toUtf8());
    f.close();

    QQuickView view;
    view.setResizeMode(QQuickView::SizeViewToRootObject);
    view.setSource(QUrl::fromLocalFile(file));
    view.show();
    const QString out = QString::fromLocal8Bit(argv[4]);
    QTimer::singleShot(1500, &app, [&] {
        view.grabWindow().save(out);
        app.quit();
    });
    return app.exec();
}
