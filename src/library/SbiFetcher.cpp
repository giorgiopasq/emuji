// SPDX-License-Identifier: GPL-3.0-or-later
#include "library/SbiFetcher.h"
#include "core/WriteWhole.h"
#include "core/ReplyCheck.h"

#include "core/CoreDownloader.h"
#include "core/ZipReader.h"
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
#include <QRegularExpression>

#include <algorithm>

Q_LOGGING_CATEGORY(lcSbi, "emuji.sbi")

namespace emuji {

namespace {

// Redump's pack of every PlayStation .sbi (a zip); plain http if https fails.
const char *const kPackUrls[] = {"https://redump.org/sbi/psx/", "http://redump.org/sbi/psx/"};
constexpr int kTimeoutMs = 25000; // without a byte: somebody is waiting to play
constexpr qint64 kMaxPack = 32 * 1024 * 1024;
constexpr int kRefreshDays = 30; // new LibCrypt dumps are rare
constexpr qint64 kAgainMs = 60000; // after a pack that could not be had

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

// An .sbi: "SBI\0", then entries of a BCD time (3 bytes), a type and its
// data (type 1: the 10-byte subchannel Q; 2, 3: a 3-byte time). Anything
// else (a file damaged or replaced on the way) is not written beside a game.
bool validSbi(const QByteArray &d)
{
    if (!d.startsWith(QByteArrayLiteral("SBI\0")) || d.size() < 8 || d.size() > 64 * 1024)
        return false;
    auto bcd = [](uchar c) { return (c >> 4) <= 9 && (c & 0x0F) <= 9; };
    qsizetype at = 4;
    int entries = 0;
    while (at < d.size()) {
        if (at + 4 > d.size())
            return false;
        for (int i = 0; i < 3; ++i)
            if (!bcd(uchar(d[at + i])))
                return false;
        const uchar type = uchar(d[at + 3]);
        const qsizetype len = type == 1 ? 10 : (type == 2 || type == 3) ? 3 : -1;
        if (len < 0 || at + 4 + len > d.size())
            return false;
        at += 4 + len;
        ++entries;
    }
    return entries > 0;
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

QStringList SbiFetcher::discsOf(const QString &gamePath)
{
    const QFileInfo fi(gamePath);
    if (fi.suffix().compare(u"m3u", Qt::CaseInsensitive) != 0)
        return isDisc(gamePath) ? QStringList{gamePath} : QStringList();
    QStringList out;
    QFile f(gamePath);
    if (fi.size() > 64 * 1024 || !f.open(QIODevice::ReadOnly | QIODevice::Text))
        return out;
    while (!f.atEnd()) {
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (line.isEmpty() || line.startsWith(u'#'))
            continue;
        const QString disc = QDir::cleanPath(fi.absoluteDir().absoluteFilePath(line.section(u'|', 0, 0)));
        if (isDisc(disc) && QFileInfo::exists(disc) && !out.contains(disc))
            out << disc;
    }
    return out;
}

// A .sbi already there, whatever the case of its extension.
static bool hasSbi(const QString &disc)
{
    const QFileInfo fi(disc);
    const QString base = fi.completeBaseName();
    for (const QFileInfo &e : fi.absoluteDir().entryInfoList(QDir::Files))
        if (e.suffix().compare(u"sbi", Qt::CaseInsensitive) == 0 && e.completeBaseName() == base)
            return true;
    return false;
}

bool SbiFetcher::needsLookup(const QString &gamePath) const
{
    const SystemDef *sys = SystemCatalog::instance().forFile(gamePath);
    if (!sys || sys->id != u"psx" || m_looked.contains(gamePath))
        return false;
    if (const auto it = m_failed.constFind(gamePath); it != m_failed.cend() && QDateTime::currentMSecsSinceEpoch() - *it < kAgainMs)
        return false;
    const QStringList discs = discsOf(gamePath);
    return !std::all_of(discs.cbegin(), discs.cend(), hasSbi);
}

// "Game (Italy) (Disc 2)": 2; 0: it doesn't say.
static int discNumber(const QString &name)
{
    static const QRegularExpression re(QStringLiteral("\\((?:Disc|Disk|CD)\\s*(\\d+)"), QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(name);
    return m.hasMatch() ? m.captured(1).toInt() : 0;
}

QStringList SbiFetcher::candidateNames(const QString &gamePath, int number)
{
    QStringList names{QFileInfo(gamePath).completeBaseName()};
    // A cue named otherwise: the DAT's names for the disc's game code.
    const QString serial = disc::ps1Serial(gamePath);
    if (!serial.isEmpty())
        names << CoverFetcher::namesForSerial(QStringLiteral("psx"), serial);
    // The discs of a game may have one code: the key of another is no use.
    if (const int its = discNumber(names.first()); its > 0)
        number = its;
    names.removeIf([number](const QString &n) { const int d = discNumber(n); return number > 0 && d > 0 && d != number; });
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
    unzipEach(pack, [&](const QString &name, const QByteArray &data) {
        const QString ext = QFileInfo(name).suffix().toLower();
        if (ext == u"sbi" && matches(name)) {
            result = data;
            if (found)
                *found = name;
            return false;
        }
        // A pack of zips, one per disc.
        if (ext == u"zip" && matches(name)) {
            unzipEach(data, [&](const QString &inner, const QByteArray &d) {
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
    if (!validSbi(result))
        result.clear();
    return result;
}

int SbiFetcher::place(const QString &gamePath, const QByteArray &pack)
{
    int written = 0;
    const QStringList discs = discsOf(gamePath);
    for (qsizetype i = 0; i < discs.size(); ++i) {
        const QString &disc = discs.at(i);
        if (hasSbi(disc))
            continue;
        QString found;
        const QByteArray sbi = findInPack(pack, candidateNames(disc, discs.size() > 1 ? int(i) + 1 : 0), &found);
        if (sbi.isEmpty()) {
            qCInfo(lcSbi) << "No SBI for" << disc << "(disc without LibCrypt)";
        } else if (writeWhole(sbiPathFor(disc), sbi)) {
            ++written;
            qCInfo(lcSbi) << "SBI" << found << "put beside" << disc;
        } else {
            qCWarning(lcSbi) << "Could not write" << sbiPathFor(disc);
        }
    }
    return written;
}

void SbiFetcher::lookup(const QString &gamePath, const QString &context)
{
    const QFileInfo cached(packPath());
    // How many were written; -1: there is no pack.
    auto look = [this, gamePath] {
        QFile f(packPath());
        return f.open(QIODevice::ReadOnly) ? place(gamePath, f.readAll()) : -1;
    };
    auto fromCache = [this, look, gamePath, context] {
        if (look() < 0)
            m_failed.insert(gamePath, QDateTime::currentMSecsSinceEpoch());
        else
            m_looked.insert(gamePath);
        // Always after lookup() has returned, as with a download.
        QMetaObject::invokeMethod(this, [this, context] { Q_EMIT finished(context); }, Qt::QueuedConnection);
    };
    if (cached.exists() && cached.lastModified().daysTo(QDateTime::currentDateTime()) < kRefreshDays) {
        fromCache();
        return;
    }
    // An old pack that has it will do: no wait, and no network needed.
    if (cached.exists() && look() > 0) {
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
        QByteArray pack = reply->readAll();
        if (!arrivedWhole(reply, pack.size()))
            pack.clear();
        if (pack.startsWith("PK")) {
            QDir().mkpath(QFileInfo(packPath()).absolutePath());
            writeWhole(packPath(), pack);
            qCInfo(lcSbi) << "SBI package downloaded from" << reply->url().toString() << pack.size() << "bytes";
        } else {
            qCWarning(lcSbi) << "SBI package not downloaded from" << reply->url().toString() << ":"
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
