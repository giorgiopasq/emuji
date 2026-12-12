// SPDX-License-Identifier: GPL-3.0-or-later
#include "CoreDownloader.h"

#include <QCoreApplication>
#include <QDir>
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

namespace emuji {

namespace {

QString buildbotBase()
{
    // Overridable for tests and mirrors.
    const QString env = qEnvironmentVariable("EMUJI_CORE_URL");
    return env.isEmpty() ? QStringLiteral("https://buildbot.libretro.com/nightly/linux/x86_64/latest/") : env;
}

QString assetsBase()
{
    const QString env = qEnvironmentVariable("EMUJI_ASSETS_URL");
    return env.isEmpty() ? QStringLiteral("https://buildbot.libretro.com/assets/") : env;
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
    return SystemCatalog::findCore(*sys).isEmpty() || SystemCatalog::assetsMissing(*sys) ? sys->id : QString();
}

void CoreDownloader::download(const QString &systemId, const QString &context)
{
    const SystemDef *sys = SystemCatalog::instance().byId(systemId);
    if (!sys || m_busy)
        return;
    m_context = context;
    m_systemName = sys->name;
    m_systemId = sys->id;
    m_candidates = sys->cores;
    m_lastError.clear();
    m_busy = true;
    m_progress = -1;
    Q_EMIT busyChanged();
    Q_EMIT progressChanged();
    if (SystemCatalog::findCore(*sys).isEmpty())
        tryNext();
    else
        coreReady();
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
    const SystemDef *sys = SystemCatalog::instance().byId(m_systemId);
    const QUrl url(assetsBase() + sys->assets);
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
        // Unpack next to the old copy, then swap: a half-written folder never
        // counts as installed.
        const QString dir = Paths::assetDir(*sys);
        const QString staging = dir + QStringLiteral(".new");
        QDir(staging).removeRecursively();
        QString error;
        bool ok = unzipTo(reply->readAll(), staging, &error);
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

void CoreDownloader::tryNext()
{
    if (m_candidates.isEmpty()) {
        done(false, m_lastError.isEmpty() ? tr("No downloadable emulator for %1").arg(m_systemName) : m_lastError);
        return;
    }
    const QString stem = m_candidates.takeFirst();
    const QUrl url(buildbotBase() + stem + QStringLiteral("_libretro.so.zip"));
    qCInfo(lcCoreDl) << "Scarico" << url.toString();

    m_reply = m_net->get(QNetworkRequest(url));
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 got, qint64 total) {
        m_progress = total > 0 ? double(got) / double(total) : -1;
        Q_EMIT progressChanged();
    });
    connect(m_reply, &QNetworkReply::finished, this, [this, stem] {
        QNetworkReply *reply = m_reply;
        reply->deleteLater();
        if (reply->error() == QNetworkReply::OperationCanceledError) {
            done(false, tr("Download cancelled"));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            m_lastError = tr("Could not download the emulator: %1").arg(reply->errorString());
            if (reply->error() == QNetworkReply::ContentNotFoundError) {
                tryNext(); // this core is not on the buildbot, try the next one
                return;
            }
            done(false, m_lastError);
            return;
        }
        QString name, error;
        const QByteArray so = unzipFirst(reply->readAll(), &name, &error);
        if (so.isEmpty() || !so.startsWith("\x7f" "ELF")) {
            m_lastError = tr("The downloaded emulator is damaged: %1").arg(error);
            tryNext();
            return;
        }
        const QString target = QDir(Paths::userCoreDir()).filePath(stem + QStringLiteral("_libretro.so"));
        QSaveFile out(target);
        if (!out.open(QIODevice::WriteOnly) || out.write(so) != so.size() || !out.commit()) {
            done(false, tr("Could not save the emulator in %1").arg(Paths::userCoreDir()));
            return;
        }
        QFile::setPermissions(target, QFile::permissions(target) | QFile::ExeOwner | QFile::ExeGroup
                                          | QFile::ExeOther);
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
