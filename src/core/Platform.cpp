// SPDX-License-Identifier: GPL-3.0-or-later
#include "Platform.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#ifdef _WIN32
#include <windows.h>
#include <timeapi.h>
#include <winioctl.h>

#include <cstring>
#include <string>
#include <vector>
#else
#include <dlfcn.h>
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
    HMODULE h = LoadLibraryExW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16()), nullptr,
                               fullPath ? LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS
                                        : LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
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
    return QStringLiteral("_libretro.so");
}

#endif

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

#ifdef _WIN32
FineTimers::FineTimers() { timeBeginPeriod(1); }
FineTimers::~FineTimers() { timeEndPeriod(1); }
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
#else
QString cpuName()
{
    QFile f(QStringLiteral("/proc/cpuinfo"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    for (const QByteArray &line : f.readAll().split('\n'))
        if (line.startsWith("model name"))
            return QString::fromUtf8(line.mid(line.indexOf(':') + 1)).trimmed();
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

} // namespace emuji::platform
