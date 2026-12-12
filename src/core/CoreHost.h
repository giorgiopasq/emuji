// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QStringList>

namespace emuji {

// Entry point of the child process started by Emulator ("emuji --core-host").
int runCoreHost(const QStringList &args);

} // namespace emuji
