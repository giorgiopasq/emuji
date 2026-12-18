// SPDX-License-Identifier: GPL-3.0-or-later
#include "CoverFetcher.h"
#include "core/Background.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QMutex>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <thread>
#include <zlib.h>

#include <archive.h>
#include <archive_entry.h>

#include "core/DiscImage.h"
#include "core/SystemCatalog.h"

Q_LOGGING_CATEGORY(lcCovers, "emuji.covers", QtInfoMsg)

namespace emuji {

namespace {

constexpr int kMaxActive = 3;
constexpr qint64 kMaxHashBytes = 1024LL * 1024 * 1024; // cartridges only; discs are matched by name
// Bump when identification improves: forgotten misses are looked up again.
constexpr int kMatcherVersion = 10; // 3: PlayStation discs by game code; 4: box region by name, links; 7: USA+Europe dumps get the European box; 8-9: PS3/Vita fall back to the game's own art (9: .vpk, installed .pkg); 10: DLC/themes last, ".dec" dumps
constexpr int kDatMaxAgeDays = 30;
constexpr int kNoCoverRetryDays = 7;

const QString kDatBase = QStringLiteral("https://raw.githubusercontent.com/libretro/libretro-database/master/metadat/");
const QString kThumbBase = QStringLiteral("https://raw.githubusercontent.com/libretro-thumbnails/");

QString cacheRoot()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/emuji");
}

QString coverBase(const QString &systemId, const QString &gameId)
{
    return cacheRoot() + QStringLiteral("/covers/") + systemId + u'/' + gameId;
}

QString datPath(const SystemDef &sys)
{
    return cacheRoot() + QStringLiteral("/db/") + sys.id + QStringLiteral(".dat");
}

// "no-intro/Nintendo - Game Boy" -> "Nintendo - Game Boy"
QString databaseName(const SystemDef &sys)
{
    return sys.database.section(u'/', -1);
}

bool isDiscImage(const QString &suffix)
{
    static const QSet<QString> disc = {QStringLiteral("cue"), QStringLiteral("chd"), QStringLiteral("m3u"),
                                       QStringLiteral("pbp"), QStringLiteral("iso"), QStringLiteral("cso"),
                                       QStringLiteral("ccd"), QStringLiteral("gcm"), QStringLiteral("rvz"),
                                       QStringLiteral("wia"), QStringLiteral("gcz"), QStringLiteral("ciso"),
                                       QStringLiteral("wbfs"), QStringLiteral("wad"), QStringLiteral("zso")};
    return disc.contains(suffix.toLower());
}

// Parses a clrmamepro DAT ("game ( name "..." ... rom ( ... crc XXXXXXXX ... ) )").
std::shared_ptr<const CoverFetcher::Index> parseDat(const QByteArray &data)
{
    auto index = std::make_shared<CoverFetcher::Index>();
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

// Known mistakes of the thumbnail archive. The list lives in the emuji-cores
// repository (covers/fixes.json) so that a fix needs no new release; a copy
// ships with Emuji (data/cover-fixes.json) for the first start and offline.
const QString kCoverFixesUrl =
    QStringLiteral("https://raw.githubusercontent.com/giorgiopasq/emuji-cores/main/covers/fixes.json");

QString coverFixesCache()
{
    return cacheRoot() + QStringLiteral("/cover-fixes.json");
}

QJsonObject readFixes(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

QJsonObject &coverFixes()
{
    static QJsonObject fixes = [] {
        QJsonObject cached = readFixes(coverFixesCache());
        return cached.isEmpty() ? readFixes(QStringLiteral(":/emuji/data/cover-fixes.json")) : cached;
    }();
    return fixes;
}

// "Final Fantasy IX (Italy) (Disc 2)" -> "Final Fantasy IX (Europe) (Disc 2)".
QString fixedBoxName(const QString &systemId, const QString &name)
{
    const QJsonObject sys = coverFixes().value(systemId).toObject();
    for (auto it = sys.constBegin(); it != sys.constEnd(); ++it) {
        const QString &bad = it.key();
        if (name == bad || name.startsWith(bad + QStringLiteral(" (")))
            return it.value().toObject().value(QStringLiteral("use")).toString() + name.mid(bad.size());
    }
    return name;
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

bool fresh(const QString &path, int days)
{
    const QFileInfo fi(path);
    return fi.exists() && fi.lastModified().daysTo(QDateTime::currentDateTime()) < days;
}

} // namespace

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

CoverFetcher::CoverFetcher(QObject *parent)
    : QObject(parent)
    , m_net(new QNetworkAccessManager(this))
{
    // Identification got better since the misses were recorded: forget them.
    const QString coversDir = cacheRoot() + QStringLiteral("/covers");
    QFile versionFile(coversDir + QStringLiteral("/.version"));
    const int cached = versionFile.open(QIODevice::ReadOnly) ? versionFile.readAll().trimmed().toInt() : 0;
    versionFile.close();
    if (cached != kMatcherVersion) {
        qCInfo(lcCovers) << "Riconoscimento copertine aggiornato:" << cached << "->" << kMatcherVersion;
        QDirIterator it(coversDir, {QStringLiteral("*.none")}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext())
            QFile::remove(it.next());
        // PlayStation covers and titles were matched by file name only.
        if (cached < 6)
            QDir(coversDir + QStringLiteral("/psx")).removeRecursively();
        // Cartridges sold as one dump in the USA and Europe now get the
        // European box: match them again (covers picked by hand live elsewhere).
        if (cached < 7)
            for (const char *sys : {"gb", "gbc", "gba", "nes", "snes", "n64", "nds"})
                QDir(coversDir + u'/' + QLatin1String(sys)).removeRecursively();
        // 10: PS3 and Vita names looked up again (a DLC's name was taken for
        // the game's, a ".dec" dump went unrecognised). Covers stay.
        if (cached < 10)
            for (const char *sys : {"ps3", "psvita"}) {
                QDirIterator names(coversDir + u'/' + QLatin1String(sys), {QStringLiteral("*.title"), QStringLiteral("*.notitle")},
                                   QDir::Files);
                while (names.hasNext())
                    QFile::remove(names.next());
            }
        QDir().mkpath(coversDir);
        if (versionFile.open(QIODevice::WriteOnly))
            versionFile.write(QByteArray::number(kMatcherVersion));
    }
    m_net->setTransferTimeout(20000);
    m_net->setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
    updateCoverFixes();
}

void CoverFetcher::updateCoverFixes()
{
    if (fresh(coverFixesCache(), 1))
        return;
    const QUrl url(qEnvironmentVariable("EMUJI_COVER_FIXES", kCoverFixesUrl));
    QNetworkReply *reply = m_net->get(QNetworkRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const QByteArray data = reply->readAll();
        const QJsonObject fresh = QJsonDocument::fromJson(data).object();
        if (reply->error() != QNetworkReply::NoError || fresh.isEmpty()) {
            qCInfo(lcCovers) << "Elenco delle correzioni copertine non aggiornato:" << reply->errorString();
            return;
        }
        // Systems whose fixes changed: their cached boxes may be the wrong
        // ones, so they are downloaded again (custom covers are elsewhere).
        QStringList changed;
        QJsonObject &current = coverFixes();
        QStringList systems = fresh.keys() + current.keys();
        systems.removeDuplicates();
        for (const QString &sys : std::as_const(systems)) {
            if (sys.startsWith(u'_') || sys == u"version")
                continue;
            if (fresh.value(sys) != current.value(sys))
                changed << sys;
        }
        for (const QString &sys : std::as_const(changed)) {
            QDirIterator it(cacheRoot() + QStringLiteral("/covers/") + sys,
                            {QStringLiteral("*.png"), QStringLiteral("*.title"), QStringLiteral("*.none")}, QDir::Files);
            while (it.hasNext())
                QFile::remove(it.next());
        }
        current = fresh;
        QDir().mkpath(cacheRoot());
        QSaveFile out(coverFixesCache());
        if (out.open(QIODevice::WriteOnly) && out.write(data) == data.size())
            out.commit();
        if (!changed.isEmpty()) {
            qCInfo(lcCovers) << "Correzioni copertine aggiornate per" << changed;
            Q_EMIT fixesChanged(changed);
        }
    });
}

CoverFetcher::~CoverFetcher() = default;

QStringList CoverFetcher::namesForSerial(const QString &systemId, const QString &serial)
{
    const SystemDef *sys = SystemCatalog::instance().byId(systemId);
    if (!sys || serial.isEmpty())
        return {};
    struct Cached { QDateTime modified; std::shared_ptr<const Index> index; };
    static QHash<QString, Cached> cache;
    static QMutex mutex; // library scans may overlap
    const QMutexLocker lock(&mutex);
    const QFileInfo fi(datPath(*sys));
    if (!fi.exists())
        return {};
    Cached &c = cache[systemId];
    if (!c.index || c.modified != fi.lastModified()) {
        QFile f(fi.absoluteFilePath());
        if (!f.open(QIODevice::ReadOnly))
            return {};
        c.index = parseDat(f.readAll());
        c.modified = fi.lastModified();
    }
    return c.index->bySerial.values(serial.toUpper());
}

QString CoverFetcher::cachedCover(const QString &systemId, const QString &gameId)
{
    const QString png = coverBase(systemId, gameId) + QStringLiteral(".png");
    return QFileInfo::exists(png) ? png : QString();
}

QString CoverFetcher::cachedTitle(const QString &systemId, const QString &gameId)
{
    QFile f(coverBase(systemId, gameId) + QStringLiteral(".title"));
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed() : QString();
}

void CoverFetcher::cancelAll()
{
    ++m_generation;
    m_waiting.clear();
    m_inFlight.clear();
    m_active = 0;
}

void CoverFetcher::retry(const Request &r)
{
    const QString base = coverBase(r.systemId, r.gameId);
    for (const char *ext : {".png", ".none", ".title", ".notitle"})
        QFile::remove(base + QLatin1String(ext));
    request(r);
}

void CoverFetcher::request(const Request &r)
{
    if (!m_enabled || m_inFlight.contains(r.path))
        return;
    if (!cachedCover(r.systemId, r.gameId).isEmpty())
        return;
    if (fresh(coverBase(r.systemId, r.gameId) + QStringLiteral(".none"), kNoCoverRetryDays))
        return;
    const SystemDef *sys = SystemCatalog::instance().byId(r.systemId);
    if (!sys || sys->database.isEmpty())
        return;
    m_inFlight.insert(r.path);
    Job job;
    job.req = r;
    m_waiting.push_back(job);
    ensureIndex(r.systemId);
    pump();
}

void CoverFetcher::ensureIndex(const QString &systemId)
{
    if (m_indexes.contains(systemId) || m_indexLoading.contains(systemId))
        return;
    const SystemDef *sys = SystemCatalog::instance().byId(systemId);
    m_indexLoading.insert(systemId);

    const QString file = datPath(*sys);
    const int generation = m_generation;
    QPointer<CoverFetcher> self(this);

    auto parseInBackground = [self, systemId, file, generation] {
        background::run([self, systemId, file, generation] {
            QFile f(file);
            auto index = f.open(QIODevice::ReadOnly) ? parseDat(f.readAll())
                                                     : std::make_shared<const Index>();
            QMetaObject::invokeMethod(qApp, [self, systemId, index, generation] {
                if (!self)
                    return;
                self->m_indexLoading.remove(systemId);
                self->m_indexes.insert(systemId, index);
                qCInfo(lcCovers) << "Database" << systemId << ":" << index->byTitle.size() << "titoli";
                if (generation == self->m_generation)
                    self->pump();
            }, Qt::QueuedConnection);
        });
    };

    if (fresh(file, kDatMaxAgeDays)) {
        parseInBackground();
        return;
    }

    QDir().mkpath(QFileInfo(file).absolutePath());
    QNetworkReply *reply = m_net->get(QNetworkRequest(QUrl(kDatBase + sys->database + QStringLiteral(".dat"))));
    // The largest DAT (Nintendo DS) is about 10 MB: 64 MB is plenty.
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 got, qint64) {
        if (got > 64 * 1024 * 1024)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [reply, file, parseInBackground] {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::NoError) {
            QSaveFile out(file);
            if (out.open(QIODevice::WriteOnly)) {
                out.write(reply->readAll());
                out.commit();
            }
        } else {
            qCWarning(lcCovers) << "Database non scaricato:" << reply->errorString();
        }
        // Use whatever we have, even a stale copy.
        parseInBackground();
    });
}

