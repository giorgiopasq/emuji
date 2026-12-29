// SPDX-License-Identifier: GPL-3.0-or-later
#include "FolderMover.h"

#include "Settings.h"
#include "core/Background.h"
#include "core/Platform.h"
#include "core/SavesLock.h"
#include "library/GameIdentity.h"
#include "library/LibraryModel.h"
#include "saves/SaveKeeper.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QLoggingCategory>
#include <QPointer>
#include <QSettings>
#include <QStandardPaths>
#include <QStorageInfo>

#include <algorithm>
#include <filesystem>

Q_LOGGING_CATEGORY(lcMove, "emuji.move")

namespace fs = std::filesystem;

namespace emuji {

namespace {

const QString kRoot = QStringLiteral("folders/root");
// A move going on: what it is at, from where, to where.
const QString kAt = QStringLiteral("move/at");
const QString kFrom = QStringLiteral("move/from");
const QString kTo = QStringLiteral("move/to");
// The copy, until it is whole.
const QString kCopying = QStringLiteral(".emuji-moving");

fs::path native(const QString &p)
{
#ifdef _WIN32
    return fs::path(QDir::toNativeSeparators(p).toStdWString());
#else
    return fs::path(QFile::encodeName(p).toStdString());
#endif
}

bool isLink(const QFileInfo &fi) { return fi.isSymLink() || fi.isJunction(); }
bool there(const QString &p) { const QFileInfo fi(p); return fi.exists() || isLink(fi); }

bool rename(const QString &from, const QString &to)
{
    std::error_code e;
    if (there(to))
        return false;
    fs::rename(native(from), native(to), e);
    return !e;
}

bool note(const QString &at, const QString &from, const QString &to, const QString &root = {})
{
    QSettings s;
    s.setValue(kAt, at);
    s.setValue(kFrom, from);
    s.setValue(kTo, to);
    if (!root.isEmpty())
        s.setValue(kRoot, root);
    s.sync();
    return s.status() == QSettings::NoError;
}

void noteDone()
{
    QSettings s;
    s.remove(QStringLiteral("move"));
    s.sync();
}

// What goes: all of a folder that is Emuji's, only Emuji's own three of one
// with another name (it may be anything, the user's home too). The big folders
// first: if they can't change name, nothing else has.
QStringList entriesOf(const QString &root)
{
    QStringList own{QStringLiteral("Games"), QStringLiteral("Saves"), QStringLiteral("Bios")};
    own.removeIf([&](const QString &n) { return !there(root + u'/' + n); });
    if (QDir(root).dirName() != u"Emuji")
        return own;
    for (const QString &n : QDir(root).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
        if (!own.contains(n) && n != kCopying)
            own << n;
    return own;
}

bool removeLink(const QString &path)
{
    std::error_code e;
    return fs::remove(native(path), e); // a junction too: never what it points to
}

// Of a copy of ours. Links are removed, not followed.
void removeTree(const QString &path)
{
    const QFileInfo fi(path);
    if (isLink(fi)) {
        removeLink(path);
    } else if (fi.isDir()) {
        for (const QString &n : QDir(path).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
            removeTree(path + u'/' + n);
        QDir().rmdir(path);
    } else {
        QFile::remove(path);
    }
}

struct Item {
    QString path; // from the root
    enum { Folder, File, Link } kind;
    qint64 size = 0;
    qint64 date = 0; // ms, as it was copied
    QString stamp;   // what the system says of it then, that no program can put back
};

qint64 dateOf(const QFileInfo &fi) { return fi.lastModified().toMSecsSinceEpoch(); }
bool isLock(const QString &name) { return name == u".emuji.lock" || name == u".playing.lock"; }

// Everything below, links as links. False, and what it is, if something can't
// be read: it would be missing from the copy.
bool gather(const QString &root, const QString &path, QList<Item> *out, QString *bad)
{
    const QFileInfo fi(root + u'/' + path);
    if (isLink(fi)) {
        out->append({path, Item::Link});
        return true;
    }
    if (!fi.isDir()) {
        // (Not the locks of the saves: made again, and on Windows nobody can
        // read one that is held, by this Emuji too.)
        if (fi.isFile() && !isLock(fi.fileName()))
            out->append({path, Item::File, fi.size(), dateOf(fi)});
        return true; // (a socket, a pipe: nothing to keep)
    }
    out->append({path, Item::Folder});
    std::error_code e;
    fs::directory_iterator it(native(root + u'/' + path), e);
    for (; !e && it != fs::directory_iterator(); it.increment(e)) {
#ifdef _WIN32
        const QString name = QString::fromStdWString(it->path().filename().wstring());
#else
        const std::string raw = it->path().filename().string();
        const QString name = QFile::decodeName(raw.c_str());
        if (QFile::encodeName(name).toStdString() != raw) {
            *bad = path + u'/' + name;
            return false;
        }
#endif
        if (!gather(root, path + u'/' + name, out, bad))
            return false;
    }
    if (e)
        *bad = path;
    return !e;
}

bool copyFile(const QString &from, const QString &to, Item *item, const std::function<bool(qint64)> &more)
{
    QFile in(from), out(to);
    if (!in.open(QIODevice::ReadOnly) || !out.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return false;
    const qint64 size = in.size();
    // Read before the content: changed while it is copied, it won't be the same.
    const QDateTime date = QFileInfo(from).lastModified();
    item->date = date.toMSecsSinceEpoch();
    item->stamp = fileStamp(from);
    QByteArray buffer(4 * 1024 * 1024, Qt::Uninitialized);
    qint64 total = 0;
    while (true) {
        const qint64 n = in.read(buffer.data(), buffer.size());
        if (n < 0 || (n > 0 && out.write(buffer.constData(), n) != n))
            return false;
        if (n == 0)
            break;
        total += n;
        if (!more(n))
            return false;
    }
    if (total != size || !out.flush())
        return false;
    out.setPermissions(in.permissions() | QFile::WriteOwner); // where the disk knows them
    const bool dated = out.setFileTime(date, QFileDevice::FileModificationTime);
    out.close();
    return dated && out.error() == QFileDevice::NoError && QFileInfo(to).size() == size;
}

bool sameContent(const QString &a, const QString &b)
{
    QFile fa(a), fb(b);
    return fa.open(QIODevice::ReadOnly) && fb.open(QIODevice::ReadOnly) && fa.readAll() == fb.readAll() && fa.error() == QFile::NoError
           && fb.error() == QFile::NoError;
}

// Links of Emuji's own, made again at every start of a game: the firmware in a
// console's storage, an emulator's cache.
bool isOwnLink(const QString &target, const QString &root)
{
    return target.startsWith(root + u'/') || target.startsWith(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/emuji/"));
}

bool copyLink(const QString &from, const QString &to, const QString &root, const QString &newRoot)
{
    const QFileInfo fi(from);
    QString target = QDir::cleanPath(fi.isJunction() ? fi.junctionTarget() : fi.symLinkTarget());
    const bool own = isOwnLink(target, root);
    if (target.startsWith(root + u'/'))
        target = newRoot + target.mid(root.size());
    return (fi.isJunction() ? platform::ensureLink(target, to, true) : QFile::link(target, to)) || own;
}

// The folder of before, once nobody needs it: what was copied goes, one by one,
// and a folder only if nothing is left in it. Something else may have written
// there in the meantime (a cloud's program, another computer): what is new, or
// isn't what was copied any more, is the only one there is. It stays, and is
// said.
QStringList leave(const QString &from, const QList<Item> &items, const QStringList &entries)
{
    for (auto i = items.crbegin(); i != items.crend(); ++i) {
        const QString path = from + u'/' + i->path;
        const QFileInfo fi(path);
        if (i->kind == Item::Link) {
            if (isLink(fi))
                removeLink(path);
        } else if (i->kind == Item::Folder) {
            for (const QString &lock : {QStringLiteral("/.emuji.lock"), QStringLiteral("/.playing.lock")})
                QFile::remove(path + lock);
            QDir().rmdir(path);
        } else if (!isLink(fi) && fi.isFile() && fi.size() == i->size && dateOf(fi) == i->date
                   && (i->stamp.isEmpty() || fileStamp(path) == i->stamp) && !QFile::remove(path)) {
            QFile::setPermissions(path, fi.permissions() | QFile::WriteOwner); // read only, on Windows
            QFile::remove(path);
        }
    }
    QStringList left;
    for (const QString &n : entries) {
        if (!there(from + u'/' + n))
            continue;
        QList<Item> rest;
        QString bad;
        gather(from, n, &rest, &bad);
        const auto file = std::find_if(rest.cbegin(), rest.cend(), [](const Item &i) { return i.kind != Item::Folder; });
        left << from + u'/' + (file != rest.cend() ? file->path : bad.isEmpty() ? n : bad);
    }
    QDir().rmdir(from); // if nothing else is in it
    return left;
}

// On the same disk nothing is copied, so a link written with its whole address
// still says the old place: those within the folder are written again.
void followLinks(const QString &from, const QString &to)
{
    QList<Item> items;
    QString bad;
    for (const QString &n : QDir(to).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
        gather(to, n, &items, &bad);
    for (const Item &i : std::as_const(items)) {
        const QString link = to + u'/' + i.path;
        const QFileInfo fi(link);
        if (i.kind != Item::Link)
            continue;
        const QString target = QDir::cleanPath(fi.isJunction() ? fi.junctionTarget() : fi.symLinkTarget());
        if (!target.startsWith(from + u'/'))
            continue;
        const QString now = to + target.mid(from.size());
        if (fi.isJunction()) {
            platform::ensureLink(now, link, true);
        } else if (const QString fresh = link + QStringLiteral(".emuji-link"); !there(fresh) && QFile::link(now, fresh)) {
            // The new one first: whatever happens, there is one.
            std::error_code e;
            fs::rename(native(fresh), native(link), e);
        }
    }
}

QString whole(const QString &path)
{
    const QString c = QFileInfo(path).canonicalFilePath();
    return c.isEmpty() ? QDir::cleanPath(QFileInfo(path).absoluteFilePath()) : c;
}

// The nearest folder above that is there.
QString nearest(QString path)
{
    while (!QFileInfo(path).isDir() && QFileInfo(path).path() != path)
        path = QFileInfo(path).path();
    return path;
}

} // namespace

FolderMover::FolderMover(Settings *settings, LibraryModel *library, SaveKeeper *keeper, QObject *parent)
    : QObject(parent), m_settings(settings), m_library(library), m_keeper(keeper)
{
}

QString FolderMover::targetFor(const QString &location)
{
    const QDir dir(QDir::cleanPath(location));
    if (dir.dirName() == u"Emuji" || (dir.exists(QStringLiteral("Games")) && dir.exists(QStringLiteral("Saves"))))
        return dir.absolutePath();
    return dir.absoluteFilePath(QStringLiteral("Emuji"));
}

FolderMover::Result FolderMover::move(const QString &root, const QString &location, const std::atomic<bool> &stop,
                                      const std::function<void(double)> &progress, bool renaming)
{
    auto stopped = [&] { return stop || background::stopping(); };
    const QString from = whole(root);
    QString to = targetFor(location);
    const QString above = nearest(to);
    to = QDir::cleanPath(whole(above) + to.mid(above.size()));
    if (to == from)
        return {End::SamePlace};
    if (to.startsWith(from + u'/'))
        return {End::Inside};
    if (there(to) && !(QFileInfo(to).isDir() && QDir(to).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot)))
        return {End::Taken};
    if (!saves::claim(from + QStringLiteral("/Saves")))
        return {End::InUse};
    const QStringList entries = entriesOf(from);
    const bool made = !there(to);
    if (!QDir().mkpath(to) || !QFileInfo(to).isWritable())
        return {End::CannotWrite};
    qCInfo(lcMove) << "Moving the Emuji folder from" << from << "to" << to;
    // A link to the folder, where the settings had it, points to nothing after.
    auto forgetLink = [&] {
        if (const QFileInfo fi(root); isLink(fi) && !fi.exists())
            removeLink(root);
    };

    // The same disk: the folders change place, and the first one to refuse
    // says that it isn't the same disk.
    if (renaming && note(QStringLiteral("renaming"), from, to)) {
        saves::letGo(); // on Windows an open file keeps its folder where it is
        qsizetype n = 0;
        while (n < entries.size() && rename(from + u'/' + entries.at(n), to + u'/' + entries.at(n)))
            ++n;
        if (n == entries.size() && note(QStringLiteral("renaming"), from, to, to)) {
            followLinks(from, to);
            noteDone();
            QDir().rmdir(from);
            forgetLink();
            qCInfo(lcMove) << "Moved, on the same disk";
            return {};
        }
        QString stuck;
        while (n-- > 0)
            if (!rename(to + u'/' + entries.at(n), from + u'/' + entries.at(n)))
                stuck = entries.at(n);
        if (!stuck.isEmpty()) // the note stays: the next start puts them together
            return {End::CannotCopy, stuck};
        note({}, from, to, root);
        noteDone();
        if (!saves::claim(from + QStringLiteral("/Saves")))
            return {End::InUse};
    }

    // Another disk.
    const QString part = to + u'/' + kCopying;
    auto giveUp = [&](Result r) {
        removeTree(part);
        if (made)
            QDir().rmdir(to);
        noteDone();
        qCInfo(lcMove) << "Not moved:" << int(r.end) << r.detail << r.needed << r.available;
        return r;
    };
    QList<Item> items;
    QString bad;
    for (const QString &n : entries)
        if (!gather(from, n, &items, &bad))
            return giveUp({End::CannotCopy, bad});
    qint64 total = 0, done = 0;
    const QStorageInfo disk(to);
    const bool fat = QList<QByteArray>{"vfat", "msdos", "FAT32", "FAT"}.contains(disk.fileSystemType());
    for (const Item &i : items) {
        total += i.size;
        if (fat && i.size >= (qint64(4) << 30))
            return giveUp({End::BigFile, i.path});
    }
    const qint64 needed = total + items.size() * 4096 + (qint64(64) << 20);
    if (disk.bytesAvailable() < needed)
        return giveUp({End::NoSpace, {}, needed, disk.bytesAvailable()});
    if (!note(QStringLiteral("copying"), from, to) || !QDir().mkpath(part))
        return giveUp({End::CannotWrite});
    QElapsedTimer t;
    t.start();
    qint64 told = -1000;
    auto more = [&](qint64 n) {
        done += n;
        if (progress && t.elapsed() - told > 100) {
            told = t.elapsed();
            progress(total > 0 ? double(done) / double(total) : 1);
        }
        return !stopped();
    };
    for (Item &i : items) {
        const QString a = from + u'/' + i.path, b = part + u'/' + i.path;
        const bool ok = i.kind == Item::Folder ? QDir().mkpath(b)
            : i.kind == Item::Link             ? copyLink(a, b, from, to)
                                               : copyFile(a, b, &i, more);
        if (stopped())
            return giveUp({End::Stopped});
        if (!ok)
            return giveUp({End::CannotCopy, i.path});
    }
    if (!platform::writeOut(part))
        return giveUp({End::CannotWrite});
    // Whole. From here on the next start would go on, not back.
    if (!note(QStringLiteral("copied"), from, to))
        return giveUp({End::CannotWrite});
    saves::letGo();
    for (qsizetype n = 0; n < entries.size(); ++n)
        if (!rename(part + u'/' + entries.at(n), to + u'/' + entries.at(n))) {
            while (n-- > 0)
                removeTree(to + u'/' + entries.at(n));
            return giveUp({End::CannotWrite});
        }
    QDir().rmdir(part);
    platform::writeOut(to);
    if (!note(QStringLiteral("leaving"), from, to, to)) {
        for (const QString &n : entries)
            removeTree(to + u'/' + n);
        return giveUp({End::CannotWrite});
    }
    qCInfo(lcMove) << "Moved, copied to another disk:" << items.size() << "items," << total << "bytes in" << t.elapsed() << "ms";
    Result r;
    r.left = leave(from, items, entries);
    if (!r.left.isEmpty())
        qCWarning(lcMove) << "Left in the old folder, new or changed since, or not to be deleted:" << r.left.first(qMin<qsizetype>(r.left.size(), 20));
    noteDone();
    forgetLink();
    return r;
}

void FolderMover::recover()
{
    const QSettings s;
    const QString at = s.value(kAt).toString(), from = s.value(kFrom).toString(), to = s.value(kTo).toString();
    if (at.isEmpty() || from.isEmpty() || to.isEmpty())
        return;
    qCInfo(lcMove) << "A move cut short," << at << "from" << from << "to" << to;
    if (at == u"renaming" || at == u"copied") {
        // Everything is on that disk, part here and part there: brought together.
        const QString rest = at == u"renaming" ? from : to + u'/' + kCopying;
        if (!QFileInfo(to).isDir())
            return; // the disk isn't here now: at the next start
        QStringList names = at == u"renaming" ? entriesOf(from)
                                              : QDir(rest).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
        for (const QString &n : std::as_const(names))
            // (There already: moved before, and something else has made another
            // one here since. That stays.)
            if (!there(to + u'/' + n) && !rename(rest + u'/' + n, to + u'/' + n)) {
                qCWarning(lcMove) << "Still can't move" << n;
                return;
            }
        if (!QFileInfo(to + QStringLiteral("/Games")).isDir() || !note(at, from, to, to))
            return;
        if (at == u"renaming")
            followLinks(from, to);
        QDir().rmdir(rest);
        // (Copied: the old folder stays, it isn't known what was done with it since.)
    } else if (at == u"copying") {
        removeTree(to + u'/' + kCopying);
        QDir().rmdir(to); // if nothing else is in it
    } else if (at == u"leaving") {
        // Of what is still there, what is the same in the new folder.
        const QStringList entries = entriesOf(from);
        QList<Item> items;
        QString bad;
        for (const QString &n : entries)
            gather(from, n, &items, &bad);
        items.removeIf([&](const Item &i) {
            const QFileInfo copy(to + u'/' + i.path);
            // (Saves are compared whole: small, and nothing else tells one
            // written since with the same size and date.)
            return i.kind == Item::File ? !copy.isFile() || copy.size() != i.size || dateOf(copy) != i.date
                                              || (i.path.startsWith(u"Saves/") && i.size <= (qint64(64) << 20) && !sameContent(from + u'/' + i.path, copy.filePath())) : i.kind == Item::Link && !there(copy.filePath());
        });
        leave(from, items, entries);
    }
    noteDone();
}

QString FolderMover::explain(const Result &r, const QString &target)
{
    const QLocale l;
    switch (r.end) {
    case End::Moved:
        return r.left.isEmpty() ? QString() : tr("Moved. Something is still in the old folder, because it changed in the meantime or couldn't be deleted: %1").arg(QDir::toNativeSeparators(r.left.first()));
    case End::Stopped: return {};
    case End::SamePlace: return tr("The Emuji folder is there already.");
    case End::Inside: return tr("The Emuji folder can't go inside itself. Choose another place.");
    case End::Taken: return tr("There is already an Emuji folder there: %1. To use that one, there is “Change…”.").arg(QDir::toNativeSeparators(target));
    case End::NoSpace:
        return tr("There isn't enough space there: %1 are needed, %2 are free. Nothing was moved.")
            .arg(l.formattedDataSize(r.needed, 1, QLocale::DataSizeSIFormat), l.formattedDataSize(r.available, 1, QLocale::DataSizeSIFormat));
    case End::BigFile: return tr("That disk (FAT32) can't hold files over 4 GB, and there is one: %1. Nothing was moved.").arg(r.detail);
    case End::InUse: return tr("Another Emuji is using the folder. Close it and try again.");
    case End::CannotWrite: return tr("That place can't be written to. Nothing was moved.");
    case End::CannotCopy: return tr("“%1” could not be moved: your Emuji folder stays where it was.").arg(r.detail);
    }
    return {};
}

void FolderMover::moveTo(const QString &location)
{
    if (m_busy || location.isEmpty())
        return;
    m_busy = true;
    m_stop = false;
    m_progress = -1;
    m_target = QDir::cleanPath(location);
    Q_EMIT changed();
    // Nobody else in the folder: the sync, the scan, the covers.
    m_library->standStill();
    if (!m_keeper->hold()) {
        m_keeper->release();
        m_busy = false;
        Q_EMIT changed();
        Q_EMIT finished(false, tr("Emuji is still working on your saves. Try again in a moment."));
        return;
    }
    QElapsedTimer t;
    t.start();
    while (background::running() > 0 && t.elapsed() < 5000) // (one may never end)
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents | QEventLoop::WaitForMoreEvents, 50);
    background::run([self = QPointer<FolderMover>(this), this, from = m_settings->rootDir(), location] {
        // (The app outlives this: it waits for it, or leaves without undoing.)
        const Result r = move(from, location, m_stop, [self](double p) {
            QMetaObject::invokeMethod(qApp, [self, p] {
                if (self) {
                    self->m_progress = p;
                    Q_EMIT self->changed();
                }
            }, Qt::QueuedConnection);
        });
        QMetaObject::invokeMethod(qApp, [self, r, location] {
            if (!self)
                return;
            const bool moved = r.end == End::Moved;
            const QString root = QSettings().value(kRoot).toString();
            if (moved)
                self->m_settings->setupFolders(root); // the paths of everything else
            self->m_busy = false;
            Q_EMIT self->changed();
            self->m_library->rescan(self->m_settings->gamesDir());
            self->m_keeper->release();
            Q_EMIT self->finished(moved, explain(r, targetFor(location)));
        }, Qt::QueuedConnection);
    });
}

} // namespace emuji
