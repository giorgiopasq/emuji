// SPDX-License-Identifier: GPL-3.0-or-later
// Saves as sets: exported, imported, brought back, synced between two
// computers through a WebDAV server (a small one, in here).
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QSettings>
#include <QStandardPaths>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

#include <archive.h>
#include <archive_entry.h>

#include <cstdio>

#include "core/Background.h"
#include "core/SystemCatalog.h"
#include "isolate.h"
#include "library/GameIdentity.h"
#include "library/UserNames.h"
#include "saves/SaveKeeper.h"
#include "saves/SaveSets.h"
#include "saves/SecretStore.h"
#include "saves/SyncEngine.h"

using namespace emuji;

static int bad = 0;
static void check(bool ok, const char *what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    std::fflush(stdout);
    bad += !ok;
}

// One that isn't there fails its check, and the next ones go on.
template<typename T> static T at(const QList<T> &list, int n) { return n >= 0 && n < list.size() ? list.at(n) : T(); }

static void put(const QString &path, const QByteArray &data, qint64 age = 0)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        std::printf("can't write %s\n", qPrintable(path));
    f.write(data);
    f.flush();
    f.setFileTime(QDateTime::currentDateTime().addSecs(-age), QFileDevice::FileModificationTime);
}
static QByteArray get(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("(none)");
}

// PROPFIND, GET, PUT, MOVE, DELETE, MKCOL of one folder, with a password.
class Server : public QTcpServer
{
public:
    QHash<QString, QByteArray> files;
    QHash<QString, int> marks;
    int mark = 0, puts = 0, gets = 0;
    bool folder = false, etags = true;
    enum { Fine, Mute, Down, NoFiles, NoGet, CutPut, Redirect, FullDisk, Html } mood = Fine;
    std::function<void()> beforeMove;

