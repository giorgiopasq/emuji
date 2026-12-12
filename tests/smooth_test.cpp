// SPDX-License-Identifier: GPL-3.0-or-later
// smooth_test <image> <k> <strength> <out.png> [zoom]
// k = frame pixels per console pixel; zoom = how much the view enlarges it.
// Runs Emuji's blocky-art rounding shader over a frame.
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
    // argv: image, k (frame pixels per console pixel), strength, out, [display zoom]
    const QString zoom = argc > 5 ? QString::fromLocal8Bit(argv[5]) : QStringLiteral("1");
    const QString qml = QStringLiteral(R"(
import QtQuick
Item {
    width: img.width * %4; height: img.height * %4
    Image { id: img; source: "file://%1"; visible: false }
    ShaderEffectSource { id: src; sourceItem: img; hideSource: true; smooth: true }
    ShaderEffect {
        anchors.fill: parent
        property var source: src
        property vector2d frameSize: Qt.vector2d(img.width, img.height)
        property real block: %2
        property real strength: %3
        fragmentShader: "qrc:/emuji/shaders/smooth.frag.qsb"
    }
}
)").arg(QString::fromLocal8Bit(argv[1]), QString::fromLocal8Bit(argv[2]), QString::fromLocal8Bit(argv[3]), zoom);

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
