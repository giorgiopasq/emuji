// SPDX-License-Identifier: GPL-3.0-or-later
// The sync against a real server: two installations, one after the other, as
// their users would. The server in save_sets_test does what we expect of one;
// this finds out what a real one does (Nextcloud refuses names ending in
// ".part"). By hand, or by robustness.yml:
//   EMUJI_DAV_URL=https://… EMUJI_DAV_USER=… EMUJI_DAV_PASSWORD=… webdav_live_test
// The folder at the address is made by it, and emptied at the end. One that
// has files already is somebody's: refused, and nothing is touched there.
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QTemporaryDir>

#include <cstdio>

#include "core/SystemCatalog.h"
#include "isolate.h"
#include "library/GameIdentity.h"
#include "saves/SaveSets.h"
#include "saves/SyncEngine.h"

using namespace emuji;

static int bad = 0;
static void check(bool ok, const char *what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    std::fflush(stdout);
    bad += !ok;
}

static void put(const QString &path, const QByteArray &data, qint64 age = 0)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size())
        std::printf("can't write %s\n", qPrintable(path));
    f.flush();
    f.setFileTime(QDateTime::currentDateTime().addSecs(-age), QFileDevice::FileModificationTime);
}
static QByteArray get(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("(none)");
}

int main(int argc, char **argv)
{
    static const QTemporaryDir home;
    qputenv("XDG_DATA_HOME", QFile::encodeName(home.path() + QStringLiteral("/data")));
    qputenv("XDG_CACHE_HOME", QFile::encodeName(home.path() + QStringLiteral("/cache")));
    QCoreApplication app(argc, argv);
    isolateData();
    const QUrl url(qEnvironmentVariable("EMUJI_DAV_URL"));
    const QString user = qEnvironmentVariable("EMUJI_DAV_USER");
    if (url.isEmpty()) {
        std::printf("No EMUJI_DAV_URL\n");
        return 2;
    }
    const QString one = home.filePath(QStringLiteral("One")), two = home.filePath(QStringLiteral("Two"));
    const QString kA(40, u'a'), kB(40, u'b');
    auto dav = [&](const QString &password) {
        auto d = std::make_unique<WebDav>(url, user, password);
        d->setDeadline(120000);
        return d;
    };
    const QString password = qEnvironmentVariable("EMUJI_DAV_PASSWORD");
    auto sync = [&](const QString &where, sync::Choice choice = sync::Choice::Ask, bool game = false) {
        Paths::configure(where, {});
        const auto d = dav(password);
        sync::Memory memory(where);
        sync::Scope scope;
        if (game)
            scope = {QStringLiteral("gb"), QStringLiteral("A"), kA, choice};
        const auto o = sync::run(*d, memory, scope, nullptr);
        std::printf("     sent %d, received %d, error %d %s %s\n", o.sent, o.received, int(o.error), qPrintable(o.detail), qPrintable(o.problems.join(QStringLiteral("; "))));
        return o;
    };
    auto know = [&](const QString &where) {
        Paths::configure(where, {});
        GameIndex index(Paths::dataRoot());
        index.claim(kA, QStringLiteral("gb"), QStringLiteral("A"));
        index.claim(kB, QStringLiteral("psx"), QStringLiteral("Città è"));
        index.save();
    };
    const QString a1 = one + QStringLiteral("/gb/A.srm"), a2 = two + QStringLiteral("/gb/A.srm");
    const QString state = QStringLiteral("/psx/States/Città è/auto.state");
    // As big as the saved states of the later consoles, and it doesn't pack.
    QByteArray large(40 << 20, Qt::Uninitialized);
    QRandomGenerator::securelySeeded().fillRange(reinterpret_cast<quint32 *>(large.data()), large.size() / 4);

    {
        QHash<QString, WebDav::Entry> theirs;
        const auto d = dav(password);
        const bool listed = d->list(&theirs, false);
        // Only an empty folder, or none: not knowing isn't enough.
        if (listed ? !theirs.isEmpty() : !d->detail().endsWith(u"404")) {
            std::printf("%s at %s: give a folder that isn't there\n", listed ? "There are files" : "No telling what is", qPrintable(url.toDisplayString()));
            return 2;
        }
    }

    know(one);
    put(a1, "first");
    put(one + QStringLiteral("/psx/Città è.srm"), "card");
    put(one + state, large);
    auto o = sync(one);
    check(o.ok() && o.sent == 2 && o.problems.isEmpty(), "connected, the folder made, the saves sent");
    QHash<QString, WebDav::Entry> ours;
    dav(password)->list(&ours, false);
    check(ours.size() == 2, "two files, and nothing else");
    o = sync(one);
    check(o.ok() && o.sent + o.received == 0 && o.problems.isEmpty(), "again: nothing to do");
    know(two);
    o = sync(two);
    check(o.received == 2 && get(a2) == "first" && get(two + state) == large, "a second installation receives them, whole");
    put(a2, "second");
    check(sync(two).sent == 1 && sync(one).received == 1 && get(a1) == "second", "played there, it goes on here");
    put(a1, "here", 10);
    put(a2, "there");
    sync(two);
    o = sync(one);
    check(o.conflicts.size() == 1 && get(a1) == "here", "played on both: asked, nothing touched");
    o = sync(one, sync::Choice::Here, true);
    check(o.ok() && o.problems.isEmpty() && sync(two).received == 1 && get(a2) == "here", "the choice reaches the other");

    QHash<QString, WebDav::Entry> files;
    const auto d = dav(password);
    check(d->list(&files, false) && files.size() == 2, "one file for each game, nothing left behind");
    const auto wrong = dav(password + u'x');
    QHash<QString, WebDav::Entry> none;
    check(!wrong->list(&none, false) && wrong->error() == WebDav::Error::Refused, "a wrong password is said");
    // Only the two games of the start: "<system>-game-<key>.", then a number that
    // grows with every save.
    for (auto it = files.cbegin(); it != files.cend(); ++it)
        for (auto o = ours.cbegin(); o != ours.cend(); ++o)
            if (ours.size() == 2 && it.key().section(u'.', 0, 0) == o.key().section(u'.', 0, 0))
                d->remove(it.key());
    check(d->list(&files, false) && files.isEmpty(), "emptied");

    std::printf(bad ? "%d FAILED\n" : "all good\n", bad);
    return bad != 0;
}
