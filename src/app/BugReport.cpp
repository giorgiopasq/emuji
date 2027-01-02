// SPDX-License-Identifier: GPL-3.0-or-later
#include "BugReport.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIODevice>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QMap>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QSysInfo>
#include <QUuid>

#include <algorithm>
#include <cstring>

#include <archive.h>
#include <archive_entry.h>

#include "app/Settings.h"
#include "core/Platform.h"
#include "core/ReplyCheck.h"
#ifdef interface
#undef interface // windows.h (pulled in by Qt's OpenGL headers) defines it
#endif
#include "core/VkRenderer.h"
#include "library/LibraryModel.h"

Q_LOGGING_CATEGORY(lcReport, "emuji.report", QtInfoMsg)

namespace emuji {

namespace {

constexpr int kTimeoutMs = 30000;
constexpr int kMaxLog = 4 * 1024 * 1024; // of each log, before the zip's own limit
constexpr int kMaxAnswer = 64 * 1024;

QString logDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/emuji");
}

QString package()
{
    if (qEnvironmentVariableIsSet("FLATPAK_ID"))
        return QStringLiteral("Flatpak");
    if (qEnvironmentVariableIsSet("APPIMAGE"))
        return QStringLiteral("AppImage");
#ifdef _WIN32
    // The installer leaves its uninstaller beside Emuji.exe.
    return QFileInfo::exists(QCoreApplication::applicationDirPath() + QStringLiteral("/unins000.exe"))
               ? QStringLiteral("Windows installer")
               : QStringLiteral("Windows zip");
#elif defined(__APPLE__)
    return QStringLiteral("Mac app");
#else
    return QCoreApplication::applicationDirPath().startsWith(u"/usr") ? QStringLiteral("deb/rpm package")
                                                                       : QStringLiteral("built from source");
#endif
}

// The OpenGL driver the interface sees ("NVIDIA GeForce RTX 5080 - 4.6.0 NVIDIA 621.24").
QString openGlDriver()
{
    QOffscreenSurface surface;
    surface.create();
    QOpenGLContext context;
    if (!context.create() || !context.makeCurrent(&surface))
        return QStringLiteral("none");
    auto *gl = context.functions();
    const QString text = QStringLiteral("%1 - %2").arg(
        QString::fromLatin1(reinterpret_cast<const char *>(gl->glGetString(GL_RENDERER))),
        QString::fromLatin1(reinterpret_cast<const char *>(gl->glGetString(GL_VERSION))));
    context.doneCurrent();
    return text;
}

// The end of a text, at most `bytes` of it, from the start of a line.
QByteArray lastPart(const QByteArray &text, qsizetype bytes)
{
    if (text.size() <= bytes)
        return text;
    const qsizetype from = text.size() - bytes;
    const qsizetype line = text.indexOf('\n', from);
    if (line >= 0 && line + 1 < text.size())
        return text.mid(line + 1);
    // One endless line: at least not from the middle of a character.
    qsizetype at = from;
    while (at < text.size() && (uchar(text.at(at)) & 0xC0) == 0x80)
        ++at;
    return text.mid(at);
}

// The start of a text, at most `bytes` of UTF-8, whole characters.
QByteArray firstPart(const QString &text, int bytes)
{
    QByteArray utf8 = text.toUtf8();
    if (utf8.size() <= bytes)
        return utf8;
    qsizetype at = bytes;
    while (at > 0 && (uchar(utf8.at(at)) & 0xC0) == 0x80)
        --at;
    return utf8.left(at);
}

QByteArray readLog(const char *name)
{
    QFile f(logDir() + u'/' + QLatin1String(name));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    // The start is cut before the names are taken out, at a line: a path cut
    // in two would no longer be recognised.
    if (f.size() > kMaxLog)
        f.seek(f.size() - kMaxLog - 1);
    return BugReport::anonymise(QString::fromUtf8(lastPart(f.readAll(), kMaxLog))).toUtf8();
}

// The message as it is sent.
QByteArray cleanMessage(const QString &message)
{
    return BugReport::anonymise(message.trimmed()).toUtf8();
}

bool addFile(archive *zip, const QString &name, const QByteArray &data)
{
    archive_entry *entry = archive_entry_new();
    archive_entry_set_pathname_utf8(entry, name.toUtf8().constData());
    archive_entry_set_size(entry, data.size());
    archive_entry_set_filetype(entry, AE_IFREG);
    archive_entry_set_perm(entry, 0644);
    archive_entry_set_mtime(entry, QDateTime::currentSecsSinceEpoch(), 0);
    bool ok = archive_write_header(zip, entry) == ARCHIVE_OK
              && archive_write_data(zip, data.constData(), size_t(data.size())) == data.size();
    archive_entry_free(entry);
    return ok;
}

la_ssize_t appendTo(archive *, void *out, const void *data, size_t size)
{
    static_cast<QByteArray *>(out)->append(static_cast<const char *>(data), qsizetype(size));
    return la_ssize_t(size);
}

// A multipart/form-data body.
struct Form {
    const QByteArray boundary = "emuji-" + QUuid::createUuid().toByteArray(QUuid::Id128);
    QByteArray body;

