// SPDX-License-Identifier: GPL-3.0-or-later
#include "CoreDownloader.h"

#include "Background.h"
#include "CoreTags.h"
#include "OldCores.h"
#include "Platform.h"
#include "ResumeManifest.h"
#include "core/WriteWhole.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QPointer>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrl>

#include <algorithm>
#include <filesystem>
#include <utility>

#include "ResumableDownload.h"
#include "SystemCatalog.h"
#include "ZipReader.h"

Q_LOGGING_CATEGORY(lcCoreDl, "emuji.coredownload", QtInfoMsg)

namespace {

// An index entry for this platform. Linux builds are the entry itself (the
// index's original form, which older Emujis read); other platforms' builds
// are under "platforms": {"windows-x64": {library, version, tag, core,
// assets}}, over the shared fields (name, systems, license...). Empty when
// the core isn't built for this platform.
QJsonObject forThisPlatform(const QJsonObject &entry)
{
#ifdef _WIN32
    const QJsonObject p = entry.value(u"platforms").toObject().value(u"windows-x64").toObject();
    if (p.isEmpty())
        return {};
    QJsonObject merged = entry;
    merged.remove(QStringLiteral("platforms"));
    merged.remove(QStringLiteral("previous"));
    merged.remove(QStringLiteral("assets")); // the Linux ones; the platform's own come next
    for (auto it = p.begin(); it != p.end(); ++it)
        merged.insert(it.key(), it.value());
    return merged;
#else
    return entry;
#endif
}

} // namespace

namespace emuji {

namespace {

// The list of emulators Emuji may download: built and published by the
// emuji-cores repository from pinned sources (see its README).
// EMUJI_CORES_INDEX overrides it for tests and mirrors.
QUrl indexUrl()
{
    const QString env = qEnvironmentVariable("EMUJI_CORES_INDEX");
    return QUrl(env.isEmpty()
                    ? QStringLiteral("https://raw.githubusercontent.com/giorgiopasq/emuji-cores/main/index.json")
                    : env);
}

bool sha256Matches(const QByteArray &data, const QString &expected)
{
    return !expected.isEmpty()
        && QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex() == expected.toLatin1().toLower();
}

// What was installed, beside the emulator (<library>.json).
// The build that says it is `made` ("LRPS2 b87aa77": it ends with the source's
// commit), among those published now and the ones before them.
QJsonObject buildThatMade(const QString &made, const QJsonObject &cores, const SystemDef &system)
{
    for (const QString &id : system.cores) {
        const QJsonObject now = forThisPlatform(cores.value(id).toObject());
        QJsonArray all = now.value(u"previous").toArray();
        all.prepend(now);
        for (const QJsonValue &v : std::as_const(all)) {
            const QJsonObject build = v.toObject();
            const QString commit = build.value(u"upstream").toObject().value(u"commit").toString().left(7);
            if (commit.size() == 7 && made.contains(commit) && build.value(u"library") == QString(id + platform::coreSuffix()))
                return build;
        }
    }
    return {};
}

// A rename that replaces, on every system.
bool replaceFile(const QString &from, const QString &to)
{
    std::error_code e;
    std::filesystem::rename(QFileInfo(from).filesystemFilePath(), QFileInfo(to).filesystemFilePath(), e);
    return !e;
}

void writeRecord(const QString &path, const QJsonObject &info)
{
    writeWhole(path, QJsonDocument(info).toJson());
}

} // namespace

CoreDownloader::CoreDownloader(QObject *parent)
    : QObject(parent)
    , m_net(new QNetworkAccessManager(this))
{
    m_net->setTransferTimeout(60000);
}

QString CoreDownloader::missingCoreFor(const QString &gamePath) const
{
    const SystemDef *sys = SystemCatalog::instance().forFile(gamePath);
    if (!sys)
        return {};
    return SystemCatalog::findCore(*sys).isEmpty() || SystemCatalog::assetsMissing(*sys) || isOutdated(*sys)
               ? sys->id : QString();
}

bool CoreDownloader::isOutdated(const SystemDef &system) const
{
    const QString path = SystemCatalog::findCore(system);
    return !path.isEmpty() && m_outdated.contains(QFileInfo(path).fileName())
           && QFileInfo(path).absolutePath() == QDir(Paths::userCoreDir()).absolutePath();
}

void CoreDownloader::checkUpdates()
{
    if (!m_busy && m_installing.acquire(installLock())) { // (or another Emuji is at it)
        finishInstalls();
        m_installing.release();
    }
    QNetworkReply *reply = m_net->get(QNetworkRequest(indexUrl()));
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError)
            return; // offline: the cores we have are fine
        const QJsonObject cores = QJsonDocument::fromJson(reply->readAll()).object().value(u"cores").toObject();
        for (auto it = cores.begin(); it != cores.end(); ++it) {
            const QJsonObject entry = forThisPlatform(it.value().toObject());
            const QString library = entry.value(u"library").toString();
            if (library.isEmpty() || library.contains(u'/'))
                continue;
            QFile record(QDir(Paths::userCoreDir()).filePath(library + QStringLiteral(".json")));
            if (!record.open(QIODevice::ReadOnly))
                continue; // not one of ours
            QJsonObject info = QJsonDocument::fromJson(record.readAll()).object();
            record.close();
            const QString installed = info.value(u"version").toString();
            const QString published = entry.value(u"version").toString();
            if (!published.isEmpty() && installed != published) {
                qCInfo(lcCoreDl) << "Update available:" << library << installed << "->" << published;
                m_outdated.insert(library);
            }
            // Installed before Emuji noted the source commit: noted now, if
            // this is the very build the list has.
            const QString commit = entry.value(u"upstream").toObject().value(u"commit").toString();
            if (!commit.isEmpty() && !info.contains(u"commit")
                && info.value(u"sha256") == entry.value(u"core").toObject().value(u"sha256")) {
                info.insert(QStringLiteral("commit"), commit);
                writeRecord(record.fileName(), info);
            }
        }
    });
}

