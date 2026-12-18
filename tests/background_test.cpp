// SPDX-License-Identifier: GPL-3.0-or-later
// Background jobs are waited for at exit: a short one is, a long one makes
// waitAll give up in time (the app then leaves at once) and is told to stop.
#include <QElapsedTimer>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

#include "core/Background.h"

using namespace emuji;

int main()
{
    int bad = 0;
    auto check = [&bad](bool ok, const char *what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        bad += ok ? 0 : 1;
    };
    std::atomic<bool> shortDone{false};
    background::run([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        shortDone = true;
    });
    std::atomic<bool> sawStop{false};
    background::run([&] {
        // A long job that checks stopping(), as a scan may.
        for (int i = 0; i < 100 && !background::stopping(); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        sawStop = background::stopping();
    });
    check(background::running() == 2, "both jobs counted");
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    check(shortDone && background::running() == 1, "the short one finished and is no longer counted");

    QElapsedTimer t;
    t.start();
    const bool all = background::waitAll(2000);
    check(all && sawStop, "at exit the long one is told to stop, and is waited for");
    check(t.elapsed() < 1500, "without waiting out its ten seconds");

    background::run([] { std::this_thread::sleep_for(std::chrono::seconds(3)); });
    t.restart();
    check(!background::waitAll(200) && t.elapsed() < 1000, "a job that won't stop: waitAll gives up in time");
    std::fflush(stdout);
    std::_Exit(bad ? 1 : 0); // as main does in that case
}
