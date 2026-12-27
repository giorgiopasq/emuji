// SPDX-License-Identifier: GPL-3.0-or-later
// "A new version is available": when it is true, once a day, and only if wanted.
#include "isolate.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

#include <cstdio>

#include "app/Settings.h"
#include "app/UpdateNotice.h"

using namespace emuji;

int main(int argc, char **argv)
{
    isolateData();
    QTemporaryDir tmp;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.path());
    QCoreApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("emuji-test"));
    app.setApplicationName(QStringLiteral("emuji-test"));
    int bad = 0;
    auto check = [&bad](bool ok, const char *what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        bad += !ok;
    };
    auto newest = [](const char *list) { return UpdateNotice::newest(list, QStringLiteral("0.38.9")); };
    check(newest(R"([{"tag_name":"v0.38.2"},{"tag_name":"v0.38.10"},{"tag_name":"v0.38.9"}])") == u"0.38.10", "0.38.10 comes after 0.38.9");
    check(newest(R"([{"tag_name":"v0.38.9"},{"tag_name":"v0.37.0"}])").isEmpty(), "nothing newer");
    check(newest(R"([{"tag_name":"v9.0.0","draft":true},{"tag_name":"v9.0"},{"tag_name":"v9.0.0-rc1"},{"tag_name":"9.0.0"},{"tag_name":"v9.0.0<b>"}])").isEmpty(),
          "drafts and other tags aren't versions");
    check(newest("<html>").isEmpty() && newest("{}").isEmpty(), "nor is another kind of answer");

    QByteArray status = "200 OK", body = R"([{"tag_name":"v0.39.0"}])";
    int asked = 0;
    QTcpServer server;
    server.listen(QHostAddress::LocalHost);
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        QTcpSocket *s = server.nextPendingConnection();
        QObject::connect(s, &QTcpSocket::readyRead, s, [&, s] {
            s->readAll();
            ++asked;
            s->write("HTTP/1.1 " + status + "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
            s->disconnectFromHost();
        });
    });
    const QUrl url(QStringLiteral("http://127.0.0.1:%1/releases").arg(server.serverPort()));
    Settings settings;
    // A start of Emuji; what it says once it has asked.
    auto start = [&](const char *version) {
        UpdateNotice notice(&settings, QLatin1String(version), url);
        bool done = false;
        QObject::connect(&notice, &UpdateNotice::checked, &notice, [&done] { done = true; });
        notice.check();
        QElapsedTimer t;
        t.start();
        while (!done && t.elapsed() < 20000)
            QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 20);
        return notice.available();
    };
    status = "500 Oops";
    check(start("0.38.3").isEmpty() && asked == 1, "no answer: nothing is said");
    status = "200 OK";
    check(start("0.38.3") == u"0.39.0" && asked == 2, "asked again at the next start: there is a new one");
    check(start("0.38.3") == u"0.39.0" && asked == 2, "the same day it is remembered, not asked");
    check(start("0.39.0").isEmpty() && asked == 2, "updated: not said any more");
    settings.setUpdateNotice(false);
    QSettings().remove(QStringLiteral("updates/checked"));
    check(start("0.38.3").isEmpty() && asked == 2, "turned off: neither asked nor said");
    settings.setUpdateNotice(true);
    QSettings().setValue(QStringLiteral("updates/checked"), 32503680000LL);
    check(start("0.38.3") == u"0.39.0" && asked == 3, "a clock that was wrong doesn't silence it");
    return bad ? 1 : 0;
}
