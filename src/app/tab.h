// CZO — karta przeglądarki i stan załadowanej strony.
#pragma once
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "app/images.h"
#include "app/page.h"
#include "gm/dom.h"
#include "gm/layout.h"
#include "gm/style.h"

namespace app {

struct NavEntry {
    std::string url, title;
    float scroll = 0;
};

/// Stan edycji aktywnej kontrolki formularza.
/// Edycja odbywa się na lokalnym buforze UI; każda zmiana jest wysyłana do strony (PageCtx::setValue).
struct FormFocus {
    gm::Node* node = nullptr;  // identyfikator kontrolki (UI nigdy nie czyta tego węzła)
    uint64_t frameId = 0;      // ramka, z której pochodzi wskaźnik
    gm::ControlKind kind = gm::ControlKind::Text;
    std::string value;         // UTF-8, bieżąca wartość widoczna w polu
    size_t caret = 0;          // pozycja w bajtach UTF-8
    int maxLength = -1;
};

struct Tab {
    int id = 0;
    bool priv = false;

    std::string url;            // zatwierdzony adres (po przekierowaniach)
    std::string title;
    std::string faviconUrl;
    std::string addressText;    // tekst wpisywany w pasek adresu (gdy edytowany)
    bool addressEdited = false;

    // ładowanie
    bool loading = false;
    float progress = 0;
    uint64_t navId = 0;
    uint64_t loadStart = 0;
    std::string pendingUrl;     // adres w trakcie ładowania
    std::string fragment;       // #kotwica do przewinięcia po załadowaniu
    std::string refreshUrl;     // meta refresh do wykonania
    int refreshHops = 0;        // licznik meta refresh (ochrona przed pętlą)
    uint64_t startVersion = 0;  // wersja danych pogody/wiadomości użyta do wygenerowania czo://start

    // strona
    std::shared_ptr<PageCtx> page;              // DOM + JS na wątku strony
    std::shared_ptr<PageCtx> pendingPage;       // nowy dokument, dopóki nie ma pierwszej ramki
    std::shared_ptr<const PageFrame> frame;     // ostatnia ramka do rysowania (tylko wątek UI)
    bool unloaded = false;      // strona zwolniona (karta w tle) — przeładować przy pokazaniu
    bool jsOnly = false;        // strona prawdopodobnie wymaga JS
    bool jsActive = false;      // JS działa na tej stronie
    float scrollY = 0;          // px CSS dokumentu
    float targetScroll = 0;
    bool firstFramePending = false;

    std::vector<NavEntry> back, fwd;
    uint64_t lastActive = 0;
    float zoom = 1.f;

    FormFocus focus;
    uint64_t caretBlinkStart = 0;

    std::string displayTitle() const;
    /// Zapisuje bieżący wpis do historii wstecz (przed nawigacją).
    void pushBack();
    void clearPage();   // zamyka PageCtx (JS i DOM zwalniane na wątku strony)
    const gm::LayoutResult* layout() const { return frame ? frame->layout.get() : nullptr; }
};

// ---------------------------------------------------------------- edycja formularzy (wątek UI)
/// Aktualna wartość pola (z FormState gdy dirty, inaczej z atrybutu value / tekstu textarea).
std::string controlValue(gm::Node* n);
/// Ustawia wartość pola (tworzy FormState, ustawia dirty).
void setControlValue(gm::Node* n, const std::string& v);
bool controlChecked(gm::Node* n);
/// Tworzy FormState (z wartościami z atrybutów), jeśli go nie ma. Wołać pod Page::mu.
gm::FormState& ensureFormState(gm::Node* n);
int controlSelected(gm::Node* n);
/// UTF-8: poprzedni / następny indeks znaku.
size_t utf8Prev(const std::string& s, size_t i);
size_t utf8Next(const std::string& s, size_t i);
std::string utf8FromCodepoint(uint32_t cp);

}  // namespace app
