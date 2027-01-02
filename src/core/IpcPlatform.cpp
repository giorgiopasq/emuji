// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - the app <-> core host link on Linux, on macOS and on Windows (see Ipc.h).
#include "Ipc.h"

#include <QDir>
#include <QFile>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

#ifdef _WIN32
#include <windows.h>

#include <condition_variable>
#include <deque>
#include <mutex>
#include <vector>
#else
#include <cerrno>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

extern char **environ;
#endif

namespace emuji::ipc {

#ifndef _WIN32

// ===========================================================================
// Linux, macOS: a socket and shared memory, passed to the child as fd 3 and 4
// ===========================================================================

constexpr int kSocketFd = 3;
constexpr int kFramesFd = 4;

#ifdef __APPLE__
// No SOCK_SEQPACKET here: packets go one after the other in a stream. All are
// of one size, so the ends are known; a packet begun is always finished.
struct Channel::Impl {
    int fd = -1;
    int waitMs = 1000; // for room, at most
    std::mutex sending;
    Packet coming;
    size_t came = 0;
};

static int linkSocket(int sv[2])
{
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0)
        return -1;
    for (int i = 0; i < 2; ++i) {
        ::fcntl(sv[i], F_SETFD, FD_CLOEXEC);
        const int on = 1, room = 256 * 1024;
        ::setsockopt(sv[i], SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
        ::setsockopt(sv[i], SOL_SOCKET, SO_SNDBUF, &room, sizeof room);
        ::setsockopt(sv[i], SOL_SOCKET, SO_RCVBUF, &room, sizeof room);
    }
    return 0;
}

// Shared memory that is gone with the last process holding it.
static int framesMemory()
{
    static std::atomic<int> n{0};
    for (int tries = 0; tries < 100; ++tries) {
        char name[32];
        std::snprintf(name, sizeof name, "/emuji-%d-%d", int(::getpid()), n++);
        const int fd = ::shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
        if (fd >= 0) {
            ::shm_unlink(name);
            ::fcntl(fd, F_SETFD, FD_CLOEXEC);
            return fd;
        }
        if (errno != EEXIST)
            break;
    }
    return -1;
}

static void waitAtMost(Channel::Impl *d, int ms) { d->waitMs = ms; }
#else
struct Channel::Impl {
    int fd = -1;
};

static int linkSocket(int sv[2]) { return ::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sv); }
static int framesMemory() { return ::memfd_create("emuji-frames", MFD_CLOEXEC); }
static void waitAtMost(Channel::Impl *d, int ms)
{
    const timeval timeout{ms / 1000, (ms % 1000) * 1000};
    ::setsockopt(d->fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
}
#endif

Channel::Channel() : d(new Impl) {}
Channel::~Channel() { close(); }
bool Channel::valid() const { return d->fd >= 0; }

#ifdef __APPLE__

bool Channel::send(const Packet &p, bool disposable)
{
    const std::lock_guard lock(d->sending);
    if (d->fd < 0)
        return false;
    const auto *bytes = reinterpret_cast<const char *>(&p);
    size_t sent = 0;
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(d->waitMs);
    while (sent < sizeof p) {
        const ssize_t n = ::send(d->fd, bytes + sent, sizeof p - sent, MSG_DONTWAIT);
        if (n > 0) {
            sent += size_t(n);
            continue;
        }
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != ENOBUFS)
            return false;
        if (disposable && sent == 0)
            return false;
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now()).count();
        if (left <= 0) {
            // Half a packet would put every later one out of step: no link, then.
            if (sent > 0)
                ::shutdown(d->fd, SHUT_RDWR);
            return false;
        }
        pollfd pfd{d->fd, POLLOUT, 0};
        ::poll(&pfd, 1, int(std::min<long long>(left, 20)));
    }
    return true;
}

int Channel::receive(Packet *p, int timeoutMs)
{
    if (d->fd < 0)
        return -1;
    for (;;) {
        pollfd pfd{d->fd, POLLIN, 0};
        if (::poll(&pfd, 1, timeoutMs) <= 0)
            return 0; // nothing yet (or EINTR)
        const ssize_t n = ::recv(d->fd, reinterpret_cast<char *>(&d->coming) + d->came, sizeof(Packet) - d->came, MSG_DONTWAIT);
        if (n == 0)
            return -1; // the other side closed
        if (n < 0)
            return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? 0 : -1; // (what came before is read first)
        d->came += size_t(n);
        if (d->came == sizeof(Packet)) {
            d->came = 0;
            *p = d->coming;
            p->text[sizeof p->text - 1] = 0; // the other process's text, always ended here
            return 1;
        }
        timeoutMs = 0; // the rest is on its way: this call or the next
    }
}

