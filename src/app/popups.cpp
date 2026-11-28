// CZO — okna wyskakujące: podpowiedzi paska adresu i panel Tarczy (rysowane GDI z podwójnym buforem).
#include "app/win.h"
#include "app/window.h"

#include <windowsx.h>
#include <algorithm>
#include <cmath>

#include "app/shield.h"
#include "app/storage.h"
#include "app/tasks.h"
#include "app/window_internal.h"
#include "gm/html.h"

namespace app {

namespace {
constexpr int kMaxSugg = 8;

COLORREF cr(Rgb c) { return rgbToColorref(c); }

void fillRound(HDC dc, const RECT& r, COLORREF c, int radius) {
    HBRUSH b = CreateSolidBrush(c);
    HPEN p = CreatePen(PS_SOLID, 1, c);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    if (radius > 0) RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
    else Rectangle(dc, r.left, r.top, r.right, r.bottom);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(p);
}

void drawText(HDC dc, const std::wstring& s, RECT r, COLORREF c, HFONT f, UINT fmt) {
    HGDIOBJ of = SelectObject(dc, f);
    SetTextColor(dc, c);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, s.c_str(), (int)s.size(), &r, fmt | DT_NOPREFIX);
    SelectObject(dc, of);
}

bool inR(const RECT& r, int x, int y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }
}  // namespace

// ================================================================ procedura okna popup

