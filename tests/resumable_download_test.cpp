// SPDX-License-Identifier: GPL-3.0-or-later
// ResumableDownload against a local server that behaves like a flaky update
// server: connections dropped halfway, with and without support for HTTP
// Range, and one that never finishes.
#include <QCoreApplication>
#include <QFile>
#include <QNetworkAccessManager>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>

#include <cstdio>

#include "core/ResumableDownload.h"

using namespace emuji;

namespace {

// Serves `body`. dropFirst: the first `drops` answers stop after `cut`
// bytes and close. ranges: whether "Range: bytes=N-" gets a 206 with the
// rest (otherwise the whole file, 200).
class FlakyServer : public QTcpServer {
public:
    QByteArray body;
    int drops = 1;
    qint64 cut = 0;
    bool ranges = true;
    bool reset = false; // drop with a reset, not an orderly close
    int requests = 0;
    QList<QByteArray> rangesAsked;

    FlakyServer()
    {
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = nextPendingConnection()) {
                connect(s, &QTcpSocket::readyRead, s, [this, s] {
                    const QByteArray req = s->readAll();
                    if (!req.contains("\r\n\r\n"))
                        return;
                    ++requests;
                    qint64 from = 0;
                    for (const QByteArray &line : req.split('\n'))
                        if (line.toLower().startsWith("range: bytes=")) {
                            rangesAsked << line.trimmed();
                            from = line.mid(13).split('-').value(0).trimmed().toLongLong();
                        }
                    const bool partial = ranges && from > 0;
                    const QByteArray payload = partial ? body.mid(from) : body;
                    QByteArray head = partial ? "HTTP/1.1 206 Partial Content\r\n" : "HTTP/1.1 200 OK\r\n";
                    head += "Content-Length: " + QByteArray::number(payload.size()) + "\r\n";
                    if (partial)
                        head += "Content-Range: bytes " + QByteArray::number(from) + '-'
                                + QByteArray::number(body.size() - 1) + '/' + QByteArray::number(body.size()) + "\r\n";
                    head += "Connection: close\r\n\r\n";
                    s->write(head);
                    if (drops > 0) {
                        --drops;
                        s->write(payload.left(cut));
                        s->flush();
                        if (reset)
                            s->abort(); // what was on its way may be lost too
                        else
                            s->disconnectFromHost();
                        return;
                    }
                    s->write(payload);
                    s->disconnectFromHost();
                });
            }
        });
    }
};

struct Result {
    bool ok = false, cancelled = false, resumed = false;
    QString error;
    QByteArray data;
};