#else

bool Channel::send(const Packet &p, bool disposable)
{
    if (d->fd < 0)
        return false;
    // Commands wait for room at most SO_SNDTIMEO (set when the link opens).
    const ssize_t n = ::send(d->fd, &p, sizeof p, MSG_NOSIGNAL | (disposable ? MSG_DONTWAIT : 0));
    return n == ssize_t(sizeof p);
}

int Channel::receive(Packet *p, int timeoutMs)
{
    if (d->fd < 0)
        return -1;
    bool reset = false;
    for (;;) {
        pollfd pfd{d->fd, POLLIN, 0};
        const int r = ::poll(&pfd, 1, timeoutMs);
        if (r <= 0)
            return 0; // nothing yet (or EINTR)
        const ssize_t n = ::recv(d->fd, p, sizeof *p, MSG_DONTWAIT);
        if (n == ssize_t(sizeof *p)) {
            p->text[sizeof p->text - 1] = 0; // the other process's text, always ended here
            return 1;
        }
        if (n == 0)
            return -1; // the other side closed
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
                return (pfd.revents & (POLLHUP | POLLERR)) ? -1 : 0;
            // It ended without reading all we had sent. That is told first, and
            // what it had said (why a game can't start, "saved") only after.
            if (errno == ECONNRESET && !reset) {
                reset = true;
                timeoutMs = 0;
                continue;
            }
            return -1;
        }
        // A packet of the wrong size: skipped.
        timeoutMs = 0;
    }
}

#endif

intptr_t Channel::watchHandle() const { return d->fd; }
void Channel::setOnArrival(std::function<void()>) {}

void Channel::close()
{
    if (d->fd >= 0)
        ::close(d->fd);
    d->fd = -1;
#ifdef __APPLE__
    d->came = 0;
#endif
}

struct HostProcess::Impl {
    pid_t pid = -1;
    int framesFd = -1;
    void *frames = nullptr;
};

HostProcess::HostProcess() : d(new Impl) {}
HostProcess::~HostProcess()
{
    if (running())
        kill();
    release();
}

bool HostProcess::start(const QString &program, const QStringList &args, Channel *channel, void **frames,
                        QString *error)
{
    auto fail = [error](const char *what, int err) {
        if (error)
            *error = QStringLiteral("%1: %2").arg(QLatin1String(what), QString::fromLocal8Bit(strerror(err)));
        return false;
    };
    int sv[2];
    if (linkSocket(sv) != 0)
        return fail("socketpair", errno);
    d->framesFd = framesMemory();
    if (d->framesFd < 0 || ::ftruncate(d->framesFd, off_t(kFramesBytes)) != 0) {
        const int e = errno;
        ::close(sv[0]);
        ::close(sv[1]);
        release();
        return fail("shared memory", e);
    }
    void *map = ::mmap(nullptr, kFramesBytes, PROT_READ | PROT_WRITE, MAP_SHARED, d->framesFd, 0);
    if (map == MAP_FAILED) {
        const int e = errno;
        ::close(sv[0]);
        ::close(sv[1]);
        release();
        return fail("mmap", e);
    }
    d->frames = map;
    static_cast<FramesHeader *>(map)->middle.store(1); // producer starts with 0, consumer with 2

    std::vector<QByteArray> bytes{QFile::encodeName(program)};
    for (const QString &a : args)
        bytes.push_back(QFile::encodeName(a));
    std::vector<char *> argv;
    for (auto &b : bytes)
        argv.push_back(b.data());
    argv.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, sv[1], kSocketFd);
    posix_spawn_file_actions_adddup2(&actions, d->framesFd, kFramesFd);
    pid_t pid = -1;
    const int rc = posix_spawn(&pid, argv[0], &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    ::close(sv[1]);
    if (rc != 0) {
        ::close(sv[0]);
        release();
        return fail("posix_spawn", rc);
    }
    d->pid = pid;
    channel->close();
    channel->d->fd = sv[0];
    waitAtMost(channel->d.get(), 1000); // a stuck core host must not freeze the app
    *frames = d->frames;
    return true;
}

