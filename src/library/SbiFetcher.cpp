// SPDX-License-Identifier: GPL-3.0-or-later
#include "library/SbiFetcher.h"

#include "core/CoreDownloader.h"
#include "core/DiscImage.h"
#include "core/SystemCatalog.h"
#include "library/CoverFetcher.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>

Q_LOGGING_CATEGORY(lcSbi, "emuji.sbi")

namespace emuji {

namespace {

// Redump's pack of every PlayStation .sbi (a zip); Redump is slow at
// times, so a generous timeout, and plain http if https fails.
const char *const kPackUrls[] = {"https://redump.org/sbi/psx/", "http://redump.org/sbi/psx/"};
constexpr int kTimeoutMs = 120000;
constexpr qint64 kMaxPack = 32 * 1024 * 1024;
constexpr int kRefreshDays = 30; // new LibCrypt dumps are rare

QString packPath()
{
    return QDir(Paths::appDataDir()).filePath(QStringLiteral("redump/psx-sbi.zip"));
}

bool isDisc(const QString &path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    return ext == u"cue" || ext == u"chd" || ext == u"pbp" || ext == u"ccd";
}

QString baseOf(const QString &name)
{
    QString n = name.section(u'/', -1).section(u'\\', -1);
    const qsizetype dot = n.lastIndexOf(u'.');
    return dot > 0 ? n.left(dot) : n;
}

} // namespace

SbiFetcher::SbiFetcher(QObject *parent)
    : QObject(parent), m_net(new QNetworkAccessManager(this))
{
}

QString SbiFetcher::sbiPathFor(const QString &gamePath)
{
    const QFileInfo fi(gamePath);
    return fi.absoluteDir().filePath(fi.completeBaseName() + QStringLiteral(".sbi"));
}

bool SbiFetcher::needsLookup(const QString &gamePath) const
{
    const SystemDef *sys = SystemCatalog::instance().forFile(gamePath);
    if (!sys || sys->id != u"psx" || !isDisc(gamePath) || m_looked.contains(gamePath))
        return false;
    // A .sbi already there, whatever the case of its extension.
    const QFileInfo fi(gamePath);
    for (const QFileInfo &e : fi.absoluteDir().entryInfoList({fi.completeBaseName() + QStringLiteral(".*")}, QDir::Files))
        if (e.suffix().compare(u"sbi", Qt::CaseInsensitive) == 0)
            return false;
    return true;
}

QStringList SbiFetcher::candidateNames(const QString &gamePath)
{
    QStringList names{QFileInfo(gamePath).completeBaseName()};
    // A cue named otherwise: the DAT's names for the disc's game code.
    const QString serial = disc::ps1Serial(gamePath);
    if (!serial.isEmpty())
        names << CoverFetcher::namesForSerial(QStringLiteral("psx"), serial);
    names.removeDuplicates();
    return names;
}

QByteArray SbiFetcher::findInPack(const QByteArray &pack, const QStringList &names, QString *found)
{
    QByteArray result;
    auto matches = [&](const QString &entry) {
        const QString b = baseOf(entry);
        for (const QString &n : names)
            if (b.compare(n, Qt::CaseInsensitive) == 0)
                return true;
        return false;
    };
    QString error;
    CoreDownloader::unzipEach(pack, [&](const QString &name, const QByteArray &data) {
        const QString ext = QFileInfo(name).suffix().toLower();
        if (ext == u"sbi" && matches(name)) {
            result = data;
            if (found)
                *found = name;
            return false;
        }
        // A pack of zips, one per disc.
        if (ext == u"zip" && matches(name)) {
            CoreDownloader::unzipEach(data, [&](const QString &inner, const QByteArray &d) {
                if (QFileInfo(inner).suffix().compare(u"sbi", Qt::CaseInsensitive) != 0)
                    return true;
                result = d;
                if (found)
                    *found = name + u'/' + inner;
                return false;
            }, &error);
            return result.isEmpty();
        }
        return true;
    }, &error);
    // An .sbi starts with "SBI\0".
    if (!result.startsWith(QByteArrayLiteral("SBI\0")))
        result.clear();
    return result;
}

void SbiFetcher::place(const QString &gamePath, const QByteArray &pack)
{
    QString found;
    const QByteArray sbi = findInPack(pack, candidateNames(gamePath), &found);
    if (sbi.isEmpty()) {
        qCInfo(lcSbi) << "Nessun SBI per" << gamePath << "(disco senza LibCrypt)";
        return;
    }
    QSaveFile out(sbiPathFor(gamePath));
    if (out.open(QIODevice::WriteOnly) && out.write(sbi) == sbi.size() && out.commit())
        qCInfo(lcSbi) << "SBI" << found << "messo accanto a" << gamePath;
    else
        qCWarning(lcSbi) << "Non riesco a scrivere" << out.fileName();
}

void SbiFetcher::lookup(const QString &gamePath, const QString &context)
{
    m_looked.insert(gamePath);
    const QFileInfo cached(packPath());
    auto fromCache = [this, gamePath, context] {
        QFile f(packPath());
        if (f.open(QIODevice::ReadOnly))
            place(gamePath, f.readAll());
        // Always after lookup() has returned, as with a download.
        QMetaObject::invokeMethod(this, [this, context] { Q_EMIT finished(context); }, Qt::QueuedConnection);
    };
    if (cached.exists() && cached.lastModified().daysTo(QDateTime::currentDateTime()) < kRefreshDays) {
        fromCache();
        return;
    }
    download(0, fromCache);
}

void SbiFetcher::download(int attempt, const std::function<void()> &then)
{
    QNetworkRequest request{QUrl(QString::fromLatin1(kPackUrls[attempt]))};
    request.setTransferTimeout(kTimeoutMs);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Emuji/" EMUJI_VERSION));
    QNetworkReply *reply = m_net->get(request);
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 got, qint64) {
        if (got > kMaxPack)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, attempt, then] {
        reply->deleteLater();
        const QByteArray pack = reply->error() == QNetworkReply::NoError ? reply->readAll() : QByteArray();
        if (pack.startsWith("PK")) {
            QDir().mkpath(QFileInfo(packPath()).absolutePath());
            QSaveFile out(packPath());
            if (out.open(QIODevice::WriteOnly) && out.write(pack) == pack.size())
                out.commit();
            qCInfo(lcSbi) << "Pacchetto SBI scaricato da" << reply->url().toString() << pack.size() << "byte";
        } else {
            qCWarning(lcSbi) << "Pacchetto SBI non scaricato da" << reply->url().toString() << ":"
                             << reply->errorString() << "HTTP"
                             << reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()
                             << pack.left(60);
            if (attempt + 1 < int(std::size(kPackUrls))) {
                download(attempt + 1, then);
                return;
            }
            // Offline, or Redump unreachable: an older pack still serves.
        }
        then();
    });
}

} // namespace emuji