QString CoreDownloader::missingFirmwareFor(const QString &gamePath) const
{
    const SystemDef *sys = SystemCatalog::instance().forFile(gamePath);
    if (!sys || sys->firmwareList.isEmpty() || SystemCatalog::biosProblem(*sys).isEmpty())
        return {};
    return sys->id;
}

QString CoreDownloader::biosNeededFor(const QString &gamePath) const
{
    const SystemDef *sys = SystemCatalog::instance().forFile(gamePath);
    if (!sys || !sys->firmwareList.isEmpty())
        return {};
    return SystemCatalog::biosProblem(*sys).isEmpty() ? QString() : sys->name;
}

namespace {

// Sony's update servers have no working HTTPS (checked in the CI): plain
// HTTP, with every file checked against its pinned SHA-256 (and, when the
// list gives one, its exact size).
QUrl overHttp(QUrl url)
{
    url.setScheme(QStringLiteral("http"));
    return url;
}

bool sonyUrl(const QUrl &url)
{
    return url.isValid() && (url.scheme() == u"http" || url.scheme() == u"https")
           && url.host().endsWith(u".playstation.net");
}

// A PS3 update is about 200 MB, the biggest Vita package 130 MB.
constexpr qint64 kMaxFirmwareFile = qint64(1) << 30;

// Those already there (added by hand, or fetched before) are kept.
QList<SystemDef::FirmwareSource> missingFirmware(const SystemDef &system)
{
    QList<SystemDef::FirmwareSource> missing = system.firmwareFiles;
    const QDir bios(Paths::biosDir(system));
    for (const QFileInfo &e : bios.entryInfoList(QDir::Files))
        missing.removeIf([&e](const auto &f) { return e.fileName().compare(f.name, Qt::CaseInsensitive) == 0; });
    return missing;
}

} // namespace

void CoreDownloader::downloadFirmware(const QString &systemId, const QString &context)
{
    const SystemDef *sys = SystemCatalog::instance().byId(systemId);
    if (!sys || sys->firmwareList.isEmpty() || m_busy)
        return;
    m_context = context;
    m_systemName = sys->name;
    m_systemId = sys->id;
    m_firmware = true;
    m_busy = true;
    m_progress = -1;
    m_firmwareQueue.clear();
    m_firmwareTotal = m_firmwareDone = 0;
    m_firmwareRetried = m_firmwareListed = false;
    Q_EMIT busyChanged();
    Q_EMIT progressChanged();
    bool addresses = true;
    for (const SystemDef::FirmwareSource &source : missingFirmware(*sys)) {
        FirmwareFile f{source.name, QUrl(source.url), source.size};
        addresses &= sonyUrl(f.url);
        m_firmwareTotal += f.size;
        m_firmwareQueue.append(f);
    }
    if (addresses)
        fetchFirmwareFile(0);
    else
        fetchFirmwareList();
}