bool HostProcess::running() const { return d->pid > 0; }

bool HostProcess::reap(bool *crashed, QString *why)
{
    if (d->pid <= 0)
        return true;
    int status = 0;
    if (::waitpid(d->pid, &status, WNOHANG) == 0)
        return false;
    d->pid = -1;
    *crashed = WIFSIGNALED(status) || (WIFEXITED(status) && WEXITSTATUS(status) != 0);
    *why = WIFSIGNALED(status) ? QStringLiteral("signal %1").arg(WTERMSIG(status))
                               : QStringLiteral("exit %1").arg(WIFEXITED(status) ? WEXITSTATUS(status) : -1);
    return true;
}

void HostProcess::kill()
{
    if (d->pid <= 0)
        return;
    ::kill(d->pid, SIGKILL);
    int status = 0;
    ::waitpid(d->pid, &status, 0);
    d->pid = -1;
}

void HostProcess::release()
{
    if (d->frames)
        ::munmap(d->frames, kFramesBytes);
    d->frames = nullptr;
    if (d->framesFd >= 0)
        ::close(d->framesFd);
    d->framesFd = -1;
}

bool openHostSide(const QStringList &, Channel *channel, void **frames)
{
    void *map = ::mmap(nullptr, kFramesBytes, PROT_READ | PROT_WRITE, MAP_SHARED, kFramesFd, 0);
    if (map == MAP_FAILED)
        return false;
    // If the app stops reading, the game keeps running and still saves on exit.
    channel->d->fd = kSocketFd;
    waitAtMost(channel->d.get(), 200);
    *frames = map;
    return true;
}

void closeHostSide(Channel *channel, void *frames)
{
    if (frames)
        ::munmap(frames, kFramesBytes);
    channel->close();
}

#else

// ===========================================================================
// Windows: two anonymous pipes (one each way) read by a thread, and a file
// mapping; the child gets the three handles by inheritance (and only those),
// named on its command line: --ipc <in>:<out>:<frames>.
// ===========================================================================

struct Channel::Impl {
    HANDLE in = nullptr, out = nullptr;
    HANDLE thread = nullptr;
    std::mutex m;
    std::condition_variable cv;
    std::deque<Packet> queue;
    bool closed = false;   // the other side is gone
    bool closing = false;  // we are closing
    std::function<void()> onArrival;
    std::mutex writeLock;

    static DWORD WINAPI readLoop(LPVOID self)
    {
        auto *d = static_cast<Impl *>(self);
        for (;;) {
            Packet p{};
            DWORD got = 0;
            auto *bytes = reinterpret_cast<char *>(&p);
            bool ok = true;
            while (got < sizeof p) {
                DWORD n = 0;
                if (!ReadFile(d->in, bytes + got, DWORD(sizeof p - got), &n, nullptr) || n == 0) {
                    ok = false;
                    break;
                }
                got += n;
            }
            std::function<void()> notify;
            {
                std::lock_guard lock(d->m);
                if (ok)
                    d->queue.push_back(p);
                else
                    d->closed = true;
                notify = d->onArrival;
            }
            d->cv.notify_all();
            if (notify && !d->closing)
                notify();
            if (!ok)
                return 0;
        }
    }

    void startReader() { thread = CreateThread(nullptr, 0, &Impl::readLoop, this, 0, nullptr); }
};

Channel::Channel() : d(new Impl) {}
Channel::~Channel() { close(); }
bool Channel::valid() const { return d->out != nullptr; }

bool Channel::send(const Packet &p, bool)
{
    std::lock_guard lock(d->writeLock);
    if (!d->out)
        return false;
    // The other side drains its pipe all the time (its reader thread), and
    // the pipe holds a thousand packets: writing doesn't wait in practice.
    const auto *bytes = reinterpret_cast<const char *>(&p);
    DWORD done = 0;
    while (done < sizeof p) {
        DWORD n = 0;
        if (!WriteFile(d->out, bytes + done, DWORD(sizeof p - done), &n, nullptr))
            return false;
        done += n;
    }
    return true;
}

