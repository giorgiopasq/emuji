// SPDX-License-Identifier: GPL-3.0-or-later
#include "Platform.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#include <timeapi.h>
#include <winioctl.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#else
#include <csignal>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>
#ifdef __APPLE__
#include <pthread.h>
#include <sys/sysctl.h>
#include <sys/ucontext.h>
#else
#include <ucontext.h>
#endif
#endif

namespace emuji::platform {

// ---------------------------------------------------------------------------
// Libraries
// ---------------------------------------------------------------------------

#ifdef _WIN32

void *openLibrary(const QString &path, QString *error)
{
    // The DLLs a core needs: from its own folder, Emuji's (the Visual C++
    // runtime ships there) and Windows'.
    // LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR takes full paths only: with a bare
    // name ("vulkan-1.dll") the call fails outright, and Vulkan was never
    // offered to a core on Windows. Bare names: Windows' own folders.
    const bool fullPath = QDir::isAbsolutePath(path);
    // A damaged library is an error to return: without this Windows opens a
    // window of its own about it, and everything waits for that.
    DWORD before = 0;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &before);
    HMODULE h = LoadLibraryExW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16()), nullptr,
                               fullPath ? LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS
                                        : LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    const DWORD loadError = GetLastError();
    SetThreadErrorMode(before, nullptr);
    SetLastError(loadError);
    if (!h && error) {
        wchar_t *msg = nullptr;
        FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                       nullptr, GetLastError(), 0, reinterpret_cast<LPWSTR>(&msg), 0, nullptr);
        *error = msg ? QString::fromWCharArray(msg).trimmed() : QStringLiteral("LoadLibrary failed");
        LocalFree(msg);
    }
    return reinterpret_cast<void *>(h);
}

void *librarySymbol(void *library, const char *name)
{
    return library ? reinterpret_cast<void *>(GetProcAddress(static_cast<HMODULE>(library), name)) : nullptr;
}

void closeLibrary(void *library)
{
    if (library)
        FreeLibrary(static_cast<HMODULE>(library));
}

QString coreSuffix()
{
    return QStringLiteral("_libretro.dll");
}

#else

void *openLibrary(const QString &path, QString *error)
{
    void *h = dlopen(QFile::encodeName(path).constData(), RTLD_NOW | RTLD_LOCAL);
    if (!h && error)
        *error = QString::fromLocal8Bit(dlerror());
    return h;
}

void *librarySymbol(void *library, const char *name)
{
    return library ? dlsym(library, name) : nullptr;
}

void closeLibrary(void *library)
{
    if (library)
        dlclose(library);
}

QString coreSuffix()
{
#ifdef __APPLE__
    return QStringLiteral("_libretro.dylib");
#else
    return QStringLiteral("_libretro.so");
#endif
}

#endif

QString coreTarget()
{
#if defined(_WIN32)
    const QString system = QStringLiteral("windows");
#elif defined(__APPLE__)
    const QString system = QStringLiteral("macos");
#else
    const QString system = QStringLiteral("linux");
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    return system + QStringLiteral("-arm64");
#else
    return system + QStringLiteral("-x64");
#endif
}

bool isLibrary(const QByteArray &data)
{
#if defined(_WIN32)
    return data.startsWith("MZ");
#elif defined(__APPLE__)
    return data.startsWith("\xcf\xfa\xed\xfe"); // Mach-O, 64 bits
#else
    return data.startsWith("\x7f" "ELF");
#endif
}

// ---------------------------------------------------------------------------
// Links
// ---------------------------------------------------------------------------

#ifdef _WIN32

