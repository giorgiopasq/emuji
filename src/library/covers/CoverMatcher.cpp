// SPDX-License-Identifier: GPL-3.0-or-later
#include "CoverMatcher.h"

#include "core/DiscImage.h"

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <zlib.h>

namespace emuji {

namespace {

constexpr qint64 kMaxHashBytes = 1024LL * 1024 * 1024; // cartridges only; discs are matched by name

bool isDiscImage(const QString &suffix)
{
    static const QSet<QString> disc = {QStringLiteral("cue"), QStringLiteral("chd"), QStringLiteral("m3u"),
                                       QStringLiteral("pbp"), QStringLiteral("iso"), QStringLiteral("cso"),
                                       QStringLiteral("ccd"), QStringLiteral("gcm"), QStringLiteral("rvz"),
                                       QStringLiteral("wia"), QStringLiteral("gcz"), QStringLiteral("ciso"),
                                       QStringLiteral("wbfs"), QStringLiteral("wad"), QStringLiteral("zso")};
    return disc.contains(suffix.toLower());
}

// Lower is better.
int preference(const QString &name)
{
    int score = 0;
    static const QStringList bad = {QStringLiteral("(Beta"), QStringLiteral("(Proto"), QStringLiteral("(Demo"),
                                    QStringLiteral("(Pirate"), QStringLiteral("(Sample"), QStringLiteral("(Kiosk"),
                                    QStringLiteral("(Unl)"), QStringLiteral("(Hack"), QStringLiteral("(Program"),
                                    QStringLiteral("Virtual Console"), QStringLiteral("(Debug")};
    for (const QString &b : bad)
        if (name.contains(b))
            score += 100;
    if (name.contains(QLatin1String("Italy")))
        score += 0;
    else if (name.contains(QLatin1String("Europe")))
        score += 1;
    else if (name.contains(QLatin1String("World")))
        score += 2;
    else if (name.contains(QLatin1String("USA")))
        score += 3;
    else if (name.contains(QLatin1String("Japan")))
        score += 6;
    else
        score += 4;
    if (name.contains(QLatin1String("(Rev")))
        score += 1; // the first release usually has the art
    return score;
}

// The regions and languages in a No-Intro name:
// "Atlantis (USA, Europe)" -> USA, Europe; "(En,Fr,De,Es,It)" -> En, ...
QStringList nameRegions(const QString &name)
{
    static const QRegularExpression re(QStringLiteral(
        R"(\(([^)]*\b(?:USA|Europe|Italy|Japan|World|France|Germany|Spain|UK|Australia|Korea)\b[^)]*)\))"));
    const auto m = re.match(name);
    QStringList out;
    if (m.hasMatch())
        for (const QString &r : m.captured(1).split(u','))
            out << r.trimmed();
    return out;
}

QStringList nameLanguages(const QString &name)
{
    static const QRegularExpression re(QStringLiteral(R"(\(((?:[A-Z][a-z](?:-[A-Z][a-z])?,)+[A-Z][a-z](?:-[A-Z][a-z])?)\))"));
    const auto m = re.match(name);
    return m.hasMatch() ? m.captured(1).split(u',') : QStringList();
}

bool isOddRelease(const QString &name)
{
    return preference(name) >= 100;
}

// Nintendo 64 dumps come in three byte orders; the database lists the
// big-endian one (.z64, starting 80 37 12 40). 1: .v64 (16-bit swapped),
// 2: .n64 (32-bit little-endian), 0: as is.
int n64Order(const QByteArray &head)
{
    if (head.startsWith(QByteArrayLiteral("\x37\x80\x40\x12")))
        return 1;
    if (head.startsWith(QByteArrayLiteral("\x40\x12\x37\x80")))
        return 2;
    return 0;
}

void toBigEndianN64(QByteArray &chunk, int order)
{
    char *d = chunk.data();
    const qsizetype n = chunk.size() & ~qsizetype(3);
    for (qsizetype i = 0; i < n; i += 4) {
        if (order == 1) {
            std::swap(d[i], d[i + 1]);
            std::swap(d[i + 2], d[i + 3]);
        } else if (order == 2) {
            std::swap(d[i], d[i + 3]);
            std::swap(d[i + 1], d[i + 2]);
        }
    }
}

quint32 crcOf(const QString &path, quint32 *headerless)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return 0;
    uLong crc = crc32(0L, Z_NULL, 0);
    uLong crcNoHeader = crc32(0L, Z_NULL, 0);
    const QByteArray head = f.peek(16);
    const bool inesHeader = head.startsWith(QByteArrayLiteral("NES\x1A"));
    const int n64 = n64Order(head);
    qint64 skip = inesHeader ? 16 : 0;
    while (!f.atEnd()) {
        QByteArray chunk = f.read(1 << 20);
        if (n64)
            toBigEndianN64(chunk, n64);
        crc = crc32(crc, reinterpret_cast<const Bytef *>(chunk.constData()), uInt(chunk.size()));
        if (skip >= chunk.size()) {
            skip -= chunk.size();
            continue;
        }
        crcNoHeader = crc32(crcNoHeader, reinterpret_cast<const Bytef *>(chunk.constData() + skip),
                            uInt(chunk.size() - skip));
        skip = 0;
    }
    if (headerless)
        *headerless = inesHeader ? quint32(crcNoHeader) : 0;
    return quint32(crc);
}

// 4-character game code stored in the cartridge header ("A2DP"). Trimmed or
// patched dumps keep it, so it identifies games whose CRC is unknown.
QString headerSerial(const QString &path, const QString &systemId)
{
    if (systemId == QLatin1String("psp"))
        return disc::pspSerial(path); // printed on the disc: "ULES-00151"
    if (systemId == QLatin1String("psx") || systemId == QLatin1String("ps2"))
        return disc::gameCode(path); // from SYSTEM.CNF: "SLES-04034"
    if (systemId == QLatin1String("gc") || systemId == QLatin1String("wii"))
        return disc::gameCode(path); // disc ID: "GALE01" -> "GALE"
    if (systemId == QLatin1String("3ds"))
        return disc::ctrHeader(path).productCode; // "CTR-P-BZLP"
    if (systemId == QLatin1String("ps3"))
        return disc::ps3Serial(path); // "BLES-00783"
    if (systemId == QLatin1String("psvita"))
        return disc::vitaSerial(path); // "PCSB-00561"
    qint64 offset = -1;
    if (systemId == QLatin1String("nds"))
        offset = 0x0C;
    else if (systemId == QLatin1String("gba"))
        offset = 0xAC;
    else if (systemId == QLatin1String("n64"))
        offset = 0x3B; // "NSME": media, 2-letter game, region
    if (offset < 0)
        return {};
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const int n64 = systemId == QLatin1String("n64") ? n64Order(f.peek(4)) : 0;
    QByteArray code;
    if (n64) { // read the aligned words around it and put them in order
        f.seek(0x38);
        QByteArray words = f.read(8);
        toBigEndianN64(words, n64);
        code = words.mid(3, 4);
    } else if (f.seek(offset)) {
        code = f.read(4);
    }
    if (code.size() != 4)
        return {};
    for (char ch : code)
        if (!QChar::fromLatin1(ch).isLetterOrNumber())
            return {};
    return QString::fromLatin1(code).toUpper();
}

} // namespace

