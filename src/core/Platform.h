// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - what differs between Linux, Windows and macOS, outside the core host link
// (see Ipc.h): loading libraries, and folders or files reachable under a
// second name.
#pragma once

#include <QByteArray>
#include <QString>

namespace emuji::platform {

// --- shared libraries (libretro cores, Vulkan loader) ---------------------

// Opens a library; on failure returns null and, if given, the reason.
void *openLibrary(const QString &path, QString *error = nullptr);
void *librarySymbol(void *library, const char *name);
void closeLibrary(void *library);
// "_libretro.so" on Linux, "_libretro.dll" on Windows, "_libretro.dylib" on macOS.
QString coreSuffix();
// The kind of computer emulators are built for, as emuji-cores names it:
// "linux-x64", "linux-arm64", "windows-x64", "windows-arm64", "macos-arm64".
// That of this very program: the Windows x64 one on an ARM PC takes x64 ones.
QString coreTarget();
// `data` starts as a shared library of this system does.
bool isLibrary(const QByteArray &data);

// --- links ------------------------------------------------------------------
//
// A folder or file of Emuji's shown to a core under the name it expects
// (Bios/ps2 as pcsx2/bios, the firmware in the console's storage...).
// Linux, macOS: a symbolic link. Windows: a junction for a folder (no admin rights
// needed), a hard link for a file (same drive; else a copy).
//
// ensureLink makes `link` point at `target`: an earlier link of ours to
// another place is replaced; a real file or folder there is the user's and
// left alone (returns false). An empty target removes a link of ours.
bool ensureLink(const QString &target, const QString &link, bool folder);
// A second name for a file on the same disk (a hard link): no space used,
// the original untouched. False where the disk can't (FAT, exFAT, another
// drive): copy instead.
bool hardLink(const QString &target, const QString &link);
// Waits until what was written to the disk of this folder is really on it (on
// Windows the system does by itself, soon). False if the disk reports an error.
bool writeOut(const QString &folder);
// Where a link of ours points, or empty if `path` isn't one.
QString linkTarget(const QString &path);

// For bug reports: the processor's name and the memory, in MB.
QString cpuName();
qint64 totalMemoryMB();

// While alive, sleeps are precise to about 1 ms. Windows otherwise sleeps in
// steps of ~15.6 ms: a frame loop waiting 0.5 ms for the audio queue would
// make every frame up to a frame late (stutter, low frame rate, audio
// breaking up), heavy games most of all. macOS joins the sleeps of ordinary
// threads together: this one asks not to be. On Linux it does nothing.
struct FineTimers {
    FineTimers();
    ~FineTimers();
    FineTimers(const FineTimers &) = delete;
    FineTimers &operator=(const FineTimers &) = delete;
};

// --- crashes -----------------------------------------------------------------
//
// A process that dies on a crash writes nothing more: these leave one line
// in its log first, with the exception or signal, the module it happened in
// (an emulator, Qt, a graphics driver...) and what the process was doing.
// Install once, after the log file exists.
void installCrashLog(const QString &logFile);
// What the process is doing, for that line ("resuming", "fast forward"...).
void setCrashActivity(const QString &what);

} // namespace emuji::platform