namespace {

std::wstring native(const QString &p)
{
    return QDir::toNativeSeparators(QFileInfo(p).absoluteFilePath()).toStdWString();
}

// A junction ("mount point" reparse point) from `link` (an empty folder we
// create) to `target`. No admin rights or developer mode needed, unlike
// symbolic links.
bool makeJunction(const QString &target, const QString &link)
{
    if (!QDir().mkpath(link))
        return false;
    HANDLE h = CreateFileW(native(link).c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        QDir().rmdir(link);
        return false;
    }
    const std::wstring substitute = L"\\??\\" + native(target);
    const std::wstring print = native(target);
    const size_t subBytes = substitute.size() * sizeof(wchar_t), printBytes = print.size() * sizeof(wchar_t);
    // REPARSE_DATA_BUFFER, MountPointReparseBuffer layout.
    struct Header {
        DWORD tag;
        WORD dataLength;
        WORD reserved;
        WORD subOffset, subLength, printOffset, printLength;
    };
    std::vector<char> buf(sizeof(Header) + subBytes + sizeof(wchar_t) + printBytes + sizeof(wchar_t), 0);
    auto *hdr = reinterpret_cast<Header *>(buf.data());
    hdr->tag = IO_REPARSE_TAG_MOUNT_POINT;
    hdr->subOffset = 0;
    hdr->subLength = WORD(subBytes);
    hdr->printOffset = WORD(subBytes + sizeof(wchar_t));
    hdr->printLength = WORD(printBytes);
    char *path = buf.data() + sizeof(Header);
    memcpy(path, substitute.data(), subBytes);
    memcpy(path + subBytes + sizeof(wchar_t), print.data(), printBytes);
    hdr->dataLength = WORD(buf.size() - 8); // everything after tag, dataLength, reserved
    DWORD out = 0;
    const BOOL ok = DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, buf.data(), DWORD(buf.size()), nullptr, 0, &out, nullptr);
    CloseHandle(h);
    if (!ok)
        QDir().rmdir(link);
    return ok;
}

bool sameFile(const QString &a, const QString &b)
{
    auto id = [](const QString &p, BY_HANDLE_FILE_INFORMATION *info) {
        HANDLE h = CreateFileW(native(p).c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return false;
        const BOOL ok = GetFileInformationByHandle(h, info);
        CloseHandle(h);
        return ok != 0;
    };
    BY_HANDLE_FILE_INFORMATION x{}, y{};
    return id(a, &x) && id(b, &y) && x.dwVolumeSerialNumber == y.dwVolumeSerialNumber
        && x.nFileIndexHigh == y.nFileIndexHigh && x.nFileIndexLow == y.nFileIndexLow;
}

// The hard links we make are recorded beside them ("<name>.emuji-link"
// holding the target), so we can tell them from the user's own files.
QString linkRecord(const QString &link)
{
    return link + QStringLiteral(".emuji-link");
}

} // namespace

QString linkTarget(const QString &path)
{
    const QFileInfo fi(path);
    if (fi.isJunction())
        return QDir::cleanPath(fi.junctionTarget());
    QFile rec(linkRecord(path));
    if (fi.isFile() && rec.open(QIODevice::ReadOnly))
        return QDir::cleanPath(QString::fromUtf8(rec.readAll()).trimmed());
    return {};
}

bool ensureLink(const QString &target, const QString &link, bool folder)
{
    const QFileInfo fi(link);
    const QString current = linkTarget(link);
    const QString want = target.isEmpty() ? QString() : QDir::cleanPath(QFileInfo(target).absoluteFilePath());
    if (!current.isEmpty()) {
        if (current.compare(want, Qt::CaseInsensitive) == 0 && (folder || sameFile(link, want)))
            return true;
        // Ours, pointing elsewhere (or stale): replaced.
        if (folder)
            RemoveDirectoryW(native(link).c_str()); // removes the junction, not what it points to
        else
            QFile::remove(link);
        QFile::remove(linkRecord(link));
    } else if (fi.exists() || fi.isJunction()) {
        return false; // the user's
    }
    if (want.isEmpty())
        return true;
    QDir().mkpath(fi.absolutePath());
    if (folder)
        return makeJunction(want, link);
    bool ok = CreateHardLinkW(native(link).c_str(), native(want).c_str(), nullptr) != 0;
    if (!ok)
        ok = QFile::copy(want, link); // another drive
    if (ok) {
        QFile rec(linkRecord(link));
        if (rec.open(QIODevice::WriteOnly))
            rec.write(want.toUtf8());
    }
    return ok;
}

#else

QString linkTarget(const QString &path)
{
    const QFileInfo fi(path);
    return fi.isSymLink() ? QDir::cleanPath(fi.symLinkTarget()) : QString();
}

bool ensureLink(const QString &target, const QString &link, bool folder)
{
    Q_UNUSED(folder)
    const QFileInfo fi(link);
    const QString want = target.isEmpty() ? QString() : QDir::cleanPath(QFileInfo(target).absoluteFilePath());
    if (fi.isSymLink()) {
        if (!want.isEmpty() && QDir::cleanPath(fi.symLinkTarget()) == want)
            return true;
        QFile::remove(link); // ours, pointing elsewhere or nowhere
    } else if (fi.exists()) {
        return false; // a real file or folder: the user's
    }
    if (want.isEmpty())
        return true;
    QDir().mkpath(fi.absolutePath());
    return QFile::link(want, link);
}

#endif