void CoreDownloader::fetchFirmwareList()
{
    const SystemDef *sys = SystemCatalog::instance().byId(m_systemId);
    if (!sys)
        return done(false, {});
    // Sony's update list names the newest files, and for the Vita their sizes.
    m_firmwareListed = true;
    m_firmwareQueue.clear();
    m_firmwareTotal = m_firmwareDone = 0;
    const QUrl listUrl = overHttp(QUrl(sys->firmwareList));
    qCInfo(lcCoreDl) << "Reading Sony's update list" << listUrl.toString();
    QNetworkRequest request(listUrl);
    request.setTransferTimeout(60000);
    m_reply = m_net->get(request);
    connect(m_reply, &QNetworkReply::finished, this, [this, sys] {
        QNetworkReply *reply = m_reply;
        reply->deleteLater();
        if (failedReply(reply, tr("Could not reach PlayStation's servers: %1")))
            return;
        const QString list = QString::fromUtf8(reply->read(1 << 20));
        for (const SystemDef::FirmwareSource &source : missingFirmware(*sys)) {
            const auto m = QRegularExpression(source.pattern).match(list);
            const QUrl url(m.captured(1).trimmed());
            if (!m.hasMatch() || !sonyUrl(url)) {
                done(false, tr("PlayStation's servers no longer list %1: add it with Add BIOS").arg(source.name));
                return;
            }
            FirmwareFile f{source.name, url, 0};
            // Sizes as the list gives them (Vita): progress, and a check.
            const QRegularExpression sizeRe(QStringLiteral("size=\"(\\d+)\"[^>]*>\\s*$"));
            if (const auto sz = sizeRe.match(list.left(m.capturedStart(1))); sz.hasMatch())
                f.size = sz.captured(1).toLongLong();
            if (f.size < 0 || f.size > kMaxFirmwareFile)
                f.size = 0;
            qCInfo(lcCoreDl) << "In the list:" << f.name << f.size << f.url.toString();
            // Another version than the one whose hash Emuji has: said now,
            // not after 200 MB that would be thrown away.
            const bool sameFile = source.url.isEmpty() || QUrl(source.url).path() == url.path();
            if (!sameFile || (source.size > 0 && f.size > 0 && source.size != f.size)) {
                done(false, tr("PlayStation's servers now give another version of %1, one this Emuji doesn't know yet. "
                               "Nothing was downloaded. Update Emuji, or add the file yourself with Add BIOS.").arg(f.name));
                return;
            }
            m_firmwareTotal += f.size;
            m_firmwareQueue.append(f);
        }
        fetchFirmwareFile(0);
    });
}

