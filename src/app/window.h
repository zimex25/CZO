// CZO — główne okno: karty, pasek narzędzi, pasek adresu, widok strony.
#pragma once
#include <windows.h>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "app/internal_pages.h"
#include "app/loader.h"
#include "app/renderer.h"
#include "app/tab.h"
#include "app/ui_theme.h"

namespace app {

enum class NavKind { Normal, Reload, Back, Forward, Replace };

struct NavOptions {
    NavKind kind = NavKind::Normal;
    bool fromInternal = false;     // nawigacja zainicjowana przez stronę czo:// (może wywoływać czo://action)
    bool typed = false;            // wpisane w pasek adresu
    bool bypassThreat = false;
    float restoreScroll = -1;
    bool silent = false;           // ponowne wygenerowanie strony czo:// bez wskaźnika ładowania
    std::string method = "GET", body, contentType;
};

/// Elementy interfejsu pod kursorem.
enum class Hit {
    None, Tab, TabClose, NewTab, Back, Forward, Reload, Home, Address, Shield, Private, Theme, Menu,
    InfoOpen, InfoJs, InfoClose, Scrollbar, Content
};

class BrowserWindow : public PageUi {
public:
    bool create(const std::string& firstUrl, int nCmdShow);
    HWND hwnd() const { return hwnd_; }

    // ---- karty (window_nav.cpp)
    Tab* newTab(const std::string& url, bool priv, bool activate, int insertAfter = -1);
    void closeTab(int index);
    void activateTab(int index);
    Tab* activeTab();
    Tab* tabById(int id);
    int indexOf(const Tab* t) const;

    void navigate(Tab* t, const std::string& url, NavOptions opt = NavOptions());
    void navigateTyped(const std::string& text);
    void goBack(Tab* t);
    void goForward(Tab* t);
    void reload(Tab* t);
    void stop(Tab* t);

    // ---- PageUi (wywołania od stron, wątek UI) — window_nav.cpp
    void pageFrame(PageCtx* p, std::shared_ptr<const PageFrame> frame, const FirstInfo* first) override;
    void pageNavigate(PageCtx* p, const NavRequest& nav) override;
    void pageOpenWindow(PageCtx* p, const std::string& url) override;
    void pageScrollTo(PageCtx* p, float y) override;
    bool pageDialog(PageCtx* p, const std::string& message, bool confirm) override;

private:
    static LRESULT CALLBACK wndProc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK editProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    static LRESULT CALLBACK popupProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);
    LRESULT editHandle(HWND h, UINT msg, WPARAM wp, LPARAM lp, bool& handled);

    // ---- wygląd (window.cpp)
    const Theme& theme() const;
    void applyTheme();
    void updateDpi();
    void createFonts();
    void layoutChrome();
    void paint();
    void paintTabs();
    void paintToolbar();
    void paintInfoBar();
    void paintContent();
    void paintScrollbar(Tab* t);
    void paintStatus();
    void paintFavicon(Tab* t, const D2D1_RECT_F& r);
    Hit hitTest(int x, int y, int* index);
    void invalidateContent();
    void invalidateChrome();
    void updateAnimTimer();

    // ---- widok strony (window.cpp)
    D2D1_RECT_F contentRect() const;
    float pageScale(const Tab* t) const;
    float viewportCssW(const Tab* t) const;
    float viewportCssH(const Tab* t) const;
    float maxScroll(Tab* t) const;
    void scrollTo(Tab* t, float y, bool smooth);
    void scrollBy(Tab* t, float dy, bool smooth = true);
    bool pagePoint(int x, int y, float& px, float& py, float& pyFixed);
    const gm::LinkArea* linkAt(int x, int y);
    const gm::FormControl* controlAt(int x, int y, size_t* index = nullptr);
    void onContentClick(int x, int y, bool middle, bool ctrl);
    void onContentContextMenu(int x, int y);
    bool onPageKey(WPARAM vk);
    void onPageChar(wchar_t ch);
    void focusControl(Tab* t, const gm::FormControl& c, const ControlState& st);
    void blurControl();
    void sendFocusValue(Tab* t);
    void openSelect(Tab* t, const gm::FormControl& c, const ControlState& st);
    void scrollToFragment(Tab* t, const std::string& frag);

