// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - reads what Emuji needs from Sony disc images without the emulator:
// which console a disc is for, and the game code printed on it.
//
// Formats: ISO 9660 (.iso), raw CD images (.bin, 2352-byte sectors),
// compressed ISO (.cso, CISO v1/v2) and PSP/PS1 eboots (.pbp). Only a few sectors are read, so this is cheap even for
// multi-gigabyte images.
#pragma once

#include <QString>

namespace emuji::disc {

// "psp", "ps2", "psx" or empty when the file isn't recognised.
QString detectSystem(const QString &path);

// Game code in the database's form ("ULES-00151", "NPEH-00020"), or empty.
QString pspSerial(const QString &path);

// PlayStation game code from SYSTEM.CNF ("SLES-04034"), for .cue / .ccd /
// .m3u (first disc) / raw .bin / .iso / .pbp; empty for .chd or unknown.
QString ps1Serial(const QString &path);

} // namespace emuji::disc