    void touch(const QString &name, const QByteArray &data)
    {
        files[name] = data;
        marks[name] = ++mark;
    }

protected:
    void incomingConnection(qintptr handle) override
    {
        auto *s = new QTcpSocket(this);
        s->setSocketDescriptor(handle);
        auto *in = new QByteArray;
        connect(s, &QObject::destroyed, [in] { delete in; });
        connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
        connect(s, &QTcpSocket::readyRead, s, [this, s, in] {
            *in += s->readAll();
            for (;;) {
                const qsizetype head = in->indexOf("\r\n\r\n");
                if (head < 0)
                    return;
                const QByteArray headers = in->left(head);
                const qsizetype length = header(headers, "content-length").toLongLong();
                if (in->size() < head + 4 + length)
                    return;
                const QByteArray body = in->mid(head + 4, length);
                in->remove(0, head + 4 + length);
                answer(s, headers, body);
            }
        });
    }
    void reply(QTcpSocket *s, const QByteArray &status, const QByteArray &body = {}, const QByteArray &more = {})
    {
        s->write("HTTP/1.1 " + status + "\r\n" + more + "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
    }
    // Names of headers come in any case: Qt 6.8 sends them in lower case.
    static QByteArray header(const QByteArray &headers, const QByteArray &name)
    {
        for (const QByteArray &line : headers.split('\n'))
            if (const qsizetype colon = line.indexOf(':'); colon > 0 && line.left(colon).trimmed().toLower() == name)
                return line.mid(colon + 1).trimmed();
        return {};
    }
    void answer(QTcpSocket *s, const QByteArray &headers, const QByteArray &body)
    {
        const QList<QByteArray> first = headers.left(headers.indexOf("\r\n")).split(' ');
        const QByteArray verb = first.value(0);
        const QString path = QUrl::fromPercentEncoding(first.value(1));
        if (mood == Mute)
            return;
        if (mood == Redirect)
            return reply(s, "302 Found", {}, "Location: http://127.0.0.1:1/elsewhere\r\n");
        if (header(headers, "authorization") != "Basic " + QByteArray("anna:secret").toBase64())
            return reply(s, "401 Unauthorized", {}, "WWW-Authenticate: Basic realm=\"x\"\r\n");
        if (mood == Html)
            return reply(s, "200 OK", "<html>hello</html>");
        if (mood == Down)
            return reply(s, "503 Service Unavailable");
        const QString name = path.section(u'/', -1);
        if (verb == "PROPFIND") {
            if (!folder)
                return reply(s, "404 Not Found");
            QByteArray xml = "<?xml version=\"1.0\"?><D:multistatus xmlns:D=\"DAV:\"><D:response><D:href>/dav/Emuji/</D:href><D:propstat><D:prop>"
                             "<D:resourcetype><D:collection/></D:resourcetype></D:prop></D:propstat></D:response>";
            for (auto it = files.cbegin(); it != files.cend(); ++it)
                xml += "<D:response><D:href>/dav/Emuji/" + it.key().toUtf8() + "</D:href><D:propstat><D:prop><D:resourcetype/>"
                       + (etags ? "<D:getetag>\"" + QByteArray::number(marks[it.key()]) + "\"</D:getetag>" : QByteArray())
                       + "<D:getlastmodified>day " + QByteArray::number(marks[it.key()]) + "</D:getlastmodified><D:getcontentlength>"
                       + QByteArray::number(it->size()) + "</D:getcontentlength></D:prop></D:propstat></D:response>";
            return reply(s, "207 Multi-Status", xml + "</D:multistatus>");
        }
        if (verb == "MKCOL") {
            folder = true;
            return reply(s, "201 Created");
        }
        if (verb == "GET") {
            if (mood == NoGet)
                return reply(s, "503 Service Unavailable");
            ++gets;
            return files.contains(name) ? reply(s, "200 OK", files[name]) : reply(s, "404 Not Found");
        }
        if (verb == "PUT") {
            if (name.endsWith(u".part")) // as Nextcloud does, always
                return reply(s, "400 Bad Request");
            if (mood == NoFiles)
                return reply(s, "400 Bad Request");
            if (mood == FullDisk)
                return reply(s, "507 Insufficient Storage");
            ++puts;
            touch(name, mood == CutPut ? body.left(body.size() / 2) : body);
            return reply(s, "201 Created");
        }
        if (verb == "DELETE") {
            files.remove(name);
            return reply(s, "204 No Content");
        }
        if (verb == "MOVE") {
            if (beforeMove)
                std::exchange(beforeMove, nullptr)();
            const QString to = QUrl::fromPercentEncoding(header(headers, "destination")).section(u'/', -1);
            if (files.contains(to) && header(headers, "overwrite") == "F")
                return reply(s, "412 Precondition Failed");
            touch(to, files.take(name));
            return reply(s, "201 Created");
        }
        reply(s, "405 Method Not Allowed");
    }
};

static const QString kFp = QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"), kFp2 = QStringLiteral("p:bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");

static void know(const QString &fp, const QString &system, const QString &name)
{
    GameIndex index(Paths::dataRoot());
    index.claim(fp, system, name);
    index.save();
}

// An archive made by hand, for what Emuji would never write.
static void forge(const QString &file, const QByteArray &manifest, const QList<std::pair<QByteArray, QByteArray>> &entries)
{
    archive *a = archive_write_new();
    archive_write_set_format_zip(a);
    archive_write_open_filename(a, QFile::encodeName(file).constData());
    auto add = [a](const QByteArray &name, const QByteArray &data) {
        archive_entry *e = archive_entry_new();
        archive_entry_set_pathname(e, name.constData());
        archive_entry_set_size(e, data.size());
        archive_entry_set_filetype(e, AE_IFREG);
        archive_entry_set_perm(e, 0644);
        archive_write_header(a, e);
        archive_write_data(a, data.constData(), size_t(data.size()));
        archive_entry_free(e);
    };
    add("emuji-saves.json", manifest);
    for (const auto &[name, data] : entries)
        add(name, data);
    archive_write_free(a);
}

int main(int argc, char **argv)
{
#ifndef _WIN32
    static const QTemporaryDir home;
    qputenv("XDG_DATA_HOME", QFile::encodeName(home.path() + QStringLiteral("/data")));
    qputenv("XDG_CACHE_HOME", QFile::encodeName(home.path() + QStringLiteral("/cache")));
    qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nowhere");
#endif
    QCoreApplication app(argc, argv);
    isolateData();
    qunsetenv("EMUJI_DATA_DIR");
    app.setOrganizationName(QStringLiteral("emuji-test"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    static const QTemporaryDir settings;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    const QTemporaryDir tmp;
    const QString one = tmp.path() + QStringLiteral("/One"), two = tmp.path() + QStringLiteral("/Two");
    const QString zip = tmp.filePath(QStringLiteral("perché – export.zip"));
    QString error;

    // --- a computer with saves of every kind -----------------------------------
    Paths::configure(one, {});
    know(kFp, QStringLiteral("gb"), QStringLiteral("Pokémon Gialla"));
    know(kFp2, QStringLiteral("psx"), QStringLiteral("Saga"));
    put(one + QStringLiteral("/gb/Pokémon Gialla.srm"), "yellow", 100);
    put(one + QStringLiteral("/gb/States/Pokémon Gialla/auto.state"), QByteArray(200000, 'q'), 100);
    put(one + QStringLiteral("/gb/Covers/Pokémon Gialla.png"), "png", 100);
    put(one + QStringLiteral("/psx/Saga.srm"), "card", 50);
    put(one + QStringLiteral("/psx/Saga_1.mcd"), "card one", 50);
    put(one + QStringLiteral("/nes/Orphan.srm"), "nobody's");
    const QString vita = QStringLiteral("/psvita/vita3k/ux0/user/00/savedata/PCSF00001");
    put(one + vita + QStringLiteral("/sub/data.bin"), "vita save");
    put(one + QStringLiteral("/psvita/vita3k/ux0/app/PCSF00001/eboot.bin"), "the game");
    put(one + QStringLiteral("/psvita/vita3k/vs0/firmware"), "firmware");
    put(one + QStringLiteral("/ps3/rpcs3/dev_hdd0/home/00000001/savedata/BLES1/PARAM.SFO"), "ps3 save");
    put(one + QStringLiteral("/ps3/rpcs3/dev_flash/x"), "firmware");
    put(one + QStringLiteral("/3ds/Azahar/sdmc/Nintendo 3DS/000/111/title/00040000/0011c500/data/00000001/main"), "alpha");
    put(one + QStringLiteral("/3ds/Azahar/nand/x"), "nand");
    put(one + QStringLiteral("/gc/User/GC/EUR/Card A/01-GZLP-x.gci"), "zelda");
    put(one + QStringLiteral("/gc/User/Config/Dolphin.ini"), "settings");
    put(one + QStringLiteral("/wii/User/Wii/title/00010000/52535045/data/save.bin"), "wii");
    put(one + QStringLiteral("/psp/PSP/SAVEDATA/ULES1/DATA.BIN"), "psp");
    names::write(names::File::Titles, {{QStringLiteral("gb/Pokémon Gialla"), QStringLiteral("La gialla")}});

    QList<sets::Set> all = sets::all();
    QStringList files;
    for (const sets::Set &s : all)
        for (const sets::File &f : s.files)
            files << f.path.mid(one.size() + 1);
    check(all.size() == 9 && files.size() == 12, "every save is found, once");
    check(files.filter(QStringLiteral("firmware")).isEmpty() && files.filter(QStringLiteral("eboot")).isEmpty()
              && files.filter(QStringLiteral("nand")).isEmpty() && files.filter(QStringLiteral("Config")).isEmpty()
              && files.filter(QStringLiteral("dev_flash")).isEmpty(),
          "no firmware, installed game or settings among them");
    check(sets::pack(all, zip, &error), "exported");
    const auto inside = sets::list(zip, &error);
    check(inside && inside->size() == all.size(), "and read back");

    // --- on another computer, where the game has another name -------------------
    Paths::configure(two, {});
    know(kFp, QStringLiteral("gb"), QStringLiteral("Yellow (Italy)"));
    check(sets::restore(zip, *inside, &error), "imported");
    if (!error.isEmpty())
        std::printf("     (%s)\n", qPrintable(error));
    check(get(two + QStringLiteral("/gb/Yellow (Italy).srm")) == "yellow" && get(two + QStringLiteral("/gb/States/Yellow (Italy)/auto.state")).size() == 200000
              && get(two + QStringLiteral("/gb/Covers/Yellow (Italy).png")) == "png" && !QFileInfo::exists(two + QStringLiteral("/gb/Pokémon Gialla.srm")),
          "a game known by another name gets its saves at that name");
    check(names::read(names::File::Titles).value(QStringLiteral("gb/Yellow (Italy)")).toString() == u"La gialla", "and the title its user gave it");
    check(get(two + QStringLiteral("/psx/Saga_1.mcd")) == "card one" && GameIndex(two).owner(QStringLiteral("psx"), QStringLiteral("Saga")) == kFp2,
          "a game that isn't here yet: its saves wait for it");
    check(get(two + vita + QStringLiteral("/sub/data.bin")) == "vita save" && get(two + QStringLiteral("/gc/User/GC/EUR/Card A/01-GZLP-x.gci")) == "zelda",
          "the consoles' storages");
    check(QFileInfo(two + QStringLiteral("/gb/Yellow (Italy).srm")).lastModified().secsTo(QDateTime::currentDateTime()) > 90, "with their dates");
    check(!QFileInfo::exists(two + QStringLiteral("/.incoming")), "nothing left behind");
    bool same = true;
    for (const sets::Set &s : *inside)
        same = same && sets::meet(s).meeting == sets::Meeting::Same;
    check(same, "imported again: everything is here already");

    // --- what is replaced is kept --------------------------------------------------
    put(two + QStringLiteral("/gb/Yellow (Italy).srm"), "later");
    put(two + QStringLiteral("/gb/States/Yellow (Italy)/slot1.state"), "new quick save");
    const sets::Set yellow = inside->at(0).systemId == u"gb" ? inside->at(0) : *std::find_if(inside->cbegin(), inside->cend(), [](const auto &s) { return s.systemId == u"gb"; });
    check(sets::meet(yellow).meeting == sets::Meeting::Different, "played since: different");
    check(sets::restore(zip, {yellow}, &error) && get(two + QStringLiteral("/gb/Yellow (Italy).srm")) == "yellow"
              && !QFileInfo::exists(two + QStringLiteral("/gb/States/Yellow (Italy)/slot1.state")),
          "replaced whole, not mixed");
    auto old = sets::versions(QStringLiteral("gb"), QStringLiteral("Yellow (Italy)"), kFp);
    check(old.size() == 1 && sets::restore(at(old, 0).file, {at(old, 0).set}, &error) && get(two + QStringLiteral("/gb/Yellow (Italy).srm")) == "later"
              && get(two + QStringLiteral("/gb/States/Yellow (Italy)/slot1.state")) == "new quick save",
          "and back to what there was");
    for (int i = 0; i < 14; ++i) {
        put(two + QStringLiteral("/gb/Yellow (Italy).srm"), "play " + QByteArray::number(i));
        sets::keepVersion(sets::ofGame(QStringLiteral("gb"), QStringLiteral("Yellow (Italy)"), kFp));
        sets::keepVersion(sets::ofGame(QStringLiteral("gb"), QStringLiteral("Yellow (Italy)"), kFp));
    }
    old = sets::versions(QStringLiteral("gb"), QStringLiteral("Yellow (Italy)"), kFp);
    check(old.size() == 10 && at(old, 0).set.files.size() == 4, "ten previous versions, no two the same");
    {
        const QString first = at(old, int(old.size()) - 1).file;
        const sets::Set s = at(old, int(old.size()) - 1).set;
        check(sets::restore(first, {s}, &error) && get(two + QStringLiteral("/gb/Yellow (Italy).srm")) == "play 4", "the oldest one too");
    }

    // --- cut short -------------------------------------------------------------------
    const QString dir = two + QStringLiteral("/.incoming/abc");
    put(dir + QStringLiteral("/1"), "second half");
    put(two + QStringLiteral("/nes/Cut.srm"), "first half");
    put(two + QStringLiteral("/nes/Cut.old"), "goes");
    put(dir + QStringLiteral("/plan.json"), R"({"files":{"0":"nes/Cut.srm","1":"nes/Cut.rtc"},"remove":["nes/Cut.old"]})");
    put(two + QStringLiteral("/.incoming/def/0"), "never complete");
    check(sets::finishPending() && get(two + QStringLiteral("/nes/Cut.srm")) == "first half" && get(two + QStringLiteral("/nes/Cut.rtc")) == "second half"
              && !QFileInfo::exists(two + QStringLiteral("/nes/Cut.old")) && !QFileInfo::exists(two + QStringLiteral("/.incoming")),
          "a replacement cut short is completed; one never begun, forgotten");

    // --- archives that aren't what they say --------------------------------------------
    QByteArray whole = get(zip);
    const QString broken = tmp.filePath(QStringLiteral("broken.zip"));
    put(two + QStringLiteral("/gb/Yellow (Italy).srm"), "mine");
    put(broken, whole.left(whole.size() / 3));
    const auto part = sets::list(broken, &error);
    check(!part || !sets::restore(broken, *part, &error), "half an archive is refused");
    int accepted = 0;
    for (int i = 0; i < whole.size(); i += qMax<qsizetype>(1, whole.size() / 150)) {
        QByteArray b = whole;
        b[i] = char(b[i] ^ 0x55);
        put(broken, b);
        if (const auto l = sets::list(broken, &error); l && sets::restore(broken, {yellow}, &error)) {
            accepted += get(two + QStringLiteral("/gb/Yellow (Italy).srm")) != "yellow";
            put(two + QStringLiteral("/gb/Yellow (Italy).srm"), "mine");
        } else {
            accepted += get(two + QStringLiteral("/gb/Yellow (Italy).srm")) != "mine";
        }
    }
    check(accepted == 0, "damaged anywhere: the right content, or nothing changes");
    const QByteArray x = QCryptographicHash::hash("x", QCryptographicHash::Sha1).toHex();
    auto manifest = [&x](const QByteArray &system, const QByteArray &key, const QByteArray &name, const QByteArray &as) {
        return R"({"version":1,"sets":[{"system":")" + system + R"(","key":")" + key + R"(","name":")" + name + R"(","files":[{"path":"p","as":")" + as
               + R"(","size":1,"sha1":")" + x + R"("}]}]})";
    };
    const QByteArray game = "game:" + kFp.toLatin1();
    int through = 0;
    for (const QByteArray &m : {manifest("gb", game, "../../evil", "save.srm"), manifest("gb", game, "ok", "save.srm/../../../evil"),
                                manifest("gb", game, "ok", "state/../evil"), manifest("gb", game, "ok", "save.game"), manifest("gb", game, "ok", "../evil"),
                                manifest("gb", "game:../x", "ok", "save.srm"), manifest("../gb", game, "ok", "save.srm") + " ",
                                manifest("psvita", "console:vita3k/vs0", "vs0", "vita3k/vs0/x"),
                                manifest("psvita", "console:vita3k/ux0/user/00/savedata/A", "A", "vita3k/ux0/app/x"),
                                manifest("psvita", "console:vita3k/ux0/user/00/savedata/..", "A", "vita3k/ux0/user/00/savedata/../x"),
                                manifest("gb", "console:PSP/SAVEDATA/A", "A", "PSP/SAVEDATA/A/x"), manifest("gb", game, "ok", "state/C:evil"),
                                QByteArray(R"({"version":2,"sets":[]})"), QByteArray("{}"), QByteArray()}) {
        forge(broken, m, {{"p", "x"}});
        const auto l = sets::list(broken, &error);
        through += l && !l->isEmpty();
    }
    check(through == 0, "nothing goes where saves don't belong");

    // --- two computers and a server ----------------------------------------------------
    QDir(one).removeRecursively();
    QDir(two).removeRecursively();
    Server server;
    server.listen(QHostAddress::LocalHost);
    const QUrl url(QStringLiteral("http://127.0.0.1:%1/dav/Emuji").arg(server.serverPort()));
    auto sync = [&](const QString &where, sync::Choice choice = sync::Choice::Ask, bool game = false, const QString &password = QStringLiteral("secret")) {
        Paths::configure(where, {});
        WebDav dav(url, QStringLiteral("anna"), password);
        dav.setDeadline(4000);
        sync::Memory memory(where);
        sync::Scope scope;
        if (game)
            scope = {QStringLiteral("gb"), QStringLiteral("A"), kFp, choice};
        const auto o = sync::run(dav, memory, scope, nullptr);
        if (!o.problems.isEmpty())
            std::printf("     (%s)\n", qPrintable(o.problems.join(QStringLiteral("; "))));
        return o;
    };
    const QString a1 = one + QStringLiteral("/gb/A.srm"), a2 = two + QStringLiteral("/gb/B.srm");
    Paths::configure(one, {});
    know(kFp, QStringLiteral("gb"), QStringLiteral("A"));
    put(a1, "first");
    put(one + QStringLiteral("/psp/PSP/SAVEDATA/ULES1/DATA.BIN"), "psp");
    auto o = sync(one);
    check(o.ok() && o.sent == 2 && server.files.size() == 2, "the first computer sends its saves");
    o = sync(one);
    check(o.ok() && o.sent == 0 && o.received == 0 && server.gets == 0, "again: nothing to do");

    Paths::configure(two, {});
    know(kFp, QStringLiteral("gb"), QStringLiteral("B"));
    o = sync(two);
    check(o.ok() && o.received == 2 && get(a2) == "first" && get(two + QStringLiteral("/psp/PSP/SAVEDATA/ULES1/DATA.BIN")) == "psp", "the second receives them, at its own name");
    put(a2, "second");
    o = sync(two);
    check(o.sent == 1 && sync(one).received == 1 && get(a1) == "second", "played there, it goes on here");
    for (const QString &name : server.files.keys())
        server.marks[name] = ++server.mark;
    o = sync(one);
    check(o.ok() && o.sent + o.received == 0 && o.conflicts.isEmpty(), "the server changes its marks, not the files: nothing to do");

    put(a1, "here", 10);
    put(a2, "there");
    sync(two);
    o = sync(one);
    check(o.conflicts.size() == 1 && get(a1) == "here" && !at(o.conflicts, 0).there.computer.isEmpty(), "played on both: asked, nothing touched");
    o = sync(one, sync::Choice::There, true);
    Paths::configure(one, {});
    old = sets::versions(QStringLiteral("gb"), QStringLiteral("A"), kFp);
    check(get(a1) == "there" && !old.isEmpty() && at(old, 0).set.size() == 4, "the other's are taken, those of here kept");
    put(a1, "here again");
    put(a2, "there again");
    sync(two);
    o = sync(one, sync::Choice::Here, true);
    old = sets::versions(QStringLiteral("gb"), QStringLiteral("A"), kFp);
    check(get(a1) == "here again" && o.sent == 1 && at(old, 0).set.size() == 11 && sync(two).received == 1 && get(a2) == "here again",
          "or those of here are sent, the other's kept");

    // --- a server, a network, a disk that fail --------------------------------------------
    auto untouched = [&](const char *what) {
        check(get(a1) == "mine now", what);
    };
    put(a1, "mine now");
    server.mood = Server::Mute;
    o = sync(one);
    check(o.error == WebDav::Error::Offline, "a server that doesn't answer: not forever");
    server.mood = Server::Redirect;
    check(sync(one).error == WebDav::Error::Moved, "redirects aren't followed");
    server.mood = Server::Html;
    check(sync(one).error == WebDav::Error::NotDav, "a web page isn't a WebDAV folder");
    server.mood = Server::Down;
    o = sync(one);
    check(o.error == WebDav::Error::Other && o.code == 503, "a server with a trouble: said with its number, not as a wrong address");
    server.mood = Server::NoFiles;
    {
        const auto was = std::exchange(server.files, {}); // (what is there already is fine)
        o = sync(one);
        server.files = was;
    }
    check(o.notSent > 0 && o.notReceived == 0 && o.code == 400, "a server that takes no file: known as such");
    o = sync(one); // (the console's storage is there already, and the same)
    check(o.notSent == 1 && o.code == 400, "also when other saves are there already");
    {
        const QString empty = tmp.path() + QStringLiteral("/Empty");
        Paths::configure(empty, {});
        know(kFp, QStringLiteral("gb"), QStringLiteral("A"));
        server.mood = Server::NoGet;
        o = sync(empty);
        check(o.ok() && o.notSent == 0 && o.notReceived > 0 && o.code == 503, "a server that gives no file: not taken for one that takes none");
    }
    server.mood = Server::Fine;
    check(sync(one, sync::Choice::Ask, false, QStringLiteral("wrong")).error == WebDav::Error::Refused, "a wrong password is said");
    server.mood = Server::FullDisk;
    check(sync(one).error == WebDav::Error::Full, "no space on the server");
    server.mood = Server::CutPut;
    const auto before = server.files;
    o = sync(one);
    server.mood = Server::Fine;
    check(!o.problems.isEmpty() && server.files == before, "sent halfway: what was there stays, and nothing is left behind");
    untouched("through all this the saves of here are as they were");
    const QString set = sync::setName(QStringLiteral("gb"), QStringLiteral("game:") + kFp);
    auto onServer = [&] {
        QStringList names;
        for (const QString &name : server.files.keys())
            if (name.startsWith(set))
                names << name;
        return names;
    };
    check(onServer().size() == 1, "one file for the game on the server, however many times it was played");
    sync(one);
    const QString file = onServer().value(0);
    // Another computer has gone on, and its file is damaged.
    sync(two, sync::Choice::There, true);
    put(a2, "theirs");
    sync(two);
    const QString theirs = onServer().value(0);
    check(theirs != file && onServer().size() == 1, "(the other has gone on)");
    const QByteArray good = server.files[theirs];
    server.touch(theirs, good.left(good.size() / 2));
    o = sync(one);
    untouched("a damaged file on the server isn't taken");
    check(!o.problems.isEmpty(), "and it is said");
    check(server.files.contains(theirs), "nor removed");
    server.touch(theirs, good);
    server.etags = false;
    o = sync(one, sync::Choice::Here, true);
    check(o.ok() && sync(one).sent == 0 && sync(two).received == 1 && get(a2) == "mine now", "a server without ETags");
    server.etags = true;
    sync(one);
    sync(two);
    put(a1, "one last");
    put(a2, "two last");
    o = sync(two);
    for (const QString &name : onServer())
        server.files.remove(name);
    o = sync(one);
    check(o.sent == 1 && onServer().size() == 1, "deleted from the server: sent again");

    // --- at the very same moment ---------------------------------------------------------
    sync(two, sync::Choice::Ask);
    Paths::configure(two, {});
    put(a2, "one last");
    sync(two);
    sync(one);
    check(get(a1) == get(a2) && onServer().size() == 1, "(both start from the same saves)");
    put(a1, "NEW-A");
    put(a2, "NEW-B");
    bool sentA = false;
    server.beforeMove = [&] { // B has looked at the server and is about to write: A does, whole
        const sync::Outcome a = sync(one);
        sentA = a.ok() && a.sent == 1;
        Paths::configure(two, {});
    };
    o = sync(two);
    check(sentA && o.sent == 1 && onServer().size() == 2, "two computers send together: both files are there");
    check(o.conflicts.size() == 1 && get(a2) == "NEW-B", "and it is seen at once, not taken for done");
    o = sync(one);
    check(o.conflicts.size() == 1 && o.sent + o.received == 0 && get(a1) == "NEW-A", "by the other too, that loses nothing");
    o = sync(one, sync::Choice::Here, true);
    check(o.conflicts.isEmpty() && onServer().size() == 1 && sync(two).received == 1 && get(a2) == "NEW-A", "an answer on one is enough for both");
    Paths::configure(two, {});
    bool kept = false;
    for (const auto &v : sets::versions(QStringLiteral("gb"), QStringLiteral("B"), kFp)) {
        const auto s = sets::list(v.file, &error);
        kept = kept || (s && s->first().size() == 5 && s->first().hash != sets::ofGame(QStringLiteral("gb"), QStringLiteral("B"), kFp).hash);
    }
    check(kept, "and what gave way is among the previous versions");
    // Opposite answers at the same moment: whatever remains, both end the same.
    put(a1, "X-1");
    put(a2, "X-2");
    server.beforeMove = [&] {
        sync(one);
        Paths::configure(two, {});
    };
    sync(two);
    server.beforeMove = nullptr;
    sync(one, sync::Choice::Here, true);
    sync(two, sync::Choice::Here, true);
    for (int i = 0; i < 3; ++i) {
        sync(one);
        sync(two);
    }
    check(get(a1) == get(a2) && onServer().size() == 1 && sync(one).conflicts.isEmpty(), "opposite answers: they still end up the same");
    // Back to an earlier version: the contents go round in a circle.
    for (const char *content : {"P", "Q", "P", "Q", "P"}) {
        put(a1, content);
        sync(one);
        sync(two);
    }
    check(get(a2) == "P" && onServer().size() == 1, "back and forth between two contents");
    check(!WebDav::acceptable(QUrl(QStringLiteral("http://example.org/dav"))) && WebDav::acceptable(QUrl(QStringLiteral("https://example.org/dav")))
              && WebDav::acceptable(QUrl(QStringLiteral("http://192.168.1.5:5005/"))) && !WebDav::acceptable(QUrl(QStringLiteral("http://192.168.1.5.example.org/")))
              && !WebDav::acceptable(QUrl(QStringLiteral("ftp://192.168.1.5/"))),
          "a password never travels in clear outside the house");

    for (const char *ending : {".0123abcd.part", ".0123abcd.upload"}) {
    const QString sent = onServer().value(0) + QLatin1String(ending);
    server.touch(sent, "half");
    sync(one);
    check(server.files.contains(sent), "something being sent isn't touched");
    {
        sync::Memory memory(one);
        memory.set(sent, QStringLiteral("4 ") + QString::number(QDateTime::currentSecsSinceEpoch() - 90000));
    }
    sync(one);
    check(!server.files.contains(sent), "left there for a day, it is removed");
    }

    // --- as the interface asks for it ----------------------------------------------------------
    {
        const QString three = tmp.path() + QStringLiteral("/Three");
        Paths::configure(three, {});
        const QString srm = three + QStringLiteral("/gb/G.srm");
        know(kFp, QStringLiteral("gb"), QStringLiteral("G"));
        put(srm, "exported", 100);
        const QString out = tmp.filePath(QStringLiteral("k.zip"));
        SaveKeeper keeper;
        auto until = [](const std::function<bool()> &done) {
            QElapsedTimer t;
            t.start();
            while (!done() && t.elapsed() < 20000)
                QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 20);
            return done();
        };
        auto idle = [&] { return until([&] { return !keeper.busy() && !keeper.working(); }); };
        keeper.exportTo(QUrl::fromLocalFile(out));
        check(idle() && QFileInfo::exists(out), "exported from the settings");
        put(srm, "played since");
        int fresh = -1;
        QStringList different;
        QObject::connect(&keeper, &SaveKeeper::inspected, [&](bool, const QString &, int f, int, const QStringList &d) { fresh = f, different = d; });
        keeper.inspect(QUrl::fromLocalFile(out));
        idle();
        check(fresh == 0 && different == QStringList{QStringLiteral("G")}, "an import says what is different");
        keeper.importInspected(QStringLiteral("newest"));
        idle();
        check(get(srm) == "played since", "the newest: those of here stay");
        keeper.importInspected(QStringLiteral("theirs"));
        idle();
        check(get(srm) == "exported", "or those of the file");
        auto list = keeper.versions(QStringLiteral("gb"), QStringLiteral("G"), {});
        check(list.size() == 1, "and what was here is among the previous ones");
        keeper.goBack(list.value(0).toMap().value(QStringLiteral("file")).toString());
        idle();
        check(get(srm) == "played since", "to go back to");
        // A game of a console with a storage: only what it wrote is its own.
        const QString storage = three + QStringLiteral("/psp/PSP/SAVEDATA/");
        put(storage + QStringLiteral("OLD/D.BIN"), "another game", 1000);
        keeper.hold();
        check(!keeper.working(), "a game starts: nobody else touches the saves");
        put(storage + QStringLiteral("NEW/D.BIN"), "this game");
        keeper.exportTo(QUrl::fromLocalFile(tmp.filePath(QStringLiteral("no.zip"))));
        keeper.gameEnded(QStringLiteral("psp"), QStringLiteral("P"), false);
        idle();
        list = keeper.versions(QStringLiteral("psp"), QStringLiteral("P"), {});
        check(list.size() == 1 && list.first().toMap().value(QStringLiteral("name")).toString() == u"NEW", "a console's storage: the version of what this game wrote");
        check(!QFileInfo::exists(tmp.filePath(QStringLiteral("no.zip"))), "no export under a running game");

        bool ok = false;
        QString said = QStringLiteral("nothing");
        QObject::connect(&keeper, &SaveKeeper::connected, [&](bool o, const QString &why) { ok = o, said = why; });
        const QString address = QStringLiteral("http://127.0.0.1:%1/dav/Emuji").arg(server.serverPort());
        keeper.connectTo(address, QStringLiteral("anna"), QStringLiteral("wrong"));
        until([&] { return said != u"nothing"; });
        check(!ok && !said.isEmpty() && !keeper.syncOn(), "a wrong password: said, and nothing is kept");
        said = QStringLiteral("nothing");
