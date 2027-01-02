// SPDX-License-Identifier: GPL-3.0-or-later
// The library, from the folder to the saves: every game its own saves, a
// moved game found by its content, names looked at to the end even when scans
// overlap, and nothing removed that isn't the game's. Waits for the library to
// say it is done, never for a time.
#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <cstdio>
#ifndef _WIN32
#include <unistd.h>
#endif
#include <functional>
#include <memory>

#include "core/SystemCatalog.h"
#include "library/GameIdentity.h"
#include "library/LibraryModel.h"
#include "library/LibraryScanner.h"
#include "library/SaveStatesModel.h"

using namespace emuji;

static int bad = 0;
static void check(bool ok, const char *what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    std::fflush(stdout);
    bad += !ok;
}
static void write(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size())
        qFatal("cannot write %s", qPrintable(path));
}
static QByteArray read(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
static bool waitFor(const std::function<bool()> &done, int ms = 60000)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 20);
    return done();
}

// The smallest PlayStation 2 disc Emuji recognises.
static QByteArray ps2Disc(const QByteArray &content)
{
    constexpr int S = 2048;
    auto le = [](quint32 v) { return QByteArray() + char(v) + char(v >> 8) + char(v >> 16) + char(v >> 24); };
    auto be = [](quint32 v) { return QByteArray() + char(v >> 24) + char(v >> 16) + char(v >> 8) + char(v); };
    auto record = [&](const QByteArray &name, quint32 at, quint32 size) {
        QByteArray r(1, '\0'); // extended attributes
        r += le(at) + be(at) + le(size) + be(size) + QByteArray(7 + 3, '\0') + QByteArray("\1\0\0\1", 4) + char(name.size()) + name;
        if (r.size() % 2 == 0)
            r += '\0';
        return char(r.size() + 1) + r;
    };
    const QByteArray cnf = "BOOT2 = cdrom0:\\SLES_523.07;1\r\n";
    QByteArray pvd("\1CD001\1\0PLAYSTATION", 19);
    pvd = pvd.leftJustified(156, '\0') + record(QByteArray(1, '\0'), 19, S);
    return QByteArray(16 * S, '\0') + pvd.leftJustified(S, '\0') + QByteArray(2 * S, '\0')
           + record("SYSTEM.CNF;1", 20, quint32(cnf.size())).leftJustified(S, '\0') + cnf.leftJustified(S, '\0') + content;
}

namespace {
struct Library {
    LibraryModel model;
    QString games;
    int identified = 0;
    explicit Library(const QString &folder) : games(folder)
    {
        model.setCoverFetching(false);
        QObject::connect(&model, &LibraryModel::identified, &model, [this] { ++identified; });
    }
    bool scan()
    {
        const int before = identified;
        model.rescan(games);
        return waitFor([&] { return identified > before; });
    }
    QString id(const QString &path) const
    {
        for (int i = 0; i < model.rowCount(); ++i)
            if (model.data(model.index(i), LibraryModel::PathRole).toString() == games + u'/' + path)
                return model.data(model.index(i), LibraryModel::GameIdRole).toString();
        return {};
    }
};
} // namespace

static void ids(const QString &dir)
{
    // Ten thousand games, names and folders repeated on purpose.
    QVector<LibraryEntry> all;
    const QStringList names{QStringLiteral("Game"), QStringLiteral("game"), QStringLiteral("disc1"), QStringLiteral("A - B"), QStringLiteral("B")};
    const QStringList folders{QStringLiteral("Pokemon"), QStringLiteral("pokemon"), QStringLiteral("A"), QStringLiteral("A - B"), QString(150, u'x')};
    for (int i = 0; all.size() < 10000; ++i) {
        LibraryEntry e;
        e.systemId = i % 2 ? QStringLiteral("gba") : QStringLiteral("psx");
        e.title = e.gameId = names[i % names.size()];
        QString where;
        for (int n = i / names.size(), depth = 0; depth < 6; ++depth, n /= 6)
            if (n % 6 < folders.size())
                where += folders[n % 6] + u'/';
        e.path = QStringLiteral("/games/") + where + e.title + (i % 3 ? QStringLiteral(".iso") : QStringLiteral(".cso"));
        all << e;
    }
    QSet<QString> paths;
    all.erase(std::remove_if(all.begin(), all.end(), [&](const LibraryEntry &e) {
                  const QString k = e.systemId + e.path;
                  const bool twice = paths.contains(k);
                  paths.insert(k);
                  return twice;
              }), all.end());
    auto again = all;
    makeIdsUnique(all, QStringLiteral("/games"));
    std::reverse(again.begin(), again.end());
    makeIdsUnique(again, QStringLiteral("/games"));
    std::reverse(again.begin(), again.end());
    QSet<QString> seen;
    bool fits = true, stable = true;
    for (int i = 0; i < all.size(); ++i) {
        seen.insert(all[i].systemId + u'/' + all[i].gameId.toLower());
        fits = fits && all[i].gameId.toUtf8().size() <= 180 && !all[i].gameId.contains(u'/');
        stable = stable && all[i].gameId == again[i].gameId;
    }
    std::printf("     (%d games)\n", int(all.size()));
    check(all.size() > 5000 && seen.size() == all.size(), "thousands of games of the same names: no two share their saves");
    check(fits && stable, "names that fit on a disk, the same whatever the order files are found in");

    // Through a scan, with two games that shared their saves until now.
    Library lib(dir + QStringLiteral("/Games"));
    write(lib.games + QStringLiteral("/GBA/Italia/Pokemon/Game.gba"), QByteArray(4096, 'i'));
    write(lib.games + QStringLiteral("/GBA/USA/Pokemon/Game.gba"), QByteArray(4096, 'u'));
    check(lib.scan(), "scanned");
    const QString it = lib.id(QStringLiteral("GBA/Italia/Pokemon/Game.gba")), us = lib.id(QStringLiteral("GBA/USA/Pokemon/Game.gba"));
    check(it == u"Italia - Pokemon - Game" && us == u"USA - Pokemon - Game", "same name, same folder name: the folder above tells them apart");
}