void CoverFetcher::pump()
{
    while (m_active < kMaxActive) {
        auto it = std::find_if(m_waiting.begin(), m_waiting.end(),
                               [this](const Job &j) { return m_indexes.contains(j.req.systemId); });
        if (it == m_waiting.end())
            return;
        Job job = *it;
        m_waiting.erase(it);
        ++m_active;
        identify(job);
    }
}

void CoverFetcher::identify(Job job)
{
    auto index = m_indexes.value(job.req.systemId);
    const int generation = m_generation;
    QPointer<CoverFetcher> self(this);

    background::run([self, job, index, generation]() mutable {
        // A multi-disc game is looked up by its first disc (the database
        // lists discs: "Final Fantasy VII (Europe) (Disc 1)").
        const QString file = job.req.lookup.isEmpty() ? job.req.path : job.req.lookup;
        const QFileInfo fi(file);
        QStringList candidates;
        bool exactMatch = false;
        QStringList discEditions; // database names for the code read from the game

        // 1. by hash
        // 3DS: the database hashes encrypted dumps, the emulator plays
        // decrypted ones: never a match, and up to 1 GB read for nothing.
        if (!isDiscImage(fi.suffix()) && fi.size() <= kMaxHashBytes && job.req.systemId != u"3ds") {
            quint32 headerless = 0;
            const quint32 crc = crcOf(file, &headerless);
            QString exact = index->byCrc.value(crc);
            if (exact.isEmpty() && headerless)
                exact = index->byCrc.value(headerless);
            if (!exact.isEmpty()) {
                exactMatch = true; // the dump itself: its own box first
                candidates << exact;
                QStringList others = index->byTitle.values(normalizeTitle(exact));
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
            const QString serial = headerSerial(file, job.req.systemId);
            if (!serial.isEmpty()) {
                // The code says which game it is; every edition of that game
                // is a candidate, since the archive often lacks one region's box.
                QStringList names = index->bySerial.values(serial);
                discEditions = names;
                for (const QString &name : index->bySerial.values(serial))
                    names << index->byTitle.values(normalizeTitle(name));
                names.removeDuplicates();
                candidates = names;
            }
        }
        // 3. by name: the file's, then the game's own (PS3 and Vita games
        // are named by their PARAM.SFO: "TALES OF HEARTS R").
        if (candidates.isEmpty())
            candidates = index->byTitle.values(normalizeTitle(fi.completeBaseName()));
        if (candidates.isEmpty() && !job.req.gameId.isEmpty())
            candidates = index->byTitle.values(normalizeTitle(job.req.gameId));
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
        job.candidates = candidates;

        QMetaObject::invokeMethod(qApp, [self, job, generation] {
            if (!self || generation != self->m_generation)
                return;
            if (job.titleOnly)
                self->finishTitle(job);
            else
                self->fetchNext(std::make_shared<Job>(job));
        }, Qt::QueuedConnection);
    });
}

void CoverFetcher::fetchNext(std::shared_ptr<Job> job)
{
    const SystemDef *sys = SystemCatalog::instance().byId(job->req.systemId);
    // Try at most a handful of releases of the same game.
    if (job->next >= job->candidates.size() || job->next >= 6) {
        finish(*job, {}, job->candidates.value(0));
        return;
    }
    const QString name = fixedBoxName(job->req.systemId, job->candidates.at(job->next++));
    QString repo = databaseName(*sys);
    repo.replace(u' ', u'_');
    QUrl url(kThumbBase);
    url.setPath(url.path() + repo + QStringLiteral("/master/Named_Boxarts/") + thumbnailFileName(name),
                QUrl::DecodedMode);

    const int generation = m_generation;
    QNetworkReply *reply = m_net->get(QNetworkRequest(url));
    // A box scan is a few hundred KB; stop anything absurdly large.
    constexpr qint64 kMaxCover = 16 << 20;
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received, qint64 total) {
        if (received > kMaxCover || total > kMaxCover) {
            reply->setProperty("emujiTooLarge", true);
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, job, name, generation] {
        reply->deleteLater();
        if (generation != m_generation)
            return;
        const QByteArray data = reply->readAll();
        // The archive keeps some boxes as git links: the file holds the name
        // of another image ("Final Fantasy VII (Europe).png"). Follow it once.
        if (reply->error() == QNetworkReply::NoError && !data.startsWith("\x89PNG") && data.size() < 512
            && data.trimmed().endsWith(".png") && !data.contains('\n') && !job->followed) {
            QString target = QString::fromUtf8(data.trimmed());
            target = target.section(u'/', -1);
            target.chop(4);
            job->followed = true;
            job->candidates.insert(job->next, target);
            fetchNext(job);
            return;
        }
        job->followed = false;
        if (reply->error() == QNetworkReply::NoError && data.startsWith("\x89PNG")) {
            const QString base = coverBase(job->req.systemId, job->req.gameId);
            QDir().mkpath(QFileInfo(base).absolutePath());
            QSaveFile out(base + QStringLiteral(".png"));
            if (out.open(QIODevice::WriteOnly)) {
                out.write(data);
                if (out.commit()) {
                    finish(*job, base + QStringLiteral(".png"), name);
                    return;
                }
            }
        } else if (reply->error() != QNetworkReply::ContentNotFoundError
                   && !reply->property("emujiTooLarge").toBool() // too large: next name
                   && reply->error() != QNetworkReply::NoError) {
            // Network trouble (GitHub limits bursts of downloads): try the
            // same name again a little later, then give up for now without
            // remembering a miss.
            qCWarning(lcCovers) << "Copertina non scaricata:" << reply->errorString();
            if (job->attempts++ < 3) {
                --job->next;
                QTimer::singleShot(10000 * job->attempts, this, [this, job, generation] {
                    if (generation == m_generation)
                        fetchNext(job);
                });
                return;
            }
            --m_active;
            m_inFlight.remove(job->req.path);
            pump();
            return;
        }
        fetchNext(job);
    });
}

