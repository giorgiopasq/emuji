// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - which version an installed emulator is, by its own words ("LRPS2
// b87aa77"), known to the app too: whether it can read a resume point has to
// be said before the user chooses, and the app never loads an emulator.
#pragma once

#include <QString>

namespace emuji::CoreTags {

// Of the emulator in `path`. Known from when it last ran, or asked now to a
// process of its own (`host`, Emuji itself): a fraction of a second, once for
// every version. Empty if it can't be told.
QString of(const QString &path, const QString &systemDir, const QString &host);
void remember(const QString &path, const QString &tag);

} // namespace emuji::CoreTags
