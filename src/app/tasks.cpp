// CZO — pula wątków i kolejka UI.
#include "app/win.h"
#include "app/tasks.h"

#include <objbase.h>
#include <atomic>
#include <condition_variable>
#include <chrono>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

namespace app {

namespace {
std::mutex g_mu;
std::condition_variable g_cv;
std::deque<std::function<void()>> g_high, g_low;
std::atomic<bool> g_quit{false};
std::vector<std::thread> g_threads;

std::mutex g_uiMu;
std::deque<std::function<void()>> g_ui;
HWND g_uiHwnd = nullptr;
bool g_uiPosted = false;

void workerMain() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lk(g_mu);
            g_cv.wait(lk, [] { return g_quit || !g_high.empty() || !g_low.empty(); });
            if (g_quit) break;
            if (!g_high.empty()) { job = std::move(g_high.front()); g_high.pop_front(); }
            else { job = std::move(g_low.front()); g_low.pop_front(); }
        }
        // Zadania nie mogą zabić procesu — błędy zwracane są wartościami, ale na wszelki wypadek:
        try { job(); } catch (...) {}
    }
    CoUninitialize();
}
}  // namespace

void tasksInit(HWND uiHwnd) {
    g_uiHwnd = uiHwnd;
    if (!g_threads.empty()) return;
    // 6 wątków: strony z JavaScriptem mogą blokować wątek na czas pobierania <script src>.
    for (int i = 0; i < 6; ++i) g_threads.emplace_back(workerMain);
}

void runAsync(std::function<void()> fn, bool high) {
    if (g_quit) return;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        (high ? g_high : g_low).push_back(std::move(fn));
    }
    g_cv.notify_one();
}

void postUi(std::function<void()> fn) {
    if (g_quit) return;
    bool needPost = false;
    {
        std::lock_guard<std::mutex> lk(g_uiMu);
        g_ui.push_back(std::move(fn));
        if (!g_uiPosted) { g_uiPosted = true; needPost = true; }
    }
    if (needPost && g_uiHwnd) PostMessageW(g_uiHwnd, WM_APP_UI, 0, 0);
}

void drainUi() {
    std::deque<std::function<void()>> batch;
    {
        std::lock_guard<std::mutex> lk(g_uiMu);
        batch.swap(g_ui);
        g_uiPosted = false;
    }
    for (auto& f : batch) {
        if (g_quit) break;
        f();
    }
}

bool appQuitting() { return g_quit; }

// ---------------------------------------------------------------- zegar
namespace {
std::mutex g_tmMu;
std::condition_variable g_tmCv;
std::multimap<uint64_t, std::function<void()>> g_timers;
bool g_tmStarted = false;

void timerMain() {
    std::unique_lock<std::mutex> lk(g_tmMu);
    while (!g_quit) {
        if (g_timers.empty()) {
            g_tmCv.wait_for(lk, std::chrono::milliseconds(500));
            continue;
        }
        uint64_t now = GetTickCount64();
        auto it = g_timers.begin();
        if (it->first > now) {
            g_tmCv.wait_for(lk, std::chrono::milliseconds(it->first - now));
            continue;
        }
        auto fn = std::move(it->second);
        g_timers.erase(it);
        lk.unlock();
        runAsync(std::move(fn), true);
        lk.lock();
    }
}
}  // namespace

void runAfter(int64_t ms, std::function<void()> fn) {
    if (g_quit) return;
    if (ms <= 0) { runAsync(std::move(fn), true); return; }
    std::lock_guard<std::mutex> lk(g_tmMu);
    if (!g_tmStarted) {
        g_tmStarted = true;
        std::thread(timerMain).detach();
    }
    g_timers.emplace(GetTickCount64() + (uint64_t)ms, std::move(fn));
    g_tmCv.notify_one();
}

// ---------------------------------------------------------------- Strand
void Strand::post(std::function<void()> fn) {
    bool start = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        q_.push_back(std::move(fn));
        if (!running_) { running_ = true; start = true; }
    }
    if (start) {
        auto self = shared_from_this();
        runAsync([self] { self->drain(); }, true);
    }
}

void Strand::postDelayed(int64_t ms, std::function<void()> fn) {
    auto self = shared_from_this();
    if (ms <= 0) { post(std::move(fn)); return; }
    runAfter(ms, [self, fn]() mutable { self->post(std::move(fn)); });
}

void Strand::drain() {
    // Najwyżej 16 zadań naraz — potem oddaj wątek innym (sprawiedliwość między kartami).
    for (int n = 0; n < 16; ++n) {
        std::function<void()> fn;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (q_.empty()) { running_ = false; return; }
            fn = std::move(q_.front());
            q_.pop_front();
        }
        if (g_quit) return;
        try { fn(); } catch (...) {}
    }
    auto self = shared_from_this();
    runAsync([self] { self->drain(); }, true);
}

void tasksShutdown() {
    g_quit = true;
    g_cv.notify_all();
    g_tmCv.notify_all();
    // Wątki mogą czekać na sieć (do 20 s) — nie czekamy na nie; proces kończy ExitProcess.
    for (auto& t : g_threads) t.detach();
    g_threads.clear();
}

}  // namespace app
