// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - "Add games": a recognised game put in Games/<system name>/, in a
// folder of its own when it is several files.
#pragma once

#include "GameDetector.h"

#include <QVariantMap>

namespace emuji::importer {

// Places one recognised unit; "added", "exists" or "error".
QVariantMap place(const Unit &u, const SystemDef &sys, const QString &gamesDir);
// A .sbi on its own, for a PlayStation game already in the library: put
// beside the disc of the same name.
QVariantMap placeSbi(const QString &path, const QString &gamesDir);

} // namespace emuji::importer