bool hardLink(const QString &target, const QString &link)
{
#ifdef _WIN32
    return CreateHardLinkW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(link).utf16()),
                           reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(target).utf16()), nullptr)
           != 0;
#else
    return ::link(QFile::encodeName(target).constData(), QFile::encodeName(link).constData()) == 0;
#endif
}

bool writeOut(const QString &folder)
{
#ifdef __linux__
    const int fd = ::open(QFile::encodeName(folder).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
        return false;
    const bool ok = ::syncfs(fd) == 0;
    ::close(fd);
    return ok;
#elif defined(__APPLE__)
    return ::sync_volume_np(QFile::encodeName(folder).constData(), SYNC_VOLUME_FULLSYNC | SYNC_VOLUME_WAIT) == 0;
#else
    Q_UNUSED(folder)
    return true;
#endif
}

#ifdef _WIN32
FineTimers::FineTimers() { timeBeginPeriod(1); }
FineTimers::~FineTimers() { timeEndPeriod(1); }
#elif defined(__APPLE__)
FineTimers::FineTimers() { pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0); }
FineTimers::~FineTimers() { pthread_set_qos_class_self_np(QOS_CLASS_DEFAULT, 0); }
#else
FineTimers::FineTimers() = default;
FineTimers::~FineTimers() = default;
#endif

#ifdef _WIN32
QString cpuName()
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0, KEY_READ, &key)
        != ERROR_SUCCESS)
        return {};
    wchar_t buf[256] = {};
    DWORD size = sizeof(buf);
    const bool ok = RegQueryValueExW(key, L"ProcessorNameString", nullptr, nullptr, reinterpret_cast<LPBYTE>(buf), &size)
                    == ERROR_SUCCESS;
    RegCloseKey(key);
    return ok ? QString::fromWCharArray(buf).trimmed() : QString();
}

qint64 totalMemoryMB()
{
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof(m);
    return GlobalMemoryStatusEx(&m) ? qint64(m.ullTotalPhys / (1024 * 1024)) : 0;
}
#elif defined(__APPLE__)
QString cpuName()
{
    char name[128] = {};
    size_t size = sizeof(name) - 1;
    return sysctlbyname("machdep.cpu.brand_string", name, &size, nullptr, 0) == 0 ? QString::fromUtf8(name) : QString();
}

