// SPDX-License-Identifier: GPL-3.0-or-later
// A disk that takes no more, for tests on Linux: while a FullDisk lives, no
// file of this process can grow past `bytes` (the write fails, as with ENOSPC).
#pragma once

#ifdef __linux__
#include <csignal>
#include <sys/resource.h>

class FullDisk
{
public:
    explicit FullDisk(rlim_t bytes)
    {
        std::signal(SIGXFSZ, SIG_IGN);
        getrlimit(RLIMIT_FSIZE, &m_old);
        rlimit now = m_old;
        now.rlim_cur = bytes;
        setrlimit(RLIMIT_FSIZE, &now);
    }
    ~FullDisk() { setrlimit(RLIMIT_FSIZE, &m_old); }

private:
    rlimit m_old{};
};
#endif
