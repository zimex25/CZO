// CZO — główne okno: tworzenie, rysowanie interfejsu, mysz i klawiatura, widok strony.
#include "app/win.h"
#include "app/window.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>

#include "app/images.h"
#include "app/czo_logo_data.h"
#include "app/shield.h"
#include "app/storage.h"
#include "app/tasks.h"
#include "app/text_measurer.h"
#include "app/window_internal.h"
#include "gm/html.h"

namespace app {

namespace {
inline D2D1_RECT_F rf(float l, float t, float r, float b) { return D2D1::RectF(l, t, r, b); }
inline bool inRect(const D2D1_RECT_F& r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }
constexpr float kScrollbarW = 12.f;   // px (przed skalowaniem DPI)
}  // namespace

// ================================================================ tworzenie

bool BrowserWindow::create(const std::string& firstUrl, int nCmdShow) {
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{sizeof wc};
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                   GetSystemMetrics(SM_CYSMICON), 0);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kWindowClass;
    RegisterClassExW(&wc);

    WNDCLASSEXW pc{sizeof pc};
    pc.style = CS_DROPSHADOW;
    pc.lpfnWndProc = popupProc;
    pc.hInstance = inst;
    pc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    pc.lpszClassName = kPopupClass;
    RegisterClassExW(&pc);

    UINT sysDpi = GetDpiForSystem();
    float s = sysDpi / 96.f;
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int w = std::min((int)(1280 * s), (int)(work.right - work.left));
    int h = std::min((int)(860 * s), (int)(work.bottom - work.top));
    hwnd_ = CreateWindowExW(0, kWindowClass, L"CZO", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT,
                            CW_USEDEFAULT, w, h, nullptr, nullptr, inst, this);
    if (!hwnd_) return false;
    tasksInit(hwnd_);
    updateDpi();
    r_.init(hwnd_);

    edit_ = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_LEFT, 0, 0, 10, 10, hwnd_,
                            (HMENU)(INT_PTR)10, inst, nullptr);
    SetWindowSubclass(edit_, editProc, 1, (DWORD_PTR)this);
    SendMessageW(edit_, EM_SETCUEBANNER, TRUE, (LPARAM)L"Szukaj (DuckDuckGo) lub wpisz adres");
    SendMessageW(edit_, EM_SETLIMITTEXT, 8192, 0);

    suggest_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kPopupClass, L"", WS_POPUP, 0, 0, 10, 10, hwnd_,
                               nullptr, inst, nullptr);
    shieldPop_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kPopupClass, L"", WS_POPUP, 0, 0, 10, 10, hwnd_,
                                 nullptr, inst, nullptr);
    SetWindowLongPtrW(suggest_, GWLP_USERDATA, (LONG_PTR)this);
    SetWindowLongPtrW(shieldPop_, GWLP_USERDATA, (LONG_PTR)this);
    DWORD round = 2;   // DWMWCP_ROUND (Windows 11)
    DwmSetWindowAttribute(suggest_, 33, &round, sizeof round);
    DwmSetWindowAttribute(shieldPop_, 33, &round, sizeof round);

    createFonts();
    applyTheme();

    setPageUi(this);
    ImageCache::instance().onReady = [this](int tabId, const std::string& url) { onImageReady(tabId, url); };
    StartData::instance().onChange = [this] { refreshInternalPages(true); };

    const ShotConfig& shot = shotConfig();
    if (!shot.png.empty()) {
        // Tryb diagnostyczny: stały rozmiar, okno poza ekranem (nie przeszkadza), karta prywatna (bez historii).
        int vx = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) + 64;
        SetWindowPos(hwnd_, nullptr, vx, 0, (int)(1280 * s), (int)(900 * s), SWP_NOZORDER | SWP_NOACTIVATE);
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        UpdateWindow(hwnd_);
        newTab(firstUrl.empty() ? "czo://start" : firstUrl, true, true);
        SetTimer(hwnd_, kTimerShot, (UINT)shot.waitMs, nullptr);
    } else {
        ShowWindow(hwnd_, nCmdShow);
        UpdateWindow(hwnd_);
        newTab(firstUrl.empty() ? "czo://start" : firstUrl, false, true);
    }
    SetTimer(hwnd_, kTimerHouse, 30000, nullptr);
    return true;
}

// ================================================================ wygląd

const Theme& BrowserWindow::theme() const { return settings().isDark() ? themeDark() : themeLight(); }

void BrowserWindow::applyTheme() {
    const Theme& t = theme();
    BOOL dark = t.dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd_, 20, &dark, sizeof dark);   // DWMWA_USE_IMMERSIVE_DARK_MODE
    COLORREF cap = rgbToColorref(t.bg);
    DwmSetWindowAttribute(hwnd_, 35, &cap, sizeof cap);     // DWMWA_CAPTION_COLOR (Windows 11)
    COLORREF txt = rgbToColorref(t.text);
    DwmSetWindowAttribute(hwnd_, 36, &txt, sizeof txt);     // DWMWA_TEXT_COLOR
    if (editBrush_) DeleteObject(editBrush_);
    editBrush_ = CreateSolidBrush(rgbToColorref(t.field));
    InvalidateRect(hwnd_, nullptr, FALSE);
    if (edit_) InvalidateRect(edit_, nullptr, TRUE);
}

void BrowserWindow::updateDpi() {
    UINT d = GetDpiForWindow(hwnd_);
    dpi_ = (d ? d : 96) / 96.f;
    tabH_ = std::round(40 * dpi_);
    toolH_ = std::round(46 * dpi_);
}