qint64 totalMemoryMB()
{
    uint64_t bytes = 0;
    size_t size = sizeof(bytes);
    return sysctlbyname("hw.memsize", &bytes, &size, nullptr, 0) == 0 ? qint64(bytes >> 20) : 0;
}
#else
QString cpuName()
{
    QFile f(QStringLiteral("/proc/cpuinfo"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    for (const QByteArray &line : f.readAll().split('\n'))
        if (line.startsWith("model name"))
            return QString::fromUtf8(line.mid(line.indexOf(':') + 1)).trimmed();
    // ARM computers say there only what the cores can do: the board's name.
    QFile board(QStringLiteral("/proc/device-tree/model"));
    if (board.open(QIODevice::ReadOnly))
        return QString::fromUtf8(board.readAll().replace('\0', ' ')).trimmed();
    return {};
}

qint64 totalMemoryMB()
{
    QFile f(QStringLiteral("/proc/meminfo"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return 0;
    for (const QByteArray &line : f.readAll().split('\n'))
        if (line.startsWith("MemTotal:"))
            return line.mid(9).trimmed().split(' ').value(0).toLongLong() / 1024;
    return 0;
}
#endif

namespace {
// Read by the crash handler: fixed storage, no allocation there.
char g_activity[200] = "-";
} // namespace

void setCrashActivity(const QString &what)
{
    const QByteArray utf8 = what.toUtf8().left(int(sizeof(g_activity)) - 1);
    std::memcpy(g_activity, utf8.constData(), size_t(utf8.size()));
    g_activity[utf8.size()] = 0;
}

#ifdef _WIN32
namespace {
HANDLE g_crashFile = INVALID_HANDLE_VALUE;

LONG WINAPI crashFilter(EXCEPTION_POINTERS *ep)
{
    // Only exceptions nobody handled reach here (emulators that use them on
    // purpose, as Dolphin and RPCS3 do, handle theirs first).
    if (g_crashFile != INVALID_HANDLE_VALUE && ep && ep->ExceptionRecord) {
        const EXCEPTION_RECORD *rec = ep->ExceptionRecord;
        char module[MAX_PATH] = "?";
        unsigned long long offset = reinterpret_cast<uintptr_t>(rec->ExceptionAddress);
        HMODULE mod = nullptr;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               static_cast<LPCSTR>(rec->ExceptionAddress), &mod)) {
            char path[MAX_PATH];
            if (GetModuleFileNameA(mod, path, MAX_PATH)) {
                const char *name = path;
                for (const char *c = path; *c; ++c)
                    if (*c == '\\' || *c == '/')
                        name = c + 1;
                lstrcpynA(module, name, MAX_PATH);
            }
            offset -= reinterpret_cast<uintptr_t>(mod);
        }
        char line[512];
        const int n = std::snprintf(line, sizeof(line), "CRASH: exception 0x%08lX in %s+0x%llx, during: %s\r\n",
                                    static_cast<unsigned long>(rec->ExceptionCode), module, offset, g_activity);
        DWORD written = 0;
        if (n > 0)
            WriteFile(g_crashFile, line, DWORD(std::min(n, int(sizeof(line)) - 1)), &written, nullptr);
    }
    return EXCEPTION_CONTINUE_SEARCH; // then die as before, with the same code
}
} // namespace

void installCrashLog(const QString &logFile)
{
    g_crashFile = CreateFileW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(logFile).utf16()),
                              FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    // Room for the filter when it is the stack that ran out.
    ULONG spare = 64 * 1024;
    SetThreadStackGuarantee(&spare);
    SetUnhandledExceptionFilter(crashFilter);
}
#else
namespace {
int g_crashFd = -1;

const char *signalName(int sig)
{
#ifdef __APPLE__
    return sig > 0 && sig < NSIG ? sys_signame[sig] : nullptr;
#else
    return sigabbrev_np(sig);
#endif
}

void crashHandler(int sig, siginfo_t *, void *context)
{
    void *pc = nullptr;
#if defined(__APPLE__) && defined(__aarch64__)
    pc = reinterpret_cast<void *>(__darwin_arm_thread_state64_get_pc(static_cast<ucontext_t *>(context)->uc_mcontext->__ss));
#elif defined(__APPLE__)
    pc = reinterpret_cast<void *>(static_cast<ucontext_t *>(context)->uc_mcontext->__ss.__rip);
#elif defined(__x86_64__)
    pc = reinterpret_cast<void *>(static_cast<ucontext_t *>(context)->uc_mcontext.gregs[REG_RIP]);
#elif defined(__aarch64__)
    pc = reinterpret_cast<void *>(static_cast<ucontext_t *>(context)->uc_mcontext.pc);
#else
    (void)context;
#endif
    const char *module = "?";
    unsigned long long offset = reinterpret_cast<uintptr_t>(pc);
    Dl_info dl{};
    if (pc && dladdr(pc, &dl) && dl.dli_fname) {
        module = dl.dli_fname;
        if (const char *slash = std::strrchr(module, '/'))
            module = slash + 1;
        offset -= reinterpret_cast<uintptr_t>(dl.dli_fbase);
    }
    if (g_crashFd >= 0) {
        char line[512];
        const int n = std::snprintf(line, sizeof(line), "CRASH: signal %d (%s) in %s+0x%llx, during: %s\n", sig,
                                    signalName(sig) ? signalName(sig) : "?", module, offset, g_activity);
        if (n > 0) {
            [[maybe_unused]] const ssize_t w = write(g_crashFd, line, size_t(std::min(n, int(sizeof(line)) - 1)));
        }
    }
    // SA_RESETHAND put the default action back: die as before.
    raise(sig);
}
} // namespace

void installCrashLog(const QString &logFile)
{
    g_crashFd = ::open(QFile::encodeName(logFile).constData(), O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
    // A stack of its own for the handler (SA_ONSTACK): when the crash is the
    // stack running out, there is no room left for it on that one. It belongs
    // to this thread, the one that runs the game: a stack that runs out in a
    // thread an emulator started still ends the process, but without the line
    // (any other crash there has it). One is there already under the sanitizers.
    alignas(16) static char spare[64 * 1024];
    stack_t old{};
    if (sigaltstack(nullptr, &old) == 0 && (old.ss_flags & SS_DISABLE)) {
        stack_t alt{};
        alt.ss_sp = spare;
        alt.ss_size = sizeof(spare);
        sigaltstack(&alt, nullptr);
    }
    struct sigaction sa {};
    sa.sa_sigaction = crashHandler;
    sa.sa_flags = SA_SIGINFO | SA_RESETHAND | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT})
        sigaction(sig, &sa, nullptr);
}
#endif

} // namespace emuji::platform
