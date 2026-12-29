// SPDX-License-Identifier: GPL-3.0-or-later
// What must never be lost: battery saves, states, resume points.
// saves_test [<emuji> <fakesave core>]: with the two arguments also
// whole games, played by a real core host.
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QThread>

#include <QtEndian>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <tuple>

#include <zlib.h>

#include "core/Emulator.h"
#include "core/Platform.h"
#include "core/ResumeManifest.h"
#include "core/StateFile.h"
#include "core/SaveFiles.h"
#include "core/SystemCatalog.h"
#include "core/WriteWhole.h"
#include "full_disk.h"
#include "library/GameIdentity.h"

using namespace emuji;

static int bad = 0;
static void check(bool ok, const char *what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    std::fflush(stdout);
    bad += !ok;
}

static QByteArray read(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

static void write(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size())
        qFatal("cannot write %s", qPrintable(path));
}

static void files(const QString &dir)
{
    const QString a = dir + QStringLiteral("/a"), b = dir + QStringLiteral("/b");
    write(a, "old a");
    write(b, "old b");
    check(!saves::writeWith({a, "new a"}, {{dir + QStringLiteral("/no such folder/c"), "c"}}) && read(a) == "old a",
          "one file can't be written: none is");
#ifdef __linux__
    bool written;
    {
        const FullDisk full(100); // nothing printed in here: that may be a file too
        written = saves::writeWith({a, "new a"}, {{b, QByteArray(5000, 'b')}});
    }
    check(!written, "full disk: said");
    check(read(a) == "old a" && read(b) == "old b" && QDir(dir).entryList(QDir::Files).size() == 2,
          "full disk: the old files are all there, and nothing else");
#endif
#ifdef __linux__
    {
        const FullDisk full(3);
        written = writeWhole(a, "new and longer");
    }
    check(!written && read(a) == "old a", "full disk: a small file isn't replaced by a piece of itself");
#endif
    check(saves::writeWith({a, "new a"}, {{b, "new b"}}) && read(a) == "new a" && read(b) == "new b", "room for all: all written");

    const QString srm = dir + QStringLiteral("/Game.srm");
    check(saves::keepCopy(srm, "12345") && read(srm + QStringLiteral("-5")) == "12345", "a copy is kept");
    check(saves::keepCopy(srm, "12345") && !QFile::exists(srm + QStringLiteral("-5-2")), "the same again: no second copy");
    check(saves::keepCopy(srm, "abcde") && read(srm + QStringLiteral("-5")) == "12345" && read(srm + QStringLiteral("-5-2")) == "abcde",
          "another of the same size: beside, not over");
}