void CoreDownloader::fetchFirmwareFile(int index)
{
    const SystemDef *sys = SystemCatalog::instance().byId(m_systemId);
    if (!sys)
        return done(false, {});
    if (index >= m_firmwareQueue.size()) {
        qCInfo(lcCoreDl) << "System software ready for" << m_systemName;
        done(true, {});
        return;
    }
    const FirmwareFile entry = m_firmwareQueue.at(index);
    const QString name = entry.name;
    const QUrl url = overHttp(entry.url);
    QDir().mkpath(Paths::biosDir(*sys));
    const QString target = QDir(Paths::biosDir(*sys)).filePath(name);
    const QString part = target + QStringLiteral(".part");
    qCInfo(lcCoreDl) << "Downloading" << name << "from" << url.toString();
    // Sony's servers drop connections now and then: the download resumes
    // where it broke off, a few times (ResumableDownload).
    auto *dl = new ResumableDownload(m_net, url, part, kMaxFirmwareFile, this);
    m_firmwareDownload = dl;
    const qint64 before = m_firmwareDone;
    connect(dl, &ResumableDownload::progress, this, [this, before](qint64 got, qint64 total) {
        m_firmwareDone = before + got;
        const qint64 all = m_firmwareTotal > 0 ? m_firmwareTotal : total;
        m_progress = all > 0 ? qMin(1.0, double(m_firmwareDone) / double(all)) : -1;
        Q_EMIT progressChanged();
    });
    connect(dl, &ResumableDownload::finished, this, [this, dl, part, target, entry, index, before](bool ok, bool cancelled,
                                                                                                const QString &error) {
        dl->deleteLater();
        const QString name = entry.name;
        const bool tooBig = !ok && error == u"larger than expected";
        const qint64 got = QFileInfo(part).size();
        if (cancelled) {
            QFile::remove(part);
            done(false, tr("Download cancelled"));
            return;
        }
        if (!ok && !tooBig) {
            QFile::remove(part);
            // Not a byte of it: gone from the address Emuji knows, maybe
            // moved. The list knows.
            if (got == 0 && !m_firmwareListed && !error.startsWith(u"cannot write to disk")) {
                qCWarning(lcCoreDl) << name << "is no longer at its address:" << error;
                fetchFirmwareList();
                return;
            }
            if (error.startsWith(u"cannot write to disk"))
                done(false, tr("Could not save %1: the disk is full or can't be written to.").arg(name));
            else
                done(false, tr("Could not download %1 from PlayStation's servers: %2").arg(name, error));
            return;
        }
        // A PlayStation update package starts with "SCEUF", and has the
        // size Sony's list gives for it.
        QFile check(part);
        const bool header = check.open(QIODevice::ReadOnly) && check.read(5).startsWith("SCEUF");
        check.close();
        // Sony serves its updates over plain HTTP only (no valid certificate
        // on any of its update servers, checked in the CI): what makes a file
        // Sony's is its SHA-256, pinned in systems.json from a copy checked
        // against hashes published independently (PS3 4.93: PS3 Developer
        // Wiki's MD5 and SHA-1, Scoop's SHA-256). Every file needs one: a
        // file with no pinned hash, or another one, is never installed.
        const SystemDef *sys = SystemCatalog::instance().byId(m_systemId);
        QString pinned;
        for (const SystemDef::FirmwareSource &source : sys ? sys->firmwareFiles : QList<SystemDef::FirmwareSource>())
            if (source.name == name)
                pinned = source.sha256;
        bool hashOk = false;
        if (!pinned.isEmpty() && !tooBig && header) {
            QFile f(part);
            QCryptographicHash h(QCryptographicHash::Sha256);
            hashOk = f.open(QIODevice::ReadOnly) && h.addData(&f) && QString::fromLatin1(h.result().toHex()) == pinned;
        }
        const bool sizeOk = entry.size <= 0 || got == entry.size;
        if (tooBig || !header || !sizeOk || !hashOk) {
            qCWarning(lcCoreDl) << name << "discarded: size" << got << "expected" << entry.size << "header" << header
                                << "hash" << (pinned.isEmpty() ? "not pinned" : hashOk ? "right" : "different");
            QFile::remove(part);
            // Pieced together from resumed connections and wrong: once more,
            // in one piece, before calling it anything else.
            if (dl->resumed() && !m_firmwareRetried) {
                qCWarning(lcCoreDl) << name << "resumed in pieces and not valid: downloading it again from the start";
                m_firmwareRetried = true;
                m_firmwareDone = before;
                fetchFirmwareFile(index);
                return;
            }
            // A whole, well-formed package that isn't the one Emuji knows: a
            // newer version from Sony, or a file changed on the way (plain
            // HTTP). Which, Emuji can't tell; either way it isn't installed.
            if (!tooBig && header && sizeOk && !pinned.isEmpty() && !hashOk)
                done(false, tr("The %1 downloaded is not the version this Emuji knows: it may be a newer version "
                               "from Sony, or the file was altered on the way. It was not installed. Update Emuji, or "
                               "add the file yourself with Add BIOS.").arg(name));
            else
                done(false, tr("The system software downloaded is damaged: %1").arg(name));
            return;
        }
        QFile::remove(target);
        if (!QFile::rename(part, target)) {
            QFile::remove(part);
            done(false, tr("Could not save the system software in %1").arg(QFileInfo(target).absolutePath()));
            return;
        }
        m_firmwareRetried = false;
        fetchFirmwareFile(index + 1);
    });
    dl->start();
}