static void overlapping(const QString &dir)
{
    Library lib(dir + QStringLiteral("/Games"));
    const QString save = dir + QStringLiteral("/Saves/gba/");
    write(lib.games + QStringLiteral("/GBA/Old.gba"), QByteArray(8 << 20, 'o'));
    lib.scan();
    write(save + QStringLiteral("Old.srm"), "80 hours");
    QFile::rename(lib.games + QStringLiteral("/GBA/Old.gba"), lib.games + QStringLiteral("/GBA/New.gba"));
    // The second scan begins while the names of the first are being looked at,
    // and finds nothing new.
    int scans = 0;
    const auto c = QObject::connect(&lib.model, &LibraryModel::scanningChanged, &lib.model, [&] {
        if (!lib.model.scanning() && ++scans == 1)
            lib.model.rescan(lib.games);
    });
    lib.model.rescan(lib.games);
    waitFor([&] { return scans >= 2; });
    QObject::disconnect(c);
    // Asked to play at once: it has to wait for its saves.
    const QString now = lib.games + QStringLiteral("/GBA/New.gba");
    bool prepared = false;
    QByteArray atStart;
    QObject::connect(&lib.model, &LibraryModel::gamePrepared, &lib.model, [&](const QString &path) {
        prepared = path == now;
        atStart = read(save + QStringLiteral("New.srm"));
    });
    const bool ready = lib.model.gameReady(now);
    lib.model.prepareGame(now);
    check(waitFor([&] { return prepared; }) && atStart == "80 hours", "a scan that finds nothing new finishes the look the first had begun");
    check(!ready, "until then the renamed game says it isn't ready");
    check(lib.scan() && lib.model.gameReady(now), "and nothing is left to look at");

    // A new game among many doesn't wait for the others.
    write(lib.games + QStringLiteral("/GBA/Brand new.gba"), QByteArray(4096, 'b'));
    prepared = false;
    const QString fresh = lib.games + QStringLiteral("/GBA/Brand new.gba");
    QObject::connect(&lib.model, &LibraryModel::gamePrepared, &lib.model, [&](const QString &path) { prepared = path == fresh; });
    const auto p = QObject::connect(&lib.model, &LibraryModel::countChanged, &lib.model, [&] { lib.model.prepareGame(fresh); });
    lib.scan();
    check(waitFor([&] { return prepared; }, 5000), "a game just added can be played");
    QObject::disconnect(p);
}

