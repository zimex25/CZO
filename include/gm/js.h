// GM Engine — opcjonalny JavaScript (QuickJS-ng + własne wiązania DOM i Web API).
// Domyślnie WYŁĄCZONY. Włączany w gm://settings („JavaScript”), opcjonalnie tylko dla wybranych stron.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include "gm/dom.h"
#include "gm/net.h"

namespace gm {

/// Usługi, które aplikacja daje silnikowi JS. WSZYSTKIE metody są wołane na wątku strony (patrz niżej).
class JsHost {
public:
    virtual ~JsHost() = default;

    /// Synchroniczne pobranie (dla <script src> w trakcie runScripts). Host sam stosuje słoik ciasteczek karty,
    /// AdFilter (zablokowane => status 0, error "zablokowane"), ThreatList i nagłówki. Typ: Script.
    virtual HttpResponse fetchBlocking(const HttpRequest& req) = 0;

    /// Asynchroniczne pobranie (fetch()/XMLHttpRequest). Host wykonuje je w tle, a po zakończeniu
    /// woła ScriptEngine::onFetchComplete(requestId, odpowiedź) NA WĄTKU STRONY.
    virtual void fetchAsync(uint64_t requestId, const HttpRequest& req) = 0;

    /// Coś czeka na wykonanie (timer, mikrozadanie, zdarzenie) — host ma zaplanować ScriptEngine::runPending
    /// na wątku strony (najpóźniej po delayMs; 0 = jak najszybciej).
    virtual void requestRun(int64_t delayMs) = 0;

    /// document.cookie — host używa słoika karty (tylko pierwsza strona; HttpOnly niewidoczne).
    virtual std::string getDocumentCookie() = 0;
    virtual void setDocumentCookie(const std::string& setCookieValue) = 0;

    /// Nawigacja z JS (location.href=, location.assign/replace/reload, form.submit()). replace = bez historii.
    virtual void navigate(const std::string& absUrl, bool replace) = 0;
    /// window.open — host otwiera kartę tylko gdy userGesture == true (inaczej blokuje popup).
    virtual void openWindow(const std::string& absUrl, bool userGesture) = 0;

    /// Wymiary okna dla innerWidth/innerHeight/matchMedia i scrollY.
    virtual float viewportWidth() = 0;
    virtual float viewportHeight() = 0;
    virtual float scrollY() = 0;
    virtual void scrollTo(float y) = 0;

    /// getBoundingClientRect/offsetWidth...: prostokąt elementu z ostatniego layoutu (współrzędne dokumentu).
    /// false = brak (element niewidoczny albo jeszcze nie rozmieszczony).
    virtual bool elementRect(Node* element, float& x, float& y, float& w, float& h) = 0;

    /// Stan obrazka dla img.complete / naturalWidth: 0 = wczytywanie (albo nieznany), 1 = gotowy (w,h), 2 = błąd.
    virtual int imageInfo(const std::string& absUrl, int& w, int& h) { return 0; }

    /// console.* — host może zapisać do pliku dziennika (domyślnie ignoruje).
    virtual void console(int level, const std::string& message) {}

    /// alert/confirm/prompt: host pokazuje własne okno; limit 3 na stronę (ochrona przed scareware).
    virtual void alert(const std::string& message) {}
    virtual bool confirm(const std::string& message) { return false; }
};

struct JsOptions {
    // Współczesne strony (React/Next.js) potrzebują setek MB i kilku sekund na interpreterze QuickJS —
    // dawne limity (64 MB / 3 s) przerywały ich skrypty, przez co strony z JS „nie ładowały się”.
    size_t memoryLimitBytes = 512u * 1024 * 1024;  // limit sterty JS na stronę (ochrona przed wyczerpaniem RAM)
    int maxScriptMs = 15000;                       // przerwanie pojedynczego zadania JS po tym czasie (pętle nieskończone)
    bool isPrivate = false;                        // localStorage tylko w pamięci, nigdy na dysk
    std::string userAgent;
    std::string language = "pl-PL";
};

/// Silnik skryptów jednej strony (jeden runtime QuickJS na dokument).
///
/// MODEL WĄTKÓW: każdy dokument ma swój „wątek strony” (kolejka szeregowa w aplikacji). Na tym wątku dzieje się
/// WSZYSTKO, co dotyka DOM: parsowanie, runScripts, runPending, dispatch*, onFetchComplete, a także computeStyles
/// i layout. Wątek UI nigdy nie czyta DOM bezpośrednio — dostaje gotowy LayoutResult.
///
/// PAMIĘĆ WĘZŁÓW: węzły usunięte z drzewa przez JS NIE są zwalniane od razu (LayoutResult może mieć na nie
/// wskaźniki) — trafiają do „cmentarza” silnika. Host woła collectDetached() zaraz po tym, jak zastąpił stary
/// LayoutResult nowym (żaden stary wskaźnik nie jest już używany).
class ScriptEngine {
public:
    virtual ~ScriptEngine() = default;

    static std::unique_ptr<ScriptEngine> create(Document& doc, JsHost& host, const JsOptions& opt);

    /// Wykonuje Document::scripts po kolei (klasyczne synchronicznie, defer po sparsowaniu, async/moduły też
    /// po kolei — uproszczenie), potem DOMContentLoaded i load. Zwraca po wykonaniu (timery czekają dalej).
    virtual void runScripts() = 0;

    /// Wykonuje zaległe mikrozadania, gotowe timery i requestAnimationFrame. Zwraca opóźnienie do następnego
    /// timera w ms albo -1 gdy nic nie czeka.
    virtual int64_t runPending() = 0;

    /// Wynik fetch()/XHR (wołane przez hosta na wątku strony).
    virtual void onFetchComplete(uint64_t requestId, const HttpResponse& resp) = 0;

    /// Zdarzenia użytkownika. Zwracają true, gdy skrypt wywołał preventDefault() (host NIE wykonuje wtedy
    /// domyślnej akcji: przejścia linkiem, wysłania formularza, przełączenia checkboxa).
    virtual bool dispatchClick(Node* target, float x, float y) = 0;
    virtual bool dispatchKey(Node* target, const std::string& type, const std::string& key) = 0;   // keydown/keyup
    virtual void dispatchInput(Node* control) = 0;    // "input" + (przy utracie fokusu) "change"
    virtual bool dispatchSubmit(Node* form) = 0;
    virtual void dispatchScroll() = 0;
    virtual void dispatchResize() = 0;

    /// true gdy od ostatniego wywołania zmienił się DOM, atrybuty, style inline lub klasy
    /// (host ma wtedy ponownie policzyć style + layout). Zeruje flagę.
    virtual bool takeDirty() = 0;

    /// Zwalnia węzły odłączone od drzewa (patrz PAMIĘĆ WĘZŁÓW) i uruchamia GC QuickJS.
    virtual void collectDetached() = 0;

    /// Bieżące zużycie pamięci przez JS (do statystyk / menedżera zadań).
    virtual size_t memoryUsage() = 0;
};

}  // namespace gm