// Replacing a state is several files changing one after the other. Stopped
// after any of them, or with any mix of old and new (a sync client brings
// them in its own order), what Emuji reads must be all of one save.
static void interrupted(const QString &dir)
{
    const QString game = dir + QStringLiteral("/Game.gba"), at = dir + QStringLiteral("/States");
    using Set = QList<std::pair<QString, QByteArray>>;
    auto makeSet = [&](const char *core, const char *gameData, int disc, const char *name) {
        write(game, gameData);
        const QByteArray manifest = resume::build(game, QString::fromLatin1(core));
        const QByteArray png = QByteArray("picture ") + core;
        const bool resumePoint = qstrcmp(name, "auto") == 0;
        const QString base = at + u'/' + QLatin1String(name);
        Set set{{base + QStringLiteral(".state"),
                 state::pack(QByteArray("state of ") + core, resumePoint ? resume::noteFor(QString::fromLatin1(core), manifest, disc)
                                                                          : resume::noteFor(QString::fromLatin1(core)), png)}};
        if (resumePoint)
            set << std::pair(resume::manifestPath(at), manifest) << std::pair(base + QStringLiteral(".png"), png)
                << std::pair(at + QStringLiteral("/disc"), QByteArray::number(disc));
        else
            set << std::pair(base + QStringLiteral(".core"), QByteArray(core)) << std::pair(base + QStringLiteral(".png"), png);
        return set;
    };
    for (const char *name : {"slot1", "auto"}) {
        const Set a = makeSet("core A 1", "game", 0, name), b = makeSet("core B 1", "game, patched", 1, name);
        bool whole = true, resumed = true, disc = true, picture = true;
        for (int mix = 0; mix < 1 << a.size(); ++mix) {
            for (int i = 0; i < a.size(); ++i)
                write(a[i].first, mix >> i & 1 ? b[i].second : a[i].second);
            const bool isNew = mix & 1; // the state itself
            const char *core = isNew ? "core B 1" : "core A 1";
            const QString file = at + u'/' + QLatin1String(name) + QStringLiteral(".state");
            whole = whole && state::read(file) == QByteArray("state of ") + core && resume::madeBy(at, QLatin1String(name)) == QLatin1String(core);
            const QString png = state::picture(at, QLatin1String(name));
            picture = picture && (png.isEmpty() || read(png) == QByteArray("picture ") + core) && ((mix != 0 && mix != (1 << a.size()) - 1) || !png.isEmpty());
            if (name[0] == 'a') { // the game is now B's
                resumed = resumed && resume::check(at, game, QStringLiteral("core B 1")) == (isNew ? resume::Status::Valid : resume::Status::Changed);
                disc = disc && state::note(file).value(QStringLiteral("disc")).toInt() == int(isNew);
            }
        }
        check(whole, name[0] == 'a' ? "resume point, any mix of files: never under another emulator's name"
                                    : "quick save, any mix of files: never under another emulator's name");
        check(picture, "its own picture, or none");
        if (name[0] == 'a')
            check(resumed && disc, "its own game files, its own disc");
    }

    // Through versions of Emuji.
    const QString file = at + QStringLiteral("/slot1.state");
    const QByteArray raw(100000, 's'), now = state::pack(raw, resume::noteFor(QStringLiteral("core B 1")), {});
    QByteArray out(raw.size(), 0);
    uLongf len = uLongf(out.size());
    check(uncompress(reinterpret_cast<Bytef *>(out.data()), &len, reinterpret_cast<const Bytef *>(now.constData() + 16), uLong(now.size() - 16)) == Z_OK
              && out == raw, "an older Emuji reads the new file (it stops before the note)");
    const qsizetype noteSize = qsizetype(qFromLittleEndian<quint32>(now.constData() + now.size() - 12));
    QByteArray older = now.left(now.size() - 16 - noteSize);
    older[17] = 0x01; // the zlib header as it was
    write(file, older);
    write(at + QStringLiteral("/slot1.core"), "core A 1");
    check(state::read(file) == raw && resume::madeBy(at, QStringLiteral("slot1")) == u"core A 1" && !state::picture(at, QStringLiteral("slot1")).isEmpty(),
          "a state from before: read, with the note and the picture beside it");
    QByteArray damaged = now;
    damaged[20] = char(damaged[20] ^ 0x55);
    write(file, damaged);
    check(state::read(file).isEmpty(), "a damaged state is not given to the emulator");
    // Cut short anywhere, or one byte wrong anywhere: refused, and never under
    // the name in the old file beside it (core A).
    auto refusedAs = [&](const QByteArray &data) {
        write(file, data);
        return state::read(file).isEmpty() && resume::madeBy(at, QStringLiteral("slot1")).isEmpty();
    };
    bool cut = true, wrong = true;
    for (qsizetype n = 1; n <= now.size() - 18; ++n)
        cut = cut && refusedAs(now.left(now.size() - n));
    check(cut, "a new state cut short by any number of bytes: refused, not taken for an old one");
    for (qsizetype i = 18; i < now.size(); ++i) {
        QByteArray one = now;
        one[i] = char(one[i] ^ 0x01);
        write(file, one);
        const QString made = resume::madeBy(at, QStringLiteral("slot1"));
        // (A few bits are padding of the compression: then the state is whole.)
        const QByteArray got = state::read(file);
        wrong = wrong && (got.isEmpty() || got == raw) && (made.isEmpty() || made == u"core B 1");
    }
    check(wrong, "one bit wrong anywhere: refused, or harmless; never another state or name");
    // Those that 0.37.3 wrote: read, and refused when cut.
    QByteArray first = now.left(now.size() - 16 - noteSize);
    first[17] = 0x01;
    const QByteArray note = now.mid(now.size() - 16 - noteSize, noteSize);
    const QByteArray v1 = first + note + now.mid(now.size() - 12, 4) + "EMUJINT1";
    write(file, v1);
    check(state::read(file) == raw && resume::madeBy(at, QStringLiteral("slot1")) == u"core B 1", "a state of 0.37.3 is read, with its note");
    cut = true;
    for (qsizetype n = 1; n < noteSize + 12; ++n) {
        write(file, v1.left(v1.size() - n));
        cut = cut && state::read(file).isEmpty();
    }
    check(cut, "and refused when cut");
}

