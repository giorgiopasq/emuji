// SPDX-License-Identifier: GPL-3.0-or-later
// "Move…": the Emuji folder to another place, whole or not at all.
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QTemporaryDir>

#include <cstdio>

#include "app/FolderMover.h"

using namespace emuji;
using End = FolderMover::End;

namespace {

void write(const QString &path, const QByteArray &data, int daysAgo = 0)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    f.open(QIODevice::WriteOnly);
    f.write(data);
    f.flush();
    f.setFileTime(QDateTime::currentDateTime().addDays(-daysAgo), QFileDevice::FileModificationTime);
}

// Every path, its date and content.
QStringList all(const QString &root)
{
    QStringList out;
    QDirIterator it(root, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QFileInfo fi(it.next());
        const QString rel = QDir(root).relativeFilePath(fi.absoluteFilePath());
        if (rel.endsWith(u".lock"))
            continue;
        QFile f(fi.filePath());
        out << rel + u' ' + (fi.isSymLink() ? QStringLiteral("link") : fi.isDir() ? QStringLiteral("dir")
            : QString::number(fi.lastModified().toSecsSinceEpoch()) + u' ' + (f.open(QIODevice::ReadOnly) ? QString::number(qHash(f.readAll())) : QString()));
    }
    out.sort();
    return out;
}

QString root() { return QSettings().value(QStringLiteral("folders/root")).toString(); }
void note(const QString &at, const QString &from, const QString &to)
{
    QSettings s;
    s.setValue(QStringLiteral("move/at"), at);
    s.setValue(QStringLiteral("move/from"), from);
    s.setValue(QStringLiteral("move/to"), to);
}

} // namespace

