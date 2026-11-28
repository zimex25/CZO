// CZO — pula wątków roboczych i kolejka zadań do wątku UI.
#pragma once
#include <windows.h>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>

namespace app {

constexpr UINT WM_APP_UI = WM_APP + 1;

/// Uruchamia 4 wątki robocze (COM MTA). uiHwnd dostaje WM_APP_UI, gdy w kolejce UI są zadania.
void tasksInit(HWND uiHwnd);
/// Zadanie w tle. high = dokumenty/CSS (priorytet), low = obrazki, favicony.
void runAsync(std::function<void()> fn, bool high = true);
/// Wykonaj na wątku UI (bezpieczne z dowolnego wątku).
void postUi(std::function<void()> fn);
/// Wywoływane przez okno po WM_APP_UI.
void drainUi();
/// true po rozpoczęciu zamykania (zadania mogą przerwać pracę).
bool appQuitting();
void tasksShutdown();
/// Uruchamia fn na wątku roboczym po ms milisekundach (wątek zegara).
void runAfter(int64_t ms, std::function<void()> fn);

/// Kolejka szeregowa („wątek strony”): zadania jednej strony nigdy nie działają równolegle,
/// ale wykonują się na wspólnej puli wątków. Kolejność zachowana.
class Strand : public std::enable_shared_from_this<Strand> {
public:
    void post(std::function<void()> fn);
    void postDelayed(int64_t ms, std::function<void()> fn);
private:
    void drain();
    std::mutex mu_;
    std::deque<std::function<void()>> q_;
    bool running_ = false;
};

}  // namespace app
