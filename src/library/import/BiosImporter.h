// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - "Add games": console BIOS files and system software.
#pragma once

#include <QString>
#include <QStringList>
#include <QVariantMap>

namespace emuji::importer {

// A console BIOS among the downloads goes to Bios/<folder>, under the name
// the system expects. Recognised by content, since downloads are often
// renamed: the emulators match a BIOS by its contents anyway.
struct Bios {
    QString systemId;   // "psx", "ps2"
    QString name;       // file name to give it
    QStringList extra;  // files that go with it (PS2: .nvm, .mec...)
};

// The BIOS this file is, or one with an empty systemId.
Bios biosOf(const QString &path);
// "bios" (placed, or its missing companions completed), "biosExists",
// "unknown" or "error".
QVariantMap placeBios(const Bios &b, const QString &path, const QString &gamesDir);

} // namespace emuji::importer