static void playlists(const QString &dir)
{
    const QString lists = dir + QStringLiteral("/playlists"), games = dir + QStringLiteral("/Games");
    const QString d1 = games + QStringLiteral("/FF (Disc 1).bin"), d2 = games + QStringLiteral("/FF (Disc 2).bin");
    const QString own = lists + QStringLiteral("/psx/FF.m3u"), foreign = dir + QStringLiteral("/other/FF.m3u");
    write(d1, "one");
    write(d2, "two");
    for (const QString &l : {own, foreign})
        write(l, (d1 + u'\n' + d2 + u'\n').toUtf8());
    const QString states = dir + QStringLiteral("/states");
    write(resume::statePath(states), "state");
    write(resume::manifestPath(states), resume::build(own, QStringLiteral("Core 1"))); // as until 0.37.1: the list only
    resume::setOwnLists(lists);
    check(resume::gameFiles(own) == QStringList{own, d1, d2}, "Emuji's own list: the discs are the game's files");
    check(resume::gameFiles(foreign) == QStringList{foreign}, "a user's list still counts only inside its folder");
    check(resume::check(states, own, QStringLiteral("Core 1")) == resume::Status::Valid, "a multi-disc resume point from before is still good");
    write(resume::manifestPath(states), resume::build(own, QStringLiteral("Core 1")));
    check(resume::check(states, own, QStringLiteral("Core 1")) == resume::Status::Valid, "a new one is good");
    write(d2, "another disc two");
    check(resume::check(states, own, QStringLiteral("Core 1")) == resume::Status::Changed, "disc 2 replaced: noticed");
    check(resume::madeBy(states, QStringLiteral("auto")) == u"Core 1", "the resume point says which emulator made it");
    // The Emuji folder moved, or the saves on another computer; the list with
    // another name; and a manifest as 0.38.0 wrote it.
    write(resume::manifestPath(states), resume::build(own, QStringLiteral("Core 1")));
    const QString elsewhere = dir + QStringLiteral("/Moved/deeper/Games"), other = lists + QStringLiteral("/psx/FF-0123abcd.m3u");
    QDir().mkpath(dir + QStringLiteral("/Moved/deeper"));
    const auto before = QFileInfo(d2).lastModified();
    const QByteArray old038 = QStringLiteral(R"({"version":1,"core":"Core 1","files":[{"path":"FF-0123abcd.m3u","size":10,"mtime":1},)"
                                             R"({"path":"../../Games/FF (Disc 1).bin","size":3,"mtime":%1},{"path":"../../Games/FF (Disc 2).bin","size":16,"mtime":%2}]})")
                                  .arg(QFileInfo(d1).lastModified().toMSecsSinceEpoch()).arg(before.toMSecsSinceEpoch()).toUtf8();
    check(QDir().rename(games, elsewhere), "(moved)");
    write(other, (elsewhere + QStringLiteral("/FF (Disc 1).bin\n") + elsewhere + QStringLiteral("/FF (Disc 2).bin\n")).toUtf8());
    check(resume::check(states, other, QStringLiteral("Core 1")) == resume::Status::Valid, "folder moved: the multi-disc resume point is still good");
    write(resume::manifestPath(states), old038);
    check(resume::check(states, other, QStringLiteral("Core 1")) == resume::Status::Valid, "one of 0.38.0 too");
    write(elsewhere + QStringLiteral("/FF (Disc 2).bin"), "yet another disc two");
    check(resume::check(states, other, QStringLiteral("Core 1")) == resume::Status::Changed, "a disc replaced after the move: noticed");
}

static void renames(const QString &dir)
{
    using Games = QList<std::tuple<QString, QString, QString>>;
    const QString gba = dir + QStringLiteral("/gba/"), psx = dir + QStringLiteral("/psx/");
    write(gba + QStringLiteral("Saga.srm"), "saga");
    write(gba + QStringLiteral("Saga_1.srm"), "saga one");
    write(psx + QStringLiteral("Saga.srm"), "card");
    write(psx + QStringLiteral("Saga_1.mcd"), "card 1");
    const QString s = QStringLiteral("Saga"), s1 = QStringLiteral("Saga_1"), adv = QStringLiteral("Adventure");
    const QString G = QStringLiteral("gba"), P = QStringLiteral("psx"), f1 = QStringLiteral("f1"), f2 = QStringLiteral("f2"), f3 = QStringLiteral("f3");
    {
        GameIndex index(dir);
        index.reconcile(Games{{f1, G, s}, {f2, G, s1}, {f3, P, s}});
        check(index.reconcile(Games{{f1, G, adv}, {f2, G, s1}, {f3, P, adv}}).size() == 2, "two games renamed");
        index.save();
    }
    check(read(gba + QStringLiteral("Adventure.srm")) == "saga", "the save follows its game");
    check(read(gba + QStringLiteral("Saga_1.srm")) == "saga one", "Saga renamed: the save of Saga_1 stays where it is");
    check(read(psx + QStringLiteral("Adventure_1.mcd")) == "card 1", "a PlayStation memory card follows its game");

    // A move that fails (here: a name too long for the disk, with its ending).
    const QString tooLong(253, u'x');
    {
        GameIndex index(dir);
        check(index.reconcile(Games{{f1, G, tooLong}}).isEmpty(), "a rename whose save can't be moved is not reported as done");
        index.save();
    }
    check(read(gba + QStringLiteral("Adventure.srm")) == "saga", "its save is still there");
    {
        GameIndex index(dir);
        const auto again = index.reconcile(Games{{f1, G, QStringLiteral("Later")}});
        check(again.size() == 1 && read(gba + QStringLiteral("Later.srm")) == "saga", "and follows as soon as it can");
        index.save();
    }
}

