// SPDX-License-Identifier: GPL-3.0-or-later
#include "SavesLock.h"

#include <QDir>
#include <QFile>
#include <QLoggingCategory>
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

FolderLock::Try FolderLock::attempt(const QString &file)
{
#ifdef _WIN32
    // Shared with nobody; gone with its owner.
    const HANDLE h = CreateFileW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(file).utf16()), GENERIC_READ | GENERIC_WRITE,
                                 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        // (Access denied: one just closed, on its way out.)
        return error == ERROR_SHARING_VIOLATION || error == ERROR_DELETE_PENDING ? Try::Busy : Try::None;
    }
    m_handle = h;
    return Try::Got;
#else
    // flock: seen from inside a Flatpak too, and never left behind.
    const int fd = ::open(QFile::encodeName(file).constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0)
        return Try::None;
    int rc = 0;
    do
        rc = ::flock(fd, LOCK_EX | LOCK_NB);
    while (rc != 0 && errno == EINTR);
    if (rc == 0) {
        m_fd = fd;
        return Try::Got;
    }
    const bool busy = errno == EWOULDBLOCK;
    ::close(fd);
    return busy ? Try::Busy : Try::None;
#endif
}

bool FolderLock::acquire(const QString &file, int waitMs)
{
    if (m_file == file)
        return true;
    release();
    for (int waited = 0;; waited += 50) {
        const Try t = attempt(file);
        if (t == Try::Got) {
            m_file = file;
            return true;
        }
        if (t == Try::None) { // (asked again next time: the folder may be new)
            qCInfo(lcLock) << "No lock here, going on without:" << file;
            return true;
        }
        if (waited >= waitMs)
            return false;
        QThread::msleep(50);
    }
}

void FolderLock::release()
{
    m_file.clear();
#ifdef _WIN32
    if (m_handle)
        CloseHandle(m_handle);
    m_handle = nullptr;
#else
    if (m_fd >= 0)
        ::close(m_fd);
    m_fd = -1;
#endif
}

bool saves::claim(const QString &folder)
{
    static FolderLock lock;
    const bool ours = lock.acquire(QDir(folder).absoluteFilePath(QStringLiteral(".emuji.lock")));
    if (!ours)
        qCWarning(lcLock) << "Another Emuji is using" << folder;
    return ours;
}

QString saves::playingLock(const QString &folder)
{
    return QDir(folder).absoluteFilePath(QStringLiteral(".playing.lock"));
}

} // namespace emuji