void CoreDownloader::download(const QString &systemId, const QString &context)
{
    const SystemDef *sys = SystemCatalog::instance().byId(systemId);
    if (!sys || m_busy)
        return;
    m_firmware = false;
    m_context = context;
    m_systemName = sys->name;
    m_systemId = sys->id;
    m_entry = {};
    m_busy = true;
    m_progress = -1;
    Q_EMIT busyChanged();
    Q_EMIT progressChanged();
    fetchIndex();
}

void CoreDownloader::fetchOlder(const QString &systemId, const QString &made, const QString &context)
{
    if (m_busy || made.isEmpty() || !SystemCatalog::instance().byId(systemId)) {
        Q_EMIT olderFinished(false, {}, context);
        return;
    }
    m_older = made;
    download(systemId, context);
}

void CoreDownloader::fetchIndex()
{
    qCInfo(lcCoreDl) << "Reading the list of emulators" << indexUrl().toString();
    m_reply = m_net->get(QNetworkRequest(indexUrl()));
    connect(m_reply, &QNetworkReply::finished, this, [this] {
        QNetworkReply *reply = m_reply;
        reply->deleteLater();
        if (failedReply(reply, tr("Could not reach the list of emulators: %1")))
            return;
        const QJsonObject cores = QJsonDocument::fromJson(reply->readAll()).object().value(u"cores").toObject();
        const SystemDef *sys = SystemCatalog::instance().byId(m_systemId);
        if (!m_older.isEmpty()) {
            m_entry = buildThatMade(m_older, cores, *sys);
            if (m_entry.isEmpty())
                done(false, tr("it is no longer published"));
            else
                fetchCore();
            return;
        }
        // The system's preferred emulator among those published.
        for (const QString &id : sys->cores) {
            const QJsonObject entry = forThisPlatform(cores.value(id).toObject());
            if (!entry.isEmpty() && entry.value(u"systems").toVariant().toStringList().contains(m_systemId)) {
                m_entry = entry;
                break;
            }
        }
        if (m_entry.isEmpty()) {
            done(false, tr("No downloadable emulator for %1").arg(m_systemName));
            return;
        }
        if (SystemCatalog::findCore(*sys).isEmpty() || isOutdated(*sys))
            fetchCore();
        else
            coreReady();
    });
}

void CoreDownloader::coreReady()
{
    const SystemDef *sys = SystemCatalog::instance().byId(m_systemId);
    if (sys && SystemCatalog::assetsMissing(*sys))
        fetchAssets();
    else
        done(true, {});
}

void CoreDownloader::fetchAssets()
{
    const QJsonObject assets = m_entry.value(u"assets").toObject();
    if (assets.isEmpty()) {
        done(false, tr("Could not download the files %1 needs: %2").arg(m_systemName, tr("not published")));
        return;
    }
    const QUrl url(assets.value(u"url").toString());
    qCInfo(lcCoreDl) << "Downloading the support files" << url.toString();
    m_progress = -1;
    Q_EMIT progressChanged();

    fetchZip(url, assets.value(u"sha256").toString(), qint64(assets.value(u"size").toDouble()),
             tr("Could not download the files %1 needs: %2").arg(m_systemName),
             tr("The files %1 needs are damaged: %2").arg(m_systemName), [this](const QByteArray &zip) {
        const SystemDef *sys = SystemCatalog::instance().byId(m_systemId);
        // Unpack next to the old copy, then swap: a half-written folder never
        // counts as installed.
        const QString dir = Paths::assetDir(*sys);
        const QString staging = dir + QStringLiteral(".new");
        QDir(staging).removeRecursively();
        QString error;
        bool ok = unzipTo(zip, staging, &error);
        // Some mirrors pack the files without their top folder ("compat.ini"
        // instead of "PPSSPP/compat.ini"): put them where the core looks.
        const QFileInfo check(sys->assetsCheck);
        if (ok && !QFileInfo::exists(staging + u'/' + sys->assetsCheck) && check.path() != u"."
            && QFileInfo::exists(staging + u'/' + check.fileName())) {
            const QString wrapped = staging + QStringLiteral(".wrap");
            QDir(wrapped).removeRecursively();
            ok = QDir().rename(staging, wrapped) && QDir().mkpath(QFileInfo(staging + u'/' + check.path()).path())
                 && QDir().rename(wrapped, staging + u'/' + check.path());
        }
        if (!ok || !QFileInfo::exists(staging + u'/' + sys->assetsCheck)) {
            QDir(staging).removeRecursively();
            done(false, tr("The files %1 needs are damaged: %2").arg(m_systemName, error));
            return;
        }
        QDir(dir).removeRecursively();
        if (!QDir().rename(staging, dir)) {
            done(false, tr("Could not save the files %1 needs in %2").arg(m_systemName, dir));
            return;
        }
        qCInfo(lcCoreDl) << "Support files installed in" << dir;
        done(true, {});
    });
}