    void add(const char *name, const QByteArray &value, const QByteArray &more = {})
    {
        body += "--" + boundary + "\r\nContent-Disposition: form-data; name=\"" + name + '"' + more + "\r\n\r\n" + value + "\r\n";
    }
    QByteArray whole() const { return body + "--" + boundary + "--\r\n"; }
};

// The body, readable only once. When a connection drops, Qt sends a request
// again on its own (up to 8 times, POST included), and the server may well
// have kept the first: from this it can't, and the user decides instead.
class OnceOnly : public QIODevice
{
public:
    OnceOnly(const QByteArray &data, QObject *parent)
        : QIODevice(parent)
        , m_data(data)
    {
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
    }
    bool isSequential() const override { return true; }
    qint64 bytesAvailable() const override { return m_data.size() - m_at + QIODevice::bytesAvailable(); }
    bool atEnd() const override { return m_at >= m_data.size(); }
    // Not a byte more (abort() alone lets a request not begun yet go).
    void stop() { m_at = m_data.size(); }

protected:
    qint64 readData(char *out, qint64 max) override
    {
        const qint64 n = std::min<qint64>(max, m_data.size() - m_at);
        if (n <= 0)
            return -1;
        std::memcpy(out, m_data.constData() + m_at, size_t(n));
        m_at += n;
        return n;
    }
    qint64 writeData(const char *, qint64) override { return -1; }

private:
    const QByteArray m_data;
    qint64 m_at = 0;
};

} // namespace

BugReport::BugReport(const Settings *settings, const LibraryModel *library, const QUrl &server, QObject *parent)
    : QObject(parent)
    , m_settings(settings)
    , m_library(library)
    , m_server(server)
    , m_net(new QNetworkAccessManager(this))
{
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(kTimeoutMs);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        m_timedOut = true;
        Q_EMIT stopped();
        if (m_reply)
            m_reply->abort();
    });
}

BugReport::~BugReport()
{
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->abort();
    }
}