void BrowserWindow::createFonts() {
    if (uiFont_) DeleteObject(uiFont_);
    if (smallFont_) DeleteObject(smallFont_);
    if (iconFont_) DeleteObject(iconFont_);
    auto mk = [&](int px, int weight, const wchar_t* face) {
        return CreateFontW(-(int)std::round(px * dpi_), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
    };
    uiFont_ = mk(15, FW_NORMAL, L"Segoe UI");
    smallFont_ = mk(12, FW_NORMAL, L"Segoe UI");
    iconFont_ = mk(14, FW_NORMAL, L"Segoe MDL2 Assets");
    if (edit_) SendMessageW(edit_, WM_SETFONT, (WPARAM)uiFont_, TRUE);
}

float BrowserWindow::infoBarHeight() const {
    if (active_ < 0 || active_ >= (int)tabs_.size()) return 0;
    const Tab* t = tabs_[active_].get();
    return (t->jsOnly && !t->jsActive) ? std::round(34 * dpi_) : 0;
}

void BrowserWindow::layoutChrome() {
    RECT rc;
    GetClientRect(hwnd_, &rc);
    W_ = rc.right;
    H_ = rc.bottom;
    float s = dpi_;
    infoH_ = infoBarHeight();
    // karty
    tabRects_.clear();
    float x = 8 * s;
    float newW = 36 * s;
    float avail = W_ - x - newW - 16 * s;
    int n = (int)tabs_.size();
    float tw = n ? std::min(240 * s, std::max(48 * s, avail / n)) : 0;
    for (int i = 0; i < n; ++i) {
        tabRects_.push_back(rf(x, 6 * s, x + tw, tabH_));
        x += tw;
    }
    newTabBtn_ = rf(x + 4 * s, 8 * s, x + 4 * s + 30 * s, 8 * s + 28 * s);
    // pasek narzędzi
    float ty = tabH_, bs = 34 * s, cy = ty + (toolH_ - bs) / 2;
    float bx = 8 * s;
    auto btn = [&](D2D1_RECT_F& r) {
        r = rf(bx, cy, bx + bs, cy + bs);
        bx += bs + 2 * s;
    };
    btn(btnBack_);
    btn(btnFwd_);
    btn(btnReload_);
    btn(btnHome_);
    float rx = W_ - 8 * s;
    auto rbtn = [&](D2D1_RECT_F& r) {
        r = rf(rx - bs, cy, rx, cy + bs);
        rx -= bs + 2 * s;
    };
    rbtn(btnMenu_);
    rbtn(btnTheme_);
    rbtn(btnPrivate_);
    rbtn(btnShield_);
    field_ = rf(bx + 6 * s, ty + 6 * s, std::max(bx + 60 * s, rx - 6 * s), ty + toolH_ - 6 * s);
    float ib = tabH_ + toolH_;
    infoClose_ = rf(W_ - 36 * s, ib + 4 * s, W_ - 8 * s, ib + infoH_ - 4 * s);
    infoOpen_ = rf(W_ - 270 * s, ib + 5 * s, W_ - 44 * s, ib + infoH_ - 5 * s);
    infoJs_ = rf(infoOpen_.left - 266 * s, ib + 5 * s, infoOpen_.left - 8 * s, ib + infoH_ - 5 * s);
    positionEdit();
}

void BrowserWindow::positionEdit() {
    if (!edit_) return;
    float s = dpi_;
    HDC dc = GetDC(edit_);
    HGDIOBJ old = SelectObject(dc, uiFont_);
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    ReleaseDC(edit_, dc);
    int eh = tm.tmHeight + 2;
    int ex = (int)(field_.left + 34 * s);
    int ew = (int)(field_.right - 52 * s) - ex;
    int ey = (int)((field_.top + field_.bottom) / 2 - eh / 2.f);
    SetWindowPos(edit_, nullptr, ex, ey, std::max(10, ew), eh, SWP_NOZORDER | SWP_NOACTIVATE);
}

D2D1_RECT_F BrowserWindow::contentRect() const {
    float top = tabH_ + toolH_ + infoBarHeight();
    return rf(0, top, std::max(top, (float)W_ - kScrollbarW * dpi_), (float)std::max<int>(H_, (int)top + 1));
}

float BrowserWindow::pageScale(const Tab* t) const { return dpi_ * (t ? t->zoom : 1.f); }
float BrowserWindow::viewportCssW(const Tab* t) const {
    D2D1_RECT_F r = contentRect();
    return std::max(100.f, (r.right - r.left) / pageScale(t));
}
float BrowserWindow::viewportCssH(const Tab* t) const {
    D2D1_RECT_F r = contentRect();
    return std::max(50.f, (r.bottom - r.top) / pageScale(t));
}

float BrowserWindow::maxScroll(Tab* t) const {
    if (!t || !t->layout()) return 0;
    return std::max(0.f, t->layout()->contentHeight - viewportCssH(t));
}

void BrowserWindow::scrollTo(Tab* t, float y, bool smooth) {
    if (!t) return;
    y = std::max(0.f, std::min(y, maxScroll(t)));
    t->targetScroll = y;
    if (!smooth) {
        t->scrollY = y;
        if (t->page) t->page->setScroll(y);   // window.scrollY dla JS (zdarzenie scroll jest dławione na stronie)
    }
    updateAnimTimer();
    invalidateContent();
}

void BrowserWindow::scrollBy(Tab* t, float dy, bool smooth) {
    if (!t) return;
    t->fragment.clear();   // użytkownik przewija — nie wracaj do kotwicy przy kolejnych układach
    float base = smooth ? t->targetScroll : t->scrollY;
    scrollTo(t, base + dy, smooth);
}

void BrowserWindow::invalidateContent() {
    D2D1_RECT_F c = contentRect();
    RECT r{0, (LONG)(tabH_ + toolH_ - 3 * dpi_), W_, H_};
    (void)c;
    InvalidateRect(hwnd_, &r, FALSE);
}

void BrowserWindow::invalidateChrome() {
    RECT r{0, 0, W_, (LONG)(tabH_ + toolH_ + infoBarHeight())};
    InvalidateRect(hwnd_, &r, FALSE);
}

void BrowserWindow::updateAnimTimer() {
    bool need = false;
    for (auto& t : tabs_) if (t->loading) need = true;
    Tab* a = activeTab();
    if (a && std::fabs(a->targetScroll - a->scrollY) > 0.5f) need = true;
    if (need && !animTimer_) {
        SetTimer(hwnd_, kTimerAnim, 16, nullptr);
        animTimer_ = true;
    } else if (!need && animTimer_) {
        KillTimer(hwnd_, kTimerAnim);
        animTimer_ = false;
    }
}

// ================================================================ rysowanie

void BrowserWindow::paint() {
    PAINTSTRUCT ps;
    BeginPaint(hwnd_, &ps);
    EndPaint(hwnd_, &ps);
    if (!r_.begin()) return;
    const Theme& t = theme();
    r_.clear(t.bg);
    paintContent();
    paintTabs();
    paintToolbar();
    paintInfoBar();
    paintStatus();
    r_.end();
}

void BrowserWindow::paintFavicon(Tab* t, const D2D1_RECT_F& r) {
    const Theme& th = theme();
    float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2, rad = (r.right - r.left) / 2;
    if (t->loading) {
        float ang = (float)(tickMs() % 1000) * 0.36f;
        r_.ellipse(cx, cy, rad - 1.5f * dpi_, rad - 1.5f * dpi_, th.muted, false, 2 * dpi_, 0.25f);
        r_.arc(cx, cy, rad - 1.5f * dpi_, ang, 100.f, t->priv ? th.privateAcc : th.accent, 2 * dpi_);
        return;
    }
    if (startsWith(t->url, "czo:")) {
        // logo CZO (rysunek Jana Czochralskiego): białe linie na ciemnym pasku kart, czarne na jasnym
        const char* logo = settings().isDark() ? kCzoLogoLight : kCzoLogoDark;
        ID2D1Bitmap* lb = ImageCache::instance().bitmap(logo, r_.rt(), r_.generation());
        if (lb) {
            D2D1_RECT_F lr = rf(r.left - 2 * dpi_, r.top - 2 * dpi_, r.right + 2 * dpi_, r.bottom + 2 * dpi_);
            r_.bitmap(lb, lr);
            return;
        }
        ImageCache::instance().request(logo, ImageRequestCtx{});
        r_.fill(r, th.accent, 4 * dpi_);
        r_.text(L"CZ", rf(r.left - 2, r.top, r.right + 2, r.bottom), {255, 255, 255}, 7.5f * dpi_, 800, 1);
        return;
    }
    ID2D1Bitmap* bmp = nullptr;
    if (!t->faviconUrl.empty()) bmp = ImageCache::instance().bitmap(t->faviconUrl, r_.rt(), r_.generation());
    if (bmp) r_.bitmap(bmp, r);
    else r_.icon(kIcoGlobe, r, th.muted, 14 * dpi_);
}

void BrowserWindow::paintTabs() {
    const Theme& th = theme();
    float s = dpi_;
    r_.fill(rf(0, 0, (float)W_, tabH_), th.bg);
    for (size_t i = 0; i < tabs_.size() && i < tabRects_.size(); ++i) {
        Tab* t = tabs_[i].get();
        D2D1_RECT_F r = tabRects_[i];
        bool act = (int)i == active_;
        bool hov = (hover_ == Hit::Tab || hover_ == Hit::TabClose) && hoverIndex_ == (int)i;
        if (act) {
            r_.fill(rf(r.left, r.top, r.right, r.bottom + 8 * s), th.toolbar, 9 * s);
        } else if (hov) {
            r_.fill(rf(r.left + 2 * s, r.top + 2 * s, r.right - 2 * s, r.bottom - 5 * s), th.hover, 8 * s);
        } else if ((int)i + 1 != active_ && i + 1 < tabs_.size()) {
            r_.line(r.right, r.top + 10 * s, r.right, r.bottom - 10 * s, th.border, 1.f);
        }
        if (t->priv) {
            r_.fill(rf(r.left + 10 * s, r.top + (act ? 0 : 2 * s), r.right - 10 * s, r.top + (act ? 2.5f : 4.5f) * s),
                    th.privateAcc, 1.5f * s);
        }
        float cy = (r.top + r.bottom) / 2 + (act ? 1 : -1) * s;
        D2D1_RECT_F fav = rf(r.left + 12 * s, cy - 8 * s, r.left + 28 * s, cy + 8 * s);
        paintFavicon(t, fav);
        bool showClose = act || hov || (r.right - r.left) > 110 * s;
        float titleR = showClose ? r.right - 32 * s : r.right - 8 * s;
        r_.text(widen(t->displayTitle()), rf(fav.right + 8 * s, cy - 10 * s, titleR, cy + 10 * s), act ? th.text : th.muted,
                13 * s, 400);
        if (showClose) {
            D2D1_RECT_F cr = rf(r.right - 30 * s, cy - 11 * s, r.right - 8 * s, cy + 11 * s);
            if (hover_ == Hit::TabClose && hoverIndex_ == (int)i) r_.fill(cr, th.border, 5 * s);
            r_.icon(kIcoClose, cr, th.muted, 9 * s);
        }
    }
    D2D1_RECT_F nb = newTabBtn_;
    if (hover_ == Hit::NewTab) r_.fill(nb, th.hover, 7 * s);
    r_.icon(kIcoAdd, nb, th.text, 13 * s);
}

void BrowserWindow::paintToolbar() {
    const Theme& th = theme();
    float s = dpi_;
    Tab* t = activeTab();
    float top = tabH_;
    r_.fill(rf(0, top, (float)W_, top + toolH_), th.toolbar);
    auto button = [&](const D2D1_RECT_F& r, Hit h, wchar_t glyph, bool enabled, Rgb color) {
        if (enabled && hover_ == h) r_.fill(r, pressed_ == h ? th.border : th.hover, 8 * s);
        r_.icon(glyph, r, color, 15 * s, enabled ? 1.f : 0.35f);
    };
    button(btnBack_, Hit::Back, kIcoBack, t && !t->back.empty(), th.text);
    button(btnFwd_, Hit::Forward, kIcoFwd, t && !t->fwd.empty(), th.text);
    button(btnReload_, Hit::Reload, t && t->loading ? kIcoStop : kIcoReload, true, th.text);
    button(btnHome_, Hit::Home, kIcoHome, true, th.text);
    button(btnShield_, Hit::Shield, kIcoShield, true, shield().listsReady ? th.accent : th.muted);
    button(btnPrivate_, Hit::Private, kIcoPrivate, true, th.privateAcc);
    button(btnTheme_, Hit::Theme, th.dark ? kIcoSun : kIcoMoon, true, th.text);
    button(btnMenu_, Hit::Menu, kIcoMenu, true, th.text);

    // pole adresu
    D2D1_RECT_F f = field_;
    float rad = (f.bottom - f.top) / 2;
    r_.fill(f, th.field, rad);   // kolor jak tło kontrolki EDIT (WM_CTLCOLOREDIT)
    if (editFocused_) r_.stroke(f, th.accent, 2 * s, rad);
    else if (hover_ == Hit::Address) r_.stroke(f, th.border, 1 * s, rad);
    else if (t && t->priv) r_.stroke(f, th.privateAcc, 1 * s, rad, 0.7f);
    std::string url = t ? (t->loading && !t->pendingUrl.empty() ? t->pendingUrl : t->url) : "";
    wchar_t glyph = kIcoSearch;
    Rgb gc = th.muted;
    if (startsWith(url, "https://")) { glyph = kIcoLock; gc = th.text; }
    else if (startsWith(url, "http://")) { glyph = kIcoWarning; gc = th.danger; }
    else if (startsWith(url, "czo://") && url != "czo://start") { glyph = kIcoInfo; }
    r_.icon(glyph, rf(f.left + 8 * s, f.top, f.left + 32 * s, f.bottom), gc, 13 * s);
    if (t && std::fabs(t->zoom - 1.f) > 0.01f) {
        wchar_t buf[16];
        swprintf(buf, 16, L"%d%%", (int)std::round(t->zoom * 100));
        r_.text(buf, rf(f.right - 52 * s, f.top, f.right - 12 * s, f.bottom), th.muted, 12 * s, 400, 2);
    }
    // pasek postępu
    if (t && t->loading) {
        float y = top + toolH_ - 2.5f * s;
        r_.fill(rf(0, y, W_ * std::max(0.05f, t->progress), y + 2.5f * s), t->priv ? th.privateAcc : th.accent);
    } else {
        r_.line(0, top + toolH_ - 0.5f, (float)W_, top + toolH_ - 0.5f, th.border, 1.f, 0.6f);
    }
}

void BrowserWindow::paintInfoBar() {
    if (infoH_ <= 0) return;
    const Theme& th = theme();
    float s = dpi_;
    float top = tabH_ + toolH_;
    Rgb bg = th.dark ? Rgb{0x33, 0x2A, 0x1E} : Rgb{0xFF, 0xF1, 0xD6};
    r_.fill(rf(0, top, (float)W_, top + infoH_), bg);
    r_.icon(kIcoInfo, rf(10 * s, top, 34 * s, top + infoH_), th.accent, 14 * s);
    r_.text(L"Ta strona wymaga JavaScriptu, który jest wyłączony w CZO.", rf(40 * s, top, infoJs_.left - 8 * s, top + infoH_),
            th.text, 13 * s);
    r_.fill(infoJs_, hover_ == Hit::InfoJs ? th.accent : th.field, 6 * s);
    r_.text(L"Włącz JavaScript dla tej strony", infoJs_, hover_ == Hit::InfoJs ? Rgb{255, 255, 255} : th.text, 12.5f * s, 600, 1);
    r_.fill(infoOpen_, hover_ == Hit::InfoOpen ? th.accent : th.field, 6 * s);
    r_.text(L"Otwórz w zwykłej przeglądarce", infoOpen_, hover_ == Hit::InfoOpen ? Rgb{255, 255, 255} : th.text, 12.5f * s, 600, 1);
    if (hover_ == Hit::InfoClose) r_.fill(infoClose_, th.hover, 5 * s);
    r_.icon(kIcoClose, infoClose_, th.muted, 10 * s);
}

void BrowserWindow::paintContent() {
    const Theme& th = theme();
    Tab* t = activeTab();
    D2D1_RECT_F area = contentRect();
    float s = dpi_;
    // pasek przewijania (tło)
    D2D1_RECT_F sb = rf(area.right, area.top, (float)W_, area.bottom);
    if (!t || !t->layout()) {
        r_.fill(rf(0, area.top, (float)W_, area.bottom), th.dark ? Rgb{0x12, 0x12, 0x16} : Rgb{0xF3, 0xF3, 0xF6});
        return;
    }
    PageView v;
    v.layout = t->layout();
    v.states = &t->frame->states;
    v.focusValue = t->focus.value;
    v.area = area;
    v.scale = pageScale(t);
    v.scrollY = t->scrollY;
    v.focusNode = t->focus.node;
    v.caret = t->focus.caret;
    v.caretVisible = caretOn_ && GetFocus() == hwnd_;
    r_.paintPage(v);
    const gm::Color& cb = v.layout->canvasBackground;
    Rgb sbBg = cb.a ? Rgb{cb.r, cb.g, cb.b} : Rgb{255, 255, 255};
    r_.fill(sb, sbBg);
    paintScrollbar(t);
    (void)s;
}

void BrowserWindow::paintScrollbar(Tab* t) {
    float ms = maxScroll(t);
    if (ms <= 0) return;
    D2D1_RECT_F area = contentRect();
    float s = dpi_;
    float track = area.bottom - area.top;
    float view = viewportCssH(t);
    float content = t->layout()->contentHeight;
    float thumbH = std::max(32 * s, track * view / content);
    float thumbY = area.top + (track - thumbH) * (t->scrollY / ms);
    const gm::Color& cb = t->layout()->canvasBackground;
    bool darkBg = cb.a && (cb.r * 0.3f + cb.g * 0.59f + cb.b * 0.11f) < 128;
    Rgb c = darkBg ? Rgb{0x80, 0x80, 0x8A} : Rgb{0x9A, 0x9A, 0xA4};
    bool hot = hover_ == Hit::Scrollbar || dragScroll_;
    float w = hot ? 8 * s : 5 * s;
    float x = W_ - 2 * s - w;
    r_.fill(rf(x, thumbY + 2 * s, x + w, thumbY + thumbH - 2 * s), c, w / 2, hot ? 0.9f : 0.6f);
}

void BrowserWindow::paintStatus() {
    Tab* t = activeTab();
    std::string msg = hoverUrl_;
    if (msg.empty()) msg = statusMsg_;
    if (msg.empty() && t && t->loading) msg = "Wczytywanie " + hostOf(t->pendingUrl) + "…";
    if (msg.empty()) return;
    const Theme& th = theme();
    float s = dpi_;
    std::wstring w = widen(msg);
    float tw = r_.textWidth(w, 12 * s) + 20 * s;
    tw = std::min(tw, W_ * 0.6f);
    float h = 24 * s;
    D2D1_RECT_F r = rf(4 * s, H_ - h - 4 * s, 4 * s + tw, (float)H_ - 4 * s);
    r_.fill(r, th.toolbar, 6 * s, 0.97f);
    r_.stroke(r, th.border, 1, 6 * s);
    r_.text(w, rf(r.left + 10 * s, r.top, r.right - 8 * s, r.bottom), th.text, 12 * s);
}

// ================================================================ trafienia

Hit BrowserWindow::hitTest(int x, int y, int* index) {
    float fx = (float)x, fy = (float)y;
    if (index) *index = -1;
    if (fy < tabH_) {
        for (size_t i = 0; i < tabRects_.size(); ++i) {
            const D2D1_RECT_F& r = tabRects_[i];
            if (fx >= r.left && fx < r.right && fy >= r.top - 6 * dpi_) {
                if (index) *index = (int)i;
                float cy = (r.top + r.bottom) / 2;
                if (fx >= r.right - 30 * dpi_ && fx < r.right - 8 * dpi_ && std::fabs(fy - cy) < 12 * dpi_) return Hit::TabClose;
                return Hit::Tab;
            }
        }
        if (inRect(newTabBtn_, fx, fy)) return Hit::NewTab;
        return Hit::None;
    }
    if (fy < tabH_ + toolH_) {
        if (inRect(btnBack_, fx, fy)) return Hit::Back;
        if (inRect(btnFwd_, fx, fy)) return Hit::Forward;
        if (inRect(btnReload_, fx, fy)) return Hit::Reload;
        if (inRect(btnHome_, fx, fy)) return Hit::Home;
        if (inRect(btnShield_, fx, fy)) return Hit::Shield;
        if (inRect(btnPrivate_, fx, fy)) return Hit::Private;
        if (inRect(btnTheme_, fx, fy)) return Hit::Theme;
        if (inRect(btnMenu_, fx, fy)) return Hit::Menu;
        if (inRect(field_, fx, fy)) return Hit::Address;
        return Hit::None;
    }
    if (infoH_ > 0 && fy < tabH_ + toolH_ + infoH_) {
        if (inRect(infoOpen_, fx, fy)) return Hit::InfoOpen;
        if (inRect(infoJs_, fx, fy)) return Hit::InfoJs;
        if (inRect(infoClose_, fx, fy)) return Hit::InfoClose;
        return Hit::None;
    }
    if (fx >= contentRect().right) return Hit::Scrollbar;
    return Hit::Content;
}

bool BrowserWindow::pagePoint(int x, int y, float& px, float& py, float& pyFixed) {
    Tab* t = activeTab();
    if (!t || !t->layout()) return false;
    D2D1_RECT_F a = contentRect();
    if (x < a.left || x >= a.right || y < a.top || y >= a.bottom) return false;
    float sc = pageScale(t);
    px = (x - a.left) / sc;
    pyFixed = (y - a.top) / sc;
    py = pyFixed + t->scrollY;
    return true;
}

const gm::LinkArea* BrowserWindow::linkAt(int x, int y) {
    float px, py, pf;
    if (!pagePoint(x, y, px, py, pf)) return nullptr;
    const auto& links = activeTab()->layout()->links;
    for (auto it = links.rbegin(); it != links.rend(); ++it)
        if (it->rect.contains(px, py)) return &*it;
    return nullptr;
}

const gm::FormControl* BrowserWindow::controlAt(int x, int y, size_t* index) {
    float px, py, pf;
    if (!pagePoint(x, y, px, py, pf)) return nullptr;
    const auto& cs = activeTab()->layout()->controls;
    for (size_t i = cs.size(); i-- > 0;) {
        if (cs[i].rect.contains(px, cs[i].fixed ? pf : py)) {
            if (index) *index = i;
            return &cs[i];
        }
    }
    return nullptr;
}

// ================================================================ strona: kliknięcia i klawiatura
// UI nigdy nie czyta DOM: stan kontrolek pochodzi z PageFrame, a zmiany idą do PageCtx (wątek strony).

static bool isTextKind(gm::ControlKind k) {
    using K = gm::ControlKind;
    return k == K::Text || k == K::Password || k == K::Search || k == K::Email || k == K::Number || k == K::TextArea;
}

static const ControlState& stateAt(const PageFrame& f, size_t i) {
    static const ControlState kEmpty;
    return i < f.states.size() ? f.states[i] : kEmpty;
}

void BrowserWindow::focusControl(Tab* t, const gm::FormControl& c, const ControlState& st) {
    if (!t || !t->frame) return;
    t->focus.node = c.element;
    t->focus.frameId = t->frame->id;
    t->focus.kind = c.kind;
    t->focus.value = st.value;
    t->focus.caret = st.value.size();
    t->focus.maxLength = st.maxLength;
    caretOn_ = true;
    SetFocus(hwnd_);
    SetTimer(hwnd_, kTimerCaret, GetCaretBlinkTime() ? GetCaretBlinkTime() : 530, nullptr);
    invalidateContent();
}

void BrowserWindow::blurControl() {
    Tab* t = activeTab();
    if (t) t->focus = FormFocus{};
    KillTimer(hwnd_, kTimerCaret);
    invalidateContent();
}

void BrowserWindow::sendFocusValue(Tab* t) {
    if (!t || !t->page || !t->focus.node) return;
    t->page->setValue(t->focus.frameId, t->focus.node, t->focus.value);
}

void BrowserWindow::onContentClick(int x, int y, bool middle, bool ctrl) {
    Tab* t = activeTab();
    if (!t || !t->layout() || !t->page) return;
    std::shared_ptr<const PageFrame> frame = t->frame;   // utrzymaj ramkę podczas obsługi (także w menu modalnych)
    std::shared_ptr<PageCtx> page = t->page;
    float px = 0, py = 0, pf = 0;
    pagePoint(x, y, px, py, pf);
    using K = gm::ControlKind;
    if (!middle) {
        size_t ci = 0;
        if (const gm::FormControl* c = controlAt(x, y, &ci)) {
            const ControlState& st = stateAt(*frame, ci);
            if (!c->element || st.disabled) return;
            if (isTextKind(c->kind)) {
                if (!st.readonly) {
                    focusControl(t, *c, st);
                    // kursor w miejscu kliknięcia (pola jednowierszowe, bez hasła)
                    if (c->kind != K::TextArea && c->kind != K::Password) {
                        const std::string& v = t->focus.value;
                        float rel = px - c->rect.x - 6.f;
                        size_t best = v.size();
                        if (rel < 0) best = 0;
                        else {
                            for (size_t i = 0; i < v.size();) {
                                size_t nx = utf8Next(v, i);
                                float w0 = r_.caretX(c->font, v, i), w1 = r_.caretX(c->font, v, nx);
                                if (rel < (w0 + w1) / 2) { best = i; break; }
                                i = nx;
                            }
                        }
                        t->focus.caret = best;
                    }
                }
                if (t->jsActive) page->clickControl(frame->id, c->element, c->kind, px, c->fixed ? pf : py);
                return;
            }
            blurControl();
            if (c->kind == K::Select) {
                if (t->jsActive) page->clickControl(frame->id, c->element, c->kind, px, py);
                openSelect(t, *c, st);
                return;
            }
            page->clickControl(frame->id, c->element, c->kind, px, c->fixed ? pf : py);
            return;
        }
    }
    if (const gm::LinkArea* l = linkAt(x, y)) {
        std::string href = l->href;
        std::string target = lower(l->target);
        if (href.empty() || startsWith(lower(href), "javascript:")) {
            if (t->jsActive && !middle) page->clickLink(frame->id, l->element, px, py, NavRequest{});
            return;
        }
        NavRequest nav;
        nav.url = href;
        nav.fromInternal = page->internal();
        nav.target = (middle || ctrl) ? 2 : (target == "_blank" || target == "_new") ? 1 : 0;
        if (t->jsActive && !middle && l->element) page->clickLink(frame->id, l->element, px, py, nav);
        else pageNavigate(page.get(), nav);
        return;
    }
    if (!middle) {
        blurControl();
        if (t->jsActive) page->clickAt(px, py);
    }
}

void BrowserWindow::openSelect(Tab* t, const gm::FormControl& c, const ControlState& st) {
    if (!t || c.options.empty() || !t->frame) return;
    HMENU m = CreatePopupMenu();
    for (size_t i = 0; i < c.options.size() && i < 500; ++i) {
        UINT flags = MF_STRING | ((int)i == st.selected ? MF_CHECKED : 0);
        if (i && i % 40 == 0) flags |= MF_MENUBARBREAK;
        AppendMenuW(m, flags, kCmdSelectBase + i, widen(c.options[i]).c_str());
    }
    D2D1_RECT_F a = contentRect();
    float sc = pageScale(t);
    POINT p{(LONG)(a.left + c.rect.x * sc), (LONG)(a.top + (c.rect.y + c.rect.h - (c.fixed ? 0 : t->scrollY)) * sc)};
    ClientToScreen(hwnd_, &p);
    gm::Node* n = c.element;
    uint64_t frameId = t->frame->id;
    std::shared_ptr<PageCtx> page = t->page;
    UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_NONOTIFY, p.x, p.y, 0, hwnd_, nullptr);
    DestroyMenu(m);
    // Podczas menu karta mogła przejść gdzie indziej — wtedy PageCtx jest zamknięty i zignoruje wywołanie.
    if (cmd >= kCmdSelectBase && page) page->selectOption(frameId, n, (int)(cmd - kCmdSelectBase));
}

