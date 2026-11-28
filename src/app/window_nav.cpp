// CZO — karty, nawigacja, wyniki ładowania, akcje czo://action, porządki pamięci.
#include "app/win.h"
#include "app/window.h"

#include <commdlg.h>
#include <malloc.h>
#include <algorithm>
#include <cmath>
#include <set>

#include "app/images.h"
#include "app/internal_pages.h"
#include "app/shield.h"
#include "app/storage.h"
#include "app/tasks.h"
#include "app/text_measurer.h"
#include "app/window_internal.h"
#include "gm/html.h"

namespace app {

static constexpr uint64_t kHiddenUnloadMs = 120000;   // 2 min
// Liczniki tarczy już przeniesione do sum w ustawieniach.
static uint64_t g_savedB = 0, g_savedD = 0, g_savedC = 0;

// ================================================================ karty

Tab* BrowserWindow::activeTab() {
    if (active_ < 0 || active_ >= (int)tabs_.size()) return nullptr;
    return tabs_[active_].get();
}

Tab* BrowserWindow::tabById(int id) {
    for (auto& t : tabs_) if (t->id == id) return t.get();
    return nullptr;
}

int BrowserWindow::indexOf(const Tab* t) const {
    for (size_t i = 0; i < tabs_.size(); ++i) if (tabs_[i].get() == t) return (int)i;
    return -1;
}

Tab* BrowserWindow::newTab(const std::string& url, bool priv, bool activate, int insertAfter) {
    auto t = std::make_unique<Tab>();
    t->id = nextTabId_++;
    t->priv = priv;
    t->lastActive = tickMs();
    Tab* raw = t.get();
    int pos = (insertAfter >= 0 && insertAfter < (int)tabs_.size()) ? insertAfter + 1 : (int)tabs_.size();
    // karty otwierane z bieżącej ustawiamy za ostatnią „dzieckiem” — uproszczenie: tuż za bieżącą
    tabs_.insert(tabs_.begin() + pos, std::move(t));
    if (active_ >= pos && !activate) active_++;
    if (activate || active_ < 0) {
        if (Tab* old = activeTab()) old->lastActive = tickMs();
        active_ = pos;
    }
    layoutChrome();
    if (!url.empty()) navigate(raw, url);
    if (activate) {
        blurControl();
        updateAddressBar(true);
        updateTitle();
        if (url == "czo://start") SetFocus(edit_);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
    return raw;
}

void BrowserWindow::closeTab(int index) {
    if (index < 0 || index >= (int)tabs_.size()) return;
    if (tabs_.size() == 1) {
        // ostatnia karta: zamknij okno
        PostMessageW(hwnd_, WM_CLOSE, 0, 0);
        return;
    }
    bool wasPriv = tabs_[index]->priv;
    tabs_[index]->clearPage();   // JS i DOM zwalniane na wątku strony, nie tutaj
    navOpts_.erase(tabs_[index]->id);
    tabs_.erase(tabs_.begin() + index);
    if (active_ > index || active_ >= (int)tabs_.size()) active_ = std::max(0, active_ - 1);
    else if (active_ == index) active_ = std::min(index, (int)tabs_.size() - 1);
    if (wasPriv) {
        bool anyPriv = false;
        for (auto& t : tabs_) if (t->priv) anyPriv = true;
        if (!anyPriv) shield().privateJar.clear();
    }
    sweepCookies();
    hover_ = Hit::None;
    activateTab(active_);
}

void BrowserWindow::activateTab(int index) {
    if (index < 0 || index >= (int)tabs_.size()) return;
    if (Tab* old = activeTab()) old->lastActive = tickMs();
    active_ = index;
    Tab* t = tabs_[index].get();
    t->lastActive = tickMs();
    showSuggestions(false);
    ShowWindow(shieldPop_, SW_HIDE);
    KillTimer(hwnd_, kTimerCaret);
    if (t->unloaded && !t->loading && !t->url.empty()) {
        NavOptions o;
        o.kind = NavKind::Replace;
        o.restoreScroll = t->scrollY;
        o.silent = startsWith(t->url, "czo:");
        o.fromInternal = true;
        navigate(t, t->url, o);
    } else if (t->page) {
        syncViewport(t);   // okno mogło zmienić rozmiar, gdy karta była w tle (PageCtx ignoruje brak zmiany)
    }
    if (t->url == "czo://start") StartData::instance().refreshIfStale();
    layoutChrome();
    updateAddressBar(true);
    updateTitle();
    if (GetFocus() == edit_ && !t->addressEdited) SetFocus(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
    updateAnimTimer();
}

// ================================================================ nawigacja

void BrowserWindow::navigateTyped(const std::string& text0) {
    std::string text = gm::trim(text0);
    Tab* t = activeTab();
    if (!t || text.empty()) return;
    std::string url;
    if (isLikelyUrl(text)) {
        std::string l = lower(text);
        if (l.find("://") == std::string::npos && !startsWith(l, "about:") && !startsWith(l, "data:") && !startsWith(l, "file:"))
            url = "https://" + text;
        else
            url = text;
    } else {
        url = kSearchUrl + gm::urlEncode(text);
    }
    NavOptions o;
    o.typed = true;
    t->addressEdited = false;
    navigate(t, url, o);
    SetFocus(hwnd_);
}

void BrowserWindow::navigate(Tab* t, const std::string& url0, NavOptions opt) {
    if (!t) return;
    std::string url = normalizeInternalUrl(gm::trim(url0));
    if (url.empty()) return;
    std::string l = lower(url);
    if (startsWith(l, "javascript:")) return;
    if (startsWith(l, "about:blank") || l == "about:newtab" || l == "about:home") url = l = "czo://start";
    if (startsWith(l, "czo://action/")) {
        // Akcje wolno wywoływać tylko ze stron wewnętrznych (strona WWW nie może np. ominąć ostrzeżenia).
        if (opt.fromInternal) handleAction(t, url);
        return;
    }
    if (startsWith(l, "mailto:") || startsWith(l, "tel:")) {
        setStatus("CZO nie obsługuje tego typu linku: " + url, 2500);
        return;
    }
    // Przewinięcie do kotwicy w tym samym dokumencie.
    size_t hash = url.find('#');
    if (hash != std::string::npos && opt.method == "GET" && opt.kind == NavKind::Normal && t->page && !t->loading) {
        std::string cur = t->url.substr(0, t->url.find('#'));
        if (url.substr(0, hash) == cur) {
            t->pushBack();
            t->fwd.clear();
            t->url = url;
            scrollToFragment(t, url.substr(hash + 1));
            updateAddressBar();
            return;
        }
    }
    t->focus = FormFocus{};
    if (startsWith(l, "czo:")) {
        showInternal(t, url, opt);
        return;
    }
    if (startsWith(l, "http://") || startsWith(l, "https://")) {
        startLoad(t, stripTrackingParams(url), opt);   // bez utm_*, fbclid, gclid...
        return;
    }
    showInternal(t, "czo://error?msg=" + gm::urlEncode("Ten rodzaj adresu nie jest obsługiwany: " + url), opt);
}

void BrowserWindow::startLoad(Tab* t, const std::string& url, const NavOptions& opt) {
    t->loading = true;
    t->progress = 0.08f;
    t->navId = ++navCounter_;
    t->pendingUrl = url;
    t->loadStart = tickMs();
    if (t == activeTab()) {
        t->addressEdited = false;
        updateAddressBar(true);
    }
    LoadRequest req;
    req.tabId = t->id;
    req.navId = t->navId;
    req.url = url;
    req.method = opt.method;
    req.body = opt.body;
    req.contentType = opt.contentType;
    req.priv = t->priv;
    req.bypassThreat = opt.bypassThreat;
    req.referrer = startsWith(t->url, "http") ? t->url : "";
    navOpts_[t->id] = opt;
    if (t->pendingPage) { t->pendingPage->shutdown(); t->pendingPage.reset(); }
    Loader::instance().load(req, [this, opt](LoadResult& r) { onLoaded(r, opt); });
    updateAnimTimer();
    invalidateChrome();
}

void BrowserWindow::showInternal(Tab* t, const std::string& url, const NavOptions& opt) {
    std::string page = lower(url);
    if (startsWith(page, "czo://start") || page == "czo://") StartData::instance().refreshIfStale();
    std::string html = internalPageHtml(url, pageEnv(t->priv));
    t->startVersion = StartData::instance().version();
    t->navId = ++navCounter_;
    t->pendingUrl = url;
    if (!opt.silent) {
        t->loading = true;
        t->progress = 0.3f;
    }
    navOpts_[t->id] = opt;
    startPage(t, url, std::make_shared<std::string>(std::move(html)), true, false);
    updateAnimTimer();
    if (t == activeTab()) {
        if (!opt.silent) updateAddressBar(true);
        invalidateChrome();
    }
}

void BrowserWindow::onLoaded(LoadResult& r, NavOptions opt) {
    Tab* t = tabById(r.tabId);
    if (!t || t->navId != r.navId) return;   // karta zamknięta albo nowsza nawigacja
    switch (r.kind) {
        case LoadResult::Dangerous: {
            t->loading = false;
            NavOptions o = opt;
            o.silent = false;
            showInternal(t, "czo://warning?u=" + gm::urlEncode(r.requestedUrl), o);
            return;
        }
        case LoadResult::Error: {
            t->loading = false;
            NavOptions o = opt;
            showInternal(t, "czo://error?msg=" + gm::urlEncode(r.error) + "&u=" + gm::urlEncode(r.requestedUrl), o);
            return;
        }
        case LoadResult::Download:
            t->loading = false;
            t->pendingUrl.clear();
            handleDownload(t, r);
            updateAddressBar(true);
            updateAnimTimer();
            invalidateChrome();
            return;
        case LoadResult::Ok:
            startPage(t, r.finalUrl, r.html, false, r.wrapper);
            return;
    }
}

void BrowserWindow::startPage(Tab* t, const std::string& url, std::shared_ptr<std::string> html, bool internal,
                              bool wrapper) {
    if (t->pendingPage) t->pendingPage->shutdown();
    PageSetup s;
    s.tabId = t->id;
    s.navId = t->navId;
    s.url = url;
    s.priv = t->priv;
    s.internal = internal;
    s.wrapper = wrapper;
    // JavaScript: tylko gdy ustawienia pozwalają dla tego hosta; nigdy dla czo:// i otoczek.
    s.jsEnabled = !internal && !wrapper && settings().jsAllowed(hostOf(url));
    s.viewportW = viewportCssW(t);
    s.viewportH = viewportCssH(t);
    auto it = navOpts_.find(t->id);
    s.scrollY = (it != navOpts_.end() && it->second.restoreScroll >= 0) ? it->second.restoreScroll : 0;
    t->pendingPage = PageCtx::create(s);
    t->pendingPage->start(std::move(html));
}

Tab* BrowserWindow::tabForPage(PageCtx* p) {
    for (auto& t : tabs_)
        if (t->page.get() == p || t->pendingPage.get() == p) return t.get();
    return nullptr;
}

void BrowserWindow::syncViewport(Tab* t) {
    if (t && t->page) t->page->setViewport(viewportCssW(t), viewportCssH(t));
}

void BrowserWindow::toggleJsForSite(Tab* t) {
    if (!t) return;
    std::string h = hostOf(t->url);
    if (h.empty()) return;
    bool on = !settings().jsAllowed(h);
    settings().setJsSite(h, on);
    setStatus(on ? "JavaScript włączony dla " + gm::baseDomain(h) : "JavaScript wyłączony dla " + gm::baseDomain(h), 2500);
    reload(t);
}

// ---------------------------------------------------------------- PageUi

void BrowserWindow::pageFrame(PageCtx* p, std::shared_ptr<const PageFrame> frame, const FirstInfo* first) {
    Tab* t = tabForPage(p);
    if (!t || !frame) return;
    if (first) {
        if (t->pendingPage.get() != p) return;   // przestarzała nawigacja
        commitFirstFrame(t, frame, *first);
        p->ackFrame(frame->id);
        return;
    }
    if (t->page.get() != p) return;
    bool newLayout = !t->frame || t->frame->layout != frame->layout;
    t->frame = frame;
    if (newLayout && t == activeTab()) r_.invalidateIndex();
    // aktywne pole: zostaje, jeśli kontrolka nadal istnieje w nowej ramce
    if (t->focus.node) {
        bool found = false;
        for (auto& c : frame->layout->controls) if (c.element == t->focus.node) found = true;
        if (found) t->focus.frameId = frame->id;
        else if (t == activeTab()) blurControl();
        else t->focus = FormFocus{};
    }
    if (!frame->title.empty() && frame->title != t->title) {
        t->title = frame->title;
        if (!t->priv && startsWith(t->url, "http")) history().updateTitle(t->url, t->title);
        if (t == activeTab()) updateTitle();
        invalidateChrome();
    }
    if (newLayout) {
        scrollTo(t, t->scrollY, false);   // przytnij do nowej wysokości
        t->targetScroll = t->scrollY;
        // kotwica, gdy dokument jeszcze się rozrastał (obrazki)
        if (!t->fragment.empty()) scrollToFragment(t, t->fragment);
    }
    p->ackFrame(frame->id);
    if (t == activeTab()) invalidateContent();
}

void BrowserWindow::pageNavigate(PageCtx* p, const NavRequest& nav) {
    Tab* t = tabForPage(p);
    if (!t || t->page.get() != p || nav.url.empty()) return;
    NavOptions o;
    o.fromInternal = nav.fromInternal && p->internal();
    o.method = nav.method;
    o.body = nav.body;
    o.contentType = nav.contentType;
    if (nav.replace) o.kind = NavKind::Replace;
    if (nav.target == 0) {
        navigate(t, nav.url, o);
        return;
    }
    if (startsWith(lower(nav.url), "czo://action/")) {
        navigate(t, nav.url, o);   // akcje zawsze w bieżącej karcie
        return;
    }
    Tab* nt = newTab("", t->priv, nav.target == 1, indexOf(t));
    o.kind = NavKind::Normal;
    navigate(nt, nav.url, o);
}

void BrowserWindow::pageOpenWindow(PageCtx* p, const std::string& url) {
    Tab* t = tabForPage(p);
    if (!t || t->page.get() != p) return;
    Tab* nt = newTab("", t->priv, true, indexOf(t));
    navigate(nt, url);
}

void BrowserWindow::pageScrollTo(PageCtx* p, float y) {
    Tab* t = tabForPage(p);
    if (!t || t->page.get() != p) return;
    t->fragment.clear();
    scrollTo(t, y, false);
}

bool BrowserWindow::pageDialog(PageCtx* p, const std::string& message, bool confirm) {
    Tab* t = tabForPage(p);
    if (!t || t->page.get() != p) return false;
    if (t != activeTab()) activateTab(indexOf(t));   // okno dialogowe dotyczy tej karty — pokaż ją
    std::wstring caption = L"Strona " + widen(hostOf(p->url())) + L" – komunikat";
    std::wstring msg = widen(message.size() > 2000 ? message.substr(0, 2000) + "…" : message);
    int r = MessageBoxW(hwnd_, msg.c_str(), caption.c_str(), (confirm ? MB_OKCANCEL : MB_OK) | MB_ICONINFORMATION);
    return confirm && r == IDOK;
}

void BrowserWindow::commitFirstFrame(Tab* t, std::shared_ptr<const PageFrame> frame, const FirstInfo& info) {
    NavOptions opt;
    auto oit = navOpts_.find(t->id);
    if (oit != navOpts_.end()) {
        opt = oit->second;
        navOpts_.erase(oit);
    }
    std::shared_ptr<PageCtx> p = t->pendingPage;
    t->pendingPage.reset();
    std::string newUrl = p->url();
    std::string oldUrl = t->url;
    if (opt.kind == NavKind::Normal && !t->url.empty() && t->url != newUrl) {
        t->pushBack();
        t->fwd.clear();
    }
    if (t->page) t->page->shutdown();   // stary dokument + JS zwalniane na jego wątku strony
    t->page = p;
    t->frame = frame;
    t->loading = false;
    t->progress = 1.f;
    t->unloaded = false;
    t->pendingUrl.clear();
    t->url = newUrl;
    t->title = frame->title;
    t->jsOnly = info.jsOnly;
    t->jsActive = p->jsActive();
    t->focus = FormFocus{};
    if (p->internal()) {
        t->faviconUrl.clear();
    } else {
        t->faviconUrl = info.faviconUrl;
        if (!t->faviconUrl.empty()) {
            ImageRequestCtx ctx;
            ctx.tabId = -1;   // -1: tylko przerysuj
            ctx.pageUrl = t->url;
            ctx.pageHost = hostOf(t->url);
            ctx.jar = Loader::instance().jarFor(t->priv);
            ctx.preferSize = (int)std::round(16 * dpi_);
            ImageCache::instance().request(t->faviconUrl, ctx);
        }
    }
    if (t == activeTab()) r_.invalidateIndex();
    // przewinięcie
    float target = opt.restoreScroll >= 0 ? opt.restoreScroll : 0;
    t->scrollY = t->targetScroll = 0;
    t->fragment.clear();
    scrollTo(t, target, false);
    size_t hash = t->url.find('#');
    if (hash != std::string::npos && opt.restoreScroll < 0) {
        t->fragment = t->url.substr(hash + 1);
        scrollToFragment(t, t->fragment);
    }

    // historia
    if (!t->priv && startsWith(t->url, "http") && opt.kind != NavKind::Replace) history().add(t->url, t->title);
    else if (!t->priv && startsWith(t->url, "http")) history().updateTitle(t->url, t->title);

    // ciasteczka stron, z których wyszliśmy
    if (!oldUrl.empty() && hostOf(oldUrl) != hostOf(t->url)) sweepCookies();

    // meta refresh
    if (!info.metaRefresh.empty() && t->refreshHops < 5) {
        std::string target = gm::resolveUrl(t->url, info.metaRefresh);
        if (!target.empty() && target != t->url) {
            t->refreshHops++;
            int id = t->id;
            uint64_t nav = t->navId;
            postUi([this, id, nav, target] {
                Tab* tt = tabById(id);
                if (!tt || tt->navId != nav) return;
                NavOptions o;
                o.kind = NavKind::Replace;
                navigate(tt, target, o);
            });
        }
    } else if (opt.kind != NavKind::Replace) {
        t->refreshHops = 0;
    }

    // dane strony startowej przyszły w trakcie jej generowania — odśwież po cichu
    if (startsWith(t->url, "czo://start") && t->startVersion != StartData::instance().version())
        postUi([this] { refreshInternalPages(true); });

    if (t == activeTab()) {
        if (!t->addressEdited) updateAddressBar(true);
        updateTitle();
        layoutChrome();
        // strona startowa: fokus w polu adresu, jak w innych przeglądarkach
        if (t->url == "czo://start" && opt.kind == NavKind::Normal && !opt.silent && GetForegroundWindow() == hwnd_ &&
            GetFocus() != edit_)
            SetFocus(edit_);
    }
    updateAnimTimer();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void BrowserWindow::handleDownload(Tab* t, LoadResult& r) {
    std::string name = r.fileName;
    // usuń znaki niedozwolone w nazwach plików
    for (auto& c : name)
        if (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|' ||
            (unsigned char)c < 32)
            c = '_';
    if (name.empty()) name = "pobrany_plik";
    if (isRiskyExtension(name)) {
        std::wstring msg = L"Plik „" + widen(name) +
                           L"” może uruchomić program na tym komputerze.\n\nPliki tego typu często zawierają wirusy. "
                           L"Pobieraj je tylko ze źródeł, którym ufasz.\n\nCzy na pewno chcesz zapisać ten plik?";
        int res = MessageBoxW(hwnd_, msg.c_str(), L"CZO – ostrzeżenie", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
        if (res != IDYES) {
            setStatus("Pobieranie anulowane", 2000);
            return;
        }
    }
    std::wstring wname = widen(name);
    wchar_t file[MAX_PATH * 2] = {};
    wcsncpy(file, wname.c_str(), MAX_PATH * 2 - 1);
    std::wstring dir = downloadsDir();
    OPENFILENAMEW ofn{sizeof ofn};
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH * 2;
    ofn.lpstrInitialDir = dir.empty() ? nullptr : dir.c_str();
    ofn.lpstrFilter = L"Wszystkie pliki (*.*)\0*.*\0";
    ofn.lpstrTitle = L"Zapisz plik";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&ofn)) return;
    bool ok = r.bytes && writeFileAtomic(file, *r.bytes);
    if (ok) writeMarkOfTheWeb(file, r.finalUrl, t && startsWith(t->url, "http") ? t->url : std::string());
    setStatus(ok ? "Zapisano: " + narrow(std::wstring(file)) : "Nie udało się zapisać pliku", 3500);
    r.bytes.reset();
    (void)t;
}

void BrowserWindow::goBack(Tab* t) {
    if (!t || t->back.empty()) return;
    NavEntry e = t->back.back();
    t->back.pop_back();
    if (!t->url.empty()) t->fwd.push_back({t->url, t->title, t->scrollY});
    NavOptions o;
    o.kind = NavKind::Back;
    o.restoreScroll = e.scroll;
    o.fromInternal = true;
    navigate(t, e.url, o);
    invalidateChrome();
}

void BrowserWindow::goForward(Tab* t) {
    if (!t || t->fwd.empty()) return;
    NavEntry e = t->fwd.back();
    t->fwd.pop_back();
    if (!t->url.empty()) t->back.push_back({t->url, t->title, t->scrollY});
    NavOptions o;
    o.kind = NavKind::Forward;
    o.restoreScroll = e.scroll;
    o.fromInternal = true;
    navigate(t, e.url, o);
    invalidateChrome();
}

void BrowserWindow::reload(Tab* t) {
    if (!t) return;
    std::string url = t->url.empty() ? t->pendingUrl : t->url;
    if (url.empty()) return;
    NavOptions o;
    o.kind = NavKind::Reload;
    o.restoreScroll = t->scrollY;
    o.fromInternal = true;
    navigate(t, url, o);
}

void BrowserWindow::stop(Tab* t) {
    if (!t || !t->loading) return;
    t->navId = ++navCounter_;   // wynik trwającego ładowania zostanie zignorowany
    if (t->pendingPage) { t->pendingPage->shutdown(); t->pendingPage.reset(); }
    navOpts_.erase(t->id);
    t->loading = false;
    t->pendingUrl.clear();
    updateAddressBar(true);
    updateAnimTimer();
    invalidateChrome();
}

// ================================================================ akcje czo://action

bool BrowserWindow::handleAction(Tab* t, const std::string& url) {
    gm::Url u;
    std::string name, query;
    if (gm::Url::parse(url, u)) {
        name = u.path;
        query = u.query;
    } else {
        std::string rest = url.substr(std::min(url.size(), (size_t)13));   // "czo://action/"
        size_t q = rest.find('?');
        name = rest.substr(0, q);
        if (q != std::string::npos) query = rest.substr(q + 1);
    }
    while (!name.empty() && name.front() == '/') name.erase(name.begin());
    if (startsWith(name, "action/")) name = name.substr(7);
    auto q = parseQuery(query);
    Settings& s = settings();
    auto backTo = [&](const std::string& page) {
        NavOptions o;
        o.kind = NavKind::Replace;
        o.restoreScroll = t->scrollY;
        o.silent = true;
        o.fromInternal = true;
        navigate(t, page, o);
    };
    auto currentInternal = [&]() -> std::string {
        if (startsWith(t->url, "czo://")) return t->url;
        return "czo://start";
    };

    if (name == "search") {
        std::string text = gm::trim(q["q"]);
        if (text.empty()) return true;
        NavOptions o;
        navigate(t, kSearchUrl + gm::urlEncode(text), o);
        return true;
    }
    if (name == "pin") {
        std::string target = gm::trim(q["url"]);
        if (!target.empty()) {
            if (target.find("://") == std::string::npos) target = "https://" + target;
            std::string title = gm::trim(q["title"]);
            if (title.empty()) {
                title = hostOf(target);
                if (startsWith(title, "www.")) title = title.substr(4);
            }
            bool exists = false;
            for (auto& tl : s.tiles) if (tl.url == target) exists = true;
            if (!exists) {
                s.tiles.push_back({title, target});
                s.save();
            }
        }
        backTo(q["back"] == "settings" ? "czo://settings#kafelki" : currentInternal());
        refreshInternalPages(true);
        return true;
    }
    if (name == "unpin") {
        int i = atoi(q["i"].c_str());
        if (i >= 0 && i < (int)s.tiles.size()) {
            s.tiles.erase(s.tiles.begin() + i);
            s.save();
        }
        backTo(q["back"] == "settings" ? "czo://settings#kafelki" : currentInternal());
        refreshInternalPages(true);
        return true;
    }
    if (name == "theme") {
        std::string m = q["m"];
        if (m == "dark" || m == "light" || m == "auto") {
            s.theme = m;
            s.save();
            applyTheme();
            refreshInternalPages(false);
        }
        return true;
    }
    if (name == "settings") {
        std::string theme = q["theme"];
        if (theme == "dark" || theme == "light" || theme == "auto") s.theme = theme;
        std::string city = gm::trim(q["city"]);
        bool cityChanged = !city.empty() && city != s.city;
        if (!city.empty()) s.city = city;
        s.autoDeleteCookies = q.count("autodel") && !q["autodel"].empty();
    s.suggestions = q.count("suggest") && !q["suggest"].empty();
        s.trusted.clear();
        std::string tr = replaceAll(q["trusted"], "\r", "");
        for (auto& line : split(tr, '\n')) {
            std::string d = lower(gm::trim(line));
            if (startsWith(d, "https://")) d = d.substr(8);
            if (startsWith(d, "http://")) d = d.substr(7);
            d = d.substr(0, d.find('/'));
            if (startsWith(d, "www.")) d = d.substr(4);
            if (!d.empty()) s.trusted.push_back(d);
        }
        s.save();
        if (cityChanged) {
            StartData::instance().invalidateWeather();
            StartData::instance().refreshIfStale();
        }
        applyTheme();
        setStatus("Zapisano ustawienia", 2000);
        refreshInternalPages(false);
        backTo("czo://settings");
        return true;
    }
    if (name == "settings-js") {
        auto parseList = [](const std::string& text) {
            std::vector<std::string> out;
            for (auto& line : split(replaceAll(text, "\r", ""), '\n')) {
                std::string d = lower(gm::trim(line));
                if (startsWith(d, "https://")) d = d.substr(8);
                if (startsWith(d, "http://")) d = d.substr(7);
                d = d.substr(0, d.find('/'));
                if (startsWith(d, "www.")) d = d.substr(4);
                if (!d.empty()) out.push_back(d);
            }
            return out;
        };
        std::string m = q["js"];
        if (m == "off" || m == "sites" || m == "all") s.jsMode = m;
        s.jsSites = parseList(q["jssites"]);
        if (q.count("jsblocked")) s.jsBlocked = parseList(q["jsblocked"]);
        s.save();
        setStatus(s.jsMode == "off" ? "JavaScript wyłączony" : "Zapisano ustawienia JavaScriptu", 2000);
        backTo("czo://settings#javascript");
        return true;
    }
    if (name == "history-clear") {
        history().clear();
        setStatus("Wyczyszczono historię", 2000);
        backTo(q["back"] == "settings" ? "czo://settings" : "czo://history");
        return true;
    }
    if (name == "history-delete") {
        history().removeUrl(q["url"]);
        backTo(currentInternal());
        return true;
    }
    if (name == "cookies-clear") {
        size_t n = shield().normalJar.size() + shield().privateJar.size();
        shield().normalJar.clear();
        shield().privateJar.clear();
        shield().countCookies((int)n);
        shield().normalJar.save(narrow(cookiesPath()), s.trusted);
        setStatus("Usunięto wszystkie ciasteczka", 2000);
        backTo("czo://settings");
        return true;
    }
    if (name == "proceed") {
        std::string target = q["u"];
        if (target.empty()) return true;
        NavOptions o;
        o.kind = NavKind::Replace;
        o.bypassThreat = true;
        navigate(t, target, o);
        return true;
    }
    if (name == "back") {
        if (!t->back.empty()) {
            // ostrzeżenie zastąpiło stronę — wróć do poprzedniej bez dodawania do „dalej”
            NavEntry e = t->back.back();
            t->back.pop_back();
            NavOptions o;
            o.kind = NavKind::Replace;
            o.restoreScroll = e.scroll;
            o.fromInternal = true;
            navigate(t, e.url, o);
        } else {
            NavOptions o;
            o.kind = NavKind::Replace;
            navigate(t, "czo://start", o);
        }
        return true;
    }
    if (name == "external") {
        openExternal(q["u"]);
        return true;
    }
    return false;
}

void BrowserWindow::refreshInternalPages(bool onlyStart) {
    for (auto& tp : tabs_) {
        Tab* t = tp.get();
        if (t->loading || !startsWith(t->url, "czo://") || !t->page) continue;
        bool isStart = startsWith(t->url, "czo://start");
        if (onlyStart && !isStart) continue;
        if (onlyStart && t->scrollY > 600) continue;   // użytkownik przewinął daleko — nie przeszkadzaj
        if (t->focus.node) continue;                     // użytkownik pisze w polu
        if (t != activeTab() && onlyStart) {
            // karta w tle: odświeży się przy aktywacji
            t->clearPage();
            t->unloaded = true;
            continue;
        }
        NavOptions o;
        o.kind = NavKind::Replace;
        o.restoreScroll = t->scrollY;
        o.silent = true;
        o.fromInternal = true;
        showInternal(t, t->url, o);
    }
}

// ================================================================ ponowny układ

void BrowserWindow::onImageReady(int tabId, const std::string& url) {
    if (tabId < 0) {
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    Tab* t = tabById(tabId);
    if (!t || !t->page) return;
    t->page->imagesChanged();   // ponowny układ na wątku strony (dławiony do 300 ms)
}

// ================================================================ prywatność i pamięć

void BrowserWindow::sweepCookies() {
    Settings& s = settings();
    if (!s.autoDeleteCookies) return;
    std::set<std::string> keepNormal, keepPriv;
    for (auto& t : tabs_) {
        for (const std::string* u : {&t->url, &t->pendingUrl}) {
            std::string h = hostOf(*u);
            if (h.empty()) continue;
            (t->priv ? keepPriv : keepNormal).insert(gm::baseDomain(h));
        }
    }
    int n = shield().normalJar.sweep(keepNormal, s.trusted);
    n += shield().privateJar.sweep(keepPriv, {});
    shield().countCookies(n);
}

void BrowserWindow::housekeeping() {
    uint64_t now = tickMs();
    bool freed = false;
    for (auto& tp : tabs_) {
        Tab* t = tp.get();
        if (t == activeTab() || t->loading || !t->page) continue;
        if (now - t->lastActive > kHiddenUnloadMs) {
            // DOM, układ i silnik JS idą do kosza; zostaje URL + przewinięcie (przeładowanie przy pokazaniu)
            t->clearPage();
            t->unloaded = true;
            freed = true;
        }
    }
    ImageCache::instance().housekeeping(60000);
    bool historyTab = false;
    for (auto& t : tabs_) if (startsWith(t->url, "czo://history")) historyTab = true;
    if (!historyTab && !editFocused_) history().unload();
    if (freed) {
        DWriteMeasurer::instance().trim();
        _heapmin();
    }
    // liczniki tarczy -> sumy w ustawieniach (zapis co 30 s tylko gdy się zmieniły)
    Settings& s = settings();
    uint64_t blocked = shield().counters.blockedSession.load();
    uint64_t dangerous = shield().counters.dangerousSession.load();
    uint64_t cookies = shield().counters.cookiesSession.load();
    if (blocked != g_savedB || dangerous != g_savedD || cookies != g_savedC) {
        s.totalBlocked += blocked - g_savedB;
        s.totalDangerous += dangerous - g_savedD;
        s.totalCookies += cookies - g_savedC;
        g_savedB = blocked;
        g_savedD = dangerous;
        g_savedC = cookies;
        s.save();
    }
}

void BrowserWindow::saveState() {
    housekeeping();
    shield().normalJar.save(narrow(cookiesPath()), settings().trusted);
    settings().save();
}

void BrowserWindow::pinCurrent() {
    Tab* t = activeTab();
    if (!t || !startsWith(t->url, "http")) return;
    Settings& s = settings();
    for (auto& tl : s.tiles) {
        if (tl.url == t->url) {
            setStatus("Ta strona jest już przypięta", 2000);
            return;
        }
    }
    std::string title = t->title;
    if (title.empty() || title.size() > 40) {
        title = hostOf(t->url);
        if (startsWith(title, "www.")) title = title.substr(4);
    }
    s.tiles.push_back({title, t->url});
    s.save();
    setStatus("Przypięto stronę do strony startowej", 2000);
    refreshInternalPages(true);
}

void BrowserWindow::setZoom(Tab* t, float z) {
    if (!t) return;
    z = std::max(0.3f, std::min(3.f, z));
    if (std::fabs(z - 1.f) < 0.03f) z = 1.f;
    if (std::fabs(z - t->zoom) < 0.001f) return;
    float rel = maxScroll(t) > 0 ? t->scrollY / maxScroll(t) : 0;
    t->zoom = z;
    if (t->page) {
        syncViewport(t);   // nowy układ przyjdzie jako ramka; do tego czasu rysujemy stary w nowej skali
        t->scrollY = t->targetScroll = rel * maxScroll(t);
    }
    invalidateChrome();
    invalidateContent();
}

// ================================================================ pasek adresu i tytuł

std::string BrowserWindow::addressFor(const Tab* t) const {
    if (!t) return {};
    if (t->addressEdited) return t->addressText;
    std::string u = t->loading && !t->pendingUrl.empty() ? t->pendingUrl : t->url;
    if (u == "czo://start" || u.empty()) return {};
    if (startsWith(u, "czo://warning") || startsWith(u, "czo://error")) {
        gm::Url pu;
        if (gm::Url::parse(u, pu)) {
            std::string orig = parseQuery(pu.query)["u"];
            if (!orig.empty()) return orig;
        }
    }
    return u;
}

void BrowserWindow::updateAddressBar(bool force) {
    if (!edit_) return;
    if (editFocused_ && !force) return;
    Tab* t = activeTab();
    if (editFocused_ && t && t->addressEdited) return;
    std::wstring w = widen(safeDisplayUrl(addressFor(t)));
    int n = GetWindowTextLengthW(edit_);
    std::wstring cur(n + 1, L'\0');
    GetWindowTextW(edit_, &cur[0], n + 1);
    cur.resize(n);
    if (cur == w) return;
    settingAddress_ = true;
    SetWindowTextW(edit_, w.c_str());
    settingAddress_ = false;
}

void BrowserWindow::updateTitle() {
    Tab* t = activeTab();
    std::wstring title = L"CZO";
    if (t) {
        std::string tt = t->displayTitle();
        if (!tt.empty()) title = widen(tt) + L" – CZO";
        if (t->priv) title += L" (prywatna)";
    }
    SetWindowTextW(hwnd_, title.c_str());
}

PageEnv BrowserWindow::pageEnv(bool priv) const {
    PageEnv e;
    Settings& s = settings();
    e.dark = s.isDark();
    e.priv = priv;
    uint64_t sb = shield().counters.blockedSession.load();
    e.blockedSession = sb;
    // sumy: zapisane + niezapisany przyrost tej sesji (housekeeping przenosi przyrost do ustawień)
    e.blockedTotal = s.totalBlocked + (sb - g_savedB);
    e.dangerousTotal = s.totalDangerous + (shield().counters.dangerousSession.load() - g_savedD);
    e.cookiesTotal = s.totalCookies + (shield().counters.cookiesSession.load() - g_savedC);
    e.adRules = shield().adRules.load();
    e.threatEntries = shield().threatEntries.load();
    e.cookieCount = shield().normalJar.size();
    return e;
}

}  // namespace app