// A renamed game finds other saves at its new name. What counts is the save
// it is played with, that is <its name now>.srm, after each scan and restart.
static void conflicts(const QString &root)
{
    using Games = QList<std::tuple<QString, QString, QString>>;
    const QString G = QStringLiteral("gba"), later = QStringLiteral("Later"), taken = QStringLiteral("Taken"), zed = QStringLiteral("Zed");
    const QString fl = QStringLiteral("f-later"), ft = QStringLiteral("f-taken");
    int n = 0;
    QString dir;
    auto fresh = [&] { dir = root + u'/' + QString::number(++n); };
    auto srm = [&](const QString &name) { return dir + QStringLiteral("/gba/") + name + QStringLiteral(".srm"); };
    auto st = [&](const QString &name) { return dir + QStringLiteral("/gba/States/") + name + QStringLiteral("/slot1.state"); };
    // A start of Emuji and a scan.
    auto scan = [&](const Games &games) {
        GameIndex index(dir);
        const auto r = index.reconcile(games);
        index.save();
        return r;
    };
    const QString aside = QStringLiteral("Taken (other save)");

    // Nobody knows whose Taken.srm is; Later has 80 hours.
    fresh();
    write(srm(later), "80 hours");
    write(srm(taken), "somebody's");
    write(st(taken), "somebody's state");
    scan({{fl, G, later}});
    const auto r = scan({{fl, G, taken}});
    check(read(srm(taken)) == "80 hours", "renamed over an old save: played with its own");
    check(read(srm(aside)) == "somebody's" && read(st(aside)) == "somebody's state" && !QFile::exists(st(taken)),
          "the other is kept, whole, and not mixed with it");
    check(r.size() == 2 && r[0].other && r[0].to == aside && !r[1].other, "both moves are reported");
    check(scan({{fl, G, taken}}).isEmpty() && read(srm(taken)) == "80 hours", "started again: nothing more happens");

    // Taken.srm is of a game Emuji knows, away at the moment.
    fresh();
    write(srm(later), "80 hours");
    write(srm(taken), "Taken's");
    scan({{fl, G, later}, {ft, G, taken}});
    scan({{fl, G, taken}});
    check(read(srm(taken)) == "80 hours" && read(srm(aside)) == "Taken's", "a known game's save goes aside");
    scan({{fl, G, taken}, {ft, G, zed}});
    check(read(srm(zed)) == "Taken's" && read(srm(taken)) == "80 hours", "and follows it when it is back, under any name");

    // Later has none of its own.
    fresh();
    scan({{fl, G, later}});
    write(srm(taken), "brought from elsewhere");
    scan({{fl, G, taken}});
    check(read(srm(taken)) == "brought from elsewhere", "a game without saves, named after a save: uses it");
    fresh();
    write(srm(taken), "Taken's");
    scan({{fl, G, later}, {ft, G, taken}});
    scan({{fl, G, taken}});
    check(!QFile::exists(srm(taken)) && read(srm(aside)) == "Taken's", "but not if it is another known game's");

    // Two names swapped; three in a circle, in every order of the list.
    fresh();
    write(srm(later), "L");
    write(srm(taken), "T");
    scan({{fl, G, later}, {ft, G, taken}});
    scan({{fl, G, taken}, {ft, G, later}});
    check(read(srm(taken)) == "L" && read(srm(later)) == "T" && !QFile::exists(srm(aside)), "two games swap names: so do their saves");
    const QStringList abc{QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("C")};
    QList<int> order{0, 1, 2};
    bool circle = true;
    do {
        fresh();
        Games one, two;
        for (int i : order) {
            write(srm(abc[i]), abc[i].toLatin1());
            one << std::tuple(u'f' + abc[i], G, abc[i]);
            two << std::tuple(u'f' + abc[i], G, abc[(i + 1) % 3]);
        }
        scan(one);
        scan(two);
        for (int i = 0; i < 3; ++i)
            circle = circle && read(srm(abc[(i + 1) % 3])) == abc[i].toLatin1()
                     && read(dir + QStringLiteral("/gba/") + abc[(i + 1) % 3] + QStringLiteral(".game")).contains("\"f" + abc[i].toLatin1() + '"');
        circle = circle && QDir(dir + QStringLiteral("/gba")).entryList(QDir::Files).size() == 6; // a save and its owner each
    } while (std::next_permutation(order.begin(), order.end()));
    check(circle, "three names in a circle: every save with its game, whatever the order");

    // Another version of the game takes the name (a patch), the original gets a new one.
    fresh();
    write(srm(taken), "progress");
    scan({{fl, G, taken}});
    scan({{ft, G, taken}});
    scan({{ft, G, taken}, {fl, G, zed}});
    check(read(srm(taken)) == "progress", "a save stays with the game that has been played with it");

    // The original renamed and a game never seen at its old name, between two
    // scans: the saves go with the original, in any order, for good.
    bool follows = true;
    for (const bool newFirst : {false, true}) {
        fresh();
        write(srm(taken), "80 hours");
        write(st(taken), "its state");
        scan({{fl, G, taken}});
        Games now{{fl, G, zed}, {ft, G, taken}};
        if (newFirst)
            std::reverse(now.begin(), now.end());
        for (int n = 0; n < 3; ++n) {
            scan(now);
            follows = follows && read(srm(zed)) == "80 hours" && read(st(zed)) == "its state" && !QFile::exists(srm(taken))
                      && !QFile::exists(st(taken));
        }
        write(srm(taken), "the new one's");
        scan(now);
        follows = follows && read(srm(taken)) == "the new one's" && read(srm(zed)) == "80 hours";
    }
    check(follows, "a new game at the old name of a renamed one doesn't get its saves");
    // Unless the one at the old name couldn't be read: perhaps the same game.
    fresh();
    write(srm(taken), "80 hours");
    scan({{fl, G, taken}});
    scan({{fl, G, zed}, {QString(), G, taken}});
    check(read(srm(taken)) == "80 hours", "one that couldn't be read: nothing moves until it can");
    scan({{fl, G, zed}, {ft, G, taken}});
    check(read(srm(zed)) == "80 hours", "then they do");

    // The index can't be written: nothing moves.
#ifdef __linux__
    fresh();
    write(srm(later), "80 hours");
    write(srm(taken), "somebody's");
    scan({{fl, G, later}});
    {
        GameIndex index(dir);
        const FullDisk full(10);
        index.reconcile({{fl, G, taken}});
    }
    check(read(srm(later)) == "80 hours" && read(srm(taken)) == "somebody's", "full disk: nothing moves");
    scan({{fl, G, taken}});
    check(read(srm(taken)) == "80 hours", "and does as soon as there is room");
#endif

    // Stopped after any number of the moves (a crash), then started again:
    // the files are put as they would be at that moment, with the index
    // written before the first of them.
    bool resumed = true;
    for (int stop = 0; stop <= 4; ++stop) {
        fresh();
        write(srm(later), "80 hours");
        write(st(later), "its state");
        write(srm(taken), "somebody's");
        write(st(taken), "somebody's state");
        scan({{fl, G, later}});
        // (The first move is struck off before the second begins.)
        const QByteArray first = R"x({"system":"gba","from":"Taken","to":"Taken (other save)","other":true},)x";
        write(dir + QStringLiteral("/library.json"),
              R"x({"version":1,"games":{"f-later":{"system":"gba","name":"Taken"}},"moves":[)x" + (stop > 2 ? QByteArray() : first)
                  + R"x({"system":"gba","from":"Later","to":"Taken","other":false}]})x");
        const QString states = dir + QStringLiteral("/gba/States/");
        const std::function<void()> moves[] = {[&] { QFile::rename(srm(taken), srm(aside)); },
                                               [&] { QDir().rename(states + taken, states + aside); },
                                               [&] { QFile::rename(srm(later), srm(taken)); },
                                               [&] { QDir().rename(states + later, states + taken); }};
        for (int i = 0; i < stop; ++i)
            moves[i]();
        scan({{fl, G, taken}});
        resumed = resumed && read(srm(taken)) == "80 hours" && read(st(taken)) == "its state" && read(srm(aside)) == "somebody's"
                  && read(st(aside)) == "somebody's state" && !QFile::exists(srm(later)) && !QFile::exists(states + later);
        resumed = resumed && scan({{fl, G, taken}}).isEmpty();
    }
    check(resumed, "stopped after any of the moves: the next start finishes, nothing mixed");

    // A move stuck halfway (one file name too long for the disk), the game renamed again, over another save.
    fresh();
    write(srm(later), "80 hours");
    write(st(later), "its state");
    write(srm(zed), "somebody's");
    scan({{fl, G, later}});
    const QString longName(245, u'x');
    write(dir + QStringLiteral("/gba/Later.a-long-ending"), "extra");
    scan({{fl, G, longName}});
    check(read(srm(longName)) == "80 hours" && QFile::exists(dir + QStringLiteral("/gba/Later.a-long-ending")), "(half of a set has moved)");
    scan({{fl, G, zed}});
    check(read(srm(zed)) == "80 hours" && read(st(zed)) == "its state" && read(dir + QStringLiteral("/gba/Zed.a-long-ending")) == "extra"
              && read(srm(QStringLiteral("Zed (other save)"))) == "somebody's",
          "renamed again: both halves together again, the other save aside");

    // Played under the new name before the saves could follow.
    fresh();
    write(srm(later), "80 hours");
    scan({{fl, G, later}});
    write(srm(taken), "two minutes");
    scan({{fl, G, taken}});
    check(read(srm(taken)) == "80 hours" && read(srm(aside)) == "two minutes", "played before the scan: both kept, its own in use");
}