bool BrowserWindow::onPageKey(WPARAM vk) {
    Tab* t = activeTab();
    if (!t) return false;
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    if (t->focus.node && t->page) {
        std::string& v = t->focus.value;
        size_t& c = t->focus.caret;
        if (c > v.size()) c = v.size();
        bool textarea = t->focus.kind == gm::ControlKind::TextArea;
        bool changed = false;
        switch (vk) {
            case VK_BACK:
                if (c > 0) {
                    size_t p = ctrl ? 0 : utf8Prev(v, c);
                    v.erase(p, c - p);
                    c = p;
                    changed = true;
                }
                break;
            case VK_DELETE:
                if (c < v.size()) {
                    v.erase(c, utf8Next(v, c) - c);
                    changed = true;
                }
                break;
            case VK_LEFT: c = utf8Prev(v, c); break;
            case VK_RIGHT: c = utf8Next(v, c); break;
            case VK_HOME:
                if (textarea) { while (c > 0 && v[c - 1] != '\n') c--; }
                else c = 0;
                break;
            case VK_END:
                if (textarea) { while (c < v.size() && v[c] != '\n') c++; }
                else c = v.size();
                break;
            case VK_RETURN:
                if (!textarea) {
                    t->page->submit(t->focus.frameId, t->focus.node, true);
                    blurControl();
                }
                return true;   // w textarea znak nowej linii wstawi WM_CHAR
            case VK_ESCAPE:
                blurControl();
                return true;
            case VK_TAB: {
                if (!t->frame) return true;
                const auto& cs = t->frame->layout->controls;
                int cur = -1;
                for (size_t i = 0; i < cs.size(); ++i) if (cs[i].element == t->focus.node) cur = (int)i;
                int nn = (int)cs.size();
                for (int k = 1; k <= nn; ++k) {
                    int j = ((cur + (shift ? -k : k)) % nn + nn) % nn;
                    const ControlState& st = stateAt(*t->frame, j);
                    if (isTextKind(cs[j].kind) && !st.disabled && !st.readonly) {
                        focusControl(t, cs[j], st);
                        float vh = viewportCssH(t);
                        if (cs[j].rect.y < t->scrollY || cs[j].rect.y + cs[j].rect.h > t->scrollY + vh)
                            scrollTo(t, cs[j].rect.y - vh / 3, true);
                        break;
                    }
                }
                return true;
            }
            case 'A':
                if (ctrl) { c = v.size(); return true; }
                return false;
            case 'V':
                if (ctrl && OpenClipboard(hwnd_)) {
                    HANDLE h = GetClipboardData(CF_UNICODETEXT);
                    std::string add;
                    if (h) {
                        const wchar_t* p = (const wchar_t*)GlobalLock(h);
                        if (p) { add = narrow(std::wstring(p)); GlobalUnlock(h); }
                    }
                    CloseClipboard();
                    if (!textarea) {
                        for (auto& ch : add) if (ch == '\r' || ch == '\n') ch = ' ';
                    } else {
                        add = replaceAll(add, "\r\n", "\n");
                    }
                    v.insert(c, add);
                    c += add.size();
                    changed = true;
                    break;
                }
                return false;
            case 'C':
                if (ctrl) {
                    if (t->focus.kind != gm::ControlKind::Password) copyToClipboard(hwnd_, v);
                    return true;
                }
                return false;
            default:
                return false;
        }
        if (changed) sendFocusValue(t);
        caretOn_ = true;
        invalidateContent();
        return true;
    }
    float vh = viewportCssH(t);
    switch (vk) {
        case VK_NEXT: scrollBy(t, vh * 0.9f); return true;
        case VK_PRIOR: scrollBy(t, -vh * 0.9f); return true;
        case VK_SPACE: scrollBy(t, shift ? -vh * 0.9f : vh * 0.9f); return true;
        case VK_DOWN: scrollBy(t, 40); return true;
        case VK_UP: scrollBy(t, -40); return true;
        case VK_HOME: scrollTo(t, 0, true); return true;
        case VK_END: scrollTo(t, maxScroll(t), true); return true;
        case 'C':
            if (ctrl && !t->url.empty() && !startsWith(t->url, "czo:")) {
                copyToClipboard(hwnd_, t->url);
                setStatus("Skopiowano adres strony", 1800);
                return true;
            }
            return false;
        default: return false;
    }
}