// PS3 and PS Vita games carry their own art, which the thumbnail archive
// mostly lacks: the Vita's start screen (sce_sys/pic0.png, else the
// LiveArea background or the icon), the PS3's title icon (ICON0.PNG beside
// PARAM.SFO). Read from the game's folder, from inside a .vpk, or, for a
// .pkg (encrypted), from where the emulator installed it.
namespace {

const QStringList &artNames(const QString &systemId)
{
    static const QStringList vita{QStringLiteral("sce_sys/pic0.png"), QStringLiteral("sce_sys/livearea/contents/bg0.png"),
                                  QStringLiteral("sce_sys/icon0.png")};
    static const QStringList ps3{QStringLiteral("PS3_GAME/ICON0.PNG"), QStringLiteral("ICON0.PNG"), QStringLiteral("PS3_GAME/PIC1.PNG")};
    static const QStringList none;
    return systemId == u"psvita" ? vita : systemId == u"ps3" ? ps3 : none;
}

bool isPng(const QByteArray &data)
{
    return data.startsWith("\x89PNG") && data.size() < (16 << 20);
}

// `rel` below `dir`, whatever the case of each part.
QString findBelow(const QDir &dir, const QString &rel)
{
    QDir d = dir;
    const QStringList parts = rel.split(u'/');
    for (int i = 0; i < parts.size(); ++i) {
        QString match;
        for (const QFileInfo &e : d.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot))
            if (e.fileName().compare(parts.at(i), Qt::CaseInsensitive) == 0)
                match = e.absoluteFilePath();
        if (match.isEmpty())
            return {};
        if (i + 1 == parts.size())
            return match;
        d = QDir(match);
    }
    return {};
}