QString BugReport::anonymise(const QString &text)
{
    QString out = text;
    // The home folder in both spellings, then any other user folder.
    const QString home = QDir::homePath();
    for (const QString &h : {home, QDir::toNativeSeparators(home)})
        if (h.size() > 3)
            out.replace(h, QStringLiteral("~"), Qt::CaseInsensitive);
    // Disks mounted for the user (/media/<user>, /run/media/<user>) too.
    static const QRegularExpression users(
        QStringLiteral(R"(((?:[A-Za-z]:)?[/\\](?:Users|home|media)[/\\])[^/\\\n"']+)"),
        QRegularExpression::CaseInsensitiveOption);
    out.replace(users, QStringLiteral("\\1<user>"));
    // And the user name wherever else it is a whole folder of a path.
    QStringList names{QDir::home().dirName(), qEnvironmentVariable("USER"), qEnvironmentVariable("USERNAME")};
    names.removeDuplicates();
    for (const QString &name : names) {
        if (name.size() < 3 || name == u"<user>")
            continue;
        const QRegularExpression folder(
            QStringLiteral(R"((?<=[/\\])%1(?=[/\\]|$|[\s"':,;)]))").arg(QRegularExpression::escape(name)),
            QRegularExpression::CaseInsensitiveOption | QRegularExpression::MultilineOption);
        out.replace(folder, QStringLiteral("<user>"));
    }
    return out;
}

QString BugReport::systemInfo() const
{
    QStringList lines;
    lines << QStringLiteral("Emuji: %1 (%2)").arg(m_settings->appVersion(), package());
    lines << QStringLiteral("OS: %1, kernel %2, %3")
                 .arg(QSysInfo::prettyProductName(), QSysInfo::kernelVersion(), QSysInfo::currentCpuArchitecture());
#ifndef _WIN32
    lines << QStringLiteral("Desktop: %1, %2")
                 .arg(qEnvironmentVariable("XDG_CURRENT_DESKTOP", QStringLiteral("?")),
                      qEnvironmentVariable("XDG_SESSION_TYPE", QStringLiteral("?")));
#endif
    lines << QStringLiteral("CPU: %1").arg(platform::cpuName());
    lines << QStringLiteral("RAM: %1 GB").arg(QString::number(platform::totalMemoryMB() / 1024.0, 'f', 1));
    const QStringList vulkan = VkRenderer::deviceNames();
    lines << QStringLiteral("Vulkan: %1").arg(vulkan.isEmpty() ? QStringLiteral("not available") : vulkan.join(u"; "));
    lines << QStringLiteral("OpenGL: %1").arg(openGlDriver());
    lines << QStringLiteral("Qt: %1, interface language %2").arg(QString::fromLatin1(qVersion()), m_settings->language());
    if (m_library) {
        QMap<QString, int> perSystem;
        for (int i = 0; i < m_library->rowCount(); ++i)
            ++perSystem[m_library->data(m_library->index(i), LibraryModel::SystemIdRole).toString()];
        QStringList parts;
        for (auto it = perSystem.cbegin(); it != perSystem.cend(); ++it)
            parts << QStringLiteral("%1 %2").arg(it.key()).arg(it.value());
        lines << QStringLiteral("Library: %1 games (%2)").arg(m_library->rowCount()).arg(parts.join(u", "));
    }
    return anonymise(lines.join(u'\n'));
}

void BugReport::prepare()
{
    if (sending())
        return;
    m_id.clear();
    m_error.clear();
    m_system = QString::fromUtf8(firstPart(systemInfo(), kMaxSystem));
    m_appLog = readLog("emuji.log");
    m_gameLog = readLog("emuji-core.log");
    // The zip within the server's limit, whatever the message will be: less
    // of the start of the logs, the longer one first, until it fits.
    const qsizetype room = kMaxZip - 2 * kMaxMessage;
    for (qsizetype size = zip({}).size(); size > room && !(m_appLog.isEmpty() && m_gameLog.isEmpty()); size = zip({}).size()) {
        QByteArray &longer = m_gameLog.size() >= m_appLog.size() ? m_gameLog : m_appLog;
        longer = lastPart(longer, longer.size() * 7 / 8);
    }
    Q_EMIT stateChanged();
}

QByteArray BugReport::zip(const QString &message) const
{
    QByteArray out;
    archive *zip = archive_write_new();
    if (!zip)
        return {};
    archive_write_set_format_zip(zip);
    archive_write_set_bytes_in_last_block(zip, 1); // no padding
    bool ok = archive_write_open(zip, &out, nullptr, appendTo, nullptr) == ARCHIVE_OK
              && addFile(zip, QStringLiteral("system.txt"), m_system.toUtf8())
              && addFile(zip, QStringLiteral("comment.txt"), cleanMessage(message));
    if (!m_appLog.isEmpty())
        ok = ok && addFile(zip, QStringLiteral("emuji.log"), m_appLog);
    if (!m_gameLog.isEmpty())
        ok = ok && addFile(zip, QStringLiteral("emuji-core.log"), m_gameLog);
    ok = archive_write_close(zip) == ARCHIVE_OK && ok;
    archive_write_free(zip);
    return ok ? out : QByteArray();
}

int BugReport::messageBytes(const QString &message) const
{
    return int(cleanMessage(message).size());
}

QStringList BugReport::preview(const QString &message, const QString &email, bool withLogs) const
{
    QStringList lines{QStringLiteral("[message]")};
    lines += QString::fromUtf8(cleanMessage(message)).split(u'\n');
    lines << QString() << QStringLiteral("[version]") << m_settings->appVersion();
    if (!email.trimmed().isEmpty())
        lines << QString() << QStringLiteral("[email]") << email.trimmed();
    lines << QString() << QStringLiteral("[system]");
    lines += m_system.split(u'\n');
    if (withLogs) {
        // The zip repeats the message and the system, and adds the logs.
        lines << QString() << QStringLiteral("[logs: zip with system.txt and comment.txt (as above), and these]");
        for (const auto &[name, log] : {std::pair{"emuji.log", m_appLog}, std::pair{"emuji-core.log", m_gameLog}}) {
            if (log.isEmpty())
                continue;
            lines << QString() << QStringLiteral("[%1]").arg(QLatin1String(name));
            lines += QString::fromUtf8(log).split(u'\n');
        }
    }
    return lines;
}

void BugReport::send(const QString &message, const QString &email, bool withLogs)
{
    if (sending())
        return;
    const QByteArray text = cleanMessage(message);
    if (text.isEmpty())
        return end({}, tr("Write what happened first."));
    if (text.size() > kMaxMessage)
        return end({}, tr("The text is too long: shorten it a little."));
    if (m_server.scheme() != u"https")
        return end({}, tr("The report could not be sent."));

    Form form;
    form.add("message", text);
    form.add("version", m_settings->appVersion().toUtf8());
    form.add("system", m_system.toUtf8());
    if (!email.trimmed().isEmpty())
        form.add("email", email.trimmed().toUtf8());
    if (withLogs) {
        const QByteArray logs = zip(message);
        if (logs.isEmpty() || logs.size() > kMaxZip)
            return end({}, tr("The logs could not be prepared: untick \"Attach Emuji's logs\" and try again."));
        form.add("logs", logs, "; filename=\"logs.zip\"\r\nContent-Type: application/zip");
    }
    const QByteArray body = form.whole();

    QNetworkRequest request(m_server);
    request.setRawHeader("X-Emuji-Report", "1");
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Emuji/") + m_settings->appVersion());
    // A report goes where it was addressed, or nowhere. The certificate is
    // checked by Qt, and nothing here (or anywhere) tells it to look away.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "multipart/form-data; boundary=" + form.boundary);
    // Straight from OnceOnly: a copy kept by Qt could be sent again.
    request.setHeader(QNetworkRequest::ContentLengthHeader, body.size());
    request.setAttribute(QNetworkRequest::DoNotBufferUploadDataAttribute, true);
    m_id.clear();
    m_error.clear();
    m_timedOut = false;
    auto *once = new OnceOnly(body, nullptr);
    QNetworkReply *reply = m_net->post(request, once);
    once->setParent(reply);
    connect(this, &BugReport::stopped, once, [once] { once->stop(); });
    m_reply = reply;
    // The answer as it comes, and no more of it than an answer needs.
    m_answer.clear();
    connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
        m_answer += reply->read(kMaxAnswer + 1 - m_answer.size());
        if (m_answer.size() > kMaxAnswer)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply] { finished(reply); });
    m_timeout.start(); // the whole exchange, not each silence in it
    qCInfo(lcReport) << "Sending the report," << (withLogs ? "with the logs" : "without logs");
    Q_EMIT stateChanged();
}