void BrowserWindow::onPageChar(wchar_t ch) {
    Tab* t = activeTab();
    if (!t || !t->focus.node || !t->page) return;
    uint32_t cp = ch;
    if (ch >= 0xD800 && ch <= 0xDBFF) { pendingHighSurrogate_ = ch; return; }
    if (ch >= 0xDC00 && ch <= 0xDFFF) {
        if (!pendingHighSurrogate_) return;
        cp = 0x10000 + ((pendingHighSurrogate_ - 0xD800) << 10) + (ch - 0xDC00);
        pendingHighSurrogate_ = 0;
    }
    bool textarea = t->focus.kind == gm::ControlKind::TextArea;
    if (cp == '\r') {
        if (!textarea) return;
        cp = '\n';
    } else if (cp < 32 || cp == 127) {
        return;   // znaki sterujące obsługuje WM_KEYDOWN
    }
    std::string& v = t->focus.value;
    size_t& c = t->focus.caret;
    if (c > v.size()) c = v.size();
    if (t->focus.maxLength > 0) {
        int chars = 0;
        for (size_t i = 0; i < v.size(); i = utf8Next(v, i)) chars++;
        if (chars >= t->focus.maxLength) return;
    }
    std::string add = utf8FromCodepoint(cp);
    v.insert(c, add);
    c += add.size();
    sendFocusValue(t);
    caretOn_ = true;
    invalidateContent();
}