QStringList coverCandidates(const DatIndex &index, const QString &file, const QString &systemId, const QString &gameId)
{
    const QFileInfo fi(file);
    QStringList candidates;
    bool exactMatch = false;
    QStringList discEditions; // database names for the code read from the game

    // 1. by hash
    // 3DS: the database hashes encrypted dumps, the emulator plays
    // decrypted ones: never a match, and up to 1 GB read for nothing.
    if (!isDiscImage(fi.suffix()) && fi.size() <= kMaxHashBytes && systemId != u"3ds") {
        quint32 headerless = 0;
        const quint32 crc = crcOf(file, &headerless);
        QString exact = index.byCrc.value(crc);
        if (exact.isEmpty() && headerless)
            exact = index.byCrc.value(headerless);
        if (!exact.isEmpty()) {
            exactMatch = true; // the dump itself: its own box first
            candidates << exact;
            QStringList others = index.byTitle.values(normalizeTitle(exact));
            others.removeAll(exact);
            std::sort(others.begin(), others.end(),
                      [](const QString &a, const QString &b) { return preference(a) < preference(b); });
            candidates << others;
            // One dump sold in the USA and in Europe ("(USA, Europe)"), or a
            // US dump that speaks Italian: the archive's box under its name
            // is the American one. Follow the language of the game instead:
            // an Italian box first, then a European one, then its own.
            const QStringList regions = nameRegions(exact);
            if (regions.contains(QStringLiteral("USA"))
                && (regions.contains(QStringLiteral("Europe")) || regions.contains(QStringLiteral("Italy"))
                    || nameLanguages(exact).contains(QStringLiteral("It")))) {
                auto rank = [&exact](const QString &name) {
                    if (name == exact)
                        return 2;
                    const QStringList r = nameRegions(name);
                    if (!isOddRelease(name) && r.contains(QStringLiteral("Italy")))
                        return 0;
                    if (!isOddRelease(name) && r.contains(QStringLiteral("Europe")) && !r.contains(QStringLiteral("USA")))
                        return 1;
                    return 3;
                };
                std::stable_sort(candidates.begin(), candidates.end(),
                                 [&rank](const QString &a, const QString &b) { return rank(a) < rank(b); });
            }
        }
    }
    // 2. by the game code in the header (GBA, NDS) or on the disc (PSP)
    if (candidates.isEmpty()) {
        const QString serial = headerSerial(file, systemId);
        if (!serial.isEmpty()) {
            // The code says which game it is; every edition of that game
            // is a candidate, since the archive often lacks one region's box.
            QStringList names = index.bySerial.values(serial);
            discEditions = names;
            for (const QString &name : index.bySerial.values(serial))
                names << index.byTitle.values(normalizeTitle(name));
            names.removeDuplicates();
            candidates = names;
        }
    }
    // 3. by name: the file's, then the game's own (PS3 and Vita games
    // are named by their PARAM.SFO: "TALES OF HEARTS R").
    if (candidates.isEmpty())
        candidates = index.byTitle.values(normalizeTitle(fi.completeBaseName()));
    if (candidates.isEmpty() && !gameId.isEmpty())
        candidates = index.byTitle.values(normalizeTitle(gameId));
    // Which edition's box:
    // 1. a region written in the file name ("Digimon World (Italy)");
    // 2. a European disc: its own edition (the archive's "Italy" box of
    //    Final Fantasy IX is the US one, so Europe must not lose to it);
    // 3. otherwise our default order (Italy, Europe, ...): a US or
    //    Japanese disc in this library is most likely a translated copy,
    //    and the local box is the one its owner knows.
    static const QRegularExpression region(QStringLiteral(
        R"(\((?:[^)]*\b)?(Italy|Europe|USA|Japan|France|Germany|Spain|UK|World)\b[^)]*\))"));
    const QRegularExpressionMatch r = region.match(fi.completeBaseName());
    const QString wanted = r.hasMatch() ? u'(' + r.captured(1) : QString();
    static const QRegularExpression european(QStringLiteral(R"(\((?:[^)]*\b)?(Europe|Italy|France|Germany|Spain|UK)\b)"));
    bool discIsEuropean = false;
    for (const QString &n : std::as_const(discEditions))
        discIsEuropean = discIsEuropean || european.match(n).hasMatch();
    auto score = [&](const QString &name) {
        if (!wanted.isEmpty())
            return preference(name) - (name.contains(wanted) ? 50 : 0);
        if (discIsEuropean)
            return preference(name) - (discEditions.contains(name) ? 50 : 0);
        return preference(name);
    };
    if (!exactMatch)
        std::stable_sort(candidates.begin(), candidates.end(),
                         [&score](const QString &a, const QString &b) { return score(a) < score(b); });
    // Add-ons share the game's code in the databases (Vita, PS3): the
    // game itself first, its DLC, themes, avatars, demos and updates last.
    static const QRegularExpression addOn(
        QStringLiteral(R"(\((DLC|Theme|Avatar|Avatars|Demo|Trial|Update|Patch|Kiosk|Beta)\))"),
        QRegularExpression::CaseInsensitiveOption);
    std::stable_partition(candidates.begin(), candidates.end(),
                          [](const QString &n) { return !addOn.match(n).hasMatch(); });
    candidates.removeDuplicates();
    return candidates;
}

} // namespace emuji