QByteArray readPng(const QString &path)
{
    QFile f(path);
    if (path.isEmpty() || f.size() > (16 << 20) || !f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray data = f.readAll();
    return isPng(data) ? data : QByteArray();
}

// A .vpk is a zip of the game's folder.
QByteArray fromVpk(const QString &path, const QStringList &names)
{
    struct archive *a = archive_read_new();
    archive_read_support_format_zip(a);
    archive_read_support_filter_all(a);
    QHash<QString, QByteArray> found;
    if (archive_read_open_filename(a, QFile::encodeName(path).constData(), 1 << 16) == ARCHIVE_OK) {
        struct archive_entry *e = nullptr;
        while (archive_read_next_header(a, &e) == ARCHIVE_OK) {
            const QString name = QString::fromUtf8(archive_entry_pathname(e)).toLower();
            for (const QString &n : names) {
                if (name != n.toLower() || archive_entry_size(e) > (16 << 20))
                    continue;
                QByteArray data(archive_entry_size(e), Qt::Uninitialized);
                if (archive_read_data(a, data.data(), size_t(data.size())) == data.size() && isPng(data))
                    found.insert(n, data);
            }
        }
    }
    archive_read_free(a);
    for (const QString &n : names)
        if (found.contains(n))
            return found.value(n);
    return {};
}

// The title id of a PKG: its content id ("EP0700-PCSB00563_00-...") at 0x30.
QString pkgTitleId(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray h = f.read(0x30 + 0x24);
    if (h.size() < 0x30 + 0x24 || !h.startsWith("\x7FPKG"))
        return {};
    const QString content = QString::fromLatin1(h.mid(0x30, 0x24));
    static const QRegularExpression re(QStringLiteral(R"(^[A-Z0-9]{6}-([A-Z]{4}[0-9]{5})_)"));
    const auto m = re.match(content);
    return m.hasMatch() ? m.captured(1) : QString();
}

QByteArray ownArt(const QString &systemId, const QString &gamePath)
{
    const QStringList &names = artNames(systemId);
    if (names.isEmpty())
        return {};
    const QFileInfo fi(gamePath);
    const QString ext = fi.suffix().toLower();
    if (ext == u"vpk")
        return fromVpk(gamePath, names);
    // Installed by the emulator into the console's storage, a folder
    // named after the title id (Vita: ux0/app/<id>, PS3: dev_hdd0/game/<id>):
    // plain files there, even when the game's own folder keeps them
    // encrypted (a Vita dump with sce_pfs).
    auto installed = [&](const QString &id) -> QByteArray {
        if (id.isEmpty() || !QDir(Paths::saveDir(systemId)).exists())
            return {};
        QDirIterator it(Paths::saveDir(systemId), {id}, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QDir dir(it.next());
            for (const QString &n : names)
                if (const QByteArray d = readPng(findBelow(dir, n)); !d.isEmpty())
                    return d;
            // PS3: the icon sits in the game's own folder.
            if (const QByteArray d = readPng(findBelow(dir, QStringLiteral("ICON0.PNG"))); !d.isEmpty())
                return d;
        }
        return {};
    };
    if (ext == u"pkg")
        return installed(pkgTitleId(gamePath));
    // A folder game: from its file upwards, a few folders.
    QDir dir = fi.isDir() ? QDir(gamePath) : fi.absoluteDir();
    for (int up = 0; up < 3; ++up) {
        for (const QString &n : names)
            if (const QByteArray d = readPng(findBelow(dir, n)); !d.isEmpty())
                return d;
        if (!dir.cdUp())
            break;
    }
    // Its images unreadable (encrypted): the emulator's installed copy.
    const QString sfo = systemId == u"psvita" ? disc::vitaSfo(gamePath) : disc::ps3Sfo(gamePath);
    return sfo.isEmpty() ? QByteArray() : installed(disc::sfoText(sfo, "TITLE_ID"));
}

} // namespace