int Channel::receive(Packet *p, int timeoutMs)
{
    std::unique_lock lock(d->m);
    auto ready = [this] { return !d->queue.empty() || d->closed; };
    if (timeoutMs < 0)
        d->cv.wait(lock, ready);
    else if (timeoutMs > 0)
        d->cv.wait_for(lock, std::chrono::milliseconds(timeoutMs), ready);
    if (!d->queue.empty()) {
        *p = d->queue.front();
        d->queue.pop_front();
        p->text[sizeof p->text - 1] = 0; // the other process's text, always ended here
        return 1;
    }
    return d->closed ? -1 : 0;
}

intptr_t Channel::watchHandle() const { return -1; }

void Channel::setOnArrival(std::function<void()> callback)
{
    std::lock_guard lock(d->m);
    d->onArrival = std::move(callback);
}

void Channel::close()
{
    {
        std::lock_guard lock(d->m);
        d->closing = true;
        d->onArrival = nullptr;
    }
    {
        std::lock_guard lock(d->writeLock);
        if (d->out)
            CloseHandle(d->out); // the other side sees the pipe break
        d->out = nullptr;
    }
    if (d->thread) {
        // The reader blocks in ReadFile: cancel it, again if a new read began
        // just after a cancel, until the thread is gone (the other side
        // closing its end ends the read too).
        bool ended = false;
        for (int i = 0; i < 50 && !ended; ++i) {
            CancelSynchronousIo(d->thread);
            ended = WaitForSingleObject(d->thread, 100) == WAIT_OBJECT_0;
        }
        if (!ended) {
            // Still reading after 5 s: its data stays allocated (a small,
            // rare leak) rather than freed under the running thread.
            qWarning("IPC reader thread did not stop: its channel is left allocated");
            (void)d.release();
            d.reset(new Impl);
            d->closed = true;
            return;
        }
        CloseHandle(d->thread);
        d->thread = nullptr;
    }
    if (d->in)
        CloseHandle(d->in);
    d->in = nullptr;
    std::lock_guard lock(d->m);
    d->queue.clear();
    d->closed = true;
    d->closing = false;
}

namespace {

// One argument quoted for CreateProcess the way the C runtime splits it back.
QString quoteArg(const QString &a)
{
    if (!a.isEmpty() && !a.contains(u' ') && !a.contains(u'\t') && !a.contains(u'"'))
        return a;
    QString r = QStringLiteral("\"");
    int slashes = 0;
    for (const QChar c : a) {
        if (c == u'\\') {
            ++slashes;
            continue;
        }
        if (c == u'"') {
            r += QString(slashes * 2 + 1, u'\\');
            r += u'"';
        } else {
            r += QString(slashes, u'\\');
            r += c;
        }
        slashes = 0;
    }
    r += QString(slashes * 2, u'\\');
    r += u'"';
    return r;
}

QString lastError(const char *what)
{
    return QStringLiteral("%1: error %2").arg(QLatin1String(what)).arg(GetLastError());
}

} // namespace

struct HostProcess::Impl {
    HANDLE process = nullptr;
    HANDLE job = nullptr;
    HANDLE mapping = nullptr;
    void *frames = nullptr;
};

HostProcess::HostProcess() : d(new Impl) {}
HostProcess::~HostProcess()
{
    if (running())
        kill();
    release();
}