// A disc image that can't be read to the end has no fingerprint.
static void fingerprints()
{
    struct Disc : QIODevice {
        qint64 length, readable; // reads beyond `readable` come short, as from a failing disk
        Disc(qint64 l, qint64 r) : length(l), readable(r) { open(QIODevice::ReadOnly | QIODevice::Unbuffered); }
        qint64 size() const override { return length; }
        qint64 readData(char *out, qint64 max) override
        {
            const qint64 n = std::min(max, readable - pos());
            if (n <= 0)
                return -1;
            memset(out, int(pos() >> 24) & 0x7f, size_t(n));
            return n;
        }
        qint64 writeData(const char *, qint64) override { return -1; }
    };
    const qint64 size = 700LL << 20, part = 16LL << 20;
    auto print = [size](qint64 readable) {
        Disc d(size, readable);
        return contentFingerprint(d, size);
    };
    check(print(size).startsWith(u"p:") && print(size) == print(size), "a large disc image has its fingerprint");
    check(print(part - 1).isEmpty(), "its start can't be read whole: none");
    check(print(size - part).isEmpty() && print(size - 1).isEmpty(), "nor its end: none, not a wrong one");
}

#ifdef __linux__
#include <sys/resource.h>

static pid_t child()
{
    QDirIterator it(QStringLiteral("/proc/self/task"), QDir::Dirs | QDir::NoDotAndDotDot);
    while (it.hasNext())
        if (const int pid = read(it.next() + QStringLiteral("/children")).split(' ').first().toInt())
            return pid;
    return 0;
}
#endif