void BrowserWindow::onContentContextMenu(int x, int y) {
    Tab* t = activeTab();
    if (!t) return;
    const gm::LinkArea* l = linkAt(x, y);
    std::string href = l ? l->href : "";
    HMENU m = CreatePopupMenu();
    if (!href.empty() && !startsWith(lower(href), "javascript:")) {
        AppendMenuW(m, MF_STRING, kCmdLinkNewTab, L"Otwórz w nowej karcie");
        AppendMenuW(m, MF_STRING, kCmdLinkPrivate, L"Otwórz w karcie prywatnej");
        AppendMenuW(m, MF_STRING, kCmdLinkCopy, L"Kopiuj adres linku");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(m, MF_STRING | (t->back.empty() ? MF_GRAYED : 0), kCmdBack, L"Wstecz\tAlt+←");
    AppendMenuW(m, MF_STRING | (t->fwd.empty() ? MF_GRAYED : 0), kCmdForward, L"Dalej\tAlt+→");
    AppendMenuW(m, MF_STRING, kCmdReload, L"Odśwież\tF5");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    bool web = startsWith(t->url, "http");
    AppendMenuW(m, MF_STRING | (web ? 0 : MF_GRAYED), kCmdPin, L"Przypnij stronę\tCtrl+D");
    AppendMenuW(m, MF_STRING | (web ? 0 : MF_GRAYED), kCmdCopyUrl, L"Kopiuj adres strony");
    AppendMenuW(m, MF_STRING | (web ? 0 : MF_GRAYED), kCmdOpenExternal, L"Otwórz w zwykłej przeglądarce");
    if (web) {
        bool on = settings().jsAllowed(hostOf(t->url));
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING | (on ? MF_CHECKED : 0), kCmdToggleJs, L"JavaScript na tej stronie");
    }
    POINT p{x, y};
    ClientToScreen(hwnd_, &p);
    UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, p.x, p.y, 0, hwnd_, nullptr);
    DestroyMenu(m);
    if (!cmd) return;
    t = activeTab();
    if (!t) return;
    switch (cmd) {
        case kCmdLinkNewTab: {
            bool fi = t->page && t->page->internal();
            Tab* nt = newTab("", t->priv, false, active_);
            NavOptions o;
            o.fromInternal = fi;
            navigate(nt, href, o);
            break;
        }
        case kCmdLinkPrivate: {
            Tab* nt = newTab("", true, true, active_);
            navigate(nt, href);
            break;
        }
        case kCmdLinkCopy: copyToClipboard(hwnd_, href); break;
        default: onMenuCommand(cmd); break;
    }
}

void BrowserWindow::scrollToFragment(Tab* t, const std::string& frag0) {
    if (!t || !t->layout()) return;
    std::string frag = gm::urlDecode(frag0);
    if (frag.empty() || frag == "top") { scrollTo(t, 0, false); return; }
    for (auto& a : t->layout()->anchors) {
        if (a.first == frag) {
            scrollTo(t, a.second, false);
            return;
        }
    }
}

void BrowserWindow::setStatus(const std::string& s, UINT ms) {
    statusMsg_ = s;
    if (ms) SetTimer(hwnd_, kTimerStatus, ms, nullptr);
    invalidateContent();
}

// ================================================================ akceleratory