#ifdef __linux__ // (Windows and macOS always have a store)
        keeper.connectTo(address, QStringLiteral("anna"), QStringLiteral("secret"));
        until([&] { return said != u"nothing"; });
        check(!ok && !keeper.syncOn() && keeper.noStore() && secret::load(QStringLiteral("anna ") + address).isEmpty(), "no password store: nothing in a file before it is said");
        said = QStringLiteral("nothing");
#endif
        keeper.connectTo(address, QStringLiteral("anna"), QStringLiteral("secret"));
        until([&] { return said != u"nothing"; });
        idle();
        check(ok && keeper.syncOn() && !keeper.syncStatus().isEmpty(), "connected, and in sync at once");
        QString notice;
        QObject::connect(&keeper, &SaveKeeper::notice, [&](const QString &text) { notice = text; });
        auto syncs = [&](auto mood) {
            notice.clear();
            server.mood = mood;
            keeper.syncNow();
            idle();
            until([&] { return !keeper.syncing(); });
        };
        server.files.clear(); // (the game there was another history)
        syncs(Server::Fine);
        put(srm, "a new game", -5);
        syncs(Server::NoFiles);
        check(notice.contains(u"on this computer, but") && notice.contains(u"400") && keeper.syncStatus() == notice, "not sent: said, with where they are");
        syncs(Server::Fine);
        check(notice.isEmpty() && !keeper.syncStatus().contains(u"400"), "then sent, and nothing more is said");
        QFile::remove(srm); // as on a new computer
        syncs(Server::NoGet);
        check(notice.contains(u"could not be taken") && notice.contains(u"503") && !notice.contains(u"are on this computer"), "not received: never said to be here");
        syncs(Server::Fine);
        check(get(srm) == "a new game", "then received");
        QString ready;
        QObject::connect(&keeper, &SaveKeeper::ready, [&](const QString &c) { ready = c; });
        server.mood = Server::Mute;
        QElapsedTimer t;
        t.start();
        keeper.beforeGame(QStringLiteral("gb"), QStringLiteral("G"), {}, QStringLiteral("go"));
        until([&] { return !ready.isEmpty(); });
        check(ready == u"go" && t.elapsed() < 15000, "a server that doesn't answer never stops a game");
        server.mood = Server::Fine;
        // Another game while one is running.
        int answers = 0;
        QObject::connect(&keeper, &SaveKeeper::conflict, [&] { keeper.resolve(QStringLiteral("here")); });
        QObject::connect(&keeper, &SaveKeeper::ready, [&] { ++answers; });
        ready.clear();
        keeper.hold();
        t.start();
        keeper.beforeGame(QStringLiteral("gb"), QStringLiteral("G"), {}, QStringLiteral("under"));
        check(ready == u"under" && t.elapsed() < 1000, "asked under a running game: no wait without end");
        ready.clear();
        keeper.gameEnded(QStringLiteral("gb"), QStringLiteral("G"), false);
        keeper.beforeGame(QStringLiteral("gb"), QStringLiteral("G"), {}, QStringLiteral("next"));
        until([&] { return !ready.isEmpty(); });
        check(ready == u"next" && t.elapsed() < 5000, "from one game to the next: its saves first, soon");
        idle();
        check(answers == 2, "one answer for each");
        server.mood = Server::Fine;
        keeper.disconnectSync();
        idle();
        check(!keeper.syncOn() && secret::load(QStringLiteral("anna ") + address).isEmpty(), "disconnected: the password is forgotten");
    }
    check(background::waitAll(3000), "every thread has ended");

    // --- the password ------------------------------------------------------------------------
    const auto where = secret::save(QStringLiteral("emuji-test"), QStringLiteral("pässword"), true);
    secret::Where from = secret::Where::None;
    check(where != secret::Where::None && secret::load(QStringLiteral("emuji-test"), &from) == QStringLiteral("pässword") && from == where, "the password is kept");
#ifdef __linux__ // (Windows and macOS always have a store)
    QDirIterator it(home.path() + QStringLiteral("/data"), {}, QDir::Files, QDirIterator::Subdirectories);
    bool closed = false;
    while (it.hasNext())
        if (it.next().contains(QStringLiteral("/secrets/")))
            closed = !(it.fileInfo().permissions() & (QFile::ReadGroup | QFile::ReadOther | QFile::WriteGroup | QFile::WriteOther));
    check(closed, "with no password store, in a file closed to the others");
#endif
    secret::forget(QStringLiteral("emuji-test"));
    check(secret::load(QStringLiteral("emuji-test")).isEmpty(), "and forgotten");

    std::printf(bad ? "%d FAILED\n" : "all good\n", bad);
    return bad != 0;
}
