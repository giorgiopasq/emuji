// SPDX-License-Identifier: GPL-3.0-or-later
// "Report a problem": the user's name never leaves the computer, what is
// shown is what is sent, and nothing is sent before send(). Against a server
// of its own on this computer, with its own certificate, never the real one:
// a report to any address but 127.0.0.1 fails the test.
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QElapsedTimer>
#include <QHash>
#include <QMouseEvent>
#include <QNetworkProxy>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslServer>
#include <QSslSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#include <cstdio>
#include <functional>
#include <memory>
#include <tuple>

#include "app/BugReport.h"
#include "app/Settings.h"

using namespace emuji;

namespace {

// An https server that keeps what it is sent and answers what it is told.
struct FakeServer {
    QSslServer server;
    QByteArray answer; // the whole HTTP answer; empty: never answers
    QList<QByteArray> requests;
    bool hangUp = false;
    int heads = 0; // requests begun, whole or not

    explicit FakeServer(const QSslConfiguration &ssl)
    {
        server.setSslConfiguration(ssl);
        server.listen(QHostAddress::LocalHost);
        QObject::connect(&server, &QTcpServer::pendingConnectionAvailable, &server, [this] {
            while (QTcpSocket *s = server.nextPendingConnection()) {
                auto got = std::make_shared<QByteArray>();
                auto read = [this, s, got] {
                    *got += s->readAll();
                    const qsizetype head = got->indexOf("\r\n\r\n");
                    if (head < 0)
                        return;
                    if (!s->property("counted").toBool()) {
                        s->setProperty("counted", true);
                        ++heads;
                    }
                    static const QRegularExpression length(QStringLiteral("content-length: *(\\d+)"),
                                                           QRegularExpression::CaseInsensitiveOption);
                    const auto m = length.match(QString::fromLatin1(got->left(head)));
                    if (got->size() < head + 4 + m.captured(1).toLongLong())
                        return;
                    requests << *got;
                    got->clear();
                    if (hangUp)
                        return s->abort();
                    if (answer.isEmpty())
                        return;
                    s->write(answer);
                    s->disconnectFromHost();
                };
                QObject::connect(s, &QTcpSocket::readyRead, s, read);
                read();
            }
        });
    }
    QUrl url() const { return QUrl(QStringLiteral("https://127.0.0.1:%1/").arg(server.serverPort())); }
    void reply(int status, const QByteArray &body, const QByteArray &more = {})
    {
        answer = "HTTP/1.1 " + QByteArray::number(status) + " X\r\nContent-Type: application/json\r\n" + more
                 + "Content-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
    }
};

// name -> body of a multipart request.
QHash<QByteArray, QByteArray> fields(const QByteArray &request)
{
    QHash<QByteArray, QByteArray> out;
    const qsizetype head = request.indexOf("\r\n\r\n");
    const QByteArray body = request.mid(head + 4);
    const QByteArray boundary = body.left(body.indexOf("\r\n"));
    qsizetype at = 0;
    while (true) {
        const qsizetype h = body.indexOf("\r\n\r\n", at);
        const qsizetype next = body.indexOf("\r\n" + boundary, h);
        if (h < 0 || next < 0)
            return out;
        const QByteArray header = body.mid(at, h - at);
        const qsizetype n = header.indexOf("name=\"") + 6;
        out.insert(header.mid(n, header.indexOf('"', n) - n), body.mid(h + 4, next - h - 4));
        at = next + 2 + boundary.size();
    }
}

bool waitFor(const std::function<bool()> &done, int ms = 10000)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 20);
    return done();
}

QByteArray unzip(const QByteArray &zip, const QStringList &args, const QString &folder)
{
    QFile f(folder + QStringLiteral("/got.zip"));
    if (!f.open(QIODevice::WriteOnly))
        return {};
    f.write(zip);
    f.close();
    QProcess p;
    p.start(QStringLiteral("unzip"), QStringList(args.first()) + QStringList(f.fileName()) + args.mid(1));
    p.waitForFinished();
    return p.readAllStandardOutput();
}

} // namespace

