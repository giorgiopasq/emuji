// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - the emulators an update has replaced.
//
// A quick save can be read only by the version of the emulator that made it.
// So no version is thrown away: an update puts the one before in
// cores/previous, and a save opens with its own. Never removed by Emuji, not
// even when no save seems to need it: the saves may be on a disk that isn't
// connected now, or not synced yet, and a few megabytes are worth less.
#pragma once

#include "SystemCatalog.h"

#include <QString>

namespace emuji::OldCores {

// Before `path` (with its record, <path>.json) is replaced. False: it could
// not be kept, and must not be replaced.
bool keep(const QString &path);

// The emulator that made a state noted `made`: the one installed, or else one
// of those kept. Empty if there is none. `host`: see CoreTags::of().
QString thatMade(const QString &made, const SystemDef &system, const QString &host);

// Asks every emulator which version it is, so that nobody has to wait for it
// later. Takes its time: for a thread in the background.
void learn(const QString &host);

} // namespace emuji::OldCores
