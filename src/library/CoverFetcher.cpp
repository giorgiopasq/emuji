// SPDX-License-Identifier: GPL-3.0-or-later
#include "CoverFetcher.h"
#include "core/ReplyCheck.h"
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

#include "covers/CoverMatcher.h"
#include "covers/GameArt.h"
#include "core/SystemCatalog.h"

Q_LOGGING_CATEGORY(lcCovers, "emuji.covers", QtInfoMsg)

namespace emuji {

namespace {

constexpr int kMaxActive = 3;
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

bool fresh(const QString &path, int days)
{
    const QFileInfo fi(path);
    return fi.exists() && fi.lastModified().daysTo(QDateTime::currentDateTime()) < days;
}

} // namespace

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
            // The name becomes a folder's: only the consoles Emuji knows.
            if (!SystemCatalog::instance().byId(sys))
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
    struct Cached { QDateTime modified; std::shared_ptr<const DatIndex> index; };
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
                                                     : std::make_shared<const DatIndex>();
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
        const QByteArray dat = reply->readAll();
        if (arrivedWhole(reply, dat.size())) {
            QSaveFile out(file);
            if (out.open(QIODevice::WriteOnly)) {
                out.write(dat);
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
        job.candidates = coverCandidates(*index, file, job.req.systemId, job.req.gameId);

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
        const bool whole = arrivedWhole(reply, data.size());
        if (whole && data.startsWith("\x89PNG")) {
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
                   && !whole) {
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
