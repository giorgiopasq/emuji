// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - work off the GUI thread (library scans, imports, covers) that the
// app knows about: at exit it waits for it, a little, instead of tearing
// itself down while a thread still posts results to it.
#pragma once

#include <functional>

namespace emuji::background {

// Runs `work` on a thread of its own, counted until it returns.
void run(std::function<void()> work);
// True once the app is closing: long jobs may stop early.
bool stopping();
// At exit: marks the app as closing and waits up to `ms` for every job.
// False if some are still running.
bool waitAll(int ms);
// Jobs running now (for tests).
int running();

} // namespace emuji::background
