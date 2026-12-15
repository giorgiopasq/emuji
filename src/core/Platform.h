// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - what differs between Linux and Windows, outside the core host link
// (see Ipc.h): loading libraries, and folders or files reachable under a
// second name.
#pragma once

#include <QString>

namespace emuji::platform {

// --- shared libraries (libretro cores, Vulkan loader) ---------------------

// Opens a library; on failure returns null and, if given, the reason.
void *openLibrary(const QString &path, QString *error = nullptr);
void *librarySymbol(void *library, const char *name);
void closeLibrary(void *library);
// "_libretro.so" on Linux, "_libretro.dll" on Windows.
QString coreSuffix();

// --- links ------------------------------------------------------------------
//
// A folder or file of Emuji's shown to a core under the name it expects
// (Bios/ps2 as pcsx2/bios, the firmware in the console's storage...).
// Linux: a symbolic link. Windows: a junction for a folder (no admin rights
// needed), a hard link for a file (same drive; else a copy).
//
// ensureLink makes `link` point at `target`: an earlier link of ours to
// another place is replaced; a real file or folder there is the user's and
// left alone (returns false). An empty target removes a link of ours.
bool ensureLink(const QString &target, const QString &link, bool folder);
// Where a link of ours points, or empty if `path` isn't one.
QString linkTarget(const QString &path);

} // namespace emuji::platform
