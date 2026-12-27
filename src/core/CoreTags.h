// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - which version an installed emulator is, by its own words ("LRPS2
// b87aa77"), known to the app too: whether it can read a resume point has to
// be said before the user chooses, and the app never loads an emulator.
#pragma once

#include <QString>

namespace emuji::CoreTags {

// Of the emulator in `path`. Known from when it last ran, or asked now to a
// process of its own (`host`, Emuji itself): a fraction of a second, once for
// every version (OldCores::learn has usually asked already, in the
// background). Empty if it can't be told, which is remembered until Emuji ends.
QString of(const QString &path, const QString &systemDir, const QString &host, int timeoutMs = 8000);
// The same without remembering anything, and how the process ended.
struct Trial {
    QString tag;
    bool ended = false; // in time
    bool clean = false; // by itself, with nothing wrong
};
Trial tryOut(const QString &path, const QString &systemDir, const QString &host, int timeoutMs);
QString hostBinary(); // this very program; tests can point elsewhere
void remember(const QString &path, const QString &tag);

} // namespace emuji::CoreTags
