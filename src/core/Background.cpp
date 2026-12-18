// SPDX-License-Identifier: GPL-3.0-or-later
#include "Background.h"

#include <QLoggingCategory>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <thread>

Q_LOGGING_CATEGORY(lcBackground, "emuji.background")

namespace emuji::background {

namespace {
std::mutex g_mutex;
std::condition_variable g_done;
int g_running = 0;
std::atomic<bool> g_stopping{false};
} // namespace

void run(std::function<void()> work)
{
    {
        std::lock_guard lock(g_mutex);
        ++g_running;
    }
    std::thread([work = std::move(work)] {
        try {
            work();
        } catch (const std::exception &e) {
            qCWarning(lcBackground) << "Lavoro in background interrotto:" << e.what();
        } catch (...) {
            qCWarning(lcBackground) << "Lavoro in background interrotto";
        }
        std::lock_guard lock(g_mutex);
        --g_running;
        g_done.notify_all();
    }).detach();
}

bool stopping()
{
    return g_stopping.load(std::memory_order_relaxed);
}

bool waitAll(int ms)
{
    g_stopping = true;
    std::unique_lock lock(g_mutex);
    return g_done.wait_for(lock, std::chrono::milliseconds(ms), [] { return g_running == 0; });
}

int running()
{
    std::lock_guard lock(g_mutex);
    return g_running;
}

} // namespace emuji::background
