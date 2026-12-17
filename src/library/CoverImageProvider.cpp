// SPDX-License-Identifier: GPL-3.0-or-later
#include "CoverImageProvider.h"

#include <QDebug>
#include <QUrl>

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
    const int maxH = h * 8 / 100, maxW = w * 8 / 100;
    int top = 0, bottom = 0, left = 0, right = 0;
    while (top < maxH && rowBlank(top))
        ++top;
    while (bottom < maxH && rowBlank(h - 1 - bottom))
        ++bottom;
    while (left < maxW && colBlank(left))
        ++left;
    while (right < maxW && colBlank(w - 1 - right))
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
