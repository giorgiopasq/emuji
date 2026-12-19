// SPDX-License-Identifier: GPL-3.0-or-later
#include "CoreDownloader.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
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
#include <QSaveFile>
#include <QUrl>
#include <QtEndian>

#include <zlib.h>

#include "ResumableDownload.h"
#include "SystemCatalog.h"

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

template <typename T>
T readLE(const QByteArray &data, qsizetype offset)
{
    return qFromLittleEndian<T>(reinterpret_cast<const uchar *>(data.constData() + offset));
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
            const QString installed = QJsonDocument::fromJson(record.readAll()).object().value(u"version").toString();
            const QString published = entry.value(u"version").toString();
            if (!published.isEmpty() && installed != published) {
                qCInfo(lcCoreDl) << "Aggiornamento disponibile:" << library << installed << "->" << published;
                m_outdated.insert(library);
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
    m_firmwareRetried = false;
    Q_EMIT busyChanged();
    Q_EMIT progressChanged();
    fetchFirmwareList();
}

void CoreDownloader::fetchFirmwareList()
{
    const SystemDef *sys = SystemCatalog::instance().byId(m_systemId);
    if (!sys)
        return done(false, {});
    // Sony's update list names the current files and their sizes.
    const QUrl listUrl = overHttp(QUrl(sys->firmwareList));
    qCInfo(lcCoreDl) << "Leggo l'elenco aggiornamenti Sony" << listUrl.toString();
    QNetworkRequest request(listUrl);
    request.setTransferTimeout(60000);
    m_reply = m_net->get(request);
    connect(m_reply, &QNetworkReply::finished, this, [this, sys] {
        QNetworkReply *reply = m_reply;
        reply->deleteLater();
        if (reply->error() == QNetworkReply::OperationCanceledError) {
            done(false, tr("Download cancelled"));
            return;
        }
        const QString list = QString::fromUtf8(reply->read(1 << 20));
        if (reply->error() != QNetworkReply::NoError) {
            done(false, tr("Could not reach PlayStation's servers: %1").arg(reply->errorString()));
            return;
        }
        const QDir bios(Paths::biosDir(*sys));
        for (const auto &[name, pattern] : sys->firmwareFiles) {
            // Already there (added by hand, or fetched before): kept.
            bool have = false;
            for (const QFileInfo &e : bios.entryInfoList(QDir::Files))
                have |= e.fileName().compare(name, Qt::CaseInsensitive) == 0;
            if (have)
                continue;
            const auto m = QRegularExpression(pattern).match(list);
            const QUrl url(m.captured(1).trimmed());
            if (!m.hasMatch() || !sonyUrl(url)) {
                done(false, tr("PlayStation's servers no longer list %1: add it with Add BIOS").arg(name));
                return;
            }
            FirmwareFile f{name, url, 0};
            // Sizes as the list gives them (Vita): progress, and a check.
            const QRegularExpression sizeRe(QStringLiteral("size=\"(\\d+)\"[^>]*>\\s*$"));
            if (const auto sz = sizeRe.match(list.left(m.capturedStart(1))); sz.hasMatch())
                f.size = sz.captured(1).toLongLong();
            if (f.size < 0 || f.size > kMaxFirmwareFile)
                f.size = 0;
            m_firmwareTotal += f.size;
            m_firmwareQueue.append(f);
        }
        if (m_firmwareQueue.isEmpty()) {
            done(true, {});
            return;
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
        qCInfo(lcCoreDl) << "Software di sistema pronto per" << m_systemName;
        done(true, {});
        return;
    }
    const FirmwareFile entry = m_firmwareQueue.at(index);
    const QString name = entry.name;
    const QUrl url = overHttp(entry.url);
    QDir().mkpath(Paths::biosDir(*sys));
    const QString target = QDir(Paths::biosDir(*sys)).filePath(name);
    const QString part = target + QStringLiteral(".part");
    qCInfo(lcCoreDl) << "Scarico" << name << "da" << url.toString();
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
        const QString pinned = sys ? sys->firmwareSha256.value(name) : QString();
        bool hashOk = false;
        if (!pinned.isEmpty() && !tooBig && header) {
            QFile f(part);
            QCryptographicHash h(QCryptographicHash::Sha256);
            hashOk = f.open(QIODevice::ReadOnly) && h.addData(&f) && QString::fromLatin1(h.result().toHex()) == pinned;
        }
        const bool sizeOk = entry.size <= 0 || got == entry.size;
        if (tooBig || !header || !sizeOk || !hashOk) {
            qCWarning(lcCoreDl) << name << "scartato: dimensione" << got << "attesa" << entry.size << "intestazione" << header
                                << "impronta" << (pinned.isEmpty() ? "non fissata" : hashOk ? "giusta" : "diversa");
            QFile::remove(part);
            // Pieced together from resumed connections and wrong: once more,
            // in one piece, before calling it anything else.
            if (dl->resumed() && !m_firmwareRetried) {
                qCWarning(lcCoreDl) << name << "ripreso a pezzi e non valido: lo riscarico da capo";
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

void CoreDownloader::fetchIndex()
{
    qCInfo(lcCoreDl) << "Leggo l'elenco degli emulatori" << indexUrl().toString();
    m_reply = m_net->get(QNetworkRequest(indexUrl()));
    connect(m_reply, &QNetworkReply::finished, this, [this] {
        QNetworkReply *reply = m_reply;
        reply->deleteLater();
        if (reply->error() == QNetworkReply::OperationCanceledError) {
            done(false, tr("Download cancelled"));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            done(false, tr("Could not reach the list of emulators: %1").arg(reply->errorString()));
            return;
        }
        const QJsonObject cores = QJsonDocument::fromJson(reply->readAll()).object().value(u"cores").toObject();
        const SystemDef *sys = SystemCatalog::instance().byId(m_systemId);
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
    qCInfo(lcCoreDl) << "Scarico i file di supporto" << url.toString();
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
        qCInfo(lcCoreDl) << "File di supporto installati in" << dir;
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
        if (reply->error() == QNetworkReply::OperationCanceledError) {
            done(false, tr("Download cancelled"));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            done(false, failed.arg(reply->errorString()));
            return;
        }
        const QByteArray zip = reply->readAll();
        if (!sha256Matches(zip, sha256)) {
            done(false, damaged.arg(tr("checksum mismatch")));
            return;
        }
        use(zip);
    });
}

void CoreDownloader::cancel()
{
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
    qCInfo(lcCoreDl) << "Scarico" << m_entry.value(u"name").toString() << m_entry.value(u"version").toString()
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
        const QString target = QDir(Paths::userCoreDir()).filePath(library);
        QSaveFile out(target);
        if (!out.open(QIODevice::WriteOnly) || out.write(so) != so.size() || !out.commit()) {
            done(false, tr("Could not save the emulator in %1").arg(Paths::userCoreDir()));
            return;
        }
        QFile::setPermissions(target, QFile::permissions(target) | QFile::ExeOwner | QFile::ExeGroup
                                          | QFile::ExeOther);
        // What was installed, for future updates.
        QSaveFile record(target + QStringLiteral(".json"));
        if (record.open(QIODevice::WriteOnly)) {
            QJsonObject info{{QStringLiteral("name"), m_entry.value(u"name")},
                             {QStringLiteral("version"), m_entry.value(u"version")},
                             {QStringLiteral("sha256"), m_entry.value(u"core").toObject().value(u"sha256")}};
            record.write(QJsonDocument(info).toJson());
            record.commit();
        }
        m_outdated.remove(library);
        qCInfo(lcCoreDl) << "Core installato:" << target;
        coreReady();
    });
}

void CoreDownloader::done(bool ok, const QString &error)
{
    m_busy = false;
    Q_EMIT busyChanged();
    Q_EMIT finished(ok, error, m_context);
}

// A small zip reader of our own, not libarchive as for "Add games": the
// emulators' archives are checked in memory (SHA-256, then each entry's CRC
// and size bounds) before anything touches the disk, and this keeps the code
// that runs on downloaded data short enough to read in one go.
bool CoreDownloader::unzipEach(const QByteArray &zip,
                               const std::function<bool(const QString &, const QByteArray &)> &fn,
                               QString *error)
{
    auto fail = [error](const QString &e) {
        if (error)
            *error = e;
        return false;
    };
    // End of central directory: last 22..65557 bytes.
    const qsizetype minEocd = 22;
    if (zip.size() < minEocd)
        return fail(QStringLiteral("too small"));
    qsizetype eocd = -1;
    for (qsizetype i = zip.size() - minEocd; i >= 0 && i >= zip.size() - 65557; --i) {
        if (readLE<quint32>(zip, i) == 0x06054b50) {
            eocd = i;
            break;
        }
    }
    if (eocd < 0)
        return fail(QStringLiteral("not a zip file"));
    // At most 65535 entries in the format (16 bits; zip64 is refused). Each
    // entry at most 1 GB, all of them together at most 4 GB once unpacked,
    // whatever the compression: checked on the headers before unpacking.
    constexpr quint64 kMaxEntry = quint64(1) << 30;
    constexpr quint64 kMaxTotal = quint64(4) << 30;
    // And at most 20000 files: Dolphin's support files, the most today,
    // are 2727; the format's 65535 is no limit for a folder to fill.
    constexpr quint16 kMaxEntries = 20000;
    const quint16 entries = readLE<quint16>(zip, eocd + 10);
    if (entries > kMaxEntries)
        return fail(QStringLiteral("too many files in the archive"));
    const qsizetype cdStart = readLE<quint32>(zip, eocd + 16);
    {
        // First pass, on the central directory only: the limits hold before
        // anything is unpacked or allocated.
        quint64 total = 0;
        qsizetype at = cdStart;
        for (quint16 n = 0; n < entries; ++n) {
            if (at < 0 || at + 46 > zip.size() || readLE<quint32>(zip, at) != 0x02014b50)
                return fail(QStringLiteral("bad central directory"));
            const quint16 method = readLE<quint16>(zip, at + 10);
            const quint32 compSize = readLE<quint32>(zip, at + 20);
            const quint32 size = readLE<quint32>(zip, at + 24);
            if (size > kMaxEntry || compSize > kMaxEntry || (method == 0 && compSize != size))
                return fail(QStringLiteral("entry too large"));
            total += size;
            if (total > kMaxTotal)
                return fail(QStringLiteral("archive too large once unpacked"));
            at += 46 + readLE<quint16>(zip, at + 28) + readLE<quint16>(zip, at + 30) + readLE<quint16>(zip, at + 32);
        }
    }
    qsizetype cd = cdStart;

    for (quint16 n = 0; n < entries; ++n) {
        if (cd + 46 > zip.size() || readLE<quint32>(zip, cd) != 0x02014b50)
            return fail(QStringLiteral("bad central directory"));
        const quint16 method = readLE<quint16>(zip, cd + 10);
        const quint32 crc = readLE<quint32>(zip, cd + 16);
        const quint32 compSize = readLE<quint32>(zip, cd + 20);
        const quint32 size = readLE<quint32>(zip, cd + 24);
        const quint16 nameLen = readLE<quint16>(zip, cd + 28);
        const quint16 extraLen = readLE<quint16>(zip, cd + 30);
        const quint16 commentLen = readLE<quint16>(zip, cd + 32);
        const quint32 localOffset = readLE<quint32>(zip, cd + 42);
        const QString name = QString::fromUtf8(zip.mid(cd + 46, nameLen));
        cd += 46 + nameLen + extraLen + commentLen;

        if (name.endsWith(u'/'))
            continue; // directory entry
        if (compSize == 0xFFFFFFFFu || size == 0xFFFFFFFFu)
            return fail(QStringLiteral("zip64 archives are not supported"));
        if (qsizetype(localOffset) + 30 > zip.size() || readLE<quint32>(zip, localOffset) != 0x04034b50)
            return fail(QStringLiteral("bad local header"));
        const quint16 localNameLen = readLE<quint16>(zip, localOffset + 26);
        const quint16 localExtraLen = readLE<quint16>(zip, localOffset + 28);
        const qsizetype dataOffset = localOffset + 30 + localNameLen + localExtraLen;
        if (dataOffset + qsizetype(compSize) > zip.size())
            return fail(QStringLiteral("truncated"));

        QByteArray out;
        if (method == 0) {
            out = zip.mid(dataOffset, compSize);
        } else if (method == 8) {
            out.resize(size);
            z_stream zs{};
            if (inflateInit2(&zs, -MAX_WBITS) != Z_OK)
                return fail(QStringLiteral("zlib"));
            zs.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(zip.constData() + dataOffset));
            zs.avail_in = compSize;
            zs.next_out = reinterpret_cast<Bytef *>(out.data());
            zs.avail_out = size;
            const int r = inflate(&zs, Z_FINISH);
            inflateEnd(&zs);
            if (r != Z_STREAM_END || zs.total_out != size)
                return fail(QStringLiteral("inflate failed: %1").arg(name));
        } else {
            return fail(QStringLiteral("unsupported compression %1").arg(method));
        }
        if (crc32(0L, reinterpret_cast<const Bytef *>(out.constData()), uInt(out.size())) != crc)
            return fail(QStringLiteral("checksum mismatch: %1").arg(name));
        if (!fn(name, out))
            return true;
    }
    return true;
}

QByteArray CoreDownloader::unzipFirst(const QByteArray &zip, QString *name, QString *error)
{
    QByteArray result;
    bool found = false;
    const bool ok = unzipEach(zip, [&](const QString &n, const QByteArray &data) {
        if (name)
            *name = n;
        result = data;
        found = true;
        return false;
    }, error);
    if (ok && !found && error)
        *error = QStringLiteral("empty archive");
    return ok ? result : QByteArray();
}

bool CoreDownloader::unzipTo(const QByteArray &zip, const QString &dir, QString *error)
{
    const QDir root(dir);
    if (!QDir().mkpath(dir)) {
        if (error)
            *error = QStringLiteral("cannot create %1").arg(dir);
        return false;
    }
    const QString rootPath = QDir::cleanPath(root.absolutePath()) + u'/';
    bool writeOk = true;
    const bool ok = unzipEach(zip, [&](const QString &name, const QByteArray &data) {
        const QString target = QDir::cleanPath(root.absoluteFilePath(name));
        if (QDir::isAbsolutePath(name) || !target.startsWith(rootPath)) {
            if (error)
                *error = QStringLiteral("unsafe path in archive: %1").arg(name);
            return writeOk = false;
        }
        QDir().mkpath(QFileInfo(target).absolutePath());
        QFile f(target);
        if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size()) {
            if (error)
                *error = QStringLiteral("cannot write %1").arg(target);
            return writeOk = false;
        }
        return true;
    }, error);
    return ok && writeOk;
}

} // namespace emuji
