// SPDX-License-Identifier: GPL-3.0-or-later
#include "SavesLock.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QStandardPaths>
#include <QThread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

Q_LOGGING_CATEGORY(lcLock, "emuji.lock", QtInfoMsg)

namespace emuji {

FolderLock::Try FolderLock::attempt(const QString &file, Handle *handle)
{
#ifdef _WIN32
    // Shared with nobody; gone with its owner.
    const HANDLE h = CreateFileW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(file).utf16()), GENERIC_READ | GENERIC_WRITE,
                                 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        // (Access denied: one just closed, on its way out, or a folder that
        // can't be written. The other lock knows.)
        return error == ERROR_SHARING_VIOLATION || error == ERROR_DELETE_PENDING ? Try::Busy : Try::None;
    }
    *handle = h;
    return Try::Got;
#else
    // flock: seen from inside a Flatpak too, and never left behind.
    // (Made by another user, it can only be read: enough to hold it.)
    int fd = ::open(QFile::encodeName(file).constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0)
        fd = ::open(QFile::encodeName(file).constData(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return Try::None;
    int rc = 0;
    do
        rc = ::flock(fd, LOCK_EX | LOCK_NB);
    while (rc != 0 && errno == EINTR);
    if (rc == 0) {
        *handle = fd;
        return Try::Got;
    }
    const bool busy = errno == EWOULDBLOCK;
    ::close(fd);
    return busy ? Try::Busy : Try::None;
#endif
}

void FolderLock::close(Handle *handle)
{
    if (*handle != kNone)
#ifdef _WIN32
        CloseHandle(*handle);
#else
        ::close(*handle);
#endif
    *handle = kNone;
}

// The same for every way of writing the same folder.
static QString ownLock(const QString &file)
{
    const QFileInfo fi(file);
    const QString folder = QFileInfo(fi.absolutePath()).canonicalFilePath();
    const QString all = (folder.isEmpty() ? fi.absolutePath() : folder) + u'/' + fi.fileName();
    const QString locks = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/emuji/locks");
    QDir().mkpath(locks);
    return locks + u'/' + QString::fromLatin1(QCryptographicHash::hash(all.toUtf8(), QCryptographicHash::Sha1).toHex());
}

bool FolderLock::acquire(const QString &file, int waitMs, const QString &beside)
{
    if (m_file == file)
        return true;
    release();
    const QString own = ownLock(file);
    for (int waited = 0;; waited += 50) {
        Try there = attempt(file, &m_there);
        if (there != Try::Busy && !beside.isEmpty())
            if (const Try t = attempt(beside, &m_beside); t != Try::None)
                there = t;
        const Try here = there == Try::Busy ? Try::Busy : attempt(own, &m_here);
        if (there != Try::Busy && here != Try::Busy && (there == Try::Got || here == Try::Got)) {
            m_file = file;
            if (there == Try::None)
                qCInfo(lcLock) << "No lock in this folder, only on this computer:" << file;
            return true;
        }
        release();
        if (there == Try::None && here == Try::None) {
            qCWarning(lcLock) << "No lock can be had, neither at" << file << "nor at" << own;
            return false;
        }
        if (waited >= waitMs)
            return false;
        QThread::msleep(50);
    }
}

void FolderLock::release()
{
    m_file.clear();
    close(&m_there);
    close(&m_beside);
    close(&m_here);
}

static FolderLock &savesLock()
{
    static FolderLock lock;
    return lock;
}

void saves::letGo() { savesLock().release(); }

bool saves::claim(const QString &folder)
{
    const bool ours = savesLock().acquire(QDir(folder).absoluteFilePath(QStringLiteral(".emuji.lock")));
    if (!ours)
        qCWarning(lcLock) << "Another Emuji is using" << folder;
    return ours;
}

QString saves::playingLock(const QString &folder)
{
    return QDir(folder).absoluteFilePath(QStringLiteral(".playing.lock"));
}

} // namespace emuji
