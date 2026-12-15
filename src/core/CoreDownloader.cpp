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
#include <QSaveFile>
#include <QtEndian>

#include <zlib.h>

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

void CoreDownloader::download(const QString &systemId, const QString &context)
{
    const SystemDef *sys = SystemCatalog::instance().byId(systemId);
    if (!sys || m_busy)
        return;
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

    m_reply = m_net->get(QNetworkRequest(url));
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 got, qint64 total) {
        m_progress = total > 0 ? double(got) / double(total) : -1;
        Q_EMIT progressChanged();
    });
    connect(m_reply, &QNetworkReply::finished, this, [this] {
        QNetworkReply *reply = m_reply;
        reply->deleteLater();
        const SystemDef *sys = SystemCatalog::instance().byId(m_systemId);
        if (reply->error() == QNetworkReply::OperationCanceledError) {
            done(false, tr("Download cancelled"));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            done(false, tr("Could not download the files %1 needs: %2").arg(m_systemName, reply->errorString()));
            return;
        }
        const QByteArray zip = reply->readAll();
        if (!sha256Matches(zip, m_entry.value(u"assets").toObject().value(u"sha256").toString())) {
            done(false, tr("The files %1 needs are damaged: %2").arg(m_systemName, tr("checksum mismatch")));
            return;
        }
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

void CoreDownloader::cancel()
{
    if (m_reply)
        m_reply->abort();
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

    m_reply = m_net->get(QNetworkRequest(url));
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 got, qint64 total) {
        m_progress = total > 0 ? double(got) / double(total) : -1;
        Q_EMIT progressChanged();
    });
    connect(m_reply, &QNetworkReply::finished, this, [this, library] {
        QNetworkReply *reply = m_reply;
        reply->deleteLater();
        if (reply->error() == QNetworkReply::OperationCanceledError) {
            done(false, tr("Download cancelled"));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            done(false, tr("Could not download the emulator: %1").arg(reply->errorString()));
            return;
        }
        const QByteArray zip = reply->readAll();
        if (!sha256Matches(zip, m_entry.value(u"core").toObject().value(u"sha256").toString())) {
            done(false, tr("The downloaded emulator is damaged: %1").arg(tr("checksum mismatch")));
            return;
        }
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
    const quint16 entries = readLE<quint16>(zip, eocd + 10);
    qsizetype cd = readLE<quint32>(zip, eocd + 16);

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
            // The archive is checked by SHA-256 first; still, no 4 GB allocation
            // on the word of a header.
            if (size > 1024u * 1024 * 1024)
                return fail(QStringLiteral("entry too large: %1").arg(name));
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