void CoreDownloader::fetchZip(const QUrl &url, const QString &sha256, qint64 size, const QString &failed,
                              const QString &damaged, std::function<void(const QByteArray &)> use)
{
    // The download stays in memory until its checksum is checked: never more
    // than the size the list gives (with room for a list a little out of
    // date), or 2 GB when it gives none.
    // A hard ceiling whatever the list says, checked before any arithmetic.
    constexpr qint64 kMaxDownload = qint64(2) << 30;
    if (size > kMaxDownload) {
        done(false, damaged.arg(tr("larger than expected")));
        return;
    }
    const qint64 limit = size > 0 ? qMin(kMaxDownload, size + size / 10 + (1 << 20)) : kMaxDownload;
    // Download, progress, cancel, and the checksum: the same for an emulator
    // and for its support files. `failed` and `damaged` take the reason.
    m_reply = m_net->get(QNetworkRequest(url));
    auto tooLarge = std::make_shared<bool>(false);
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this, limit, tooLarge](qint64 got, qint64 total) {
        if ((got > limit || total > limit) && !*tooLarge) {
            *tooLarge = true;
            m_reply->abort();
            return;
        }
        m_progress = total > 0 ? double(got) / double(total) : -1;
        Q_EMIT progressChanged();
    });
    connect(m_reply, &QNetworkReply::finished, this, [this, sha256, failed, damaged, tooLarge, use = std::move(use)] {
        QNetworkReply *reply = m_reply;
        reply->deleteLater();
        if (*tooLarge) {
            done(false, damaged.arg(tr("larger than expected")));
            return;
        }
        if (failedReply(reply, failed))
            return;
        const QByteArray zip = reply->readAll();
        if (!sha256Matches(zip, sha256)) {
            done(false, damaged.arg(tr("checksum mismatch")));
            return;
        }
        use(zip);
    });
}

bool CoreDownloader::failedReply(const QNetworkReply *reply, const QString &message)
{
    if (reply->error() == QNetworkReply::NoError)
        return false;
    done(false, reply->error() == QNetworkReply::OperationCanceledError ? tr("Download cancelled")
                                                                        : message.arg(reply->errorString()));
    return true;
}

void CoreDownloader::cancel()
{
    m_cancelled = m_busy;
    if (m_reply)
        m_reply->abort();
    if (m_firmwareDownload)
        m_firmwareDownload->abort();
}