QString CoverFetcher::officialTitle(const QString &datName)
{
    // Official title without the release tags: "Super Mario World (USA)" -> "Super Mario World"
    QString title = datName;
    static const QRegularExpression tags(QStringLiteral(R"(\s*[\(\[][^\)\]]*[\)\]])"));
    title.remove(tags);
    title = title.trimmed();
    // "Legend of Zelda, The - A Link to the Past" -> "The Legend of Zelda - A Link to the Past"
    static const QRegularExpression article(QStringLiteral(R"(^(.*?), (The|A|An)( - .*|$))"));
    if (const auto m = article.match(title); m.hasMatch())
        title = m.captured(2) + u' ' + m.captured(1) + m.captured(3);
    return title;
}

void CoverFetcher::requestTitle(const Request &r)
{
    // A cover chosen by the user: only the game's official name is wanted.
    if (!m_enabled || m_inFlight.contains(r.path) || !cachedTitle(r.systemId, r.gameId).isEmpty())
        return;
    if (fresh(coverBase(r.systemId, r.gameId) + QStringLiteral(".notitle"), kNoCoverRetryDays))
        return;
    const SystemDef *sys = SystemCatalog::instance().byId(r.systemId);
    if (!sys || sys->database.isEmpty())
        return;
    m_inFlight.insert(r.path);
    Job job;
    job.req = r;
    job.titleOnly = true;
    m_waiting.push_back(job);
    ensureIndex(r.systemId);
    pump();
}

