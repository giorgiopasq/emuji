// SPDX-License-Identifier: GPL-3.0-or-later
#include "WebDav.h"

#include <QAuthenticator>
#include <QDateTime>
#include <QEventLoop>
#include <QFile>
#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QTimer>
#include <QUuid>
#include <QXmlStreamReader>

namespace emuji {

namespace {
constexpr int kQuiet = 30000;                 // ms without a byte: given up
constexpr qint64 kListLimit = 16LL << 20;     // of an answer kept in memory
constexpr qint64 kFileLimit = 2LL << 30;
} // namespace

WebDav::WebDav(const QUrl &folder, const QString &user, const QString &password, const std::atomic<bool> *stop)
    : m_folder(folder)
    , m_user(user)
    , m_password(password)
    , m_stop(stop)
    , m_net(std::make_unique<QNetworkAccessManager>())
{
    m_folder.setUserInfo(QString());
    m_folder.setQuery(QString());
    m_folder.setFragment(QString());
    if (QString path = m_folder.path(); !path.endsWith(u'/'))
        m_folder.setPath(path + u'/');
    // Asked once for each request: asked again, they were refused.
    QObject::connect(m_net.get(), &QNetworkAccessManager::authenticationRequired, m_net.get(), [this](QNetworkReply *reply, QAuthenticator *who) {
        if (reply->property("asked").toBool())
            return;
        reply->setProperty("asked", true);
        who->setUser(m_user);
        who->setPassword(m_password);
    });
}

WebDav::~WebDav() = default;

bool WebDav::acceptable(const QUrl &url)
{
    if (!url.isValid() || url.host().isEmpty())
        return false;
    if (url.scheme() == u"https")
        return true;
    if (url.scheme() != u"http")
        return false;
    const QString host = url.host().toLower();
    if (host == u"localhost" || host.endsWith(u".local") || host.endsWith(u".lan") || host.endsWith(u".home.arpa"))
        return true;
    const QHostAddress a(host);
    if (a.isNull())
        return false;
    return a.isLoopback() || a.isLinkLocal() || a.isInSubnet(QHostAddress(QStringLiteral("10.0.0.0")), 8)
           || a.isInSubnet(QHostAddress(QStringLiteral("172.16.0.0")), 12) || a.isInSubnet(QHostAddress(QStringLiteral("192.168.0.0")), 16)
           || a.isInSubnet(QHostAddress(QStringLiteral("fc00::")), 7);
}

void WebDav::setDeadline(int ms)
{
    m_deadline = ms > 0 ? QDateTime::currentMSecsSinceEpoch() + ms : 0;
}

bool WebDav::fail(Error e, const QString &detail)
{
    m_error = e;
    // It goes in the log, and the log in the reports of problems: whose server
    // this is stays here.
    m_detail = detail;
    m_detail.replace(m_folder.toString(), QStringLiteral("<server>/"));
    if (!m_folder.host().isEmpty())
        m_detail.replace(m_folder.host(), QStringLiteral("<server>"), Qt::CaseInsensitive);
    return false;
}

QUrl WebDav::urlOf(const QString &name) const
{
    QUrl url = m_folder;
    url.setPath(m_folder.path() + name);
    return url;
}

// The status, 0 when there was no answer (m_error says why). Answers of 400
// and more are for the caller to judge, but for those that end everything.
QByteArray WebDav::call(const QByteArray &verb, const QUrl &url, int *status, const QList<std::pair<QByteArray, QByteArray>> &headers,
                        const QByteArray &body, const QString &fromFile, const QString &toFile)
{
    *status = 0;
    m_error = Error::None;
    m_code = 0;
    m_detail.clear();
    if (!acceptable(url)) {
        fail(Error::Unsafe, QStringLiteral("not https"));
        return {};
    }
    QNetworkRequest request(url);
    // No redirect: the password and the saves go where the user said.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Emuji"));
    request.setRawHeader("Accept-Encoding", "identity");
    for (const auto &[name, value] : headers)
        request.setRawHeader(name, value);
    QFile in(fromFile);
    if (!fromFile.isEmpty() && !in.open(QIODevice::ReadOnly)) {
        fail(Error::Other, in.errorString());
        return {};
    }
    QSaveFile out(toFile);
    if (!toFile.isEmpty() && !out.open(QIODevice::WriteOnly)) {
        fail(Error::Other, out.errorString());
        return {};
    }
    if (!fromFile.isEmpty())
        request.setHeader(QNetworkRequest::ContentLengthHeader, in.size());
    std::unique_ptr<QNetworkReply> reply(fromFile.isEmpty() ? m_net->sendCustomRequest(request, verb, body)
                                                            : m_net->sendCustomRequest(request, verb, &in));
    QByteArray answer;
    qint64 got = 0, last = QDateTime::currentMSecsSinceEpoch();
    Error why = Error::None;
    QEventLoop loop;
    auto alive = [&last] { last = QDateTime::currentMSecsSinceEpoch(); };
    auto end = [&](Error e) {
        why = e;
        reply->abort();
    };
    auto read = [&] {
        alive();
        const QByteArray data = reply->readAll();
        got += data.size();
        const bool good = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() < 300;
        if (!toFile.isEmpty() && good) {
            if (got > kFileLimit || out.write(data) != data.size())
                end(Error::Other);
        } else if (answer.size() + data.size() > kListLimit) {
            end(Error::Other);
        } else {
            answer += data;
        }
    };
    QObject::connect(reply.get(), &QNetworkReply::readyRead, &loop, read);
    QObject::connect(reply.get(), &QNetworkReply::uploadProgress, &loop, alive);
    QObject::connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer watch;
    QObject::connect(&watch, &QTimer::timeout, &loop, [&] {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (m_stop && *m_stop)
            end(Error::Stopped);
        else if (now - last > kQuiet || (m_deadline && now > m_deadline))
            end(Error::Offline);
    });
    watch.start(50);
    if (!reply->isFinished())
        loop.exec();
    watch.stop();
    if (why == Error::None)
        read();
    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const auto net = reply->error();
    m_code = code >= 300 ? code : 0;
    if (why != Error::None) {
        fail(why, why == Error::Offline ? QStringLiteral("too slow") : reply->errorString());
        return {};
    }
    if (net == QNetworkReply::SslHandshakeFailedError) {
        fail(Error::Unsafe, reply->errorString());
        return {};
    }
    if (code == 401 || net == QNetworkReply::AuthenticationRequiredError) {
        fail(Error::Refused, reply->errorString());
        return {};
    }
    // A connection cut halfway has a status too, and a part of the answer.
    if (code == 0 || net == QNetworkReply::RemoteHostClosedError || net == QNetworkReply::TimeoutError) {
        fail(Error::Offline, reply->errorString());
        return {};
    }
    if (code >= 300 && code < 400) {
        fail(Error::Moved, QStringLiteral("redirected: %1").arg(code));
        return {};
    }
    if (code == 507) {
        fail(Error::Full, reply->errorString());
        return {};
    }
    if (!toFile.isEmpty() && code == 200) {
        const QByteArray length = reply->rawHeader("Content-Length");
        if ((!length.isEmpty() && length.toLongLong() != got) || !out.flush() || !out.commit()) {
            fail(Error::Other, QStringLiteral("incomplete"));
            return {};
        }
    }
    *status = code;
    return answer;
}

bool WebDav::list(QHash<QString, Entry> *files, bool create)
{
    static const QByteArray question = "<?xml version=\"1.0\"?><d:propfind xmlns:d=\"DAV:\"><d:prop><d:getetag/><d:getcontentlength/>"
                                       "<d:getlastmodified/><d:resourcetype/></d:prop></d:propfind>";
    int status = 0;
    QByteArray xml;
    for (int attempt = 0; attempt < 2; ++attempt) {
        xml = call("PROPFIND", m_folder, &status, {{"Depth", "1"}, {"Content-Type", "application/xml; charset=utf-8"}}, question);
        if (status == 0)
            return false;
        if (status != 404 || !create || attempt > 0)
            break;
        call("MKCOL", m_folder, &status);
        if (status == 0)
            return false;
        if (status != 201 && status != 405) // 405: there already
            return fail(status == 403 ? Error::Refused : status == 404 || status == 409 ? Error::NotDav : Error::Other, QStringLiteral("MKCOL %1").arg(status));
    }
    if (status != 207)
        // (Below 300: a web page.) Anything else is a server with a trouble.
        return fail(status == 403 ? Error::Refused : status == 404 || status == 405 || status < 300 ? Error::NotDav : Error::Other, QStringLiteral("PROPFIND %1").arg(status));
    files->clear();
    const QString here = m_folder.path(QUrl::FullyDecoded);
    QXmlStreamReader x(xml);
    QString href, etag, date, text;
    qint64 size = 0;
    bool folder = false;
    while (!x.atEnd()) {
        x.readNext();
        if (x.isStartElement()) {
            text.clear();
            if (x.name() == u"response") {
                href.clear(), etag.clear(), date.clear();
                size = 0;
                folder = false;
            } else if (x.name() == u"collection") {
                folder = true;
            }
        } else if (x.isCharacters()) {
            text += x.text();
        } else if (x.isEndElement()) {
            if (x.name() == u"href" && href.isEmpty())
                href = text.trimmed();
            else if (x.name() == u"getetag")
                etag = text.trimmed();
            else if (x.name() == u"getlastmodified")
                date = text.trimmed();
            else if (x.name() == u"getcontentlength")
                size = text.trimmed().toLongLong();
            else if (x.name() == u"response" && !folder) {
                const QString path = QUrl(href).path(QUrl::FullyDecoded);
                const QString name = path.section(u'/', -1);
                if (!name.isEmpty() && path != here)
                    files->insert(name, {etag.isEmpty() ? date + u' ' + QString::number(size) : etag, size});
            }
            text.clear();
        }
    }
    if (x.hasError())
        return fail(Error::NotDav, x.errorString());
    return true;
}

bool WebDav::get(const QString &name, const QString &toFile)
{
    int status = 0;
    call("GET", urlOf(name), &status, {}, {}, {}, toFile);
    return status == 200 || (status != 0 && fail(status == 403 ? Error::Refused : Error::Other, QStringLiteral("GET %1").arg(status)));
}

bool WebDav::remove(const QString &name)
{
    int status = 0;
    call("DELETE", urlOf(name), &status);
    return status == 200 || status == 204 || status == 404;
}

bool WebDav::put(const QString &name, const QString &file, QHash<QString, Entry> *files)
{
    const qint64 size = QFile(file).size();
    const QString part = name + u'.' + QUuid::createUuid().toString(QUuid::Id128).left(8) + QStringLiteral(".upload");
    const QUrl partUrl = urlOf(part);
    int status = 0;
    auto clean = [&] { // (what went wrong stays the answer)
        const Error e = m_error;
        const QString detail = m_detail;
        const int code = m_code;
        int ignored = 0;
        if (e != Error::Offline && e != Error::Stopped)
            call("DELETE", partUrl, &ignored);
        m_error = e;
        m_detail = detail;
        m_code = code;
        return false;
    };
    call("PUT", partUrl, &status, {{"Content-Type", "application/zip"}}, {}, file);
    if (status == 0)
        return clean();
    if (status < 200 || status >= 300) {
        fail(status == 403 ? Error::Refused : status == 413 ? Error::Full : Error::Other, QStringLiteral("PUT %1").arg(status));
        return clean();
    }
    if (!list(files, false))
        return clean();
    if (files->value(part).size != size) {
        fail(Error::Other, QStringLiteral("arrived incomplete"));
        return clean();
    }
    call("MOVE", partUrl, &status, {{"Destination", urlOf(name).toEncoded()}, {"Overwrite", "F"}});
    if (status == 0)
        return clean();
    if (status == 412) { // the same, from another computer
        int ignored = 0;
        call("DELETE", partUrl, &ignored);
    } else if (status != 201 && status != 204) {
        fail(Error::Other, QStringLiteral("MOVE %1").arg(status));
        return clean();
    }
    if (!list(files, false))
        return false;
    return files->contains(name) || fail(Error::Other, QStringLiteral("not there after sending it"));
}

} // namespace emuji
