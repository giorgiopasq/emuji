// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - reads what Emuji needs from Sony disc images without the emulator:
// which console a disc is for, and the game code printed on it.
//
// Formats: ISO 9660 (.iso), raw CD images (.bin, 2352-byte sectors, also
// through .cue / .ccd), CHD (.chd, CD or DVD), compressed ISO (.cso, CISO
// v1/v2) and PSP/PS1 eboots (.pbp). Only a few sectors are read, so this is cheap even for
// multi-gigabyte images.
#pragma once

#include <QString>

namespace emuji::disc {

// "psp", "ps2", "psx" or empty when the file isn't recognised.
QString detectSystem(const QString &path);

// Game code in the database's form ("ULES-00151", "NPEH-00020"), or empty.
QString pspSerial(const QString &path);

// PlayStation / PlayStation 2 game code from SYSTEM.CNF (or, for a GameCube
// or Wii disc, its 4-character game code) ("SLES-04034",
// "SLES-52307"), for .cue / .ccd / .m3u (first disc) / raw .bin / .iso /
// .chd / .pbp; empty if unknown.
QString gameCode(const QString &path);
QString ps1Serial(const QString &path); // same as gameCode()
// GameCube / Wii: the 6-character disc ID ("GALE01"), empty if unknown or
// compressed (.gcz). gameCode() gives its first 4 characters.
QString nintendoDiscId(const QString &path);

// PS3 and PS Vita games, whose files sit in folders.
// The PARAM.SFO of a PS3 game: the file itself, or PS3_GAME/PARAM.SFO next
// to a PS3_DISC.SFB. Empty if there is none.
QString ps3Sfo(const QString &path);
// The sce_sys/param.sfo next to a PS Vita eboot.bin, or empty.
QString vitaSfo(const QString &path);
// The title ID as the databases write it ("BLES-00783", "PCSB-00561"): from
// PARAM.SFO for a game folder, from PS3_DISC.SFB for a PS3 disc image.
QString ps3Serial(const QString &path);
QString vitaSerial(const QString &path);
// A text value (TITLE, TITLE_ID) of a PARAM.SFO file, or empty.
QString sfoText(const QString &sfoPath, const char *key);
// "ps3", "psvita" or empty for a .pkg.
QString pkgSystem(const QString &path);
// TITLE of an EBOOT.PBP's PARAM.SFO, or empty.
QString pbpTitle(const QString &path);

// Nintendo 3DS game (.3ds / .cci cartridge dump, .cxi): the product code in
// its header ("CTR-P-BZLP", as the database lists it) and whether the game
// is still encrypted (the emulator plays decrypted dumps only). valid is
// false for anything else (homebrew .3dsx, unknown files).
struct CtrHeader {
    bool valid = false;
    bool encrypted = false;
    QString productCode;
};
CtrHeader ctrHeader(const QString &path);

} // namespace emuji::disc