int main(int argc, char **argv)
{
    QTemporaryDir tmp;
    const QString w = QFileInfo(tmp.path()).canonicalFilePath();
    qputenv("HOME", QFile::encodeName(w + QStringLiteral("/home")));
    for (const char *v : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME"})
        qunsetenv(v);
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("emuji-test"));
    QCoreApplication::setApplicationName(QStringLiteral("mover"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, w + QStringLiteral("/conf"));
    int bad = 0;
    auto check = [&bad](bool ok, const char *what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        bad += ok ? 0 : 1;
    };
    const std::atomic<bool> go{false};
    auto make = [&](const QString &r) {
        write(r + QStringLiteral("/Games/Game Boy/Zèlda.gb"), "zelda", 400);
        write(r + QStringLiteral("/Games/PlayStation 3/Big/USRDIR/EBOOT.BIN"), QByteArray(9 * 1024 * 1024, 'x'), 30);
        write(r + QStringLiteral("/Saves/gb/Zèlda.srm"), "saved", 3);
        write(r + QStringLiteral("/Saves/library.json"), "{}", 2);
        write(r + QStringLiteral("/Bios/ps2/scph.bin"), "bios", 900);
        write(r + QStringLiteral("/Games/.hidden"), "h", 5);
        QDir().mkpath(r + QStringLiteral("/Games/Empty"));
#ifndef _WIN32
        QFile::link(r + QStringLiteral("/Bios/ps2/scph.bin"), r + QStringLiteral("/Saves/firmware"));
        QFile::link(w + QStringLiteral("/outside"), r + QStringLiteral("/Games/Elsewhere"));
#endif
        QSettings().setValue(QStringLiteral("folders/root"), r);
    };
    write(w + QStringLiteral("/outside/keep.gb"), "keep");

    for (const bool renaming : {true, false}) {
        const QString from = w + (renaming ? QStringLiteral("/a/Emuji") : QStringLiteral("/b/Emuji"));
        make(from);
        write(from + QStringLiteral("/notes.txt"), "mine");
        const QStringList before = all(from);
        const QString at = w + (renaming ? QStringLiteral("/to1") : QStringLiteral("/to2"));
        double last = 0;
        const auto r = FolderMover::move(from, at, go, [&](double p) { last = p; }, renaming);
        const QString to = at + QStringLiteral("/Emuji");
        if (r.end != End::Moved)
            std::printf("     stopped at %s (%d)\n", qPrintable(r.detail), int(r.end));
        check(r.end == End::Moved && r.left.isEmpty() && root() == to, renaming ? "same disk: moved, and the settings say where" : "another disk: moved, and the settings say where");
        check(all(to) == before, "everything there, with its date");
        check(!QFileInfo::exists(from), "nothing left of the old one");
        check(QFileInfo::exists(w + QStringLiteral("/outside/keep.gb")), "what a link pointed to: untouched");
        check(!QSettings().contains(QStringLiteral("move/at")), "nothing left to finish");
        check(renaming || last > 0, "progress told while copying");
#ifndef _WIN32
        check(QFile::symLinkTarget(to + QStringLiteral("/Saves/firmware")) == to + QStringLiteral("/Bios/ps2/scph.bin"), "a link within the folder: to the new place");
#endif
    }

    // Something else writes in the folder while it is copied (a cloud's program):
    // what isn't in the new place stays in the old one.
    {
        const QString from = w + QStringLiteral("/live/Emuji"), to = w + QStringLiteral("/to3/Emuji");
        make(from);
        const QString late = from + QStringLiteral("/Saves/gb/late.srm"), changed = from + QStringLiteral("/Games/Game Boy/Zèlda.gb");
        bool once = false;
        QString same;
        const auto r = FolderMover::move(from, w + QStringLiteral("/to3"), go, [&](double) {
            if (once)
                return;
            once = true;
            write(late, "a save from another computer");
            write(changed, "ZELDA");
            write(from + QStringLiteral("/Saves/library.json"), "[]");
            // The one being copied right now, whichever it is.
            QDirIterator part(to + QStringLiteral("/.emuji-moving"), QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
            if (part.hasNext())
                same = QDir(to + QStringLiteral("/.emuji-moving")).relativeFilePath(part.next());
            QFile f(from + u'/' + same);
            const QDateTime date = QFileInfo(f).lastModified();
            if (f.open(QIODevice::ReadWrite)) {
                f.write("!");
                f.flush();
                f.setFileTime(date, QFileDevice::FileModificationTime);
            }
        }, false);
        check(once && r.end == End::Moved && root() == to, "written to while it is copied: moved");
        check(QFileInfo::exists(late) && !QFileInfo::exists(to + QStringLiteral("/Saves/gb/late.srm")), "the new file is still where it was written");
        for (const auto &[file, now] : {std::pair{QStringLiteral("/Games/Game Boy/Zèlda.gb"), QByteArray("ZELDA")}, {QStringLiteral("/Saves/library.json"), QByteArray("[]")}}) {
            QFile a(from + file), b(to + file);
            // (The one being copied may be one of these: then it begins with "!".)
            const QByteArray want = u'/' + same == file ? "!" + now.mid(1) : now;
            const bool here = a.open(QIODevice::ReadOnly) && a.readAll() == want, there = b.open(QIODevice::ReadOnly) && b.readAll() == want;
            check(here || there, "one that changed: as it is now, in one place or the other");
        }
        check(!r.left.isEmpty(), "and it is said");
        QFile kept(from + u'/' + same);
        check(!same.isEmpty() && kept.open(QIODevice::ReadOnly) && kept.read(1) == "!",
              "one that changed with the same size and date (a cloud's program keeps dates): not lost");
        check(!QFileInfo::exists(from + QStringLiteral("/Games/PlayStation 3")) && !QFileInfo::exists(from + QStringLiteral("/Bios")), "the rest of the old folder is gone");
    }

    // Refused, with nothing touched.
    {
        const QString from = w + QStringLiteral("/c/Emuji");
        make(from);
        const QStringList before = all(from);
        check(FolderMover::move(from, w + QStringLiteral("/c"), go).end == End::SamePlace, "where it is already: said");
        check(FolderMover::move(from, from, go).end == End::SamePlace, "itself: said");
        check(FolderMover::move(from, from + QStringLiteral("/Games/New"), go).end == End::Inside, "inside itself: refused");
        check(FolderMover::move(from, w + QStringLiteral("/to1"), go).end == End::Taken, "another Emuji folder there: refused");
        std::atomic<bool> stop{false};
        const auto r = FolderMover::move(from, w + QStringLiteral("/d"), stop, [&](double) { stop = true; }, false);
        check(r.end == End::Stopped && !QFileInfo::exists(w + QStringLiteral("/d/Emuji")), "cancelled: nothing left there");
        check(all(from) == before && root() == from, "refused or cancelled: the folder and the settings as they were");
#ifndef _WIN32
        if (QFile no(from + QStringLiteral("/Games/.hidden")); no.setPermissions({}) && !no.open(QIODevice::ReadOnly)) {
            const auto x = FolderMover::move(from, w + QStringLiteral("/d"), go, {}, false);
            check(x.end == End::CannotCopy && x.detail == u"Games/.hidden" && root() == from && !QFileInfo::exists(w + QStringLiteral("/d/Emuji")),
                  "a file that can't be read: named, nothing moved");
            no.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
        }
#endif
    }

    // A folder with another name: only what is Emuji's goes.
    {
        const QString from = w + QStringLiteral("/person");
        make(from);
        write(from + QStringLiteral("/thesis.odt"), "years of work");
        check(FolderMover::move(from, w + QStringLiteral("/e"), go).end == End::Moved && QFileInfo::exists(w + QStringLiteral("/e/Emuji/Saves/library.json"))
                  && QFileInfo::exists(from + QStringLiteral("/thesis.odt")) && !QFileInfo::exists(from + QStringLiteral("/Games")),
              "a folder that isn't only Emuji's: the rest stays");
    }

    // Cut short: what the next start does.
    {
        const QString from = w + QStringLiteral("/f/Emuji"), to = w + QStringLiteral("/g/Emuji");
        make(from);
        const QStringList before = all(from);
        QDir().mkpath(to);
        QDir().rename(from + QStringLiteral("/Games"), to + QStringLiteral("/Games"));
        note(QStringLiteral("renaming"), from, to);
        FolderMover::recover();
        check(all(to) == before && root() == to && !QFileInfo::exists(from), "cut short on the same disk: finished at the next start");

        write(w + QStringLiteral("/h/Emuji/.emuji-moving/Games/half.iso"), "ha");
        note(QStringLiteral("copying"), to, w + QStringLiteral("/h/Emuji"));
        FolderMover::recover();
        check(all(to) == before && root() == to && !QFileInfo::exists(w + QStringLiteral("/h/Emuji")), "cut short while copying: the half copy goes, the folder stays");

        const QString there = w + QStringLiteral("/i/Emuji");
        make(there + QStringLiteral("/.emuji-moving"));
        QSettings().setValue(QStringLiteral("folders/root"), to);
        note(QStringLiteral("copied"), to, there);
        FolderMover::recover();
        check(root() == there && QFileInfo::exists(there + QStringLiteral("/Saves/library.json")) && !QFileInfo::exists(there + QStringLiteral("/.emuji-moving")),
              "cut short with the copy whole: taken into use");

        // (The two folders have different games here: only one is in both.)
        const QString both = QStringLiteral("/Games/both.iso");
        for (const QString &r : {to, there}) {
            write(r + both, "same");
            QFile f(r + both);
            f.open(QIODevice::ReadWrite);
            f.setFileTime(QDateTime::fromSecsSinceEpoch(1700000000), QFileDevice::FileModificationTime);
        }
        write(to + QStringLiteral("/Saves/gb/newer.srm"), "only here");
        note(QStringLiteral("leaving"), to, there);
        FolderMover::recover();
        check(!QFileInfo::exists(to + both) && QFileInfo::exists(there + both) && QFileInfo::exists(to + QStringLiteral("/Saves/gb/newer.srm")) && root() == there,
              "cut short while deleting: what the new folder has too goes, the rest stays");
        check(!QSettings().contains(QStringLiteral("move/at")), "nothing left to finish");
    }
    std::printf("%s\n", bad ? "FAILED" : "all good");
    return bad ? 1 : 0;
}