Result run(FlakyServer &server, const QString &path, int attempts = 5, bool abortSoon = false)
{
    QNetworkAccessManager net;
    ResumableDownload dl(&net, QUrl(QStringLiteral("http://127.0.0.1:%1/PS3UPDAT.PUP").arg(server.serverPort())), path,
                         64 << 20);
    dl.setRetryDelayMs(10);
    dl.setMaxAttempts(attempts);
    Result r;
    QEventLoop loop;
    QObject::connect(&dl, &ResumableDownload::finished, &loop, [&](bool ok, bool cancelled, const QString &error) {
        r.ok = ok;
        r.cancelled = cancelled;
        r.error = error;
        loop.quit();
    });
    QTimer::singleShot(20000, &loop, &QEventLoop::quit);
    dl.start();
    if (abortSoon)
        QTimer::singleShot(0, &dl, &ResumableDownload::abort);
    loop.exec();
    r.resumed = dl.resumed();
    QFile f(path);
    if (!path.startsWith(u"/dev/") && f.open(QIODevice::ReadOnly)) // /dev/full reads as endless zeros
        r.data = f.readAll();
    return r;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    int bad = 0;
    QString lastError; // printed with a failure: why it went that way
    auto check = [&bad, &lastError](bool ok, const char *what) {
        std::printf("%s %s%s\n", ok ? "ok  " : "FAIL", what,
                    ok || lastError.isEmpty() ? "" : qPrintable(QStringLiteral(" (error: %1)").arg(lastError)));
        bad += ok ? 0 : 1;
    };
    QTemporaryDir dir;
    QByteArray body(3 << 20, '\0');
    for (char &c : body)
        c = char(QRandomGenerator::global()->bounded(256));

    {
        FlakyServer server;
        server.listen(QHostAddress::LocalHost);
        server.body = body;
        server.drops = 2;
        server.cut = 1 << 20;
        const Result r = run(server, dir.filePath(QStringLiteral("a.part")));
        lastError = r.error;
        check(r.ok && r.data == body, "dropped twice, server resumes: the file is whole and exact");
        // (Qt repeats a request by itself at times: at least, not exactly.)
        check(r.resumed && !server.rangesAsked.isEmpty() && server.rangesAsked.first().endsWith("bytes=1048576-"),
              "it asked for the rest only, from where it broke off");
    }
    {
        FlakyServer server;
        server.listen(QHostAddress::LocalHost);
        server.body = body;
        server.drops = 1;
        server.cut = 1 << 20;
        server.ranges = false;
        const Result r = run(server, dir.filePath(QStringLiteral("b.part")));
        lastError = r.error;
        check(r.ok && r.data == body, "server ignores Range: the file starts over, nothing appended twice");
    }
    {
        FlakyServer server;
        server.listen(QHostAddress::LocalHost);
        server.body = body;
        server.drops = 100;
        server.cut = 1000;
        const Result r = run(server, dir.filePath(QStringLiteral("c.part")), 3);
        lastError = r.error;
        check(!r.ok && !r.cancelled && !r.error.isEmpty() && server.requests >= 3,
              "always dropped: gives up after the tries it has, with the reason");
    }
    {
        // Reset connections: now and then Qt reports no error and hands over
        // the part that arrived. How many tries it takes varies; that a part
        // never passes for the whole does not.
        int wrong = 0, whole = 0;
        for (int i = 0; i < 25; ++i) {
            FlakyServer server;
            server.listen(QHostAddress::LocalHost);
            server.body = body.left(200000);
            server.drops = i % 5;
            server.cut = 1000 * (i + 1);
            server.reset = true;
            const Result r = run(server, dir.filePath(QStringLiteral("r%1.part").arg(i)), 10);
            whole += r.ok;
            wrong += r.ok && r.data != server.body;
        }
        lastError.clear();
        check(wrong == 0 && whole == 25, "connections reset: a part is never taken for the whole file");
    }
    {
        FlakyServer server;
        server.listen(QHostAddress::LocalHost);
        server.body = body;
        server.drops = 0;
        const Result r = run(server, dir.filePath(QStringLiteral("d.part")), 5, true);
        lastError = r.error;
        check(!r.ok && r.cancelled, "cancelled: says so");
    }
    {
        FlakyServer server;
        server.listen(QHostAddress::LocalHost);
        server.body = body;
        server.drops = 0;
        QFile stale(dir.filePath(QStringLiteral("e.part")));
        stale.open(QIODevice::WriteOnly);
        stale.write("left over from another time");
        stale.close();
        const Result r = run(server, stale.fileName());
        lastError = r.error;
        check(r.ok && r.data == body && !r.resumed, "a .part left from before is not resumed: started over");
    }
#ifdef __linux__
    {
        // A disk that refuses every write (/dev/full: "no space left"): the
        // download stops at once with a disk error, and no other try.
        FlakyServer server;
        server.listen(QHostAddress::LocalHost);
        server.body = body;
        server.drops = 0;
        const Result r = run(server, QStringLiteral("/dev/full"));
        lastError = r.error;
        check(!r.ok && !r.cancelled && r.error.startsWith(u"cannot write to disk") && server.requests == 1,
              "disk full: stopped with a disk error, not tried again");
    }
#endif
    return bad ? 1 : 0;
}