void CoverFetcher::finishTitle(const Job &job)
{
    const QString base = coverBase(job.req.systemId, job.req.gameId);
    QDir().mkpath(QFileInfo(base).absolutePath());
    const QString title = officialTitle(job.candidates.value(0));
    if (!title.isEmpty()) {
        QSaveFile t(base + QStringLiteral(".title"));
        if (t.open(QIODevice::WriteOnly)) {
            t.write(title.toUtf8());
            t.commit();
        }
    } else {
        QFile none(base + QStringLiteral(".notitle"));
        if (none.open(QIODevice::WriteOnly))
            none.close();
    }
    --m_active;
    m_inFlight.remove(job.req.path);
    if (!title.isEmpty())
        Q_EMIT titleReady(job.req.path, title);
    pump();
}

void CoverFetcher::finish(const Job &job, const QString &foundCover, const QString &datName)
{
    const QString base = coverBase(job.req.systemId, job.req.gameId);
    QDir().mkpath(QFileInfo(base).absolutePath());
    QString coverPath = foundCover;
    // No box in the archive: the game's own art, if it has some.
    if (coverPath.isEmpty()) {
        const QByteArray art = ownArt(job.req.systemId, job.req.path);
        if (!artNames(job.req.systemId).isEmpty())
            qCInfo(lcCovers) << "Nessuna copertina nell'archivio per" << job.req.path
                             << (art.isEmpty() ? "e nessuna immagine nel gioco" : ": uso l'immagine del gioco");
        if (!art.isEmpty()) {
            QSaveFile out(base + QStringLiteral(".png"));
            if (out.open(QIODevice::WriteOnly) && out.write(art) == art.size() && out.commit())
                coverPath = base + QStringLiteral(".png");
        }
    }

    const QString title = officialTitle(datName);
    if (!title.isEmpty()) {
        QSaveFile t(base + QStringLiteral(".title"));
        if (t.open(QIODevice::WriteOnly)) {
            t.write(title.toUtf8());
            t.commit();
        }
    }
    if (coverPath.isEmpty()) {
        QFile none(base + QStringLiteral(".none"));
        if (none.open(QIODevice::WriteOnly))
            none.close();
    } else {
        QFile::remove(base + QStringLiteral(".none"));
    }

    --m_active;
    m_inFlight.remove(job.req.path);
    Q_EMIT coverReady(job.req.path, coverPath, title);
    pump();
}

} // namespace emuji
