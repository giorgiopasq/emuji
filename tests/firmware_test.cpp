// SPDX-License-Identifier: GPL-3.0-or-later
// Where the consoles' system software is looked for, with a proxy playing
// Sony's servers. "SCEUF" and 5000 x is the file whose hash is known
// (tests/data/firmware-systems.json).
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QNetworkProxy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

#include <cstdio>

#include "isolate.h"
#include "core/CoreDownloader.h"
#include "core/SystemCatalog.h"

using namespace emuji;

int main(int argc, char **argv)
{
    isolateData();
    QTemporaryDir tmp;
    for (const char *v : {"XDG_DATA_HOME", "XDG_CACHE_HOME", "LOCALAPPDATA", "EMUJI_DATA_DIR"})
        qputenv(v, QFile::encodeName(tmp.filePath(QStringLiteral("home"))));
    QCoreApplication app(argc, argv);
    int bad = 0;
    auto check = [&bad](bool ok, const char *what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        bad += !ok;
    };
    QHash<QByteArray, QByteArray> sony; // address -> content; the others are 404
    QList<QByteArray> asked;
    QTcpServer server;
    server.setProxy(QNetworkProxy::NoProxy);
    server.listen(QHostAddress::LocalHost);
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        QTcpSocket *s = server.nextPendingConnection();
        QObject::connect(s, &QTcpSocket::readyRead, s, [&, s] {
            const QByteArray url = s->readAll().split(' ').value(1);
            asked << url;
            const QByteArray body = sony.value(url, "<html>Not found, says a page</html>");
            s->write((sony.contains(url) ? "HTTP/1.1 200 OK" : "HTTP/1.1 404 Not Found") + QByteArray("\r\nContent-Length: ")
                     + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
            s->disconnectFromHost();
        });
    });
    QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpCachingProxy, QStringLiteral("127.0.0.1"), server.serverPort()));

    const SystemDef *ps3 = SystemCatalog::instance().byId(QStringLiteral("ps3"));
    const QString file = QDir(Paths::biosDir(*ps3)).filePath(QStringLiteral("PS3UPDAT.PUP"));
    QString error;
    auto fetch = [&] {
        asked.clear();
        error.clear();
        QFile::remove(file);
        CoreDownloader dl;
        int result = -1;
        QObject::connect(&dl, &CoreDownloader::finished, &dl, [&](bool ok, const QString &e, const QString &) { result = ok; error = e; });
        dl.downloadFirmware(QStringLiteral("ps3"), {});
        QElapsedTimer t;
        t.start();
        while (result < 0 && t.elapsed() < 60000)
            QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 20);
        return result == 1 && QFile::exists(file);
    };
    const QByteArray known = "http://deu01.ps3.update.playstation.net/known/PS3UPDAT.PUP";
    const QByteArray moved = "http://dus01.ps3.update.playstation.net/known/PS3UPDAT.PUP";
    const QByteArray newer = "http://deu01.ps3.update.playstation.net/newer/PS3UPDAT.PUP";
    const QByteArray list = "http://fus01.ps3.update.playstation.net/list.txt";
    const QByteArray good = "SCEUF" + QByteArray(5000, 'x'), other = "SCEUF" + QByteArray(6000, 'y');

    sony = {{known, good}, {newer, other}, {list, "Dest=85;CDN=" + newer + ";"}};
    check(fetch() && asked == QList<QByteArray>{known}, "Sony has a newer version: the known one is fetched from its own address");

    sony = {{newer, other}, {list, "Dest=85;CDN=" + newer + ";"}};
    check(!fetch() && !asked.contains(newer) && error.contains(QStringLiteral("another version")),
          "the known one is gone: said without downloading the other");

    sony = {{moved, good}, {list, "Dest=85;CDN=" + moved + ";"}};
    check(fetch() && asked.last() == moved, "the same version on another server: found through the list");

    sony = {{known, other}, {list, "Dest=85;CDN=" + known + ";"}};
    check(!fetch() && !QFile::exists(file), "another content at the known address: never installed");

    sony = {};
    check(!fetch() && !error.isEmpty(), "nothing there: an error, and an end");
    return bad ? 1 : 0;
}