void CoreDownloader::fetchCore()
{
    const QJsonObject core = m_entry.value(u"core").toObject();
    const QString library = m_entry.value(u"library").toString();
    const QUrl url(core.value(u"url").toString());
    if (library.isEmpty() || library.contains(u'/') || library.contains(u'\\') || library.startsWith(u'.') || !url.isValid()) {
        done(false, tr("No downloadable emulator for %1").arg(m_systemName));
        return;
    }
    qCInfo(lcCoreDl) << "Downloading" << m_entry.value(u"name").toString() << m_entry.value(u"version").toString()
                     << url.toString();

    fetchZip(url, core.value(u"sha256").toString(), qint64(core.value(u"size").toDouble()),
             tr("Could not download the emulator: %1"),
             tr("The downloaded emulator is damaged: %1"), [this, library](const QByteArray &zip) {
        QString name, error;
        const QByteArray so = unzipFirst(zip, &name, &error);
        // A shared library of this system: ELF on Linux, PE ("MZ") on Windows.
#ifdef _WIN32
        const bool library_ok = so.startsWith("MZ");
#else
        const bool library_ok = so.startsWith("\x7f" "ELF");
#endif
        if (so.isEmpty() || !library_ok) {
            if (error.isEmpty())
                error = tr("not a library for this system");
            done(false, tr("The downloaded emulator is damaged: %1").arg(error));
            return;
        }
        // One at a time in there, and nothing of an installation cut short
        // that couldn't be put right yet.
        if (!m_installing.acquire(installLock()) || !finishInstalls()) {
            m_installing.release();
            done(false, tr("Could not save the emulator in %1").arg(Paths::userCoreDir()));
            return;
        }
        // First beside the others, whole and with its record: nothing is
        // replaced until this computer has been seen to run it.
        const QString incoming = QDir(Paths::userCoreDir()).filePath(QStringLiteral("incoming"));
        const QString staged = QDir(incoming).filePath(library);
        const QJsonObject record{{QStringLiteral("name"), m_entry.value(u"name")},
                                 {QStringLiteral("version"), m_entry.value(u"version")},
                                 {QStringLiteral("commit"), m_entry.value(u"upstream").toObject().value(u"commit")},
                                 {QStringLiteral("sha256"), m_entry.value(u"core").toObject().value(u"sha256")}};
        QDir().mkpath(incoming);
        if (!writeWhole(staged, so) || !writeWhole(staged + QStringLiteral(".json"), QJsonDocument(record).toJson())) {
            QDir(incoming).removeRecursively();
            done(false, tr("Could not save the emulator in %1").arg(Paths::userCoreDir()));
            return;
        }
        QFile::setPermissions(staged, QFile::permissions(staged) | QFile::ExeOwner | QFile::ExeGroup | QFile::ExeOther);
        m_progress = -1;
        Q_EMIT progressChanged();
        const SystemDef *sys = SystemCatalog::instance().byId(m_systemId);
        const QString systemDir = sys ? Paths::systemDir(*sys) : QString();
        QPointer<CoreDownloader> self(this);
        background::run([self, staged, systemDir, library] {
            const CoreTags::Trial trial = CoreTags::tryOut(staged, systemDir, CoreTags::hostBinary(), 30000);
            QMetaObject::invokeMethod(qApp, [self, library, trial] {
                if (self)
                    self->installCore(library, trial.tag, trial.clean);
            }, Qt::QueuedConnection);
        });
    });
}

// An installation cut short (the computer went off): finished if the emulator
// was already in its place, undone otherwise.
// With m_installing held. False if something is left: what is needed to try
// again stays where it is.
bool CoreDownloader::finishInstalls()
{
    const QDir cores(Paths::userCoreDir()), incoming(cores.filePath(QStringLiteral("incoming")));
    if (!incoming.exists())
        return true;
    bool ok = true;
    for (const QString &name : incoming.entryList({QStringLiteral("*.json")}, QDir::Files)) {
        const QString library = QFileInfo(name).completeBaseName(), record = cores.filePath(name);
        if (name == u"replaced.json" || QFileInfo::exists(record) || !QFileInfo::exists(cores.filePath(library)))
            continue;
        const QString old = incoming.filePath(QStringLiteral("replaced.json"));
        const bool inPlace = !QFileInfo::exists(incoming.filePath(library));
        if ((inPlace || QFileInfo::exists(old)) && !replaceFile(inPlace ? incoming.filePath(name) : old, record)) {
            qCWarning(lcCoreDl) << "Interrupted installation, not put right yet:" << library;
            ok = false;
            continue;
        }
        qCInfo(lcCoreDl) << "Interrupted installation" << (inPlace ? "completed:" : "undone:") << library;
    }
    if (ok)
        QDir(incoming).removeRecursively();
    return ok;
}

QString CoreDownloader::installLock()
{
    return QDir(Paths::userCoreDir()).filePath(QStringLiteral(".install.lock"));
}

