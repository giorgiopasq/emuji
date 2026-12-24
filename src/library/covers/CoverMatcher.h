// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - automatic cover art: which database entries a game file could be,
// from its hash, its game code or its name, the best box first.
#pragma once

#include "CoverDatabase.h"

#include <QStringList>

namespace emuji {

// Database names to try for this file, best first. Reads the whole file (up
// to 1 GB) for cartridges: call it off the main thread.
QStringList coverCandidates(const DatIndex &index, const QString &file, const QString &systemId, const QString &gameId);

} // namespace emuji
