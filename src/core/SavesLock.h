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

    // Two locks for each: `file`, which every computer and package sees, and
    // one among this user's own files, for the disks that know no locks and
    // the folders where nothing can be created (their subfolders may well be
    // writable). True if at least one is held and nobody has the other.
    // `beside`: one more, closer to what is written, for a `file` that can't
    // be created: other users, packages and computers see it too.
    bool acquire(const QString &file, int waitMs = 0, const QString &beside = {});
    void release();

private:
    enum class Try { Got, Busy, None };
#ifdef _WIN32
    using Handle = void *;
    static constexpr Handle kNone = nullptr;
#else
    using Handle = int;
    static constexpr Handle kNone = -1;
#endif
    static Try attempt(const QString &file, Handle *handle);
    static void close(Handle *handle);
    Handle m_there = kNone, m_beside = kNone, m_here = kNone;
    QString m_file; // held
};

namespace saves {
// This Emuji's hold on `folder`, kept until it ends (or takes another one).
// Asked again when it was refused: the other Emuji may have been closed.
bool claim(const QString &folder);
// Lets go of it: the folder itself is about to move.
void letGo();
// Another one, of the process that plays the game: an Emuji that crashed may
// leave it behind for a moment, still saving.
QString playingLock(const QString &folder);
} // namespace saves

} // namespace emuji