bool BrowserWindow::accelerator(WPARAM vk, bool fromEdit) {
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, alt = GetKeyState(VK_MENU) < 0;
    Tab* t = activeTab();
    if (alt && !ctrl) {
        if (vk == VK_LEFT) { goBack(t); return true; }
        if (vk == VK_RIGHT) { goForward(t); return true; }
        if (vk == VK_HOME) { navigate(t, "czo://start"); return true; }
        return false;
    }
    if (ctrl) {
        switch (vk) {
            case 'T': newTab("czo://start", false, true); return true;
            case 'N':
                if (shift) { newTab("czo://start", true, true); return true; }
                newTab("czo://start", false, true);
                return true;
            case 'W': case VK_F4: closeTab(active_); return true;
            case VK_TAB: {
                int n = (int)tabs_.size();
                if (n > 1) activateTab(((active_ + (shift ? -1 : 1)) % n + n) % n);
                return true;
            }
            case VK_PRIOR: if (tabs_.size() > 1) activateTab((active_ + (int)tabs_.size() - 1) % (int)tabs_.size()); return true;
            case VK_NEXT: if (tabs_.size() > 1) activateTab((active_ + 1) % (int)tabs_.size()); return true;
            case 'L': SetFocus(edit_); SendMessageW(edit_, EM_SETSEL, 0, -1); return true;
            case 'H': newTab("czo://history", t && t->priv, true, active_); return true;
            case 'D': pinCurrent(); return true;
            case 'R': reload(t); return true;
            case VK_OEM_PLUS: case VK_ADD: setZoom(t, t ? t->zoom * 1.1f : 1.f); return true;
            case VK_OEM_MINUS: case VK_SUBTRACT: setZoom(t, t ? t->zoom / 1.1f : 1.f); return true;
            case '0': case VK_NUMPAD0: setZoom(t, 1.f); return true;
            default: break;
        }
        if (vk >= '1' && vk <= '9') {
            int idx = vk == '9' ? (int)tabs_.size() - 1 : (int)(vk - '1');
            if (idx < (int)tabs_.size()) activateTab(idx);
            return true;
        }
        return false;
    }
    switch (vk) {
        case VK_F5: reload(t); return true;
        case VK_F6: SetFocus(edit_); SendMessageW(edit_, EM_SETSEL, 0, -1); return true;
        case VK_F11: toggleFullscreen(); return true;
        case VK_ESCAPE:
            if (fromEdit) return false;
            if (t && t->loading) { stop(t); return true; }
            return false;
        default: return false;
    }
}

void BrowserWindow::toggleFullscreen() {
    if (!fullscreen_) {
        savedStyle_ = GetWindowLongPtrW(hwnd_, GWL_STYLE);
        GetWindowPlacement(hwnd_, &savedPlacement_);
        MONITORINFO mi{sizeof mi};
        GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi);
        SetWindowLongPtrW(hwnd_, GWL_STYLE, (savedStyle_ & ~WS_OVERLAPPEDWINDOW) | WS_POPUP);
        SetWindowPos(hwnd_, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        fullscreen_ = true;
    } else {
        SetWindowLongPtrW(hwnd_, GWL_STYLE, savedStyle_);
        SetWindowPlacement(hwnd_, &savedPlacement_);
        SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        fullscreen_ = false;
    }
}

void BrowserWindow::showMenu() {
    Tab* t = activeTab();
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, kCmdNewTab, L"Nowa karta\tCtrl+T");
    AppendMenuW(m, MF_STRING, kCmdNewPrivate, L"Nowa karta prywatna\tCtrl+Shift+N");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kCmdHistory, L"Historia\tCtrl+H");
    AppendMenuW(m, MF_STRING, kCmdSettings, L"Ustawienia");
    bool web = t && startsWith(t->url, "http");
    AppendMenuW(m, MF_STRING | (web ? 0 : MF_GRAYED), kCmdPin, L"Przypnij stronę\tCtrl+D");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kCmdZoomIn, L"Powiększ\tCtrl++");
    AppendMenuW(m, MF_STRING, kCmdZoomOut, L"Pomniejsz\tCtrl+-");
    AppendMenuW(m, MF_STRING, kCmdZoomReset, L"Rzeczywisty rozmiar\tCtrl+0");
    AppendMenuW(m, MF_STRING | (fullscreen_ ? MF_CHECKED : 0), kCmdFullscreen, L"Pełny ekran\tF11");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kCmdOpenGoogle, L"Otwórz w google.com");
    AppendMenuW(m, MF_STRING | (web ? 0 : MF_GRAYED), kCmdOpenExternal, L"Otwórz w zwykłej przeglądarce");
    AppendMenuW(m, MF_STRING | (web ? 0 : MF_GRAYED), kCmdCopyUrl, L"Kopiuj adres strony");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kCmdExit, L"Zakończ");
    POINT p{(LONG)btnMenu_.right, (LONG)btnMenu_.bottom};
    ClientToScreen(hwnd_, &p);
    UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTALIGN | TPM_TOPALIGN | TPM_NONOTIFY, p.x, p.y, 0, hwnd_, nullptr);
    DestroyMenu(m);
    if (cmd) onMenuCommand(cmd);
}

void BrowserWindow::onMenuCommand(UINT cmd) {
    Tab* t = activeTab();
    switch (cmd) {
        case kCmdNewTab: newTab("czo://start", false, true); break;
        case kCmdNewPrivate: newTab("czo://start", true, true); break;
        case kCmdHistory: newTab("czo://history", t && t->priv, true, active_); break;
        case kCmdSettings: newTab("czo://settings", false, true, active_); break;
        case kCmdPin: pinCurrent(); break;
        case kCmdZoomIn: setZoom(t, t ? t->zoom * 1.1f : 1.f); break;
        case kCmdZoomOut: setZoom(t, t ? t->zoom / 1.1f : 1.f); break;
        case kCmdZoomReset: setZoom(t, 1.f); break;
        case kCmdFullscreen: toggleFullscreen(); break;
        case kCmdOpenGoogle: {
            std::string q;
            if (t && startsWith(t->url, kSearchUrl)) {
                gm::Url u;
                if (gm::Url::parse(t->url, u)) q = parseQuery(u.query)["q"];
            }
            openExternal(q.empty() ? "https://www.google.com/" : "https://www.google.com/search?q=" + gm::urlEncode(q));
            break;
        }
        case kCmdOpenExternal: if (t) openExternal(t->url); break;
        case kCmdCopyUrl:
            if (t) {
                copyToClipboard(hwnd_, t->url);
                setStatus("Skopiowano adres strony", 1800);
            }
            break;
        case kCmdExit: PostMessageW(hwnd_, WM_CLOSE, 0, 0); break;
        case kCmdBack: goBack(t); break;
        case kCmdForward: goForward(t); break;
        case kCmdReload: reload(t); break;
        case kCmdCloseTab: closeTab(active_); break;
        default: break;
    }
}

// ================================================================ procedury okien

LRESULT CALLBACK BrowserWindow::wndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    BrowserWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<BrowserWindow*>(cs->lpCreateParams);
        self->hwnd_ = h;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)self);
    } else {
        self = reinterpret_cast<BrowserWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    }
    if (!self) return DefWindowProcW(h, msg, wp, lp);
    return self->handle(msg, wp, lp);
}