static bool wait(const std::function<bool()> &done, int ms)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return done();
}

static void played(const QString &dir, const QString &emuji, const QString &core)
{
    const QString cores = dir + QStringLiteral("/cores"), data = dir + QStringLiteral("/Saves"), log = dir + QStringLiteral("/loaded");
    QDir().mkpath(cores);
    QFile::copy(core, cores + QStringLiteral("/mgba") + platform::coreSuffix());
    qputenv("EMUJI_CORE_HOST", emuji.toLocal8Bit());
    qputenv("EMUJI_CORE_DIR", cores.toLocal8Bit());
    qputenv("EMUJI_DATA_DIR", data.toLocal8Bit());
    qputenv("XDG_DATA_HOME", (dir + QStringLiteral("/share")).toLocal8Bit());
    qputenv("FAKE_LOG", log.toLocal8Bit());
    qputenv("SDL_AUDIODRIVER", "dummy");
    const QString game = dir + QStringLiteral("/Game.gba");
    write(game, QByteArray(1024, 'g'));
    const QString states = data + QStringLiteral("/gba/States/Game"), srm = data + QStringLiteral("/gba/Game.srm");
    auto set = [&states] {
        QList<QByteArray> all;
        for (const char *f : {"auto.state", "auto.manifest", "auto.png", "slot1.state", "slot1.core", "slot1.png"})
            all << read(states + u'/' + QLatin1String(f));
        return all;
    };

    QStringList said;
#ifdef __linux__
    std::signal(SIGXFSZ, SIG_IGN); // the core host inherits it
#endif
    Emulator emu;
    int saved = -1;
    QObject::connect(&emu, &Emulator::message, [&said](const QString &m) { said << m; });
    // (Not on this computer either: asked for. Nothing answers here.)
    QObject::connect(&emu, &Emulator::olderCoreNeeded, &emu, [&said](const QString &, const QString &, const QString &) { said << QStringLiteral("another version"); });
    QObject::connect(&emu, &Emulator::stateSaved, [&saved](const QString &, bool ok) { saved = ok; });
    auto play = [&](const char *version) {
        qputenv("FAKE_VERSION", version);
        said.clear();
        saved = -1;
        const bool ok = emu.start(game, false);
        wait([&emu] { return !emu.currentFrame().isNull(); }, 20000); // (a busy machine takes seconds)
        QElapsedTimer t;
        t.start();
        wait([&t] { return t.elapsed() > 1200; }, 3000);
        return ok && emu.running();
    };

    // Version 1 leaves a resume point and a quick save.
    check(play("1"), "a game runs");
    emu.saveState(1);
    wait([&saved] { return saved >= 0; }, 20000);
    emu.stopAndWait();
    const auto first = set();
    if (saved != 1 || first.contains(QByteArray()))
        std::printf("     (saved %d, missing: %d)\n", saved, int(first.indexOf(QByteArray())));
    check(saved == 1 && !first.contains(QByteArray()), "quick save and resume point written, with their notes and pictures");
    check(resume::madeBy(states, QStringLiteral("auto")) == u"fakesave 1", "the resume point names version 1");

    // Version 2: neither can be loaded, from the saves window either.
    check(play("2"), "the emulator is updated");
    for (const char *name : {"auto", "slot1"}) {
        said.clear();
        emu.loadStateNamed(QLatin1String(name));
        wait([&said] { return !said.isEmpty(); }, 20000);
        check(said.value(0).contains(u"another version") && !QFile::exists(log),
              name[0] == 'a' ? "a resume point of version 1 is refused" : "a quick save of version 1 is refused");
    }

#ifdef __linux__
    // The disk fills up while playing: small files still fit, states don't.
    emu.saveState(1);
    saved = -1;
    wait([&saved] { return saved >= 0; }, 20000);
    const auto before = set();
    const rlimit small{4096, RLIM_INFINITY};
    check(child() > 0 && prlimit(child(), RLIMIT_FSIZE, &small, nullptr) == 0, "(the disk of the core host is full)");
    saved = -1;
    emu.saveState(1);
    wait([&saved] { return saved >= 0; }, 20000);
    check(saved == 0 && set() == before, "full disk: the quick save is as it was, picture included");
    said.clear();
    emu.stopAndWait();
    check(set() == before, "full disk at the end: the resume point is as it was, all of it");
    check(said.join(u' ').contains(u"resume point could not be saved"), "and it is said");
    check(read(srm).size() == 1024, "the game's own save, small, is written");
#else
    // (There, the resume point is still version 1's. Here, one is made.)
    emu.stopAndWait();
    play("1");
    emu.stopAndWait();
#endif

    // The same version again: loads.
    check(play("1"), "version 1 again");
    emu.loadStateNamed(QStringLiteral("auto"));
    check(wait([&log] { return QFile::exists(log); }, 20000), "its own resume point is loaded");
    emu.stopAndWait();

    // An emulator with less battery memory than the save has.
    const QByteArray big = QByteArray(32768, 'S');
    write(srm, big);
    qputenv("FAKE_SRAM", "8192");
    check(play("1"), "an emulator with a smaller save memory");
    emu.stopAndWait();
    check(read(srm).size() == 8192 && read(srm).mid(1, 100) == QByteArray(100, 'S'), "it reads what it can and writes its own size");
    check(read(srm + QStringLiteral("-32768")) == big, "the whole original is kept beside");
    qunsetenv("FAKE_SRAM");

    // A save that is there and can't be read (here: a folder in its place).
    const QString other = dir + QStringLiteral("/Other.gba"), otherSrm = data + QStringLiteral("/gba/Other.srm");
    write(other, QByteArray(1024, 'o'));
    QDir().mkpath(otherSrm);
    said.clear();
    emu.start(other, false);
    // (What it hasn't read when it ends must not take away what it said.)
    for (int i = 0; i < 20; ++i)
        emu.setDisplayRate(50 + i);
    QThread::msleep(1500); // it is over before anything of it is read
    check(wait([&emu] { return !emu.running(); }, 10000) && emu.errorString().contains(u"can't be read") && QFileInfo(otherSrm).isDir(),
          "a save that can't be read: the game isn't started, and it is said why");
    if (!emu.errorString().contains(u"can't be read"))
        std::printf("     running %d, error: %s\n", emu.running(), qPrintable(emu.errorString()));
    QDir().rmdir(otherSrm);

    // An emulator that shows its save memory late never got the save.
    const QByteArray kept(1024, 'K');
    write(srm, kept);
    qputenv("FAKE_LATE", "1");
    check(play("1"), "an emulator whose save memory comes late");
    emu.stopAndWait();
    qunsetenv("FAKE_LATE");
    check(read(srm + QStringLiteral("-1024")) == kept, "the save it was not given is kept in a copy");

    // An emulator that writes its own memory card while closing.
    const QString card = dir + QStringLiteral("/card");
    qputenv("FAKE_CARD", card.toLocal8Bit());
    check(play("1"), "an emulator that takes three seconds to close");
    emu.stop();
    check(wait([&emu] { return !emu.running(); }, 15000) && read(card) == "whole", "game closed: its memory card is written");
    QFile::remove(card);
    check(play("1"), "again");
    emu.stopAndWait();
    check(read(card) == "whole", "Emuji closed: too");
    qunsetenv("FAKE_CARD");
}