int main(int argc, char **argv)
{
    QTemporaryDir tmp;
    qputenv("HOME", QFile::encodeName(tmp.path() + QStringLiteral("/home/mario.rossi")));
    qputenv("XDG_DATA_HOME", QFile::encodeName(tmp.path() + QStringLiteral("/home/mario.rossi/.local/share")));
    QGuiApplication app(argc, argv);
    app.setApplicationVersion(QStringLiteral("9.8.7"));
    int bad = 0;
    auto check = [&bad](bool ok, const char *what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        bad += ok ? 0 : 1;
    };
    const QString home = QDir::homePath();
    check(BugReport::anonymise(home + QStringLiteral("/Emuji/Games/x.iso")) == u"~/Emuji/Games/x.iso", "home folder becomes ~");
    check(BugReport::anonymise(QStringLiteral("C:/Users/Giorgio Pasqualini/Emuji/Games/x.iso"))
              == u"C:/Users/<user>/Emuji/Games/x.iso", "Windows user folder anonymised");
    check(BugReport::anonymise(QStringLiteral("path=C:\\Users\\Giorgio Pasqualini\\AppData"))
              == u"path=C:\\Users\\<user>\\AppData", "Windows backslashes too");
    check(BugReport::anonymise(QStringLiteral("/home/someone/Games")) == u"/home/<user>/Games", "other homes too");
    check(BugReport::anonymise(QStringLiteral("/run/media/someone/Disk/Emuji")) == u"/run/media/<user>/Disk/Emuji",
          "external disks (udisks) too");
    check(BugReport::anonymise(QStringLiteral("/media/someone/Disk")) == u"/media/<user>/Disk", "/media too");
    const QString me = QDir::home().dirName();
    if (me.size() >= 3) {
        check(BugReport::anonymise(QStringLiteral("/mnt/") + me + QStringLiteral("/Games\nD:\\") + me)
                  == u"/mnt/<user>/Games\nD:\\<user>",
              "user name as a folder anywhere");
        check(BugReport::anonymise(QStringLiteral("/mnt/x") + me + QStringLiteral("y/Games"))
                  == QStringLiteral("/mnt/x") + me + QStringLiteral("y/Games"),
              "part of another folder name left alone");
    }

    // A log as Emuji writes it.
    const QString logs = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/emuji");
    QDir().mkpath(logs);
    QFile core(logs + QStringLiteral("/emuji-core.log"));
    core.open(QIODevice::WriteOnly);
    for (int i = 0; i < 3000; ++i)
        core.write(QStringLiteral("line %1 %2/Emuji/Games/game.iso\n").arg(i).arg(home).toUtf8());
    core.close();

    // A certificate for 127.0.0.1, made now: Qt checks it like any other.
    const QString pem = tmp.path() + QStringLiteral("/cert.pem"), keyFile = tmp.path() + QStringLiteral("/key.pem");
    QProcess::execute(QStringLiteral("openssl"),
                      {QStringLiteral("req"), QStringLiteral("-x509"), QStringLiteral("-newkey"), QStringLiteral("rsa:2048"),
                       QStringLiteral("-nodes"), QStringLiteral("-keyout"), keyFile, QStringLiteral("-out"), pem,
                       QStringLiteral("-days"), QStringLiteral("2"), QStringLiteral("-subj"), QStringLiteral("/CN=127.0.0.1"),
                       QStringLiteral("-addext"), QStringLiteral("subjectAltName=IP:127.0.0.1"),
                       QStringLiteral("-addext"), QStringLiteral("extendedKeyUsage=serverAuth")}); // (macOS wants it)
    const QList<QSslCertificate> certs = QSslCertificate::fromPath(pem);
    QFile kf(keyFile);
    if (certs.isEmpty() || !kf.open(QIODevice::ReadOnly)) {
        std::printf("FAIL no test certificate (openssl)\n");
        return 1;
    }
    QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
    const QSslConfiguration plain = QSslConfiguration::defaultConfiguration();
    QSslConfiguration ssl = plain;
    ssl.setLocalCertificate(certs.first());
    ssl.setPrivateKey(QSslKey(&kf, QSsl::Rsa));
    FakeServer server(ssl);
    server.reply(200, R"({"ok":true,"id":"EMJ-20261226-AB12"})");

    Settings settings;
    const QString message = QStringLiteral("The game crashes: ") + home + QStringLiteral("/x.iso, perché?");

    // An unknown certificate: refused, and nothing said to the server.
    {
        BugReport report(&settings, nullptr, server.url());
        report.prepare();
        report.send(message, {}, true);
        waitFor([&] { return !report.sending(); });
        check(report.reportId().isEmpty() && report.error().contains(u"secure") && server.requests.isEmpty(),
              "a certificate that isn't trusted: nothing is sent");
    }
    QSslConfiguration trusting = plain;
    trusting.setCaCertificates(certs);
    QSslConfiguration::setDefaultConfiguration(trusting);
    // The right certificate for another name.
    {
        QUrl other = server.url();
        other.setHost(QStringLiteral("localhost"));
        BugReport report(&settings, nullptr, other);
        report.prepare();
        report.send(message, {}, true);
        waitFor([&] { return !report.sending(); });
        check(report.reportId().isEmpty() && server.requests.isEmpty(), "a certificate for another name: nothing is sent");
    }
    // Not https.
    {
        BugReport report(&settings, nullptr, QUrl(QStringLiteral("http://127.0.0.1:%1/").arg(server.server.serverPort())));
        report.prepare();
        report.send(message, {}, true);
        check(!report.sending() && !report.error().isEmpty(), "plain http: not even tried");
    }

    BugReport report(&settings, nullptr, server.url());
    const QString info = report.systemInfo();
    check(info.contains(u"Emuji: ") && info.contains(u"OS: ") && info.contains(u"Vulkan: "), "system information");
    report.prepare();
    const QString shown = report.preview(message, QStringLiteral(" me@example.org "), true).join(u'\n');
    waitFor([] { return false; }, 300);
    check(server.requests.isEmpty() && !report.sending(), "opening the window and reading the preview sends nothing");

    // A log that changes after the window opened: what was shown is sent.
    if (core.open(QIODevice::Append)) {
        core.write("written later\n");
        core.close();
    }
    report.send(message, QStringLiteral(" me@example.org "), true);
    check(report.sending(), "sending");
    report.send(message, {}, true); // a second press
    waitFor([&] { return !report.sending(); });
    check(report.reportId() == u"EMJ-20261226-AB12" && report.error().isEmpty(), "arrived, with its code");
    check(server.requests.size() == 1, "one report, however many presses");
    const QByteArray request = server.requests.value(0);
    const QByteArray head = request.left(request.indexOf("\r\n\r\n")).toLower();
    auto f = fields(request);
    check(head.startsWith("post / ") && head.contains("x-emuji-report: 1") && head.contains("multipart/form-data"),
          "POST, multipart, with Emuji's header");
    check(f.value("message") == QStringLiteral("The game crashes: ~/x.iso, perché?").toUtf8(), "the message, cleaned");
    check(f.value("version") == "9.8.7" && f.value("email") == "me@example.org", "version and email");
    check(f.size() == 5 && f.value("system") == info.toUtf8(), "the five fields and no other");
    const QByteArray names = unzip(f.value("logs"), {QStringLiteral("-Z1")}, tmp.path());
    check(names == "system.txt\ncomment.txt\nemuji-core.log\n", "only the allowed files in the zip (an empty log left out)");
    const QByteArray log = unzip(f.value("logs"), {QStringLiteral("-p"), QStringLiteral("emuji-core.log")}, tmp.path());
    check(log.contains("line 2999 ~/Emuji/Games/game.iso") && !log.contains("written later"), "the log as it was shown");
    check(!request.contains("mario.rossi") && !unzip(f.value("logs"), {QStringLiteral("-p")}, tmp.path()).contains("mario.rossi"),
          "the user's name nowhere in it");
    bool all = shown.contains(QString::fromUtf8(log));
    for (const char *name : {"message", "version", "email", "system"})
        all = all && shown.contains(QString::fromUtf8(f.value(name)));
    check(all, "all of it was in the preview, word for word");

    // Without logs and email.
    server.requests.clear();
    report.prepare();
    check(report.reportId().isEmpty(), "opened again: a new report");
    report.send(message, QStringLiteral("  "), false);
    waitFor([&] { return !report.sending(); });
    f = fields(server.requests.value(0));
    check(f.size() == 3 && !f.contains("logs") && !f.contains("email") && !server.requests.value(0).contains("line 2999"),
          "logs off, no email: neither is sent");
    check(!report.preview(message, {}, false).join(u'\n').contains(u"line 2999"), "nor shown");

    // The message's limit is in bytes, and is said, not cut.
    server.requests.clear();
    report.send(QString(4001, u'è'), {}, false);
    check(!report.sending() && !report.error().isEmpty(), "8002 bytes in 4001 letters: refused here");
    report.send(QStringLiteral("  \n "), {}, false);
    check(!report.sending() && !report.error().isEmpty(), "an empty message: refused here");
    report.send(QString(4000, u'è'), {}, false);
    waitFor([&] { return !report.sending(); });
    check(fields(server.requests.value(0)).value("message").size() == 8000, "8000 bytes: sent whole");

    // Two logs that hardly compress: the zip within its limit, their ends kept.
    for (const char *name : {"/emuji.log", "/emuji-core.log"}) {
        QFile big(logs + QLatin1String(name));
        if (!big.open(QIODevice::WriteOnly))
            continue;
        for (int i = 0; i < 60000; ++i) {
            QByteArray noise(48, 0);
            for (char &c : noise)
                c = char(QRandomGenerator::global()->bounded(256));
            big.write(QByteArray::number(i) + ' ' + noise.toBase64() + " \xc3\xa8\n");
        }
        big.write("the last line\n");
    }
    server.requests.clear();
    report.prepare();
    report.send(QString(4000, u'è'), {}, true);
    waitFor([&] { return !report.sending(); });
    const QByteArray zip = fields(server.requests.value(0)).value("logs");
    check(zip.size() <= 1500000 && zip.size() > 1000000, "huge logs: the zip within 1,500,000 bytes");
    for (const char *name : {"emuji.log", "emuji-core.log"}) {
        const QByteArray text = unzip(zip, {QStringLiteral("-p"), QLatin1String(name)}, tmp.path());
        check(text.endsWith("the last line\n") && !text.startsWith("0 ") && text.left(text.indexOf(' ')).toInt() > 0,
              "their start cut at a line, their end kept");
    }

    // Each refusal has its own words, and none passes for an arrival.
    QHash<QString, int> said;
    auto refused = [&](const char *what, int status, const QByteArray &body, const QByteArray &more = {}) {
        server.reply(status, body, more);
        report.send(message, {}, false);
        waitFor([&] { return !report.sending(); });
        check(report.reportId().isEmpty() && !report.error().isEmpty(), what);
        ++said[report.error()];
        return report.error();
    };
    refused("400", 400, R"({"ok":false,"error":"bad_request"})");
    refused("403", 403, R"({"ok":false,"error":"forbidden"})");
    refused("405", 405, R"({"ok":false,"error":"method"})");
    refused("413", 413, R"({"ok":false,"error":"too_big"})");
    refused("422 bad_email", 422, R"({"ok":false,"error":"bad_email"})");
    refused("422 missing_message", 422, R"({"ok":false,"error":"missing_message"})");
    check(refused("429", 429, R"({"ok":false,"error":"rate"})").contains(u"already sent several reports"), "429 in its words");
    const QString down = refused("502", 502, "<html>bad gateway</html>");
    check(said.size() == 8, "eight answers, eight explanations");
    check(refused("503", 503, "") == down, "503 like 502");
    refused("200 that says no", 200, R"({"ok":false,"error":"x"})");
    refused("200 without a code", 200, R"({"ok":true})");
    refused("200 with something else for a code", 200, R"({"ok":true,"id":"<b>hello</b>"})");
    refused("200 that is not JSON", 200, "welcome to this hotel");
    refused("an endless answer", 200, QByteArray(3000000, 'x'));
    // Good at the end, but too long, or cut short.
    refused("a confirmation after 90,000 spaces", 200, QByteArray(90000, ' ') + R"({"ok":true,"id":"EMJ-1"})");
    refused("a refusal with a body too long", 429, QByteArray(90000, ' '));
    server.answer = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 100\r\nConnection: close\r\n\r\n"
                    R"({"ok":true,"id":"EMJ-1"})";
    report.send(message, {}, false);
    waitFor([&] { return !report.sending(); });
    check(report.reportId().isEmpty() && report.error().contains(u"may or may not"), "a confirmation cut short isn't one, and it says so");

    // A redirect is not followed, not even to a server that would accept.
    {
        FakeServer second(ssl);
        second.reply(200, R"({"ok":true,"id":"EMJ-1"})");
        for (int status : {301, 302, 303, 307, 308})
            refused("redirect", status, "", "Location: " + second.url().toEncoded() + "\r\n");
        check(second.requests.isEmpty(), "redirects are not followed");
    }

    // After a failure the same report can go again.
    server.reply(200, R"({"ok":true,"id":"EMJ-2"})");
    report.send(message, {}, false);
    waitFor([&] { return !report.sending(); });
    check(report.reportId() == u"EMJ-2" && report.error().isEmpty(), "tried again: arrived");

    // Silence, and a report stopped by the user.
    server.answer.clear();
    server.requests.clear();
    report.setTimeoutMs(700);
    QElapsedTimer t;
    t.start();
    report.send(message, {}, false);
    waitFor([&] { return !report.sending(); });
    check(report.error().contains(u"in time") && t.elapsed() >= 600 && t.elapsed() < 6000, "no answer: gives up in time");
    check(server.requests.size() == 1, "and does not try again by itself");
    report.setTimeoutMs(30000);
    server.requests.clear();
    report.send(message, {}, true);
    report.cancel();
    check(!report.sending() && report.error().isEmpty() && report.reportId().isEmpty(), "stopped by the user");
    waitFor([] { return false; }, 1000);
    check(server.requests.isEmpty(), "stopped at once: it doesn't arrive");

    // The window, with its real buttons.
    {
        server.requests.clear();
        QQmlEngine engine;
        engine.addImportPath(QStringLiteral("qrc:/window"));
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import Emuji
            ApplicationWindow {
                id: w
                width: 900; height: 760; visible: true
                color: Theme.background
                property var report
                property alias dialog: d
                function find(name) { return search(name, d.contentItem) }
                function search(name, at) {
                    if (at.objectName === name) return at
                    for (let i = 0; i < at.children.length; ++i) {
                        const f = search(name, at.children[i])
                        if (f) return f
                    }
                    return null
                }
                ReportDialog { id: d; bugReport: w.report }
            })", QUrl(QStringLiteral("qrc:/test.qml")));
        std::unique_ptr<QObject> window(component.createWithInitialProperties({{QStringLiteral("report"), QVariant::fromValue(&report)}}));
        if (!window)
            std::printf("%s\n", qPrintable(component.errorString()));
        check(window != nullptr, "the window loads");
        if (window) {
            auto *view = qobject_cast<QQuickWindow *>(window.get());
            QObject *dialog = window->property("dialog").value<QObject *>();
            auto item = [&](const char *name) {
                QVariant found;
                QMetaObject::invokeMethod(window.get(), "find", Q_RETURN_ARG(QVariant, found),
                                          Q_ARG(QVariant, QString::fromLatin1(name)));
                return found.value<QObject *>();
            };
            auto settle = [] { waitFor([] { return false; }, 300); };
            auto press = [&](const char *name) {
                auto *i = qobject_cast<QQuickItem *>(item(name));
                const QPointF at = i->mapToScene(QPointF(i->width() / 2, i->height() / 2));
                for (QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
                    QMouseEvent e(type, at, view->mapToGlobal(at), Qt::LeftButton,
                                  type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
                    QCoreApplication::sendEvent(view, &e);
                }
                settle();
            };
            const QString shots = qEnvironmentVariable("EMUJI_TEST_SHOTS");
            auto shot = [&](const char *name) {
                if (!shots.isEmpty())
                    view->grabWindow().save(shots + u'/' + QLatin1String(name) + QStringLiteral(".png"));
            };
            QMetaObject::invokeMethod(dialog, "open");
            settle();
            shot("empty");
            check(!item("reportSend")->property("enabled").toBool(), "nothing written: Send is off");
            item("reportMessage")->setProperty("text", message);
            settle();
            check(item("reportSend")->property("enabled").toBool(), "something written: Send is on");
            press("reportShow");
            check(item("reportPreview")->property("count").toInt() > 20, "\"Show what is sent\" shows it");
            shot("preview");
            check(server.requests.isEmpty(), "still nothing sent");
            // A small window, a handheld, large text: the buttons are there.
            auto inside = [&](const char *name) {
                auto *i = qobject_cast<QQuickItem *>(item(name));
                const QRectF at = i->mapRectToScene(QRectF(0, 0, i->width(), i->height()));
                return i->isVisible() && at.top() >= 0 && at.bottom() <= view->height() && at.left() >= 0 && at.right() <= view->width();
            };
            const QFont normal = view->property("font").value<QFont>();
            const qreal usual = qobject_cast<QQuickItem *>(item("reportLogs"))->height();
            for (const auto &[w, h, size] : {std::tuple(800, 480, 0), std::tuple(640, 360, 0), std::tuple(800, 480, 20), std::tuple(1280, 800, 26)}) {
                view->resize(w, h);
                QFont f = normal;
                if (size)
                    f.setPixelSize(size);
                view->setProperty("font", f);
                settle();
                if (size == 26)
                    check(qobject_cast<QQuickItem *>(item("reportLogs"))->height() > usual * 1.2, "(the text is larger)");
                const QByteArray what = "Send and Cancel in sight at " + QByteArray::number(w) + "x" + QByteArray::number(h)
                                        + (size ? " with large text" : "") + ", the preview open";
                check(inside("reportSend") && inside("reportCancel"), what.constData());
                shot(("small-" + QByteArray::number(w) + "-" + QByteArray::number(size)).constData());
            }
            view->setProperty("font", normal);
            view->resize(800, 480);
            settle();
            auto *button = qobject_cast<QQuickItem *>(item("reportShow"));
            button->forceActiveFocus();
            settle();
            check(inside("reportShow"), "what has the focus is scrolled into sight");
            view->resize(900, 760);
            settle();
            press("reportShow");

            server.reply(429, R"({"ok":false,"error":"rate"})");
            press("reportSend");
            waitFor([&] { return !report.sending(); });
            settle();
            check(item("reportFailure")->property("visible").toBool() && item("reportMessage")->property("text").toString() == message
                      && item("reportSend")->property("text").toString() == u"Try again",
                  "refused: the text is still there, the reason and Try again");
            shot("failed");
            // Closed and opened again: the text is still there.
            QMetaObject::invokeMethod(dialog, "close");
            settle();
            QMetaObject::invokeMethod(dialog, "open");
            settle();
            check(item("reportMessage")->property("text").toString() == message, "closed and opened again: the text is still there");

            server.answer.clear();
            server.requests.clear();
            press("reportSend");
            check(report.sending() && !item("reportSend")->property("enabled").toBool(), "while sending the button is off");
            shot("sending");
            press("reportSend");
            check(server.requests.size() == 1, "pressing it does nothing");
            report.cancel();
            settle();

            server.reply(200, R"({"ok":true,"id":"EMJ-20261226-AB12"})");
            press("reportSend");
            waitFor([&] { return !report.sending(); });
            settle();
            check(item("reportCode")->property("text").toString() == u"EMJ-20261226-AB12", "arrived: the code is shown");
            shot("sent");
            QMetaObject::invokeMethod(dialog, "close");
            settle();
            QMetaObject::invokeMethod(dialog, "open");
            settle();
            check(item("reportMessage")->property("text").toString().isEmpty(), "the next report starts empty");
        }
    }

    // The server hangs up without a word once it has it all: it may have kept
    // it, so Emuji must not quietly send it again.
    server.requests.clear();
    server.hangUp = true;
    server.heads = 0;
    report.send(message, {}, true);
    waitFor([&] { return !report.sending(); });
    waitFor([] { return false; }, 500);
    check(!report.error().isEmpty() && server.requests.size() == 1, "the server hangs up: sent once, and said");
    check(server.heads == 1, "not even the start of it a second time");
    check(report.error().contains(u"dropped"), "in its words");
    server.hangUp = false;

    // Nobody there.
    server.server.close();
    report.send(message, {}, false);
    waitFor([&] { return !report.sending(); });
#ifndef __APPLE__ // (its firewall, where these run, says nothing of a closed port: the time runs out, as tried above)
    check(report.error().contains(u"reached"), "no server: says so");
#endif
#ifndef __APPLE__ // (the system keeps them, and chooses where)
    // Settings that can't be written: setting Emuji up doesn't say it worked.
    {
        QCoreApplication::setOrganizationName(QStringLiteral("emuji-test"));
        QCoreApplication::setApplicationName(QStringLiteral("emuji-test"));
        QFile file(tmp.path() + QStringLiteral("/not a folder"));
        file.open(QIODevice::WriteOnly);
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, file.fileName());
        Settings unwritable;
        check(!unwritable.setupFolders(tmp.path() + QStringLiteral("/new")) && !unwritable.completeOnboarding(tmp.path() + QStringLiteral("/new")),
              "settings that can't be written: said");
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, tmp.path() + QStringLiteral("/config"));
        Settings writable;
        QSettings().setValue(QStringLiteral("folders/library"), QStringLiteral("before 0.5"));
        check(writable.completeOnboarding(tmp.path() + QStringLiteral("/new")), "that can: done");
        check(writable.onboardingDone() && writable.rootDir() == tmp.path() + QStringLiteral("/new/Emuji") && !QSettings().contains(QStringLiteral("folders/library")),
              "and it is done: the folder is kept, the old settings aren't");
        check(writable.completeOnboarding(tmp.path() + QStringLiteral("/moved")) && writable.onboardingDone() && writable.rootDir() == tmp.path() + QStringLiteral("/moved/Emuji"),
              "another folder later, from the settings: that one");
    }
#endif
    return bad ? 1 : 0;
}