LRESULT BrowserWindow::handle(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_APP_UI:
            drainUi();
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            paint();
            return 0;
        case WM_SIZE: {
            layoutChrome();
            r_.resize(LOWORD(lp), HIWORD(lp));
            showSuggestions(false);
            ShowWindow(shieldPop_, SW_HIDE);
            Tab* t = activeTab();
            if (t) scrollTo(t, t->scrollY, false);
            SetTimer(hwnd_, kTimerResize, 120, nullptr);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_MOVE:
            showSuggestions(false);
            ShowWindow(shieldPop_, SW_HIDE);
            return 0;
        case WM_GETMINMAXINFO: {
            auto mm = reinterpret_cast<MINMAXINFO*>(lp);
            mm->ptMinTrackSize.x = (LONG)(480 * dpi_);
            mm->ptMinTrackSize.y = (LONG)(320 * dpi_);
            return 0;
        }
        case WM_DPICHANGED: {
            updateDpi();
            createFonts();
            r_.discard();
            auto rc = reinterpret_cast<RECT*>(lp);
            SetWindowPos(hwnd_, nullptr, rc->left, rc->top, rc->right - rc->left, rc->bottom - rc->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            layoutChrome();
            if (Tab* t = activeTab()) syncViewport(t);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_SETTINGCHANGE:
            if (settings().theme == "auto") {
                applyTheme();
                refreshInternalPages(false);
            }
            break;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) {
                showSuggestions(false);
                ShowWindow(shieldPop_, SW_HIDE);
            }
            break;
        case WM_SETFOCUS:
            invalidateContent();
            return 0;
        case WM_KILLFOCUS:
            invalidateContent();
            return 0;
        case WM_CTLCOLOREDIT: {
            const Theme& t = theme();
            HDC dc = (HDC)wp;
            SetTextColor(dc, rgbToColorref(t.text));
            SetBkColor(dc, rgbToColorref(t.field));
            return (LRESULT)editBrush_;
        }
        case WM_COMMAND:
            if ((HWND)lp == edit_) {
                switch (HIWORD(wp)) {
                    case EN_CHANGE:
                        if (!settingAddress_) onAddressChanged();
                        return 0;
                    case EN_SETFOCUS:
                        editFocused_ = true;
                        editSelectAllOnUp_ = true;
                        ShowWindow(shieldPop_, SW_HIDE);
                        invalidateChrome();
                        return 0;
                    case EN_KILLFOCUS:
                        editFocused_ = false;
                        showSuggestions(false);
                        if (Tab* t = activeTab()) { t->addressEdited = false; }
                        updateAddressBar(true);
                        invalidateChrome();
                        return 0;
                }
            }
            break;
        case WM_TIMER:
            switch (wp) {
                case kTimerShot: {
                    // zrzut bieżącego widoku, przewinięcie o ekran, kolejny zrzut... potem zamknięcie
                    KillTimer(hwnd_, kTimerShot);
                    const ShotConfig& sc = shotConfig();
                    Tab* t = activeTab();
                    std::wstring p = sc.png;
                    if (shotIndex_ > 0) {
                        size_t dot = p.rfind(L".");
                        p = (dot == std::wstring::npos ? p : p.substr(0, dot)) + L"_" + std::to_wstring(shotIndex_ + 1) +
                            (dot == std::wstring::npos ? L"" : p.substr(dot));
                    }
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    UpdateWindow(hwnd_);
                    if (!r_.savePng(p)) saveWindowPng(hwnd_, p);
                    if (t && t->layout()) {   // lista rysowania widocznego fragmentu (diagnostyka)
                        const gm::LayoutResult* L = t->layout();
                        std::string txt = "url " + t->url + "\nscroll " + std::to_string(t->scrollY) + " contentH " +
                                          std::to_string(L->contentHeight) + " items " + std::to_string(L->items.size()) + "\n";
                        static const char* tn[] = {"Rect", "Border", "Text", "Image", "Marker", "Push", "Pop"};
                        float y0 = t->scrollY, y1 = t->scrollY + 2400;
                        for (size_t i = 0; i < L->items.size() && txt.size() < 400000; ++i) {
                            const gm::DLItem& it = L->items[i];
                            if (!it.fixed && (it.rect.y > y1 || it.rect.y + it.rect.h < y0) && it.type != gm::DLType::PushClip &&
                                it.type != gm::DLType::PopClip) continue;
                            char b[256];
                            snprintf(b, sizeof b, "%zu %s [%.0f,%.0f %.0fx%.0f] rgba(%d,%d,%d,%d) op=%.2f%s ", i, tn[(int)it.type],
                                     it.rect.x, it.rect.y, it.rect.w, it.rect.h, it.color.r, it.color.g, it.color.b, it.color.a,
                                     it.opacity, it.fixed ? " FIXED" : "");
                            txt += b;
                            if (it.type == gm::DLType::Text) txt += "\"" + it.text.substr(0, 60) + "\"";
                            if (it.type == gm::DLType::Image) txt += it.url.substr(0, 120);
                            txt += "\n";
                        }
                        writeFileAtomic(p + L".txt", txt);
                    }
                    ++shotIndex_;
                    if (shotIndex_ >= sc.pages || !t || t->scrollY + 1 >= maxScroll(t)) {
                        PostMessageW(hwnd_, WM_CLOSE, 0, 0);
                    } else {
                        D2D1_RECT_F cr = contentRect();
                        scrollTo(t, t->scrollY + (cr.bottom - cr.top) / (dpi_ * t->zoom) * 0.9f, false);
                        SetTimer(hwnd_, kTimerShot, 2500, nullptr);
                    }
                    return 0;
                }
                case kTimerAnim: {
                    bool any = false;
                    for (auto& t : tabs_) {
                        if (t->loading) {
                            t->progress += (0.9f - t->progress) * 0.015f;
                            any = true;
                        }
                    }
                    Tab* a = activeTab();
                    if (a && std::fabs(a->targetScroll - a->scrollY) > 0.5f) {
                        a->scrollY += (a->targetScroll - a->scrollY) * 0.3f;
                        if (std::fabs(a->targetScroll - a->scrollY) <= 0.5f) a->scrollY = a->targetScroll;
                        if (a->page) a->page->setScroll(a->scrollY);
                        invalidateContent();
                    }
                    if (any) invalidateChrome();
                    updateAnimTimer();
                    return 0;
                }
                case kTimerCaret:
                    caretOn_ = !caretOn_;
                    invalidateContent();
                    return 0;
                case kTimerResize: {
                    KillTimer(hwnd_, kTimerResize);
                    // tylko aktywna karta; pozostałe dostosują się przy aktywacji (activateTab)
                    if (Tab* t = activeTab()) syncViewport(t);
                    return 0;
                }
                case kTimerSuggest:
                    KillTimer(hwnd_, kTimerSuggest);
                    fetchSuggestions();
                    return 0;
                case kTimerHouse:
                    housekeeping();
                    return 0;
                case kTimerStatus:
                    KillTimer(hwnd_, kTimerStatus);
                    statusMsg_.clear();
                    invalidateContent();
                    return 0;
            }
            return 0;
        case WM_SETCURSOR:
            if ((HWND)wp == hwnd_ && LOWORD(lp) == HTCLIENT) {
                POINT p;
                GetCursorPos(&p);
                ScreenToClient(hwnd_, &p);
                int idx;
                Hit h = hitTest(p.x, p.y, &idx);
                LPCWSTR cur = IDC_ARROW;
                if (h == Hit::Address) cur = IDC_IBEAM;
                else if (h == Hit::InfoOpen || h == Hit::InfoJs) cur = IDC_HAND;
                else if (h == Hit::Content) {
                    if (const gm::FormControl* c = controlAt(p.x, p.y)) cur = isTextKind(c->kind) ? IDC_IBEAM : IDC_HAND;
                    else if (linkAt(p.x, p.y)) cur = IDC_HAND;
                }
                SetCursor(LoadCursorW(nullptr, cur));
                return TRUE;
            }
            break;
        case WM_MOUSEMOVE: {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            TRACKMOUSEEVENT tme{sizeof tme, TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&tme);
            Tab* t = activeTab();
            if (dragScroll_ && t) {
                D2D1_RECT_F a = contentRect();
                float track = a.bottom - a.top;
                float ms = maxScroll(t);
                float content = t->layout() ? t->layout()->contentHeight : 1;
                float thumbH = std::max(32 * dpi_, track * viewportCssH(t) / std::max(1.f, content));
                float denom = std::max(1.f, track - thumbH);
                scrollTo(t, dragStartScroll_ + (y - dragStartY_) * ms / denom, false);
                return 0;
            }
            int idx;
            Hit h = hitTest(x, y, &idx);
            std::string url;
            if (h == Hit::Content) {
                if (const gm::LinkArea* l = linkAt(x, y)) url = l->href;
                if (startsWith(url, "czo://action/")) url.clear();
            }
            bool chromeChange = h != hover_ || idx != hoverIndex_;
            hover_ = h;
            hoverIndex_ = idx;
            if (url != hoverUrl_) {
                hoverUrl_ = url;
                invalidateContent();
            }
            if (chromeChange) {
                invalidateChrome();
                RECT sb{(LONG)contentRect().right, 0, W_, H_};
                InvalidateRect(hwnd_, &sb, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (hover_ != Hit::None || !hoverUrl_.empty()) {
                hover_ = Hit::None;
                hoverIndex_ = -1;
                hoverUrl_.clear();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK: {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            ShowWindow(shieldPop_, SW_HIDE);
            int idx;
            Hit h = hitTest(x, y, &idx);
            if (h != Hit::Address) {
                if (GetFocus() != hwnd_) SetFocus(hwnd_);
            } else {
                SetFocus(edit_);
                SendMessageW(edit_, EM_SETSEL, 0, -1);
                return 0;
            }
            pressed_ = h;
            pressedIndex_ = idx;
            if (h == Hit::Tab && idx >= 0) {
                activateTab(idx);
            } else if (h == Hit::None && y < tabH_ && msg == WM_LBUTTONDBLCLK) {
                newTab("czo://start", false, true);
            } else if (h == Hit::Scrollbar) {
                Tab* t = activeTab();
                if (t && maxScroll(t) > 0) {
                    D2D1_RECT_F a = contentRect();
                    float track = a.bottom - a.top, ms = maxScroll(t);
                    float thumbH = std::max(32 * dpi_, track * viewportCssH(t) / t->layout()->contentHeight);
                    float thumbY = a.top + (track - thumbH) * (t->scrollY / ms);
                    if (y < thumbY) scrollBy(t, -viewportCssH(t) * 0.9f);
                    else if (y > thumbY + thumbH) scrollBy(t, viewportCssH(t) * 0.9f);
                    else {
                        dragScroll_ = true;
                        t->fragment.clear();
                        dragStartY_ = (float)y;
                        dragStartScroll_ = t->scrollY;
                    }
                }
            }
            SetCapture(hwnd_);
            invalidateChrome();
            return 0;
        }
        case WM_LBUTTONUP: {
            ReleaseCapture();
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            if (dragScroll_) {
                dragScroll_ = false;
                pressed_ = Hit::None;
                invalidateContent();
                return 0;
            }
            int idx;
            Hit h = hitTest(x, y, &idx);
            Hit p = pressed_;
            pressed_ = Hit::None;
            invalidateChrome();
            if (h != p) return 0;
            Tab* t = activeTab();
            switch (h) {
                case Hit::TabClose: if (idx == pressedIndex_) closeTab(idx); break;
                case Hit::NewTab: newTab("czo://start", false, true); break;
                case Hit::Back: goBack(t); break;
                case Hit::Forward: goForward(t); break;
                case Hit::Reload: if (t && t->loading) stop(t); else reload(t); break;
                case Hit::Home: if (t) navigate(t, "czo://start"); break;
                case Hit::Shield: showShieldPopup(); break;
                case Hit::Private: newTab("czo://start", true, true); break;
                case Hit::Theme:
                    settings().theme = settings().isDark() ? "light" : "dark";
                    settings().save();
                    applyTheme();
                    refreshInternalPages(false);
                    break;
                case Hit::Menu: showMenu(); break;
                case Hit::InfoOpen: if (t) openExternal(t->url); break;
                case Hit::InfoJs: if (t) toggleJsForSite(t); break;
                case Hit::InfoClose:
                    if (t) { t->jsOnly = false; layoutChrome(); InvalidateRect(hwnd_, nullptr, FALSE); }
                    break;
                case Hit::Content: onContentClick(x, y, false, GetKeyState(VK_CONTROL) < 0); break;
                default: break;
            }
            return 0;
        }
        case WM_MBUTTONDOWN:
            ShowWindow(shieldPop_, SW_HIDE);
            return 0;
        case WM_MBUTTONUP: {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            int idx;
            Hit h = hitTest(x, y, &idx);
            if ((h == Hit::Tab || h == Hit::TabClose) && idx >= 0) closeTab(idx);
            else if (h == Hit::Content) onContentClick(x, y, true, false);
            return 0;
        }
        case WM_RBUTTONUP: {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            int idx;
            Hit h = hitTest(x, y, &idx);
            if (h == Hit::Content) onContentContextMenu(x, y);
            else if ((h == Hit::Tab || h == Hit::TabClose) && idx >= 0) {
                HMENU m = CreatePopupMenu();
                AppendMenuW(m, MF_STRING, kCmdDuplicate, L"Duplikuj kartę");
                AppendMenuW(m, MF_STRING, kCmdCloseOthers, L"Zamknij pozostałe karty");
                AppendMenuW(m, MF_STRING, kCmdCloseTab, L"Zamknij kartę\tCtrl+W");
                POINT p{x, y};
                ClientToScreen(hwnd_, &p);
                UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, p.x, p.y, 0, hwnd_, nullptr);
                DestroyMenu(m);
                if (idx < (int)tabs_.size()) {
                    if (cmd == kCmdCloseTab) closeTab(idx);
                    else if (cmd == kCmdDuplicate) {
                        Tab* src = tabs_[idx].get();
                        newTab(src->url.empty() ? "czo://start" : src->url, src->priv, true, idx);
                    } else if (cmd == kCmdCloseOthers) {
                        int keepId = tabs_[idx]->id;
                        for (int i = (int)tabs_.size() - 1; i >= 0; --i)
                            if (tabs_[i]->id != keepId) closeTab(i);
                    }
                }
            }
            return 0;
        }
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            Tab* t = activeTab();
            if (!t) return 0;
            if (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL) {
                setZoom(t, delta > 0 ? t->zoom * 1.1f : t->zoom / 1.1f);
                return 0;
            }
            UINT lines = 3;
            SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
            float step = (lines == WHEEL_PAGESCROLL) ? viewportCssH(t) : (100.f / 3.f) * (float)(lines ? lines : 3);
            scrollBy(t, -(float)delta / WHEEL_DELTA * step);
            return 0;
        }
        case WM_KEYDOWN:
            if (accelerator(wp, false)) return 0;
            if (onPageKey(wp)) return 0;
            if (wp == VK_ESCAPE) blurControl();
            return 0;
        case WM_SYSKEYDOWN:
            if (accelerator(wp, false)) return 0;
            break;
        case WM_CHAR:
            onPageChar((wchar_t)wp);
            return 0;
        case WM_CLOSE:
            saveState();
            DestroyWindow(hwnd_);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd_, kTimerHouse);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

LRESULT CALLBACK BrowserWindow::editProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref) {
    auto self = reinterpret_cast<BrowserWindow*>(ref);
    bool handled = false;
    LRESULT r = self->editHandle(h, msg, wp, lp, handled);
    if (handled) return r;
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(h, editProc, 1);
    return DefSubclassProc(h, msg, wp, lp);
}

LRESULT BrowserWindow::editHandle(HWND h, UINT msg, WPARAM wp, LPARAM lp, bool& handled) {
    switch (msg) {
        case WM_KEYDOWN: {
            bool ctrl = GetKeyState(VK_CONTROL) < 0;
            if (wp == VK_RETURN) {
                handled = true;
                if (suggSel_ >= 0 && suggSel_ < (int)sugg_.size()) {
                    Suggestion s = sugg_[suggSel_];
                    showSuggestions(false);
                    if (!s.url.empty()) {
                        NavOptions o;
                        o.typed = true;
                        navigate(activeTab(), s.url, o);
                        SetFocus(hwnd_);
                    } else {
                        navigateTyped(s.text);
                    }
                } else {
                    int n = GetWindowTextLengthW(edit_);
                    std::wstring w(n + 1, L'\0');
                    GetWindowTextW(edit_, &w[0], n + 1);
                    w.resize(n);
                    showSuggestions(false);
                    navigateTyped(narrow(w));
                }
                return 0;
            }
            if (wp == VK_ESCAPE) {
                handled = true;
                if (IsWindowVisible(suggest_)) {
                    showSuggestions(false);
                } else {
                    if (Tab* t = activeTab()) t->addressEdited = false;
                    updateAddressBar(true);
                    SetFocus(hwnd_);
                }
                return 0;
            }
            if (wp == VK_DOWN || wp == VK_UP) {
                if (IsWindowVisible(suggest_)) {
                    handled = true;
                    moveSuggestion(wp == VK_DOWN ? 1 : -1);
                    return 0;
                }
            }
            if (ctrl && wp == 'A') {
                handled = true;
                SendMessageW(h, EM_SETSEL, 0, -1);
                return 0;
            }
            // skróty okna działają także w polu adresu (bez kolizji z Ctrl+C/V/X/Z/A)
            if (ctrl && (wp == 'C' || wp == 'V' || wp == 'X' || wp == 'Z' || wp == VK_LEFT || wp == VK_RIGHT ||
                         wp == VK_BACK || wp == VK_DELETE || wp == VK_HOME || wp == VK_END))
                return 0;
            if (accelerator(wp, true)) {
                handled = true;
                return 0;
            }
            return 0;
        }
        case WM_SYSKEYDOWN:
            if (accelerator(wp, true)) {
                handled = true;
                return 0;
            }
            return 0;
        case WM_CHAR:
            // bez "piknięcia" dla Enter / Esc / Ctrl+A / Ctrl+Backspace
            if (wp == '\r' || wp == 27 || wp == 1 || wp == 127 || wp == '\n') {
                handled = true;
                return 0;
            }
            return 0;
        case WM_LBUTTONUP:
            if (editSelectAllOnUp_) {
                editSelectAllOnUp_ = false;
                DWORD s = 0, e = 0;
                SendMessageW(h, EM_GETSEL, (WPARAM)&s, (LPARAM)&e);
                if (s == e) {
                    DefSubclassProc(h, msg, wp, lp);
                    SendMessageW(h, EM_SETSEL, 0, -1);
                    handled = true;
                    return 0;
                }
            }
            return 0;
        case WM_MOUSEWHEEL:
            handled = true;
            return SendMessageW(hwnd_, msg, wp, lp);
    }
    return 0;
}

}  // namespace app