bool HostProcess::start(const QString &program, const QStringList &args, Channel *channel, void **frames,
                        QString *error)
{
    SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE toHostR = nullptr, toHostW = nullptr, toAppR = nullptr, toAppW = nullptr;
    auto closeAll = [&] {
        for (HANDLE h : {toHostR, toHostW, toAppR, toAppW})
            if (h)
                CloseHandle(h);
    };
    if (!CreatePipe(&toHostR, &toHostW, &sa, 1 << 20) || !CreatePipe(&toAppR, &toAppW, &sa, 1 << 20)) {
        if (error)
            *error = lastError("CreatePipe");
        closeAll();
        return false;
    }
    // Our ends stay ours.
    SetHandleInformation(toHostW, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(toAppR, HANDLE_FLAG_INHERIT, 0);

    const unsigned long long size = kFramesBytes;
    d->mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, DWORD(size >> 32), DWORD(size), nullptr);
    d->frames = d->mapping ? MapViewOfFile(d->mapping, FILE_MAP_ALL_ACCESS, 0, 0, kFramesBytes) : nullptr;
    if (!d->frames) {
        if (error)
            *error = lastError("CreateFileMapping");
        closeAll();
        release();
        return false;
    }

    static_cast<FramesHeader *>(d->frames)->middle.store(1); // producer starts with 0, consumer with 2

    QStringList all{program};
    all << args << QStringLiteral("--ipc")
        << QStringLiteral("%1:%2:%3")
               .arg(quintptr(toHostR))
               .arg(quintptr(toAppW))
               .arg(quintptr(d->mapping));
    QStringList quoted;
    for (const QString &a : std::as_const(all))
        quoted << quoteArg(a);
    std::wstring cmd = quoted.join(u' ').toStdWString();

    // Inherit these three handles and nothing else.
    HANDLE inherit[3] = {toHostR, toAppW, d->mapping};
    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<char> attrBuf(attrSize);
    auto *attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
    InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize);
    UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof inherit, nullptr, nullptr);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof si;
    si.lpAttributeList = attrs;
    PROCESS_INFORMATION pi{};
    const std::wstring exe = QDir::toNativeSeparators(program).toStdWString();
    const BOOL created = CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                                        EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr,
                                        nullptr, &si.StartupInfo, &pi);
    DeleteProcThreadAttributeList(attrs);
    CloseHandle(toHostR);
    CloseHandle(toAppW);
    toHostR = toAppW = nullptr;
    if (!created) {
        if (error)
            *error = lastError("CreateProcess");
        CloseHandle(toHostW);
        CloseHandle(toAppR);
        release();
        return false;
    }
    // A job that ends the core host if the app goes away, even by crashing.
    d->job = CreateJobObjectW(nullptr, nullptr);
    if (d->job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(d->job, JobObjectExtendedLimitInformation, &limits, sizeof limits);
        AssignProcessToJobObject(d->job, pi.hProcess);
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    d->process = pi.hProcess;

    channel->close();
    channel->d->closed = false;
    channel->d->in = toAppR;
    channel->d->out = toHostW;
    channel->d->startReader();
    *frames = d->frames;
    return true;
}

bool HostProcess::running() const { return d->process != nullptr; }

bool HostProcess::reap(bool *crashed, QString *why)
{
    if (!d->process)
        return true;
    if (WaitForSingleObject(d->process, 0) != WAIT_OBJECT_0)
        return false;
    DWORD code = 0;
    GetExitCodeProcess(d->process, &code);
    CloseHandle(d->process);
    d->process = nullptr;
    *crashed = code != 0;
    // 0xC0000005 and the like: an exception (the core crashed).
    *why = code >= 0xC0000000u ? QStringLiteral("exception 0x%1").arg(code, 8, 16, QLatin1Char('0'))
                               : QStringLiteral("exit %1").arg(code);
    return true;
}

void HostProcess::kill()
{
    if (!d->process)
        return;
    TerminateProcess(d->process, 1);
    WaitForSingleObject(d->process, INFINITE);
    CloseHandle(d->process);
    d->process = nullptr;
}

void HostProcess::release()
{
    if (d->frames)
        UnmapViewOfFile(d->frames);
    d->frames = nullptr;
    if (d->mapping)
        CloseHandle(d->mapping);
    d->mapping = nullptr;
    if (d->job)
        CloseHandle(d->job);
    d->job = nullptr;
}

bool openHostSide(const QStringList &args, Channel *channel, void **frames)
{
    const int i = args.indexOf(QStringLiteral("--ipc"));
    const QStringList h = i >= 0 && i + 1 < args.size() ? args.at(i + 1).split(u':') : QStringList();
    if (h.size() != 3)
        return false;
    auto handle = [&h](int k) { return reinterpret_cast<HANDLE>(quintptr(h.at(k).toULongLong())); };
    void *map = MapViewOfFile(handle(2), FILE_MAP_ALL_ACCESS, 0, 0, kFramesBytes);
    if (!map)
        return false;
    channel->d->in = handle(0);
    channel->d->out = handle(1);
    channel->d->startReader();
    *frames = map;
    return true;
}

void closeHostSide(Channel *channel, void *frames)
{
    if (frames)
        UnmapViewOfFile(frames);
    channel->close();
}

#endif

} // namespace emuji::ipc
