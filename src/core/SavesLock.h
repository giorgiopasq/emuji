// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - one writer at a time in the Saves folder.
//
// Two windows of Emuji find each other through a socket (SingleInstance.h),
// and that can fail: no socket allowed, the first one hung, a Flatpak and a
// .deb that can't see one another. Whatever happens there, a lock on the
// folder itself decides who may write in it. The system lets it go when its
// owner ends, however it ends.
#pragma once

#include <QString>

namespace emuji {

class FolderLock
{
public:
    FolderLock() = default;
    ~FolderLock() { release(); }
    FolderLock(const FolderLock &) = delete;
    FolderLock &operator=(const FolderLock &) = delete;

    // False only if another process has it. On a disk that knows no locks, or
    // that can't be written, there is nothing to hold: true.
    bool acquire(const QString &file, int waitMs = 0);
    void release();

private:
    enum class Try { Got, Busy, None };
    Try attempt(const QString &file);
#ifdef _WIN32
    void *m_handle = nullptr;
#else
    int m_fd = -1;
#endif
    QString m_file; // held
};

namespace saves {
// This Emuji's hold on `folder`, kept until it ends (or takes another one).
// Asked again when it was refused: the other Emuji may have been closed.
bool claim(const QString &folder);
// Another one, of the process that plays the game: an Emuji that crashed may
// leave it behind for a moment, still saving.
QString playingLock(const QString &folder);
} // namespace saves

} // namespace emuji