LRESULT CALLBACK BrowserWindow::popupProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto self = reinterpret_cast<BrowserWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            if (self) {
                RECT rc;
                GetClientRect(h, &rc);
                HDC mem = CreateCompatibleDC(dc);
                HBITMAP bmp = CreateCompatibleBitmap(dc, std::max<LONG>(1, rc.right), std::max<LONG>(1, rc.bottom));
                HGDIOBJ ob = SelectObject(mem, bmp);
                if (h == self->suggest_) self->paintSuggestions(h, mem);
                else self->paintShieldPopup(h, mem);
                BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
                SelectObject(mem, ob);
                DeleteObject(bmp);
                DeleteDC(mem);
            }
            EndPaint(h, &ps);
            return 0;
        }
        case WM_MOUSEMOVE:
            if (self) {
                TRACKMOUSEEVENT tme{sizeof tme, TME_LEAVE, h, 0};
                TrackMouseEvent(&tme);
                self->popupMove(h, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            }
            return 0;
        case WM_MOUSELEAVE:
            if (self) self->popupMove(h, -1, -1);
            return 0;
        case WM_LBUTTONUP:
            if (self) self->popupClick(h, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;
        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            return TRUE;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void BrowserWindow::popupMove(HWND h, int x, int y) {
    if (h == suggest_) {
        int rowH = (int)std::round(34 * dpi_), pad = (int)std::round(6 * dpi_);
        int idx = (x < 0 || y < pad) ? -1 : (y - pad) / rowH;
        if (idx >= (int)sugg_.size()) idx = -1;
        if (idx != suggHover_) {
            suggHover_ = idx;
            InvalidateRect(h, nullptr, FALSE);
        }
    } else {
        int hv = 0;
        if (inR(shieldTrust_, x, y)) hv = 1;
        else if (inR(shieldJs_, x, y)) hv = 4;
        else if (inR(shieldClear_, x, y)) hv = 2;
        else if (inR(shieldSettings_, x, y)) hv = 3;
        if (hv != shieldHover_) {
            shieldHover_ = hv;
            InvalidateRect(h, nullptr, FALSE);
        }
    }
}

void BrowserWindow::popupClick(HWND h, int x, int y) {
    if (h == suggest_) {
        int rowH = (int)std::round(34 * dpi_), pad = (int)std::round(6 * dpi_);
        int idx = (y - pad) / rowH;
        if (y < pad || idx < 0 || idx >= (int)sugg_.size()) return;
        Suggestion s = sugg_[idx];
        showSuggestions(false);
        if (!s.url.empty()) {
            NavOptions o;
            o.typed = true;
            if (Tab* t = activeTab()) t->addressEdited = false;
            navigate(activeTab(), s.url, o);
            SetFocus(hwnd_);
        } else {
            navigateTyped(s.text);
        }
        return;
    }
    Tab* t = activeTab();
    std::string host = t ? hostOf(t->url) : "";
    if (inR(shieldTrust_, x, y) && !host.empty()) {
        settings().setTrusted(host, !settings().isTrusted(host));
        shield().normalJar.save(narrow(cookiesPath()), settings().trusted);
        InvalidateRect(h, nullptr, FALSE);
    } else if (inR(shieldJs_, x, y) && !host.empty()) {
        ShowWindow(h, SW_HIDE);
        toggleJsForSite(t);
    } else if (inR(shieldClear_, x, y) && !host.empty()) {
        gm::CookieJar& jar = t->priv ? shield().privateJar : shield().normalJar;
        int n = jar.removeBase(gm::baseDomain(host));
        shield().countCookies(n);
        setStatus("Usunięto ciasteczka strony " + gm::baseDomain(host) + " (" + std::to_string(n) + ")", 2500);
        ShowWindow(h, SW_HIDE);
    } else if (inR(shieldSettings_, x, y)) {
        ShowWindow(h, SW_HIDE);
        newTab("czo://settings", false, true, active_);
    }
}

// ================================================================ podpowiedzi

void BrowserWindow::onAddressChanged() {
    Tab* t = activeTab();
    if (!t) return;
    int n = GetWindowTextLengthW(edit_);
    std::wstring w(n + 1, L'\0');
    GetWindowTextW(edit_, &w[0], n + 1);
    w.resize(n);
    t->addressEdited = true;
    t->addressText = narrow(w);
    typedText_ = w;
    suggSel_ = -1;
    if (w.empty()) {
        showSuggestions(false);
        KillTimer(hwnd_, kTimerSuggest);
        return;
    }
    SetTimer(hwnd_, kTimerSuggest, 150, nullptr);
}

void BrowserWindow::fetchSuggestions() {
    Tab* t = activeTab();
    if (!t || !editFocused_) return;
    std::string text = gm::trim(narrow(typedText_));
    if (text.empty()) return;
    uint64_t seq = ++suggSeq_;
    // historia (lokalnie, natychmiast) — nie dla kart prywatnych
    std::vector<Suggestion> local;
    if (!t->priv) {
        for (auto& h : history().search(text, 3)) local.push_back({h.title.empty() ? h.url : h.title, h.url, true});
    }
    // pierwsza pozycja: dokładnie to, co wpisano
    Suggestion typed;
    typed.text = text;
    if (isLikelyUrl(text)) typed.url = text.find("://") == std::string::npos ? "https://" + text : text;
    std::vector<Suggestion> base{typed};
    for (auto& l : local) base.push_back(l);
    sugg_ = base;
    showSuggestions(true);
    if (t->priv || !settings().suggestions) return;   // karta prywatna / wyłączone: nic nie wysyłamy
    gm::Fetcher* f = Loader::instance().fetcher();
    if (!f) return;
    runAsync([this, f, text, seq, base] {
        gm::HttpRequest req;
        req.url = "https://duckduckgo.com/ac/?type=list&kl=pl-pl&q=" + gm::urlEncode(text);
        req.type = gm::ResourceType::Other;
        req.timeoutMs = 4000;
        req.maxBytes = 64 * 1024;
        gm::HttpResponse r = f->fetch(req, nullptr);
        if (r.status != 200) return;
        std::string body = gm::decodeToUtf8(r.body, r.charset());
        gm::Json j = gm::Json::parse(body);
        std::vector<std::string> list;
        for (auto& e : j[1].arr)
            if (e.type == gm::Json::String && !e.str.empty()) list.push_back(e.str);
        postUi([this, seq, list, base] {
            if (seq != suggSeq_ || !editFocused_) return;
            std::vector<Suggestion> out = base;
            for (auto& s : list) {
                if ((int)out.size() >= kMaxSugg) break;
                bool dup = false;
                for (auto& o : out) if (o.url.empty() && lower(o.text) == lower(s)) dup = true;
                if (!dup) out.push_back({s, "", false});
            }
            sugg_ = out;
            if (suggSel_ >= (int)sugg_.size()) suggSel_ = -1;
            showSuggestions(true);
        });
    }, true);
}

void BrowserWindow::showSuggestions(bool show) {
    if (!suggest_) return;
    if (!show || sugg_.empty() || !editFocused_) {
        if (IsWindowVisible(suggest_)) ShowWindow(suggest_, SW_HIDE);
        suggHover_ = -1;
        return;
    }
    int rowH = (int)std::round(34 * dpi_), pad = (int)std::round(6 * dpi_);
    RECT fr{(LONG)field_.left, (LONG)field_.top, (LONG)field_.right, (LONG)field_.bottom};
    POINT p{fr.left, fr.bottom + (LONG)(4 * dpi_)};
    ClientToScreen(hwnd_, &p);
    int w = fr.right - fr.left;
    int h = rowH * (int)sugg_.size() + pad * 2;
    SetWindowPos(suggest_, HWND_TOP, p.x, p.y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(suggest_, nullptr, FALSE);
}

void BrowserWindow::moveSuggestion(int delta) {
    if (sugg_.empty()) return;
    int n = (int)sugg_.size();
    suggSel_ += delta;
    if (suggSel_ < -1) suggSel_ = n - 1;
    if (suggSel_ >= n) suggSel_ = -1;
    settingAddress_ = true;
    std::wstring w = suggSel_ >= 0 ? widen(sugg_[suggSel_].url.empty() ? sugg_[suggSel_].text : sugg_[suggSel_].url) : typedText_;
    SetWindowTextW(edit_, w.c_str());
    SendMessageW(edit_, EM_SETSEL, w.size(), w.size());
    settingAddress_ = false;
    InvalidateRect(suggest_, nullptr, FALSE);
}

void BrowserWindow::paintSuggestions(HWND h, HDC dc) {
    const Theme& t = theme();
    RECT rc;
    GetClientRect(h, &rc);
    fillRound(dc, rc, cr(t.popup), 0);
    HBRUSH bb = CreateSolidBrush(cr(t.border));
    FrameRect(dc, &rc, bb);
    DeleteObject(bb);
    int rowH = (int)std::round(34 * dpi_), pad = (int)std::round(6 * dpi_);
    for (size_t i = 0; i < sugg_.size(); ++i) {
        RECT r{pad, pad + (int)i * rowH, rc.right - pad, pad + (int)(i + 1) * rowH};
        bool sel = (int)i == suggSel_, hov = (int)i == suggHover_;
        if (sel || hov) fillRound(dc, r, cr(sel ? t.field : t.hover), (int)(8 * dpi_));
        const Suggestion& s = sugg_[i];
        wchar_t glyph = s.history ? 0xE81C /* historia */ : (!s.url.empty() ? kIcoGlobe : kIcoSearch);
        RECT ir{r.left + (int)(8 * dpi_), r.top, r.left + (int)(32 * dpi_), r.bottom};
        drawText(dc, std::wstring(1, glyph), ir, cr(t.muted), iconFont_, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        RECT tr{r.left + (int)(40 * dpi_), r.top, r.right - (int)(10 * dpi_), r.bottom};
        std::wstring main = widen(s.text);
        if (s.history) {
            drawText(dc, main, tr, cr(t.text), uiFont_, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            HGDIOBJ of = SelectObject(dc, uiFont_);
            SIZE sz{};
            GetTextExtentPoint32W(dc, main.c_str(), (int)main.size(), &sz);
            SelectObject(dc, of);
            RECT ur = tr;
            ur.left = std::min(tr.right, tr.left + sz.cx + (int)(12 * dpi_));
            drawText(dc, L"— " + widen(s.url), ur, cr(t.muted), smallFont_, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        } else if (!s.url.empty()) {
            drawText(dc, widen(s.url), tr, cr(t.text), uiFont_, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        } else {
            drawText(dc, main, tr, cr(t.text), uiFont_, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            if (i == 0) {
                RECT hr = tr;
                drawText(dc, L"Szukaj w DuckDuckGo", hr, cr(t.muted), smallFont_, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            }
        }
    }
}

// ================================================================ panel Tarczy

void BrowserWindow::showShieldPopup() {
    if (IsWindowVisible(shieldPop_)) {
        ShowWindow(shieldPop_, SW_HIDE);
        return;
    }
    showSuggestions(false);
    int w = (int)std::round(330 * dpi_), h = (int)std::round(372 * dpi_);
    POINT p{(LONG)btnShield_.right - w, (LONG)(btnShield_.bottom + 6 * dpi_)};
    ClientToScreen(hwnd_, &p);
    shieldHover_ = 0;
    SetWindowPos(shieldPop_, HWND_TOP, p.x, p.y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(shieldPop_, nullptr, FALSE);
}

void BrowserWindow::paintShieldPopup(HWND h, HDC dc) {
    const Theme& t = theme();
    RECT rc;
    GetClientRect(h, &rc);
    fillRound(dc, rc, cr(t.popup), 0);
    HBRUSH bb = CreateSolidBrush(cr(t.border));
    FrameRect(dc, &rc, bb);
    DeleteObject(bb);
    float s = dpi_;
    int pad = (int)(16 * s);
    int y = (int)(14 * s);
    Tab* tab = activeTab();
    std::string host = tab ? hostOf(tab->url) : "";

    HFONT big = CreateFontW(-(int)std::round(17 * s), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                            L"Segoe UI");
    HFONT ico = CreateFontW(-(int)std::round(20 * s), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                            L"Segoe MDL2 Assets");
    RECT ir{pad, y, pad + (int)(26 * s), y + (int)(26 * s)};
    drawText(dc, std::wstring(1, kIcoShield), ir, cr(t.accent), ico, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    RECT hr{pad + (int)(32 * s), y, rc.right - pad, y + (int)(26 * s)};
    drawText(dc, L"Tarcza CZO", hr, cr(t.text), big, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    y += (int)(30 * s);
    RECT sr{pad, y, rc.right - pad, y + (int)(20 * s)};
    std::wstring sub = host.empty() ? L"Strona wewnętrzna" : widen(host);
    drawText(dc, sub, sr, cr(t.muted), smallFont_, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    y += (int)(28 * s);

    // liczniki (2 x 2)
    PageEnv env = pageEnv(false);
    struct Stat { std::wstring value, label; };
    Stat stats[4] = {
        {widen(formatCount(env.blockedSession)), L"zablokowane w tej sesji"},
        {widen(formatCount(env.blockedTotal)), L"zablokowane łącznie"},
        {widen(formatCount(env.dangerousTotal)), L"zatrzymane groźne strony"},
        {widen(formatCount(env.cookiesTotal)), L"usunięte ciasteczka"},
    };
    int cw = (rc.right - pad * 2 - (int)(8 * s)) / 2, ch = (int)(54 * s);
    for (int i = 0; i < 4; ++i) {
        int cx = pad + (i % 2) * (cw + (int)(8 * s));
        int cy = y + (i / 2) * (ch + (int)(8 * s));
        RECT box{cx, cy, cx + cw, cy + ch};
        fillRound(dc, box, cr(t.field), (int)(10 * s));
        RECT vr{cx + (int)(10 * s), cy + (int)(6 * s), cx + cw - (int)(6 * s), cy + (int)(30 * s)};
        drawText(dc, stats[i].value, vr, cr(t.text), big, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        RECT lr{cx + (int)(10 * s), cy + (int)(30 * s), cx + cw - (int)(6 * s), cy + ch - (int)(4 * s)};
        drawText(dc, stats[i].label, lr, cr(t.muted), smallFont_, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    y += ch * 2 + (int)(18 * s);

    // przełączniki: „Zaufana” i „JavaScript na tej stronie”
    int rowH = (int)(36 * s);
    auto toggleRow = [&](RECT& area, int hoverId, const wchar_t* label, bool on) {
        area = RECT{pad - (int)(6 * s), y, rc.right - pad + (int)(6 * s), y + rowH};
        if (shieldHover_ == hoverId && !host.empty()) fillRound(dc, area, cr(t.hover), (int)(8 * s));
        RECT tl{pad, y, rc.right - pad - (int)(50 * s), y + rowH};
        drawText(dc, label, tl, host.empty() ? cr(t.muted) : cr(t.text), uiFont_,
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        int sw = (int)(38 * s), sh = (int)(20 * s);
        RECT tg{rc.right - pad - sw, y + (rowH - sh) / 2, rc.right - pad, y + (rowH - sh) / 2 + sh};
        fillRound(dc, tg, on ? cr(t.accent) : cr(t.border), sh);
        int kd = sh - (int)(6 * s);
        int kx = on ? tg.right - kd - (int)(3 * s) : tg.left + (int)(3 * s);
        RECT knob{kx, tg.top + (int)(3 * s), kx + kd, tg.top + (int)(3 * s) + kd};
        fillRound(dc, knob, RGB(255, 255, 255), kd);
        y += rowH;
    };
    toggleRow(shieldTrust_, 1, L"Zaufana – nie usuwaj ciasteczek", !host.empty() && settings().isTrusted(host));
    toggleRow(shieldJs_, 4, L"JavaScript na tej stronie", !host.empty() && settings().jsAllowed(host));

    shieldClear_ = RECT{pad - (int)(6 * s), y, rc.right - pad + (int)(6 * s), y + rowH};
    if (shieldHover_ == 2 && !host.empty()) fillRound(dc, shieldClear_, cr(t.hover), (int)(8 * s));
    RECT cl{pad, y, rc.right - pad, y + rowH};
    drawText(dc, L"Usuń teraz ciasteczka tej strony", cl, host.empty() ? cr(t.muted) : cr(t.text), uiFont_,
             DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    y += rowH;

    shieldSettings_ = RECT{pad - (int)(6 * s), y, rc.right - pad + (int)(6 * s), y + rowH};
    if (shieldHover_ == 3) fillRound(dc, shieldSettings_, cr(t.hover), (int)(8 * s));
    RECT st{pad, y, rc.right - pad, y + rowH};
    drawText(dc, L"Ustawienia ochrony", st, cr(t.accent), uiFont_, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    y += rowH;

    RECT foot{pad, y, rc.right - pad, rc.bottom - (int)(6 * s)};
    std::wstring ft = shield().listsReady ? L"Reguły: " + widen(formatCount(env.adRules)) + L" • groźne domeny: " +
                                                widen(formatCount(env.threatEntries))
                                          : L"Wczytywanie list ochrony…";
    RECT f1 = foot, f2 = foot;
    f1.bottom = foot.top + (foot.bottom - foot.top) / 2;
    f2.top = f1.bottom;
    drawText(dc, ft, f1, cr(t.muted), smallFont_, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    size_t jsMem = PageCtx::totalJsMemory();
    wchar_t jm[96];
    swprintf(jm, 96, L"Pamięć JavaScriptu (wszystkie karty): %.1f MB", jsMem / (1024.0 * 1024.0));
    std::wstring jl = settings().jsMode == "off" ? std::wstring(L"JavaScript: wyłączony w ustawieniach") : std::wstring(jm);
    drawText(dc, jl, f2, cr(t.muted), smallFont_, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    DeleteObject(big);
    DeleteObject(ico);
}

}  // namespace app
