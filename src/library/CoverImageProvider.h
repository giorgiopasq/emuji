// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - covers as the library shows them: a scan's white or transparent
// margins (a thin white strip, a scanner's border) trimmed away, so the box
// fills its frame.
#pragma once

#include <QImage>
#include <QQuickImageProvider>

namespace emuji {

class CoverImageProvider : public QQuickImageProvider
{
public:
    CoverImageProvider();
    // id: the cover's file URL, percent-encoded ("image://cover/file%3A...").
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

    // The image without its blank margins (at most 8% of a side each).
    static QImage trimmed(const QImage &image);
};

} // namespace emuji