// The files of a game are read while it is played, never while it closes.
static void prints(const QString &dir)
{
    const QString cue = dir + QStringLiteral("/Game.cue"), states = dir + QStringLiteral("/States");
    QByteArray list;
    QStringList tracks;
    for (int i = 1; i <= 3; ++i) { // (sparse: 40 MB each)
        tracks << dir + QStringLiteral("/Track %1.bin").arg(i);
        write(tracks.last(), "track " + QByteArray::number(i));
        QFile::resize(tracks.last(), 40 << 20);
        list += "FILE \"Track " + QByteArray::number(i) + ".bin\" BINARY\n";
    }
    write(cue, list);
    auto noted = [&](const QByteArray &manifest) {
        int n = 0;
        for (const QJsonValue &v : QJsonDocument::fromJson(manifest).object().value(QStringLiteral("files")).toArray())
            n += v.toObject().contains(QStringLiteral("print"));
        return n;
    };
    QElapsedTimer t;
    t.start();
    QByteArray early;
    {
        const resume::Prints p(cue, states, 60000);
        early = resume::build(cue, QStringLiteral("c"), &p);
    }
    std::printf("     (%lld ms)\n", static_cast<long long>(t.elapsed()));
    check(noted(early) == 0 && t.elapsed() < 1000, "closed at once: nothing is read, nor waited for");
    write(resume::statePath(states), state::pack("s", resume::noteFor(QStringLiteral("c"), early), {}));
    check(resume::check(states, cue, QStringLiteral("c")) == resume::Status::Valid, "and its resume point is good");
    QByteArray full;
    {
        resume::Prints p(cue, states, 0, 0);
        p.wait();
        full = resume::build(cue, QStringLiteral("c"), &p);
    }
    check(noted(full) == 4 && full == resume::build(cue, QStringLiteral("c")), "played for a while: all of them, the same as ever");
    write(resume::statePath(states), state::pack("s", resume::noteFor(QStringLiteral("c"), full), {}));
    {
        const resume::Prints p(cue, states, 60000);
        check(resume::build(cue, QStringLiteral("c"), &p) == full, "the next time they are known already");
    }
    QFile f(tracks[1]);
    f.open(QIODevice::ReadWrite);
    f.setFileTime(QDateTime::fromSecsSinceEpoch(1700000000), QFileDevice::FileModificationTime);
    f.close();
    check(resume::check(states, cue, QStringLiteral("c")) == resume::Status::Valid, "a copy without its date: still the same game");
    const resume::Prints p(cue, states, 60000);
    check(noted(resume::build(cue, QStringLiteral("c"), &p)) == 3, "but a file with another date is read again");
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir tmp;
    QDir().mkpath(tmp.filePath(QStringLiteral("files")));
    files(tmp.filePath(QStringLiteral("files")));
    interrupted(tmp.filePath(QStringLiteral("mixed")));
    playlists(tmp.filePath(QStringLiteral("lists")));
    renames(tmp.filePath(QStringLiteral("names")));
    conflicts(tmp.filePath(QStringLiteral("taken")));
    fingerprints();
    prints(tmp.filePath(QStringLiteral("prints")));
    if (argc == 3)
        played(tmp.filePath(QStringLiteral("play")), app.arguments().at(1), app.arguments().at(2));
    return bad ? 1 : 0;
}
