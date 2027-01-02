// SPDX-License-Identifier: GPL-3.0-or-later
// An emulator is installed and works; its update doesn't arrive. The game
// starts all the same. core_update_test <a core> <emuji>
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
#ifndef _WIN32
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

#include <cstdio>
#include <functional>

#include "isolate.h"
#include "core/CoreDownloader.h"
#include "core/OldCores.h"
#include "core/Platform.h"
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
    qputenv("EMUJI_CORE_HOST", QFile::encodeName(QFileInfo(app.arguments().value(2)).absoluteFilePath()));
    const QString game = tmp.filePath(QStringLiteral("Game.gba"));
    QFile g(game);
    g.open(QIODevice::WriteOnly);
    g.write("game");
    g.close();
    const SystemDef *gba = SystemCatalog::instance().byId(QStringLiteral("gba"));
    const QString library = QStringLiteral("mgba") + platform::coreSuffix();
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
               + R"(,"platforms":{")" + platform::coreTarget().toUtf8() + R"(":{"library":")" + library.toUtf8() + R"(","version":"2","core":)" + core + R"(}}}}})";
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
    // (One that hangs up, not a port where nobody is: some firewalls say nothing
    // about those, and the answer would be minutes away.)
    QTcpServer closed;
    closed.listen(QHostAddress::LocalHost);
    QObject::connect(&closed, &QTcpServer::newConnection, &closed, [&] { closed.nextPendingConnection()->abort(); });
    const QByteArray nobody = "http://127.0.0.1:" + QByteArray::number(closed.serverPort());
    for (const bool corrupt : {true, false}) {
        list = listWith(corrupt ? base + "/core.zip" : nobody + "/core.zip");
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
    // Publishes `lib` as the new version; the update, and what became of it.
    auto publish = [&](const QByteArray &lib) {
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
        return run(dl);
    };
    auto content = [](const QString &path) {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    };
    const QString recordPath = core + QStringLiteral(".json"), incoming = Paths::userCoreDir() + QStringLiteral("/incoming");
    const QByteArray oldRecord = content(recordPath);
    {
        // Whole, with the right hash, and this computer can't run it.
        // (As a library of this system begins, and nothing else.)
        const auto r = publish(before.left(4) + " version 2");
        check(r.ok && r.warned && content(core) == before && content(recordPath) == oldRecord && !QFile::exists(incoming),
              "an update that doesn't start here: said, and the emulator that works stays");
    }
    {
        // It starts, says its version, and then ends with an error.
        qputenv("FAKE_BAD_END", "1");
        const auto r = publish(before + "bad end");
        check(r.ok && r.warned && content(core) == before && content(recordPath) == oldRecord && !QFile::exists(incoming),
              "an update that ends with an error: the one that works stays");
        qunsetenv("FAKE_BAD_END");
    }
    const QByteArray second = before + "version 2"; // (what follows a library is ignored)
    {
        qputenv("FAKE_SLOW", "1"); // (an old computer, an antivirus: nothing wrong with it)
        const auto r = publish(second);
        qunsetenv("FAKE_SLOW");
        check(r.ok && !r.warned && content(core) == second && content(recordPath).contains(R"("version": "2")") && !QFile::exists(incoming),
              "one that does is installed, with its record");
        QDirIterator it(Paths::userCoreDir() + QStringLiteral("/previous"), {library}, QDir::Files, QDirIterator::Subdirectories);
        const QString old = it.hasNext() ? it.next() : QString();
        check(content(old) == before && content(old + QStringLiteral(".json")) == oldRecord, "and the version before is kept, with its record");

        // That copy is all that is left of it: damaged, it is made again.
        auto put = [](const QString &path, const QByteArray &data) {
            QFile f(path);
            f.open(QIODevice::WriteOnly);
            f.write(data);
        };
        put(core, before);
        put(recordPath, oldRecord);
        QFile::remove(old + QStringLiteral(".json"));
        check(OldCores::keep(core) && content(old + QStringLiteral(".json")) == oldRecord, "kept again, its record is back");
        put(old, QByteArray(before.size(), 'x'));
        check(OldCores::keep(core) && content(old) == before, "and its content too, not only its size");

        // The computer goes off in the middle of an installation.
        QDir().mkpath(incoming);
        QFile::remove(recordPath);
        put(incoming + QStringLiteral("/replaced.json"), oldRecord);
        put(incoming + u'/' + library, second);
        put(incoming + u'/' + library + QStringLiteral(".json"), R"({"version":"2"})");
        { CoreDownloader dl; dl.checkUpdates(); }
        check(content(core) == before && content(recordPath) == oldRecord && !QFile::exists(incoming), "cut short before the emulator was replaced: undone");
        QDir().mkpath(incoming);
        QFile::remove(recordPath);
        put(core, second);
        put(incoming + QStringLiteral("/replaced.json"), oldRecord);
        put(incoming + u'/' + library + QStringLiteral(".json"), R"({"version":"2"})");
        { CoreDownloader dl; dl.checkUpdates(); }
        check(content(recordPath) == R"({"version":"2"})" && !QFile::exists(incoming), "after: completed, never with the old one's record");

#ifndef _WIN32
        // Its record can't be put in place now: what is needed stays.
        if (geteuid() != 0) {
            const auto mode = QFile::permissions(Paths::userCoreDir());
            QDir().mkpath(incoming);
            QFile::remove(recordPath);
            put(incoming + u'/' + library + QStringLiteral(".json"), R"({"version":"2"})");
            QFile::setPermissions(Paths::userCoreDir(), QFile::ReadOwner | QFile::ExeOwner);
            { CoreDownloader dl; dl.checkUpdates(); }
            const bool kept = QFile::exists(incoming + u'/' + library + QStringLiteral(".json"));
            QFile::setPermissions(Paths::userCoreDir(), mode);
            { CoreDownloader dl; dl.checkUpdates(); }
            check(kept && content(recordPath) == R"({"version":"2"})" && !QFile::exists(incoming), "a folder that can't be written: put right the next time");
        }
        // Another Emuji is installing in there.
        {
            const int fd = ::open(QFile::encodeName(Paths::userCoreDir() + QStringLiteral("/.install.lock")).constData(), O_RDWR | O_CREAT, 0644);
            ::flock(fd, LOCK_EX);
            QDir().mkpath(incoming);
            put(incoming + QStringLiteral("/theirs"), "x");
            { CoreDownloader dl; dl.checkUpdates(); }
            put(recordPath, oldRecord);
            const auto r = publish(before + "meanwhile");
            check(r.ok && r.warned && content(incoming + QStringLiteral("/theirs")) == "x", "another Emuji is installing: it is let be");
            ::close(fd);
            put(recordPath, R"({"version":"2"})");
            QDir(incoming).removeRecursively();
        }
#endif
    }
    // A save of a version that isn't on this computer any more.
    {
        const QByteArray third = before + "version 3";
        publish(third); // (its zip in `file`; the list as an update left it)
        QDir(Paths::userCoreDir() + QStringLiteral("/previous")).removeRecursively();
        const QByteArray sha = QCryptographicHash::hash(file, QCryptographicHash::Sha256).toHex();
        const QByteArray lib = library.toUtf8();
        auto build = [&](const QByteArray &version, const QByteArray &commit, const QByteArray &hash) {
            return QByteArray(R"("library":")" + lib + R"(","version":")" + version + R"(","upstream":{"commit":")" + commit
                              + R"("},"core":{"url":")" + base + R"(/core.zip","sha256":")" + hash + R"("})");
        };
        const QByteArray now = build("9", "999999999999", "00") + R"(,"previous":[{)" + build("8", "888888888888", "00") + "},{"
                               + build("7", "777777777777", sha) + "}]";
        list = R"({"cores":{"mgba":{"systems":["gba"],)" + now + R"(,"platforms":{")" + platform::coreTarget().toUtf8() + R"(":{)" + now + "}}}}}";
        const QByteArray installedBefore = content(core), recordBefore = content(recordPath);
        auto fetch = [&](const char *made) {
            CoreDownloader dl;
            int result = -1;
            QObject::connect(&dl, &CoreDownloader::olderFinished, &dl, [&result](bool ok) { result = ok; });
            dl.fetchOlder(QStringLiteral("gba"), QLatin1String(made), QStringLiteral("{}"));
            wait([&] { return result >= 0; });
            return result == 1;
        };
        const QString host = QFileInfo(app.arguments().value(2)).absoluteFilePath();
        check(!fetch("fakesave 1 1234567"), "a version never published: it can't be had");
        check(!fetch("fakesave 1 8888888"), "one that arrives damaged: neither");
        check(fetch("fakesave 1 7777777"), "one published before: downloaded");
        const QString found = OldCores::thatMade(QStringLiteral("fakesave 1 7777777"), *gba, host);
        check(found.contains(u"/previous/") && content(found) == third, "and there for the save that needs it");
        check(content(core) == installedBefore && content(recordPath) == recordBefore, "with the installed one as it was");
    }
    return bad ? 1 : 0;
}
