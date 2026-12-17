// SPDX-License-Identifier: GPL-3.0-or-later
#include "CoverImageProvider.h"

#include <QDebug>
#include <QUrl>

#include <algorithm>

namespace emuji {

namespace {

// Near white, or (almost) transparent: what a scan's margin is made of.
bool blank(QRgb p)
{
    return qAlpha(p) < 24 || (qRed(p) >= 232 && qGreen(p) >= 232 && qBlue(p) >= 232);
}

} // namespace

CoverImageProvider::CoverImageProvider()
    : QQuickImageProvider(QQuickImageProvider::Image, QQmlImageProviderBase::ForceAsynchronousImageLoading)
{
}

QImage CoverImageProvider::trimmed(const QImage &source)
{
    if (source.isNull() || source.width() < 16 || source.height() < 16)
        return source;
    const QImage img = source.convertToFormat(QImage::Format_ARGB32);
    const int w = img.width(), h = img.height();
    // A line is margin when nearly all of it is blank (a few specks of dust
    // or a stray pixel of art allowed).
    auto rowBlank = [&](int y) {
        const auto *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        int n = 0;
        for (int x = 0; x < w; ++x)
            n += blank(line[x]);
        return n * 100 >= w * 97;
    };
    auto colBlank = [&](int x) {
        int n = 0;
        for (int y = 0; y < h; ++y)
            n += blank(reinterpret_cast<const QRgb *>(img.constScanLine(y))[x]);
        return n * 100 >= h * 97;
    };
    // The scanner's own edge: a line of light grey shadow between the white
    // and the art. Light and even along its whole length, which art rarely
    // is; only taken within the outermost 2% of a side.
    auto edgeLine = [&](auto pixel, int n) {
        int light = 0;
        double sum = 0, sq = 0;
        for (int i = 0; i < n; ++i) {
            const QRgb p = pixel(i);
            const int v = qGray(p);
            light += blank(p) || (qRed(p) >= 160 && qGreen(p) >= 160 && qBlue(p) >= 160);
            sum += v;
            sq += double(v) * v;
        }
        const double mean = sum / n, var = sq / n - mean * mean;
        return light * 100 >= n * 97 && var <= 24.0 * 24.0;
    };
    auto rowEdge = [&](int y) {
        const auto *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        return edgeLine([line](int x) { return line[x]; }, w);
    };
    auto colEdge = [&](int x) {
        return edgeLine([&img, x](int y) { return reinterpret_cast<const QRgb *>(img.constScanLine(y))[x]; }, h);
    };
    const int maxH = h * 8 / 100, maxW = w * 8 / 100;
    const int edgeH = std::max(2, h * 2 / 100), edgeW = std::max(2, w * 2 / 100);
    int top = 0, bottom = 0, left = 0, right = 0;
    while (top < maxH && (rowBlank(top) || (top < edgeH && rowEdge(top))))
        ++top;
    while (bottom < maxH && (rowBlank(h - 1 - bottom) || (bottom < edgeH && rowEdge(h - 1 - bottom))))
        ++bottom;
    while (left < maxW && (colBlank(left) || (left < edgeW && colEdge(left))))
        ++left;
    while (right < maxW && (colBlank(w - 1 - right) || (right < edgeW && colEdge(w - 1 - right))))
        ++right;
    // A whole side at the limit is not a margin but the art itself (a box
    // with a white background): leave that side alone.
    if (top == maxH)
        top = 0;
    if (bottom == maxH)
        bottom = 0;
    if (left == maxW)
        left = 0;
    if (right == maxW)
        right = 0;
    // Where a margin was found, the line after it may be the scan's blend of
    // margin and art, clearly lighter than the art beyond it: it goes too.
    auto rowMean = [&](int y) {
        const auto *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        double sum = 0;
        for (int x = 0; x < w; ++x)
            sum += qGray(line[x]);
        return sum / w;
    };
    auto colMean = [&](int x) {
        double sum = 0;
        for (int y = 0; y < h; ++y)
            sum += qGray(reinterpret_cast<const QRgb *>(img.constScanLine(y))[x]);
        return sum / h;
    };
    constexpr double kBlend = 16;
    if (top && rowMean(top) > rowMean(top + 1) + kBlend)
        ++top;
    if (bottom && rowMean(h - 1 - bottom) > rowMean(h - 2 - bottom) + kBlend)
        ++bottom;
    if (left && colMean(left) > colMean(left + 1) + kBlend)
        ++left;
    if (right && colMean(w - 1 - right) > colMean(w - 2 - right) + kBlend)
        ++right;
    if (!top && !bottom && !left && !right)
        return source;
    return source.copy(left, top, w - left - right, h - top - bottom);
}

QImage CoverImageProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    // The id comes percent-encoded once more than the file URL it carries.
    QString url = QUrl::fromPercentEncoding(id.toUtf8());
    if (!url.startsWith(u"file:", Qt::CaseInsensitive))
        url = QUrl::fromPercentEncoding(url.toUtf8());
    const QUrl file(url);
    QImage image(file.isLocalFile() ? file.toLocalFile() : QString());
    if (image.isNull())
        qWarning().noquote() << "Copertina non leggibile:" << file.toLocalFile();
    image = trimmed(image);
    if (!image.isNull() && requestedSize.height() > 0 && image.height() > requestedSize.height())
        image = image.scaledToHeight(requestedSize.height(), Qt::SmoothTransformation);
    if (size)
        *size = image.size();
    return image;
}

} // namespace emuji
