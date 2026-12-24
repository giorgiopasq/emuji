// SPDX-License-Identifier: GPL-3.0-or-later
#include "LibraryEntry.h"
#include "NaturalSort.h"
#include "covers/CoverDatabase.h"

#include <QRegularExpression>

namespace emuji {

QString cleanTitle(const QString &fileTitle)
{
    // "Final Fantasy XIII (Europe, Australia) (En,Fr,De,Es,It)" -> "Final Fantasy XIII"
    static const QRegularExpression tags(QStringLiteral(R"(\s*[\(\[][^\)\]]*[\)\]])"));
    QString t = stripDumpSuffix(fileTitle);
    t.remove(tags);
    t = stripDumpSuffix(t.trimmed());
    t = t.simplified();
    // "Legend of Zelda, The - A Link to the Past" -> "The Legend of Zelda - A Link to the Past"
    static const QRegularExpression article(QStringLiteral(R"(^(.*?), (The|A|An)( - .*|$))"));
    if (const auto m = article.match(t); m.hasMatch())
        t = m.captured(2) + u' ' + m.captured(1) + m.captured(3);
    return t.isEmpty() ? fileTitle : t;
}

QString sortKey(const LibraryEntry &e)
{
    if (!e.sortName.isEmpty())
        return e.sortName;
    const QString title = displayTitle(e);
    const QString series = seriesKey(title);
    return series.isEmpty() ? title : series;
}

QString displayTitle(const LibraryEntry &e)
{
    if (!e.userTitle.isEmpty())
        return e.userTitle;
    return automaticTitle(e);
}

QString automaticTitle(const LibraryEntry &e)
{
    // A game inside a compilation shown as that game, a cartridge with every
    // language in Emuji's (data/series.json).
    return shownTitle(e.officialTitle.isEmpty() ? cleanTitle(e.title) : e.officialTitle);
}

} // namespace emuji
