// SPDX-License-Identifier: GPL-3.0-or-later
// Game databases and titles. The input is a DAT file; its lines are also
// titles, whose order must be one a sort can use: std::sort may read out of
// bounds when the comparison contradicts itself.
#include "fuzz.h"

#include "library/NaturalSort.h"
#include "library/covers/CoverMatcher.h"

#include <QList>

using namespace emuji;

static int sign(int v) { return (v > 0) - (v < 0); }

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size > 4096)
        return 0;
    const QByteArray text(reinterpret_cast<const char *>(data), qsizetype(size));
    const auto index = parseDat(text);
    const QString path = fuzz::write(QStringLiteral("Game.gba"), text);
    coverCandidates(*index, path, QStringLiteral("gba"), QString::fromUtf8(text.left(80)));
    QList<QString> t;
    for (const QByteArray &line : text.split('\n').mid(0, 6)) {
        const QString s = QString::fromUtf8(line);
        normalizeTitle(s);
        stripDumpSuffix(s);
        shownTitle(s, QStringLiteral("it"));
        const QString key = seriesKey(s);
        t << (key.isEmpty() ? s : key);
    }
    for (const QString &a : t)
        for (const QString &b : t) {
            const int ab = sign(naturalCompare(a, b));
            REQUIRE(ab == -sign(naturalCompare(b, a)));
            for (const QString &c : t) {
                const int bc = sign(naturalCompare(b, c)), ac = sign(naturalCompare(a, c));
                if (ab < 0 && bc < 0)
                    REQUIRE(ac < 0);
                if (ab == 0 && bc == 0)
                    REQUIRE(ac == 0);
            }
        }
    return 0;
}
