// SPDX-License-Identifier: GPL-3.0-or-later
// An emulator is installed and works; its update doesn't arrive. The game
// starts all the same. core_update_test <any core file>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

#include <zlib.h>

#include <cstdio>
#include <functional>

#include "isolate.h"
#include "core/CoreDownloader.h"
#include "core/SystemCatalog.h"

using namespace emuji;

int main(int argc, char **argv)
{
    isolateData();
    QTemporaryDir tmp;
    for (const char *v : {"XDG_DATA_HOME", "XDG_CACHE_HOME", "LOCALAPPDATA"})
        qputenv(v, QFile::encodeName(tmp.filePath(QStringLiteral("home"))));
    qunsetenv("EMUJI_CORE_DIR");
    QCoreApplication app(argc, argv);
    int bad = 0;
    auto check = [&bad](bool ok, const char *what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        bad += !ok;
    };
    auto wait = [](const std::function<bool()> &done, int ms = 20000) {
        QElapsedTimer t;
        t.start();
        while (!done() && t.elapsed() < ms)
            QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 20);
        return done();
    };
    const QString game = tmp.filePath(QStringLiteral("Game.gba"));
    QFile g(game);
    g.open(QIODevice::WriteOnly);
    g.write("game");
    g.close();
    const SystemDef *gba = SystemCatalog::instance().byId(QStringLiteral("gba"));
#ifdef _WIN32
    const QString library = QStringLiteral("mgba_libretro.dll");
#else
    const QString library = QStringLiteral("mgba_libretro.so");
#endif
    // A list with a newer version, whose file can't be had.
    QByteArray list, file = "not a zip";
    int asked = 0;
    QTcpServer server;
    server.listen(QHostAddress::LocalHost);
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        QTcpSocket *s = server.nextPendingConnection();
        QObject::connect(s, &QTcpSocket::readyRead, s, [&, s] {
            const QByteArray request = s->readAll();
            ++asked;
            const QByteArray body = request.startsWith("GET /list") ? list : file;
            s->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
            s->disconnectFromHost();
        });
    });
    const QByteArray base = "http://127.0.0.1:" + QByteArray::number(server.serverPort());
    auto listWith = [&](const QByteArray &url) {
        const QByteArray core = R"({"url":")" + url + R"(","sha256":"00"})";
        return R"({"cores":{"mgba":{"library":"mgba_libretro.so","version":"2","systems":["gba"],"core":)" + core
               + R"(,"platforms":{"windows-x64":{"library":"mgba_libretro.dll","version":"2","core":)" + core + R"(}}}}})";
    };
    qputenv("EMUJI_CORES_INDEX", base + "/list");

    auto run = [&](CoreDownloader &dl, bool cancel = false) {
        struct { int finished = 0; bool ok = false, warned = false; } r;
        auto c1 = QObject::connect(&dl, &CoreDownloader::finished, &dl, [&r](bool ok, const QString &, const QString &) { ++r.finished; r.ok = ok; });
        auto c2 = QObject::connect(&dl, &CoreDownloader::updateFailed, &dl, [&r] { r.warned = true; });
        dl.download(QStringLiteral("gba"), QStringLiteral("{}"));
        if (cancel)
            dl.cancel();
        wait([&r] { return r.finished > 0; });
        QObject::disconnect(c1);
        QObject::disconnect(c2);
        return r;
    };

    // Nothing installed: a failure is a failure.
    list = listWith(base + "/core.zip");
    if (SystemCatalog::findCore(*gba).isEmpty()) { // (unless this computer has one of its own)
        CoreDownloader dl;
        check(dl.missingCoreFor(game) == u"gba", "no emulator: it is needed");
        const auto r = run(dl);
        check(r.finished == 1 && !r.ok && !r.warned, "and without it the game can't start");
    }
    // Installed, version 1.
    const QString core = QDir(Paths::userCoreDir()).filePath(library);
    QFile::copy(app.arguments().value(1), core);
    QFile record(core + QStringLiteral(".json"));
    record.open(QIODevice::WriteOnly);
    record.write(R"({"version":"1"})");
    record.close();
    QFile installed(core);
    installed.open(QIODevice::ReadOnly);
    const QByteArray before = installed.readAll();
    installed.close(); // Windows replaces no file that is open
    check(!SystemCatalog::findCore(*gba).isEmpty(), "(installed)");
    for (const bool corrupt : {true, false}) {
        list = listWith(corrupt ? base + "/core.zip" : QByteArray("http://127.0.0.1:1/core.zip"));
        CoreDownloader dl;
        dl.checkUpdates();
        check(wait([&] { return !dl.missingCoreFor(game).isEmpty(); }), "an update is there");
        const auto r = run(dl);
        check(r.finished == 1 && r.ok && r.warned, corrupt ? "the update is damaged: said, and the game goes on" : "it can't be downloaded: the same");
        check(dl.missingCoreFor(game).isEmpty(), "and it isn't asked for again in this session");
    }
    {
        CoreDownloader dl;
        dl.checkUpdates();
        wait([&] { return !dl.missingCoreFor(game).isEmpty(); });
        const auto r = run(dl, true);
        check(r.finished == 1 && !r.ok && dl.missingCoreFor(game).isEmpty(), "stopped by hand: no game now, the next one starts at once");
    }
    installed.open(QIODevice::ReadOnly);
    check(installed.readAll() == before, "a failed update never touches the emulator installed");
    installed.close();
    {
        // One that arrives: in its place, and the version before is kept.
#ifdef _WIN32
        const QByteArray lib = "MZ version 2";
#else
        const QByteArray lib = "\x7f" "ELF version 2";
#endif
        auto le = [](quint32 v, int bytes) { QByteArray b; for (int i = 0; i < bytes; ++i) b += char(v >> (8 * i)); return b; };
        const QByteArray name = library.toUtf8();
        const quint32 crc = quint32(crc32(0, reinterpret_cast<const Bytef *>(lib.constData()), uInt(lib.size())));
        const QByteArray common = le(20, 2) + le(0, 2) + le(0, 2) + le(0, 4) + le(crc, 4) + le(quint32(lib.size()), 4)
                                  + le(quint32(lib.size()), 4) + le(quint32(name.size()), 2) + le(0, 2);
        const QByteArray local = "PK\x03\x04" + common + name + lib;
        const QByteArray central = "PK\x01\x02" + le(20, 2) + common + le(0, 2) + le(0, 2) + le(0, 2) + le(0, 4) + le(0, 4) + name;
        file = local + central + "PK\x05\x06" + le(0, 4) + le(1, 2) + le(1, 2) + le(quint32(central.size()), 4) + le(quint32(local.size()), 4) + le(0, 2);
        list = listWith(base + "/core.zip");
        list.replace(R"("sha256":"00")", R"("sha256":")" + QCryptographicHash::hash(file, QCryptographicHash::Sha256).toHex() + '"');
        CoreDownloader dl;
        dl.checkUpdates();
        wait([&] { return !dl.missingCoreFor(game).isEmpty(); });
        const auto r = run(dl);
        QFile now(core);
        check(r.ok && !r.warned && now.open(QIODevice::ReadOnly) && now.readAll() == lib, "an update that arrives is installed");
        QDirIterator it(Paths::userCoreDir() + QStringLiteral("/previous"), {library}, QDir::Files, QDirIterator::Subdirectories);
        QFile old(it.hasNext() ? it.next() : QString());
        check(old.open(QIODevice::ReadOnly) && old.readAll() == before && QFile::exists(old.fileName() + QStringLiteral(".json")),
              "and the version before is kept, with its record");
    }
    return bad ? 1 : 0;
}
