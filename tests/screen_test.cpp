// SPDX-License-Identifier: GPL-3.0-or-later
// The consoles' screens (shaders/screen.frag), measured on drawn pictures: no
// game needed. Wants OpenGL and a display (Xvfb and llvmpipe are enough).
#include <QEventLoop>
#include <QGuiApplication>
#include <QImage>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QTemporaryDir>
#include <QTimer>

#include <cmath>
#include <cstdio>

static int bad = 0;
static void check(bool ok, const char *what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    bad += !ok;
}

static QTemporaryDir dir;

static QImage shown(const QImage &frame, QSize size, double colors, double grid, double scan)
{
    static int n = 0;
    const QString file = dir.filePath(QStringLiteral("%1.png").arg(++n)), qml = dir.filePath(QStringLiteral("%1.qml").arg(n));
    frame.save(file);
    QFile f(qml);
    if (!f.open(QIODevice::WriteOnly))
        return {};
    f.write(QStringLiteral(R"(import QtQuick
Item {
    width: %2; height: %3
    Image { id: img; source: "%1"; visible: false; smooth: true }
    ShaderEffect {
        anchors.fill: parent
        property var source: img
        property vector2d frameSize: Qt.vector2d(img.sourceSize.width, img.sourceSize.height)
        property vector2d outSize: Qt.vector2d(width, height)
        property real colors: %4
        property real grid: %5
        property real scan: %6
        fragmentShader: "qrc:/emuji/shaders/screen.frag.qsb"
    }
})").arg(QUrl::fromLocalFile(file).toString()).arg(size.width()).arg(size.height()).arg(colors).arg(grid).arg(scan).toUtf8());
    f.close();
    QQuickView view;
    view.setSource(QUrl::fromLocalFile(qml));
    view.show();
    QEventLoop loop;
    QTimer::singleShot(300, &loop, &QEventLoop::quit);
    loop.exec();
    return view.grabWindow().convertToFormat(QImage::Format_RGB32);
}

static double grey(QRgb c) { return (qRed(c) + qGreen(c) + qBlue(c)) / 3.0; }
static double average(const QImage &i, QRect r)
{
    double sum = 0;
    for (int y = r.top(); y <= r.bottom(); ++y)
        for (int x = r.left(); x <= r.right(); ++x)
            sum += grey(i.pixel(x, y));
    return sum / (r.width() * r.height());
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    // Black and white, one pixel each: the hardest picture for an enlargement.
    QImage chess(60, 40, QImage::Format_RGB32);
    for (int y = 0; y < 40; ++y)
        for (int x = 0; x < 60; ++x)
            chess.setPixel(x, y, (x + y) % 2 ? qRgb(255, 255, 255) : qRgb(0, 0, 0));
    const QImage whole = shown(chess, {360, 240}, 0, 0, 0);
    if (whole.isNull() || whole.size() != QSize(360, 240)) {
        std::printf("no picture can be drawn here: skipped\n");
        return 77;
    }
    int wrong = 0;
    for (int y = 0; y < 240; ++y)
        for (int x = 0; x < 360; ++x)
            wrong += std::abs(grey(whole.pixel(x, y)) - grey(chess.pixel(x / 6, y / 6))) > 2;
    check(wrong == 0, "at a whole number of times every pixel is exact, to its edges");

    // 5.5 times: only the screen pixel across an edge is a mix.
    const QImage half = shown(chess, {330, 220}, 0, 0, 0);
    int mixed = 0;
    double widest = 0, narrowest = 100, run = 0;
    for (int x = 0; x < 330; ++x) {
        const double g = grey(half.pixel(x, 2)) / 255;
        mixed += g > 0.02 && g < 0.98;
    }
    for (int n = 1; n < 59; ++n) { // the width of each pixel, by its light
        run = 0;
        for (int x = int(n * 5.5) - 1; x <= int((n + 1) * 5.5) + 1; ++x) {
            const double g = grey(half.pixel(x, 2)) / 255;
            const double from = std::max<double>(x, n * 5.5), to = std::min<double>(x + 1, (n + 1) * 5.5);
            if (to > from)
                run += (to - from) * (n % 2 ? g : 1 - g);
        }
        widest = std::max(widest, run);
        narrowest = std::min(narrowest, run);
    }
    check(mixed <= 30, "at five and a half, one screen pixel in two edges at most is a mix");
    check(widest - narrowest < 0.6, "and all the pixels are as wide");

    QImage mid(60, 40, QImage::Format_RGB32);
    mid.fill(qRgb(120, 120, 120));
    for (const auto &[what, size, grid, scan] : {std::tuple{"the grid of a handheld", QSize(405, 270), 0.10, 0.0}, std::tuple{"the lines of a television", QSize(330, 185), 0.0, 0.12}}) {
        const QImage i = shown(mid, size, 0, grid, scan);
        const double all = average(i, i.rect());
        std::printf("     %s: %.1f on average, for 120\n", what, all);
        check(std::abs(all - 120) < 4, "the picture is as bright as without");
        // Over whole pixels of the console: no lighter and darker bands.
        const double sx = size.width() / 60.0, sy = size.height() / 40.0;
        double low = 255, high = 0;
        for (int n = 0; n + 4 <= 40; n += 4) {
            const double a = average(i, QRect(QPoint(0, int(std::lround(n * sy))), QPoint(size.width() - 1, int(std::lround((n + 4) * sy)) - 1)));
            low = std::min(low, a), high = std::max(high, a);
        }
        for (int n = 0; n + 4 <= 60; n += 4) {
            const double a = average(i, QRect(QPoint(int(std::lround(n * sx)), 0), QPoint(int(std::lround((n + 4) * sx)) - 1, size.height() - 1)));
            low = std::min(low, a), high = std::max(high, a);
        }
        check(high - low < 4, "with no bands");
        const QImage small = shown(mid, {120, 80}, 0, grid, scan);
        check(std::abs(grey(small.pixel(50, 40)) - 120) < 2 && std::abs(grey(small.pixel(51, 41)) - 120) < 2, "and in a small window there is none of it");
    }

    QImage ramp(64, 40, QImage::Format_RGB32);
    for (int y = 0; y < 40; ++y)
        for (int x = 0; x < 64; ++x)
            ramp.setPixel(x, y, qRgb(x * 4, x * 4, x * 4));
    int back = 0, tinted = 0;
    for (const double colors : {0.0, 1.0, 2.0}) {
        const QImage i = shown(ramp, {384, 240}, colors, 0, 0);
        for (int x = 1; x < 384; ++x)
            back += grey(i.pixel(x, 100)) < grey(i.pixel(x - 1, 100)) - 1;
        for (int x = 0; x < 384; ++x) {
            const QRgb c = i.pixel(x, 100);
            tinted += std::max({qRed(c), qGreen(c), qBlue(c)}) - std::min({qRed(c), qGreen(c), qBlue(c)}) > 10;
        }
    }
    check(back == 0, "a gradient never goes back");
    check(tinted == 0, "and greys stay grey, on every screen");
    QImage red(60, 40, QImage::Format_RGB32);
    red.fill(qRgb(255, 0, 0));
    const QRgb gbc = shown(red, {360, 240}, 1, 0, 0).pixel(100, 100), gba = shown(red, {360, 240}, 2, 0, 0).pixel(100, 100);
    check(qRed(gbc) > 200 && qRed(gba) > 200 && qGreen(gba) < 90 && qBlue(gbc) < 60, "red is softer, and still red");
    std::printf(bad ? "%d FAILED\n" : "all good\n", bad);
    return bad != 0;
}
