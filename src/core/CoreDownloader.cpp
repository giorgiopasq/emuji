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
    const SystemDef *sys = SystemCatalog::instance().byExtension(QFileInfo(gamePath).suffix());
    if (!sys || sys->requiresHwRender)
        return {};
    return SystemCatalog::findCore(*sys).isEmpty() ? sys->id : QString();
}

void CoreDownloader::download(const QString &systemId, const QString &context)
{
    const SystemDef *sys = SystemCatalog::instance().byId(systemId);
    if (!sys || m_busy)
        return;
    m_context = context;
    m_systemName = sys->name;
    m_candidates = sys->cores;
    m_lastError.clear();
    m_busy = true;
    m_progress = -1;
    Q_EMIT busyChanged();
    Q_EMIT progressChanged();
    tryNext();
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
        done(true, {});
    });
}

void CoreDownloader::done(bool ok, const QString &error)
{
    m_busy = false;
    Q_EMIT busyChanged();
    Q_EMIT finished(ok, error, m_context);
}

QByteArray CoreDownloader::unzipFirst(const QByteArray &zip, QString *name, QString *error)
{
    auto fail = [error](const QString &e) {
        if (error)
            *error = e;
        return QByteArray();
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
    const quint32 cdOffset = readLE<quint32>(zip, eocd + 16);
    if (qsizetype(cdOffset) + 46 > zip.size() || readLE<quint32>(zip, cdOffset) != 0x02014b50)
        return fail(QStringLiteral("bad central directory"));

    const quint16 method = readLE<quint16>(zip, cdOffset + 10);
    const quint32 crc = readLE<quint32>(zip, cdOffset + 16);
    const quint32 compSize = readLE<quint32>(zip, cdOffset + 20);
    const quint32 size = readLE<quint32>(zip, cdOffset + 24);
    const quint16 nameLen = readLE<quint16>(zip, cdOffset + 28);
    const quint32 localOffset = readLE<quint32>(zip, cdOffset + 42);
    if (name)
        *name = QString::fromUtf8(zip.mid(cdOffset + 46, nameLen));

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
            return fail(QStringLiteral("inflate failed"));
    } else {
        return fail(QStringLiteral("unsupported compression %1").arg(method));
    }
    if (crc32(0L, reinterpret_cast<const Bytef *>(out.constData()), uInt(out.size())) != crc)
        return fail(QStringLiteral("checksum mismatch"));
    return out;
}

} // namespace emuji
