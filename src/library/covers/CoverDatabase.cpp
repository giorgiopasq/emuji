// SPDX-License-Identifier: GPL-3.0-or-later
#include "CoverDatabase.h"

#include <QList>
#include <QRegularExpression>

namespace emuji {

// Parses a clrmamepro DAT ("game ( name "..." ... rom ( ... crc XXXXXXXX ... ) )").
std::shared_ptr<const DatIndex> parseDat(const QByteArray &data)
{
    auto index = std::make_shared<DatIndex>();
    static const QRegularExpression nameRe(QStringLiteral(R"re(^\s*name\s+"(.*)"\s*$)re"));
    static const QRegularExpression crcRe(QStringLiteral(R"(\bcrc\s+([0-9A-Fa-f]{8})\b)"));
    static const QRegularExpression serialRe(QStringLiteral(R"re(\bserial\s+"([^"]+)")re"));

    QString currentName;
    const QList<QByteArray> lines = data.split('\n');
    for (const QByteArray &raw : lines) {
        const QString line = QString::fromUtf8(raw);
        if (line.startsWith(QLatin1String("game ("))) {
            currentName.clear();
            continue;
        }
        if (currentName.isEmpty()) {
            const auto m = nameRe.match(line);
            if (m.hasMatch()) {
                currentName = m.captured(1);
                index->byTitle.insert(normalizeTitle(currentName), currentName);
            }
            continue;
        }
        if (line.contains(QLatin1String("rom ("))) {
            const auto m = crcRe.match(line);
            if (m.hasMatch())
                index->byCrc.insert(m.captured(1).toUInt(nullptr, 16), currentName);
            const auto s = serialRe.match(line);
            if (s.hasMatch()) {
                const QString serial = s.captured(1).trimmed().toUpper();
                index->bySerial.insert(serial, currentName);
                // GameCube "DL-DOL-GALE-USA", Wii "RVL-RMCP-EUR": the disc
                // itself holds only the 4-character game code.
                static const QRegularExpression nintendoRe(QStringLiteral(R"(^(?:DL-DOL|RVL)-([A-Z0-9]{4})(?:-|$))"));
                if (const auto n = nintendoRe.match(serial); n.hasMatch())
                    index->bySerial.insert(n.captured(1), currentName);
            }
        }
    }
    return index;
}

QString stripDumpSuffix(const QString &name)
{
    // What dumping tools add to a file name: "Final Fantasy XIII.dec",
    // "Game_decrypted", "Game (Decrypted)".
    static const QRegularExpression suffix(
        QStringLiteral(R"((?:[\s._-]+[\(\[]?|[\(\[])(dec|decrypted|decr|3k3y)[\)\]]?$)"),
        QRegularExpression::CaseInsensitiveOption);
    QString s = name;
    s.remove(suffix);
    return s.trimmed().isEmpty() ? name : s.trimmed();
}

QString normalizeTitle(const QString &name)
{
    QString s = stripDumpSuffix(name);
    // Drop (Region), [!], (Rev 1)...
    static const QRegularExpression tags(QStringLiteral(R"(\s*[\(\[][^\)\]]*[\)\]])"));
    s.remove(tags);
    s = s.toLower().trimmed();
    // "Legend of Zelda, The - A Link..." -> "the legend of zelda - a link..."
    static const QRegularExpression article(QStringLiteral(R"(^(.*?), (the|a|an)(\s+-.*|$))"));
    const auto m = article.match(s);
    if (m.hasMatch())
        s = m.captured(2) + u' ' + m.captured(1) + m.captured(3);
    s.replace(u'&', QStringLiteral("and"));
    QString out;
    out.reserve(s.size());
    for (const QChar c : std::as_const(s))
        if (c.isLetterOrNumber())
            out += c;
    return out;
}

QString thumbnailFileName(const QString &datName)
{
    QString s = datName;
    for (const QChar c : QStringLiteral("&*/:`<>?\\|"))
        s.replace(c, u'_');
    return s + QStringLiteral(".png");
}

} // namespace emuji