void BugReport::cancel()
{
    if (!m_reply)
        return;
    QNetworkReply *reply = m_reply;
    Q_EMIT stopped();
    reply->disconnect(this);
    reply->abort();
    reply->deleteLater();
    qCInfo(lcReport) << "Sending cancelled";
    end({}, {});
}

void BugReport::end(const QString &id, const QString &error)
{
    m_timeout.stop();
    m_reply = nullptr;
    m_id = id;
    m_error = error;
    Q_EMIT stateChanged();
}

void BugReport::finished(QNetworkReply *reply)
{
    reply->deleteLater();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->isOpen() && m_answer.size() <= kMaxAnswer)
        m_answer += reply->read(kMaxAnswer + 1 - m_answer.size());
    // Too long, or cut short: not an answer, whatever it seems to say.
    const bool whole = m_answer.size() <= kMaxAnswer && arrivedWhole(reply, m_answer.size());
    const QJsonObject answer = whole || status >= 300 ? QJsonDocument::fromJson(m_answer.left(kMaxAnswer)).object() : QJsonObject();
    const QString id = answer.value(u"id").toString();
    const QString code = answer.value(u"error").toString();
    static const QRegularExpression valid(QStringLiteral("^EMJ-[A-Za-z0-9-]{1,40}$"));

    if (!m_timedOut && whole && status >= 200 && status < 300 && answer.value(u"ok").toBool() && valid.match(id).hasMatch()) {
        qCInfo(lcReport) << "Report received:" << id;
        return end(id, {});
    }
    qCWarning(lcReport) << "Report not sent: HTTP" << status << code.left(60) << reply->error() << (m_timedOut ? "timed out" : "");
    if (m_timedOut)
        return end({}, tr("The server did not answer in time. Check the connection and try again."));
    // Accepted, it seems, but without a confirmation that can be trusted.
    if (status >= 200 && status < 300 && !(answer.contains(u"ok") && !answer.value(u"ok").toBool()))
        return end({}, tr("The server gave no valid confirmation: the report may or may not have arrived. You can try again."));
    switch (status) {
    case 0:
        if (reply->error() == QNetworkReply::SslHandshakeFailedError)
            return end({}, tr("No secure connection to the server: nothing was sent. If you are on a hotel or office network, try another one."));
        // It hung up, with the report perhaps already in its hands.
        if (reply->error() == QNetworkReply::RemoteHostClosedError || reply->error() == QNetworkReply::ContentReSendError)
            return end({}, tr("The connection dropped before the server answered: the report may not have arrived. Try again."));
        return end({}, tr("The server can't be reached. Check the connection and try again."));
    case 413: return end({}, tr("The report is too big: untick \"Attach Emuji's logs\" and try again."));
    case 422:
        if (code == u"bad_email")
            return end({}, tr("The email address doesn't look right: correct it, or leave it empty."));
        if (code == u"missing_message")
            return end({}, tr("Write what happened first."));
        break;
    case 429: return end({}, tr("You have already sent several reports: try again later."));
    case 502:
    case 503: return end({}, tr("The server is not available right now: try again in a few minutes."));
    default: break;
    }
    end({}, tr("The server did not accept the report (code %1). Try again, or update Emuji if there is a newer version.").arg(status));
}

} // namespace emuji
