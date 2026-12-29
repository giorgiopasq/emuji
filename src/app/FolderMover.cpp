// SPDX-License-Identifier: GPL-3.0-or-later
#include "FolderMover.h"

#include "Settings.h"
#include "core/Background.h"
#include "core/Platform.h"
#include "core/SavesLock.h"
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
// The copy, until it is whole; and what is being deleted of the old folder.
const QString kCopying = QStringLiteral(".emuji-moving");
const QString kLeaving = QStringLiteral(".emuji-moved");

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
        if (!own.contains(n) && n != kLeaving)
            own << n;
    return own;
}

bool removeLink(const QString &path)
{
    std::error_code e;
    return fs::remove(native(path), e); // a junction too: never what it points to
}

// Links are removed, not followed.
void removeTree(const QString &path, QStringList *left = nullptr)
{
    const QFileInfo fi(path);
    if (isLink(fi)) {
        if (!removeLink(path) && left)
            *left << path;
        return;
    }
    if (fi.isDir()) {
        for (const QString &n : QDir(path).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
            removeTree(path + u'/' + n, left);
        if (!QDir().rmdir(path) && left && left->isEmpty())
            *left << path;
        return;
    }
    if (!there(path) || QFile::remove(path))
        return;
    QFile::setPermissions(path, QFile::permissions(path) | QFile::WriteOwner); // read only, on Windows
    if (!QFile::remove(path) && left)
        *left << path;
}

// The folder of before, once nobody needs it: out of the way at once, then
// deleted.
QStringList leave(const QString &from, const QStringList &entries)
{
    QStringList left;
    const QString away = from + u'/' + kLeaving;
    QDir().mkpath(away);
    for (const QString &n : entries)
        if (!rename(from + u'/' + n, away + u'/' + n))
            left << from + u'/' + n;
    removeTree(away, &left);
    QDir().rmdir(from); // if nothing else is in it
    return left;
}

struct Item {
    QString path; // from the root
    enum { Folder, File, Link } kind;
    qint64 size = 0;
};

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
        if (fi.isFile() && fi.fileName() != u".emuji.lock" && fi.fileName() != u".playing.lock")
            out->append({path, Item::File, fi.size()});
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

bool copyFile(const QString &from, const QString &to, const std::function<bool(qint64)> &more)
{
    QFile in(from), out(to);
    if (!in.open(QIODevice::ReadOnly) || !out.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return false;
    const qint64 size = in.size();
    const QDateTime date = QFileInfo(from).lastModified();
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
    for (const Item &i : std::as_const(items)) {
        const QString a = from + u'/' + i.path, b = part + u'/' + i.path;
        const bool ok = i.kind == Item::Folder ? QDir().mkpath(b)
            : i.kind == Item::Link             ? copyLink(a, b, from, to)
                                               : copyFile(a, b, more);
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
    for (const QString &n : entries)
        if (!rename(part + u'/' + n, to + u'/' + n)) {
            for (const QString &m : entries)
                removeTree(to + u'/' + m);
            return giveUp({End::CannotWrite, n});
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
    r.left = leave(from, entries);
    if (!r.left.isEmpty())
        qCWarning(lcMove) << "Of the old folder, not deleted:" << r.left.first(qMin<qsizetype>(r.left.size(), 20));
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
            if (!rename(rest + u'/' + n, to + u'/' + n)) {
                qCWarning(lcMove) << "Still can't move" << n;
                return;
            }
        if (!QFileInfo(to + QStringLiteral("/Games")).isDir() || !note(QStringLiteral("leaving"), from, to, to))
            return;
        QDir().rmdir(rest);
        // (Copied: the old folder stays, it isn't known what was done with it since.)
    } else if (at == u"copying") {
        removeTree(to + u'/' + kCopying);
        QDir().rmdir(to); // if nothing else is in it
    } else if (at == u"leaving") {
        // Only what had been put aside to be deleted.
        removeTree(from + u'/' + kLeaving);
        QDir().rmdir(from);
    }
    noteDone();
}

QString FolderMover::explain(const Result &r, const QString &target)
{
    const QLocale l;
    switch (r.end) {
    case End::Moved:
        return r.left.isEmpty() ? QString() : tr("Moved. Something of the old folder could not be deleted: %1").arg(QDir::toNativeSeparators(r.left.first()));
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