// Tried and found good (`tag`: what it says it is), it takes the place of the
// one before.
void CoreDownloader::installCore(const QString &library, const QString &tag, bool clean)
{
    const QString incoming = QDir(Paths::userCoreDir()).filePath(QStringLiteral("incoming"));
    const QString staged = QDir(incoming).filePath(library), target = QDir(Paths::userCoreDir()).filePath(library);
    auto failed = [&](const QString &error) {
        QDir(incoming).removeRecursively();
        done(false, error);
    };
    if (m_cancelled)
        return failed({});
    if (tag.isEmpty())
        return failed(m_older.isEmpty() ? tr("The new version of the emulator doesn't start on this computer")
                                        : tr("it doesn't start on this computer"));
    // It says what it is, and then ends badly. In place of one that works, no;
    // where there is none it is better than nothing: by then a game's saves
    // are on disk.
    if (!clean) {
        qCWarning(lcCoreDl) << "It starts, and doesn't end as it should:" << library << tag;
        if (m_older.isEmpty() && QFileInfo::exists(target))
            return failed(tr("The new version of the emulator doesn't work as it should on this computer"));
    }
    if (!m_older.isEmpty()) {
        // For one save: beside the installed one, not in its place.
        if (!resume::sameCore(m_older, tag))
            return failed(tr("it is no longer published"));
        const bool kept = OldCores::keep(staged);
        QDir(incoming).removeRecursively();
        return done(kept, kept ? QString() : tr("Could not save the emulator in %1").arg(Paths::userCoreDir()));
    }
    // The one replaced stays, for the quick saves only it can read. (PS3 and
    // PS Vita have none, and theirs are the biggest.)
    const auto &systems = SystemCatalog::instance().systems();
    const bool quickSaves = std::any_of(systems.cbegin(), systems.cend(), [&](const SystemDef &s) {
        return s.saveStates && s.cores.contains(library.chopped(platform::coreSuffix().size()));
    });
    if (quickSaves && !OldCores::keep(target))
        return failed(tr("Could not save the emulator in %1").arg(Paths::userCoreDir()));
    // Both files are on this disk already: only names change, which needs no
    // room. The old record goes first, the new one comes last: cut short in
    // between, an emulator is never taken for another, and finishInstalls()
    // knows how far it got.
    const QString record = target + QStringLiteral(".json"), aside = QDir(incoming).filePath(QStringLiteral("replaced.json"));
    const bool had = QFileInfo::exists(record);
    if (had && !replaceFile(record, aside))
        return failed(tr("Could not save the emulator in %1").arg(Paths::userCoreDir()));
    if (!replaceFile(staged, target)) { // (Windows: a game is using it)
        if (had && !replaceFile(aside, record)) // finishInstalls() tries again
            return done(false, tr("Could not save the emulator in %1").arg(Paths::userCoreDir()));
        return failed(tr("Could not save the emulator in %1").arg(Paths::userCoreDir()));
    }
    if (replaceFile(staged + QStringLiteral(".json"), record))
        QDir(incoming).removeRecursively();
    else
        qCWarning(lcCoreDl) << "Record not in place yet:" << record; // next time
    CoreTags::remember(target, tag);
    m_outdated.remove(library);
    qCInfo(lcCoreDl) << "Core installed:" << target << tag;
    coreReady();
}

void CoreDownloader::done(bool ok, const QString &error)
{
    m_busy = false;
    m_installing.release();
    const bool cancelled = std::exchange(m_cancelled, false);
    if (!std::exchange(m_older, {}).isEmpty()) {
        qCInfo(lcCoreDl) << "Earlier version:" << ok << error;
        Q_EMIT busyChanged();
        Q_EMIT olderFinished(ok, error, m_context);
        return;
    }
    // An update that fails is no reason not to play: the emulator installed
    // is there, whole. It is tried again at the next start of Emuji.
    if (!ok && !m_firmware) {
        const SystemDef *sys = SystemCatalog::instance().byId(m_systemId);
        const QString installed = sys ? SystemCatalog::findCore(*sys) : QString();
        if (!installed.isEmpty() && !SystemCatalog::assetsMissing(*sys)) {
            qCWarning(lcCoreDl) << "Update failed, the installed one stays:" << installed << "-" << error;
            m_outdated.remove(QFileInfo(installed).fileName());
            Q_EMIT busyChanged();
            if (!cancelled) // stopped by hand: the user may not want to play now
                Q_EMIT updateFailed(m_systemName, error);
            Q_EMIT finished(!cancelled, error, m_context);
            return;
        }
    }
    Q_EMIT busyChanged();
    Q_EMIT finished(ok, error, m_context);
}

} // namespace emuji