// Another game at the name of one just renamed, played at once: it must not get
// the saves that are still there, nor write in them.
static void replaced(const QString &dir)
{
    const QString save = dir + QStringLiteral("/Saves/gba/");
    for (int when = 0; when < 4; ++when) {
        Library lib(dir + QStringLiteral("/Games%1").arg(when));
        const QString old = lib.games + QStringLiteral("/GBA/Old%1.gba").arg(when), now = lib.games + QStringLiteral("/GBA/New%1.gba").arg(when);
        const QString oldSave = save + QStringLiteral("Old%1.srm").arg(when), nowSave = save + QStringLiteral("New%1.srm").arg(when);
        write(old, QByteArray(8 << 20, char('a' + when)));
        lib.scan();
        write(oldSave, "80 hours");
        const bool before = lib.model.gameReady(old);
        QFile::rename(old, now);
        write(old, QByteArray((8 << 20) + 1, char('p' + when)));
        QByteArray atStart = "never started";
        QObject::connect(&lib.model, &LibraryModel::gamePrepared, &lib.model, [&](const QString &path) {
            if (path == old && atStart == "never started")
                atStart = read(oldSave);
        });
        bool ready = false;
        auto play = [&] {
            ready = lib.model.gameReady(old);
            lib.model.prepareGame(old);
        };
        // As soon as the list is there; while the scan runs; before any; with
        // this game's content already known.
        if (when == 0) {
            const auto c = QObject::connect(&lib.model, &LibraryModel::countChanged, &lib.model, play);
            lib.model.rescan(lib.games);
            waitFor([&] { return atStart != "never started"; });
            QObject::disconnect(c);
        } else {
            if (when == 1)
                lib.model.rescan(lib.games);
            if (when == 3)
                gameFingerprint(old);
            play();
            waitFor([&] { return atStart != "never started"; });
        }
        static const char *const what[] = {"the list just read", "during the scan", "before any scan", "its content already known"};
        std::printf("     (%s)\n", what[when]);
        check(before && !ready, "another game took the name of one renamed: not to be started at once");
        check(atStart.isEmpty() && read(nowSave) == "80 hours", "it starts with no saves, those there have followed their game");
        check(lib.model.gameReady(old), "and from then on at once");
    }
    // A name whose saves can't be moved away: said, and not started.
#ifndef _WIN32
    if (geteuid() != 0) {
        Library lib(dir + QStringLiteral("/GamesX"));
        const QString old = lib.games + QStringLiteral("/GBA/OldX.gba");
        write(old, QByteArray(4096, 'x'));
        lib.scan();
        write(save + QStringLiteral("OldX.srm"), "80 hours");
        QFile::rename(old, lib.games + QStringLiteral("/GBA/NewX.gba"));
        write(old, QByteArray(5000, 'y'));
        QFile::setPermissions(save, QFile::ReadOwner | QFile::ExeOwner);
        bool started = false, said = false;
        QObject::connect(&lib.model, &LibraryModel::gamePrepared, &lib.model, [&] { started = true; });
        QObject::connect(&lib.model, &LibraryModel::savesNotReady, &lib.model, [&] { said = true; });
        lib.model.prepareGame(old);
        waitFor([&] { return started || said; });
        QFile::setPermissions(save, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        check(said && !started, "saves that can't be moved: the game isn't started on them");
    }
#endif
}

// Two different games of the same name, size and date, as many collections
// have them; and an index that isn't there, or can't be used.
static void owners(const QString &dir)
{
    const QString save = dir + QStringLiteral("/Saves/gba/"), index = dir + QStringLiteral("/Saves/library.json");
    const QDateTime date = QDateTime::fromSecsSinceEpoch(851466720); // 24 December 1996, 23:32
    int n = 0;
    auto rom = [&](const QString &path, char c) { // (each set has games of its own)
        write(path, QByteArray(299999, c) + char(n));
        QFile f(path);
        if (f.open(QIODevice::ReadWrite))
            f.setFileTime(date, QFileDevice::FileModificationTime);
    };
    struct Answer {
        bool atOnce = false, started = false, refused = false;
        QString why;
    };
    // As the window does.
    auto play = [](Library &lib, const QString &path) {
        Answer a;
        a.atOnce = lib.model.gameReady(path);
        if (!a.atOnce) {
            const auto c1 = QObject::connect(&lib.model, &LibraryModel::gamePrepared, &lib.model, [&] { a.started = true; });
            const auto c2 = QObject::connect(&lib.model, &LibraryModel::savesNotReady, &lib.model, [&](const QString &, const QString &why) {
                a.refused = true;
                a.why = why;
            });
            lib.model.prepareGame(path);
            waitFor([&] { return a.started || a.refused; });
            QObject::disconnect(c1);
            QObject::disconnect(c2);
        }
        if (a.atOnce || a.started) {
            a.started = lib.model.gameReady(path) && lib.model.claimGame(path, QFileInfo(path).completeBaseName()).isEmpty();
            a.refused = !a.started;
        }
        return a;
    };
    // A library with "Old", played, then renamed "New", and another game put
    // in its place.
    struct Set {
        std::unique_ptr<Library> lib;
        QString old, now, name;
    };
    auto swapped = [&](bool swap = true) {
        ++n;
        Set s;
        s.name = QStringLiteral("Old%1").arg(n);
        s.lib = std::make_unique<Library>(dir + QStringLiteral("/Owners%1").arg(n));
        s.old = s.lib->games + QStringLiteral("/GBA/Old%1.gba").arg(n);
        s.now = s.lib->games + QStringLiteral("/GBA/New%1.gba").arg(n);
        rom(s.old, 'a');
        s.lib->scan();
        play(*s.lib, s.old);
        write(save + s.name + QStringLiteral(".srm"), "80 hours");
        if (swap) {
            QFile::rename(s.old, s.now);
            rom(s.old, 'b');
        }
        return s;
    };
    auto srm = [&](const QString &name) { return read(save + name + QStringLiteral(".srm")); };
    auto news = [&] { return srm(QStringLiteral("New%1").arg(n)); };

    {
        Set s = swapped();
        const Answer a = play(*s.lib, s.old);
        const bool right = !a.atOnce && a.started && srm(s.name).isEmpty() && news() == "80 hours";
        check(right, "same name, size and date: known for another game all the same");
        if (!right)
            std::printf("     at once %d, started %d, refused %d (%s), here \"%s\", there \"%s\"\n", a.atOnce, a.started, a.refused, qPrintable(a.why), srm(s.name).constData(), news().constData());
    }
    {
        // A disk that keeps only dates a program can set (FAT): the cache says
        // that it is still the one from before.
        Set s = swapped();
        s.lib->scan();
        QFile::remove(s.old);
        QFile::rename(s.now, s.old);
        s.lib->scan();
        check(srm(s.name) == "80 hours", "(renamed back)");
        const QString cache = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/emuji/fingerprints.json");
        check(stillTheSame(s.old) && !lastFingerprint(s.old).isEmpty() && QFile::exists(cache), "the pieces of a file are those of its fingerprint");
        rom(s.old, 'c');
        check(!stillTheSame(s.old) && lastFingerprint(s.old).isEmpty(), "and of another file they aren't: it is read again");
    }
    {
        // The first session ended before the index was written.
        Set s = swapped();
        QFile::remove(index);
        const Answer a = play(*s.lib, s.old);
        const bool right = a.started && srm(s.name).isEmpty() && news() == "80 hours";
        check(right, "no index: whose the saves are is beside them");
        if (!right)
            std::printf("     at once %d, started %d, refused %d (%s), here \"%s\", there \"%s\"\n", a.atOnce, a.started, a.refused, qPrintable(a.why), srm(s.name).constData(), news().constData());
    }
    {
        Set s = swapped();
        write(index, read(index).left(40));
        const Answer a = play(*s.lib, s.old);
        check(a.started && srm(s.name).isEmpty() && news() == "80 hours", "a damaged index: the same");
        check(read(index).contains("\"games\"") && read(index + QStringLiteral(".damaged")).size() == 40, "it is made again, and the damaged one kept");
    }
    {
        // Saves from before 0.38.4, with nothing beside them, and the index damaged.
        Set s = swapped();
        QFile::remove(save + s.name + QStringLiteral(".game"));
        write(index, read(index).left(40));
        const Answer a = play(*s.lib, s.old);
        const QString kept = s.name + QStringLiteral(" (other save)");
        check(a.started && srm(kept) == "80 hours", "a damaged index and saves that say nothing: copied before anyone plays on them");
        write(save + s.name + QStringLiteral(".srm"), "another story");
        s.lib->scan();
        check(srm(kept) == "80 hours" && QDir(save).entryList({s.name + QStringLiteral(" (other*.srm")}).size() == 1, "once");
    }
    for (const bool scanned : {false, true}) {
        // The same with no index at all, asked before the first scan and
        // after one that has made it again.
        Set s = swapped();
        QFile::remove(save + s.name + QStringLiteral(".game"));
        QFile::remove(index);
        const QString kept = s.name + QStringLiteral(" (other save)");
        if (scanned) {
            QFile::rename(s.old, s.old + QStringLiteral(".away"));
            s.lib->scan();
            QFile::rename(s.old + QStringLiteral(".away"), s.old);
            s.lib->scan();
            s.lib->scan();
            check(!QFile::exists(save + kept + QStringLiteral(".srm")), "saves brought here: nothing is copied until they are played");
        }
        check(play(*s.lib, s.old).started && srm(kept) == "80 hours", "no index, saves that say nothing: copied first");
        write(save + s.name + QStringLiteral(".srm"), "another story");
        check(play(*s.lib, s.old).started && srm(kept) == "80 hours" && QDir(save).entryList({s.name + QStringLiteral(" (other*.srm")}).size() == 1, "once");
    }
    {
        // Brought from another emulator, scanned, and renamed before being played.
        ++n;
        Library lib(dir + QStringLiteral("/Owners%1").arg(n));
        rom(lib.games + QStringLiteral("/GBA/Brought.gba"), 'q');
        write(save + QStringLiteral("Brought.srm"), "from elsewhere");
        lib.scan();
        QFile::rename(lib.games + QStringLiteral("/GBA/Brought.gba"), lib.games + QStringLiteral("/GBA/Renamed.gba"));
        lib.scan();
        check(srm(QStringLiteral("Renamed")) == "from elsewhere", "saves from another emulator follow their game too");
        check(play(lib, lib.games + QStringLiteral("/GBA/Renamed.gba")).started && srm(QStringLiteral("Renamed (other save)")) == "from elsewhere", "and are copied when it is first played");
    }
    {
        // What 0.38.3 remembered of the files: size and date.
        Set s = swapped();
        QFile::remove(save + s.name + QStringLiteral(".game"));
        const QString cache = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/emuji/fingerprints.json");
        s.lib->scan();
        QFile::remove(s.old);
        QFile::rename(s.now, s.old);
        s.lib->scan();
        QFile::remove(save + s.name + QStringLiteral(".game"));
        QJsonObject all = QJsonDocument::fromJson(read(cache)).object();
        QJsonObject one = all.value(s.old).toObject();
        const bool there = !one.isEmpty();
        one.remove(QStringLiteral("ctime"));
        one.remove(QStringLiteral("sample"));
        QFile::rename(s.old, s.now);
        rom(s.old, 'b');
        QProcess again; // (the cache is read once: another process)
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        const QString home = dir + QStringLiteral("/oldcache");
        for (const char *v : {"XDG_CACHE_HOME", "LOCALAPPDATA"})
            env.insert(QLatin1String(v), home);
        write(home + QStringLiteral("/emuji/fingerprints.json"), QJsonDocument(QJsonObject{{s.old, one}}).toJson());
        again.setProcessEnvironment(env);
        again.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--fingerprint"), s.old});
        again.waitForFinished(60000);
        const QByteArray fp = again.readAllStandardOutput().trimmed();
        check(there && !fp.isEmpty() && fp != one.value(QStringLiteral("fp")).toString().toUtf8(), "what an earlier Emuji remembered isn't trusted: the file is read again");
        s.lib->scan();
    }
    {
        // A later Emuji that keeps something else in there.
        Set s = swapped();
        const QByteArray before = read(index), newer = R"({"version": 2, "entries": []})";
        write(index, newer);
        const Answer a = play(*s.lib, s.old);
        check(a.refused && read(index) == newer && !read(index + QStringLiteral(".damaged")).contains("entries"), "an index of a later Emuji made in another way: not taken for a damaged one");
        write(index, before);
        s.lib->scan();
    }
    {
        // Whose the saves are can't be written, the saves can.
        ++n;
        Library lib(dir + QStringLiteral("/Owners%1").arg(n));
        const QString path = lib.games + QStringLiteral("/GBA/Blocked.gba");
        rom(path, 'z');
        QDir().mkpath(save + QStringLiteral("Blocked.game/in the way"));
        QDir().mkpath(save + QStringLiteral(".probe")); // (the check uses no name of anyone's)
        QFile::remove(index);
        QDir().mkpath(index + QStringLiteral("/in the way"));
        lib.scan();
        const QString why = lib.model.claimGame(path, QStringLiteral("Blocked"));
        check(!why.isEmpty() && !why.contains(u"another game"), "no way to write whose the saves are: not started, and said why");
        QDir(save + QStringLiteral("Blocked.game")).removeRecursively();
        check(lib.model.claimGame(path, QStringLiteral("Blocked")).isEmpty(), "and as soon as there is, it is");
        QDir(index).removeRecursively();
        lib.scan();
    }
    {
        Set s = swapped();
        const QByteArray newer = read(index).replace("\"version\": 1", "\"version\": 2");
        write(index, newer);
        const Answer a = play(*s.lib, s.old), b = play(*s.lib, s.now);
        check(a.refused && a.why.contains(u"newer version") && srm(s.name) == "80 hours" && read(index) == newer, "an index of a later Emuji: not played on another's saves, and said why");
        check(b.refused, "nor its own game without them");
        rom(s.lib->games + QStringLiteral("/GBA/Third%1.gba").arg(n), 'd');
        s.lib->scan();
        check(play(*s.lib, s.lib->games + QStringLiteral("/GBA/Third%1.gba").arg(n)).started, "the others are played");
        QFile::remove(index);
        s.lib->scan();
    }
    {
        // Replaced by another file, and the first is nowhere.
        Set s = swapped(false);
        write(save + QStringLiteral("States/") + s.name + QStringLiteral("/save-1.state"), "state");
        rom(s.old, 'e');
        QString kept;
        QObject::connect(&s.lib->model, &LibraryModel::savesSetAside, &s.lib->model, [&](const QString &, const QString &as) { kept = as; });
        const Answer a = play(*s.lib, s.old);
        check(a.started && srm(s.name) == "80 hours", "a corrected or translated copy goes on from the saves there");
        check(!kept.isEmpty() && srm(kept) == "80 hours" && read(save + QStringLiteral("States/") + kept + QStringLiteral("/save-1.state")) == "state",
              "and what there was is copied first");
        write(save + s.name + QStringLiteral(".srm"), "another story");
        s.lib->scan();
        check(srm(s.name) == "another story" && QDir(save).entryList({s.name + QStringLiteral(" (other*.srm")}).size() == 1, "once");
        rom(s.now, 'a');
        s.lib->scan();
        check(news() == "80 hours" && srm(s.name) == "another story", "the first one comes back: with its own");
    }
    {
        // The Saves folder on another computer, where the game has another name.
        Set s = swapped(false);
        QFile::remove(index);
        Library there(dir + QStringLiteral("/There"));
        const QString path = there.games + QStringLiteral("/GBA/Altrove.gba");
        rom(path, 'a');
        QFile::remove(s.old);
        // (Every set of these tests was made with the same game: only this one is left.)
        for (const QString &f : QDir(save).entryList(QDir::Files))
            if (!f.startsWith(s.name + u'.'))
                QFile::remove(save + f);
        there.scan();
        check(srm(QStringLiteral("Altrove")) == "80 hours", "saves brought from another computer find their game, whatever its name");
    }
#ifndef _WIN32
    if (geteuid() != 0) {
        const QString root = dir + QStringLiteral("/Saves");
        {
            Set s = swapped();
            QFile::setPermissions(root, QFile::ReadOwner | QFile::ExeOwner);
            const Answer a = play(*s.lib, s.old), b = play(*s.lib, s.now);
            QFile::setPermissions(root, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
            check(a.refused && a.why.contains(QDir::toNativeSeparators(save.chopped(1))) && b.refused && srm(s.name) == "80 hours", "an index that can't be written: neither is played on the wrong saves");
            const Answer c = play(*s.lib, s.old), d = play(*s.lib, s.now);
            check(c.started && d.started && srm(s.name).isEmpty() && news() == "80 hours", "and when it can, both are");
        }
        {
            Set s = swapped();
            QFile::setPermissions(index, QFile::Permissions());
            const Answer a = play(*s.lib, s.old);
            QFile::setPermissions(index, QFile::ReadOwner | QFile::WriteOwner);
            check(a.refused && srm(s.name) == "80 hours" && read(index).contains(s.name.toUtf8()), "an index that can't be read: left there, and the same");
            s.lib->scan();
        }
    }
#endif
}

// The folder is shared with a later Emuji, whose index means more than this one
// understands.
static void later(const QString &dir)
{
    Library lib(dir + QStringLiteral("/Games"));
    const QString save = dir + QStringLiteral("/Saves/gba/"), index = dir + QStringLiteral("/Saves/library.json");
    write(lib.games + QStringLiteral("/GBA/Old.gba"), QByteArray(4096, 'o'));
    lib.scan();
    write(save + QStringLiteral("Old.srm"), "80 hours");
    const QByteArray newer = read(index).replace("\"version\": 1", "\"version\": 2, \"more\": true");
    check(newer.contains("more"), "(an index of a later version)");
    write(index, newer);
    QFile::rename(lib.games + QStringLiteral("/GBA/Old.gba"), lib.games + QStringLiteral("/GBA/New.gba"));
    lib.scan();
    check(read(index) == newer && read(save + QStringLiteral("Old.srm")) == "80 hours" && !QFile::exists(save + QStringLiteral("New.srm")),
          "it is left as it is, and so are the saves");
}

static void moved(const QString &dir)
{
    Library lib(dir + QStringLiteral("/Games"));
    const QString a = QStringLiteral("GBA/Final Fantasy/disc1.gba"), b = QStringLiteral("GBA/Metal Gear/disc1.gba");
    write(lib.games + u'/' + a, QByteArray(4096, 'a'));
    write(lib.games + u'/' + b, QByteArray(4096, 'b'));
    lib.scan();
    QString path, id;
    int answers = 0;
    QObject::connect(&lib.model, &LibraryModel::movedGameFound, &lib.model, [&](const QString &p, const QString &i) {
        path = p;
        id = i;
        ++answers;
    });
    auto find = [&](const QString &what) {
        const int before = answers;
        lib.model.findMovedGame(lib.games + u'/' + what, lib.id(what), lib.games);
        return waitFor([&] { return answers > before; });
    };
    // Gone: the other of the same name is not it.
    QDir().mkpath(dir + QStringLiteral("/away"));
    QFile::rename(lib.games + u'/' + a, dir + QStringLiteral("/away/disc1.gba"));
    check(find(a) && path.isEmpty(), "a game taken away: another of the same name isn't started in its place");
    // Back elsewhere, under another name.
    QFile::rename(dir + QStringLiteral("/away/disc1.gba"), lib.games + QStringLiteral("/GBA/FF.gba"));
    lib.scan();
    write(dir + QStringLiteral("/Saves/gba/FF.srm"), "ff");
    QDir().mkpath(lib.games + QStringLiteral("/GBA/RPG"));
    QFile::rename(lib.games + QStringLiteral("/GBA/FF.gba"), lib.games + QStringLiteral("/GBA/RPG/Final.gba"));
    check(find(QStringLiteral("GBA/FF.gba")) && path == lib.games + QStringLiteral("/GBA/RPG/Final.gba") && id == u"Final",
          "moved and renamed: found by its content, with its own saves' name");
    check(read(dir + QStringLiteral("/Saves/gba/Final.srm")) == "ff", "and its save is there already");
    check(find(QStringLiteral("GBA/never there.gba")) && path.isEmpty(), "a game Emuji never knew: not found, nothing started");
}

// A game opened by its path alone (command line, file manager).
static void opened(const QString &dir)
{
    Library lib(dir + QStringLiteral("/Games"));
    write(lib.games + QStringLiteral("/GBA/Italia/Game.gba"), QByteArray(4096, 'i'));
    write(lib.games + QStringLiteral("/GBA/USA/Game.gba"), QByteArray(4096, 'u'));
    write(lib.games + QStringLiteral("/GBA/Other.gba"), QByteArray(4096, 'o'));
    write(dir + QStringLiteral("/Downloads/Other.gba"), QByteArray(4096, 'x'));
    write(dir + QStringLiteral("/Downloads/Lone.gba"), QByteArray(4096, 'l'));
    write(dir + QStringLiteral("/Downloads/copy.gba"), QByteArray(4096, 'u'));
    lib.scan();
    auto id = [&](const QString &path) { return lib.model.gameIdFor(path); };
    check(id(lib.games + QStringLiteral("/GBA/Italia/Game.gba")) == u"Italia - Game" && id(lib.games + QStringLiteral("/GBA/USA/Game.gba")) == u"USA - Game",
          "two of the same name opened directly: each its own saves, as from the library");
    const QString other = id(dir + QStringLiteral("/Downloads/Other.gba"));
    check(other != u"Other" && other.startsWith(u"Other - ") && id(dir + QStringLiteral("/Downloads/Other.gba")) == other,
          "one from elsewhere with the name of a game in the library: its own, always the same");
    check(id(dir + QStringLiteral("/Downloads/Lone.gba")) == u"Lone", "with a name of its own: that one");
    check(id(dir + QStringLiteral("/Downloads/copy.gba")) == u"USA - Game", "a copy of a game in the library: its saves");
}

// Games on several discs: what the emulator is given has one name, wherever
// the Emuji folder is, and the memory card called after it follows the game.
static void discs(const QString &dir)
{
    const QString cards = dir + QStringLiteral("/Saves/ps2/");
    auto card = [&](const QString &name) { return cards + name + QStringLiteral(".ps2"); };
    auto put = [&](const QString &games, const QString &folder, const QString &name) {
        for (int n = 1; n < 3; ++n) // a PS2 disc is recognised by its SYSTEM.CNF; the folder will do here
            write(QStringLiteral("%1/%2/%3 (Disc %4).iso").arg(games, folder, name).arg(n), ps2Disc(name.toUtf8() + char('0' + n)));
    };
    auto given = [](Library &lib, const QString &id) {
        for (int i = 0; i < lib.model.rowCount(); ++i)
            if (lib.model.data(lib.model.index(i), LibraryModel::GameIdRole).toString() == id)
                return lib.model.data(lib.model.index(i), LibraryModel::PathRole).toString();
        return QString();
    };
    auto dated = [](const QString &path, const QByteArray &data, qint64 seconds) {
        write(path, data);
        QFile f(path);
        if (f.open(QIODevice::ReadWrite))
            f.setFileTime(QDateTime::fromSecsSinceEpoch(seconds), QFileDevice::FileModificationTime);
    };
    // Cards from when their name had the folder in it, from two places.
    dated(card(QStringLiteral("Xenosaga II-08911154")), "older", 1700000000);
    dated(card(QStringLiteral("Xenosaga II-7d7b9b03")), "newest", 1700000900);
    dated(card(QStringLiteral("Other II-7d7b9b04")), "another game", 1700009000);
    put(dir + QStringLiteral("/Old/Games"), QStringLiteral("PS2"), QStringLiteral("Xenosaga II"));
    QString first;
    {
        Library lib(dir + QStringLiteral("/Old/Games"));
        check(lib.scan() && lib.model.rowCount() == 1, "two discs, one game");
        first = QFileInfo(given(lib, QStringLiteral("Xenosaga II"))).fileName();
    }
    check(first == u"Xenosaga II.m3u", "the emulator is given a list with the name of the saves");
    check(read(card(QStringLiteral("Xenosaga II"))) == "newest", "the newest of its old cards is the one in use");
    check(read(card(QStringLiteral("Xenosaga II-08911154"))) == "older" && read(card(QStringLiteral("Xenosaga II-7d7b9b03"))) == "newest",
          "and all of them are still there");
    write(card(QStringLiteral("Xenosaga II")), "played on");
    QDir().rename(dir + QStringLiteral("/Old"), dir + QStringLiteral("/New"));
    {
        Library lib(dir + QStringLiteral("/New/Games"));
        lib.scan();
        const QString now = given(lib, QStringLiteral("Xenosaga II"));
        check(QFileInfo(now).fileName() == first && read(now).contains((dir + QStringLiteral("/New/Games")).toUtf8()),
              "the folder moved: the same name, and the discs where they are now");
        check(read(card(QStringLiteral("Xenosaga II"))) == "played on", "the same card, not an old one over it");
        // Renamed.
        for (int n = 1; n < 3; ++n)
            QFile::rename(QStringLiteral("%1/PS2/Xenosaga II (Disc %2).iso").arg(lib.games).arg(n),
                          QStringLiteral("%1/PS2/Jenseits (Disc %2).iso").arg(lib.games).arg(n));
        lib.scan();
        check(QFileInfo(given(lib, QStringLiteral("Jenseits"))).fileName() == u"Jenseits.m3u" && read(card(QStringLiteral("Jenseits"))) == "played on"
                  && !QFile::exists(card(QStringLiteral("Xenosaga II"))),
              "renamed: the card follows");
        // Another set of the same name in another folder: its own list and card.
        put(lib.games, QStringLiteral("PS2/Japan"), QStringLiteral("Jenseits"));
        write(lib.games + QStringLiteral("/PS2/Japan/Jenseits (Disc 1).iso"), ps2Disc("another"));
        lib.scan();
        const QString one = given(lib, QStringLiteral("PS2 - Jenseits")), two = given(lib, QStringLiteral("Japan - Jenseits"));
        check(!one.isEmpty() && !two.isEmpty() && one != two && read(card(QStringLiteral("PS2 - Jenseits"))) == "played on"
                  && !QFile::exists(card(QStringLiteral("Japan - Jenseits"))),
              "two sets of one name: a list and a card each");
    }
    // Renamed while its card still has the old kind of name.
    const QString late = dir + QStringLiteral("/Late/Games");
    put(late, QStringLiteral("PS2"), QStringLiteral("Late"));
    Library lib(late);
    lib.scan();
    write(card(QStringLiteral("Late-0123abcd")), "late");
    for (int n = 1; n < 3; ++n)
        QFile::rename(QStringLiteral("%1/PS2/Late (Disc %2).iso").arg(late).arg(n), QStringLiteral("%1/PS2/Later (Disc %2).iso").arg(late).arg(n));
    lib.scan();
    check(read(card(QStringLiteral("Later"))) == "late", "renamed before its old card was taken over: found all the same");
}

static void removal(const QString &dir)
{
    Library lib(dir + QStringLiteral("/Games"));
    auto there = [&](const char *p) { return QFileInfo::exists(lib.games + u'/' + QString::fromUtf8(p)); };
    auto put = [&](const char *p, const QByteArray &d = "x") { write(lib.games + u'/' + QString::fromUtf8(p), d); };
    put("GBA/Mario/Mario.gba", QByteArray(4096, 'm'));
    put("GBA/Mario/Mario.sav");
    put("GBA/Mario/Thumbs.db");
    put("GBA/Mario/Mario.pdf");
    put("GBA/Mario/Mario.zip");
    put("GBA/Mario/Tesi/capitolo 1.odt");
    put("GBA/Mario/foto.raw");
    put("GBA/Zelda/Zelda.gba", QByteArray(4096, 'z'));
    put("GBA/Zelda/desktop.ini");
    put("PSX/Solo/Solo.cue", "FILE \"Solo.bin\" BINARY\n");
    put("PSX/Solo/Solo.bin", QByteArray(4096, 's'));
    put("PSX/Solo/Solo.sbi");
    // Two playlists with a disc in common, one folder each.
    put("PSX/Story/common.cue", "FILE \"common.bin\" BINARY\n");
    put("PSX/Story/common.bin", QByteArray(4096, 'c'));
    put("PSX/A/a.cue", "FILE \"a.bin\" BINARY\n");
    put("PSX/A/a.bin", QByteArray(4096, 'a'));
    put("PSX/B/b.cue", "FILE \"b.bin\" BINARY\n");
    put("PSX/B/b.bin", QByteArray(4096, 'b'));
    put("PSX/Game A.m3u", "A/a.cue\nStory/common.cue\n");
    put("PSX/Game B.m3u", "B/b.cue\nStory/common.cue\n");
    lib.scan();
    const QString mario = lib.games + QStringLiteral("/GBA/Mario/Mario.gba");
    const QStringList extras = lib.model.removalExtras(mario, lib.games);
    check(extras == QStringList({QStringLiteral("GBA/Mario/Mario.pdf"), QStringLiteral("GBA/Mario/Mario.sav"), QStringLiteral("GBA/Mario/Mario.zip"),
                                    QStringLiteral("GBA/Mario/Tesi/capitolo 1.odt"), QStringLiteral("GBA/Mario/foto.raw")}),
          "the user's own files in a game's folder are found");
    check(lib.model.removeGame(mario, lib.games, true).isEmpty() && !there("GBA/Mario/Mario.gba") && there("GBA/Mario/Mario.sav")
              && there("GBA/Mario/Mario.pdf") && there("GBA/Mario/Mario.zip")
              && there("GBA/Mario/Tesi/capitolo 1.odt") && there("GBA/Mario/foto.raw"),
          "the game deleted for good: they stay, whatever their names");
    check(lib.model.removeGame(lib.games + QStringLiteral("/GBA/Zelda/Zelda.gba"), lib.games, true).isEmpty() && !there("GBA/Zelda"),
          "nothing else in the folder: it goes too");
    check(lib.model.removeGame(lib.games + QStringLiteral("/PSX/Solo/Solo.cue"), lib.games, true).isEmpty() && !there("PSX/Solo"),
          "a disc with its tracks and its .sbi: all of it");
    check(lib.model.removeGame(lib.games + QStringLiteral("/PSX/Game A.m3u"), lib.games, true).isEmpty() && !there("PSX/A")
              && !there("PSX/Game A.m3u") && there("PSX/Story/common.cue") && there("PSX/Story/common.bin") && there("PSX/B/b.bin")
              && there("PSX/Game B.m3u"),
          "a disc that another playlist needs stays, with its tracks");
    put("GBA/Mario/Mario.gba", QByteArray(4096, 'm'));
    lib.scan();
    check(lib.model.removeGame(mario, lib.games, true, true).isEmpty() && !there("GBA/Mario"), "asked for those too: the whole folder");
}

// A big folder with a picture beside every game: no time that grows with the
// square of the games.
static void covers(const QString &dir)
{
    QImage image(300, 300, QImage::Format_RGB32);
    image.fill(Qt::red);
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    auto time = [&](int n) {
        const QString games = QStringLiteral("%1/%2").arg(dir).arg(n);
        for (int i = 0; i < n; ++i) {
            write(QStringLiteral("%1/GBA/Game %2.gba").arg(games).arg(i), "rom" + QByteArray::number(i));
            write(QStringLiteral("%1/GBA/Game %2.png").arg(games).arg(i), png);
        }
        QElapsedTimer t;
        t.start();
        const auto found = scanLibrary(games, {}, [] { return false; });
        const qint64 took = t.elapsed();
        const bool all = found && found->size() == n
                         && std::all_of(found->cbegin(), found->cend(), [](const LibraryEntry &e) { return e.localCover.endsWith(e.title + QStringLiteral(".png")); });
        std::printf("     (%d games: %lld ms)\n", n, static_cast<long long>(took));
        return all ? took : -1;
    };
    const qint64 few = time(500), many = time(4000);
    check(few >= 0 && many >= 0, "every game has the picture beside it");
    check(many < std::max<qint64>(few, 50) * 25 && many < 20000, "eight times the games, not sixty times the time");
}

static void states(const QString &dir)
{
    SaveStatesModel model;
    const QString at = dir + QStringLiteral("/States");
    QDir().mkpath(at);
    model.setDirectory(at);
    QSet<QString> names;
    for (int i = 0; i < 1000; ++i)
        names.insert(model.newName());
    check(names.size() == 1000, "a thousand new saves in a second: a thousand names");
    // A state that can't be deleted (here: a folder that isn't empty).
    write(at + QStringLiteral("/one.state/in"), "x");
    write(at + QStringLiteral("/one.core"), "core 1");
    write(at + QStringLiteral("/one.json"), "{}");
    check(!model.remove(QStringLiteral("one")) && read(at + QStringLiteral("/one.core")) == "core 1" && QFile::exists(at + QStringLiteral("/one.json")),
          "a state that can't be deleted keeps its notes, and it is said");
    write(at + QStringLiteral("/two.state"), "x");
    write(at + QStringLiteral("/two.core"), "core 1");
    check(model.remove(QStringLiteral("two")) && !QFile::exists(at + QStringLiteral("/two.state")) && !QFile::exists(at + QStringLiteral("/two.core")),
          "one that can goes with them");
}

int main(int argc, char **argv)
{
    if (argc == 3 && QByteArray(argv[1]) == "--fingerprint") {
        QCoreApplication app(argc, argv);
        std::puts(qPrintable(gameFingerprint(app.arguments().at(2))));
        return 0;
    }
    QTemporaryDir tmp;
    for (const char *var : {"XDG_CACHE_HOME", "XDG_DATA_HOME", "LOCALAPPDATA"})
        qputenv(var, QFile::encodeName(tmp.filePath(QStringLiteral("home"))));
    QGuiApplication app(argc, argv);
    int n = 0;
    for (const auto part : {ids, overlapping, replaced, owners, later, moved, opened, discs, removal, covers, states}) {
        const QString dir = QDir(QFileInfo(tmp.path()).canonicalFilePath()).filePath(QString::number(++n));
        Paths::configure(dir + QStringLiteral("/Saves"), {});
        part(dir);
    }
    return bad ? 1 : 0;
}