    // ---- ładowanie (window_nav.cpp)
    void startLoad(Tab* t, const std::string& url, const NavOptions& opt);
    void onLoaded(LoadResult& r, NavOptions opt);
    void startPage(Tab* t, const std::string& url, std::shared_ptr<std::string> html, bool internal, bool wrapper);
    void commitFirstFrame(Tab* t, std::shared_ptr<const PageFrame> frame, const FirstInfo& info);
    Tab* tabForPage(PageCtx* p);
    void syncViewport(Tab* t);
    void toggleJsForSite(Tab* t);
    void handleDownload(Tab* t, LoadResult& r);
    bool handleAction(Tab* t, const std::string& url);
    void showInternal(Tab* t, const std::string& url, const NavOptions& opt);
    void refreshInternalPages(bool onlyStart);
    void onImageReady(int tabId, const std::string& url);
    void sweepCookies();
    void housekeeping();
    void pinCurrent();
    void setZoom(Tab* t, float z);
    void toggleFullscreen();
    void updateAddressBar(bool force = false);
    std::string addressFor(const Tab* t) const;
    void updateTitle();
    PageEnv pageEnv(bool priv) const;
    bool accelerator(WPARAM vk, bool fromEdit);
    void showMenu();
    void onMenuCommand(UINT cmd);
    void positionEdit();
    float infoBarHeight() const;
    void saveState();
    void setStatus(const std::string& s, UINT ms = 0);

    // ---- podpowiedzi i tarcza (popups.cpp)
    void onAddressChanged();
    void fetchSuggestions();
    void showSuggestions(bool show);
    void moveSuggestion(int delta);
    void paintSuggestions(HWND h, HDC dc);
    void paintShieldPopup(HWND h, HDC dc);
    void showShieldPopup();
    void popupClick(HWND h, int x, int y);
    void popupMove(HWND h, int x, int y);

    HWND hwnd_ = nullptr, edit_ = nullptr, suggest_ = nullptr, shieldPop_ = nullptr;
    Renderer r_;
    float dpi_ = 1.f;
    HFONT uiFont_ = nullptr, iconFont_ = nullptr, smallFont_ = nullptr;
    HBRUSH editBrush_ = nullptr;
    bool fullscreen_ = false;
    WINDOWPLACEMENT savedPlacement_{sizeof(WINDOWPLACEMENT)};
    LONG_PTR savedStyle_ = 0;

    std::vector<std::unique_ptr<Tab>> tabs_;
    int active_ = -1;
    int nextTabId_ = 1;
    uint64_t navCounter_ = 1;

    // geometria (piksele fizyczne)
    int W_ = 0, H_ = 0;
    float tabH_ = 0, toolH_ = 0, infoH_ = 0;
    D2D1_RECT_F field_{}, btnBack_{}, btnFwd_{}, btnReload_{}, btnHome_{}, btnShield_{}, btnPrivate_{}, btnTheme_{}, btnMenu_{};
    D2D1_RECT_F newTabBtn_{}, infoOpen_{}, infoJs_{}, infoClose_{};
    std::vector<D2D1_RECT_F> tabRects_;

    // stan myszy
    Hit hover_ = Hit::None;
    int hoverIndex_ = -1;
    Hit pressed_ = Hit::None;
    int pressedIndex_ = -1;
    bool dragScroll_ = false;
    int shotIndex_ = 0;   // tryb --zrzut: numer kolejnego zrzutu
    float dragStartY_ = 0, dragStartScroll_ = 0;
    std::string hoverUrl_;
    std::string statusMsg_;
    bool editFocused_ = false;
    bool settingAddress_ = false;
    bool caretOn_ = true;
    bool animTimer_ = false;

    // podpowiedzi
    struct Suggestion { std::string text, url; bool history = false; };
    std::vector<Suggestion> sugg_;
    int suggSel_ = -1;
    int suggHover_ = -1;
    uint64_t suggSeq_ = 0;
    std::wstring typedText_;

    // popup tarczy
    RECT shieldTrust_{}, shieldJs_{}, shieldClear_{}, shieldSettings_{};
    int shieldHover_ = 0;

    // pozostałe
    std::vector<int> recentlyClosedUnused_;
    const gm::LayoutResult* fixedCacheFor_ = nullptr;
    bool fixedCacheVal_ = false;
    wchar_t pendingHighSurrogate_ = 0;
    bool editSelectAllOnUp_ = false;
    std::map<int, NavOptions> navOpts_;   // opcje trwającej nawigacji (klucz: id karty)
    uint64_t baseBlocked_ = 0;
};

}  // namespace app
