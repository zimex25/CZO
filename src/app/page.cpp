// CZO — strona w karcie: wątek strony, JavaScript (JsHost), style i układ.
#include "app/win.h"
#include "app/page.h"

#include <algorithm>
#include <chrono>
#include <future>
#include <mutex>
#include <set>
#include <thread>

#include "app/loader.h"
#include "app/shield.h"
#include "app/storage.h"
#include "app/tab.h"
#include "app/text_measurer.h"
#include "app/util.h"
#include "gm/html.h"

namespace app {

namespace {
PageUi* g_ui = nullptr;
std::mutex g_pagesMu;
std::set<PageCtx*> g_pages;   // do sumowania pamięci JS

/// ImageProvider strony: pyta globalny cache z kontekstem karty.
class PageImages : public gm::ImageProvider {
public:
    explicit PageImages(const ImageRequestCtx& c) : ctx_(c) {}
    bool imageSize(const std::string& absUrl, int& w, int& h) override {
        return ImageCache::instance().size(absUrl, ctx_, w, h);
    }
private:
    ImageRequestCtx ctx_;
};

bool mediaIsScreen(const std::string& media) {
    std::string m = lower(media);
    if (m.empty()) return true;
    if (m.find("print") != std::string::npos && m.find("screen") == std::string::npos && m.find("all") == std::string::npos)
        return false;
    if (m.find("speech") != std::string::npos && m.find("screen") == std::string::npos) return false;
    return true;
}

/// Liczba widocznych znaków tekstu (do wykrywania stron zbudowanych wyłącznie przez JavaScript).
size_t visibleTextLen(gm::Node* n, size_t limit) {
    if (!n) return 0;
    if (n->isText()) {
        size_t c = 0;
        for (char ch : n->text) if (ch != ' ' && ch != '\n' && ch != '\t' && ch != '\r') c++;
        return c;
    }
    if (n->is("script") || n->is("style") || n->is("template") || n->is("noscript")) return 0;
    if (n->style && n->style->display == gm::Display::None) return 0;
    size_t total = 0;
    for (auto& c : n->children) {
        total += visibleTextLen(c.get(), limit);
        if (total >= limit) break;
    }
    return total;
}

std::string findFavicon(gm::Document& doc) {
    gm::Node* head = doc.head();
    std::string best;
    if (head) {
        for (auto& c : head->children) {
            if (!c->is("link")) continue;
            std::string rel = lower(c->attrOr("rel"));
            if (rel.find("icon") == std::string::npos || rel.find("mask-icon") != std::string::npos) continue;
            std::string href = c->attrOr("href");
            if (href.empty()) continue;
            std::string abs = gm::resolveUrl(doc.baseUrl.empty() ? doc.url : doc.baseUrl, href);
            if (abs.empty()) continue;
            if (best.empty() || rel == "icon" || rel == "shortcut icon") best = abs;
        }
    }
    if (best.empty()) {
        gm::Url u;
        if (gm::Url::parse(doc.url, u) && u.isHttp()) best = u.origin() + "/favicon.ico";
    }
    return best;
}

bool hasJsScripts(const gm::Document& d) {
    for (auto& s : d.scripts) if (s.isJavaScript()) return true;
    return false;
}

bool isTextControl(gm::ControlKind k) {
    using K = gm::ControlKind;
    return k == K::Text || k == K::Password || k == K::Search || k == K::Email || k == K::Number || k == K::TextArea;
}

void forEachNode(gm::Node* root, const std::function<void(gm::Node*)>& fn) {
    std::vector<gm::Node*> stack{root};
    while (!stack.empty()) {
        gm::Node* n = stack.back();
        stack.pop_back();
        fn(n);
        for (auto it = n->children.rbegin(); it != n->children.rend(); ++it) stack.push_back(it->get());
    }
}
}  // namespace

void setPageUi(PageUi* ui) { g_ui = ui; }

// ================================================================ JsHost

class PageHost : public gm::JsHost {
public:
    explicit PageHost(PageCtx* p) : p_(p) {}

    gm::HttpResponse fetchBlocking(const gm::HttpRequest& req0) override { return doFetch(req0); }

    void fetchAsync(uint64_t requestId, const gm::HttpRequest& req) override {
        auto self = p_->shared_from_this();
        // kopia potrzebnych danych — fetch odbywa się poza wątkiem strony
        runAsync([self, requestId, req] {
            if (self->closed_) return;
            // fetchFor używa tylko niezmiennych pól strony (URL, host, prywatność) — bezpieczne poza wątkiem strony
            auto resp = std::make_shared<gm::HttpResponse>(PageHost::fetchFor(*self, req));
            self->post([self, requestId, resp] {
                if (!self->js_) return;
                self->js_->onFetchComplete(requestId, *resp);
                self->afterJs();
            });
        }, true);
    }

    void requestRun(int64_t delayMs) override { p_->scheduleRun(delayMs); }

    std::string getDocumentCookie() override {
        gm::CookieJar* jar = Loader::instance().jarFor(p_->priv());
        return jar->headerFor(p_->url(), p_->host_);
    }
    void setDocumentCookie(const std::string& v) override {
        gm::CookieJar* jar = Loader::instance().jarFor(p_->priv());
        jar->setFromHeader(p_->url(), v, p_->host_);
    }

    void navigate(const std::string& absUrl, bool replace) override {
        std::string l = lower(absUrl);
        if (!startsWith(l, "http://") && !startsWith(l, "https://")) return;   // nie czo://, nie javascript:
        NavRequest nav;
        nav.url = absUrl;
        nav.replace = replace;
        PageCtx* p = p_;
        p_->toUi([p, nav](PageUi* ui) { ui->pageNavigate(p, nav); });
    }

    void openWindow(const std::string& absUrl, bool userGesture) override {
        if (!userGesture) return;   // popupy bez kliknięcia użytkownika są blokowane
        std::string l = lower(absUrl);
        if (!startsWith(l, "http://") && !startsWith(l, "https://")) return;
        auto self = p_->shared_from_this();
        postUi([self, absUrl] { if (g_ui && !self->closed_) g_ui->pageOpenWindow(self.get(), absUrl); });
    }

    float viewportWidth() override { return p_->vw_; }
    float viewportHeight() override { return p_->vh_; }
    float scrollY() override { return p_->scroll_; }
    void scrollTo(float y) override {
        p_->scroll_ = y;
        auto self = p_->shared_from_this();
        postUi([self, y] { if (g_ui && !self->closed_) g_ui->pageScrollTo(self.get(), y); });
    }

    bool elementRect(gm::Node* el, float& x, float& y, float& w, float& h) override {
        // Wymuszony układ (jak w przeglądarkach): po zmianach DOM skrypt pytający o wymiary dostaje aktualne wartości,
        // a nie te z poprzedniej klatki (np. TVN24 mierzy nagłówek i ustawia odstęp pod nim). Limit chroni przed
        // „thrashingiem” — najwyżej 40 wymuszeń na sekundę na stronę, potem wymiary z ostatniego układu.
        if (p_->js_ && !p_->inForcedLayout_) {
            uint64_t now = tickMs();
            if (now - p_->forcedWindow_ > 1000) { p_->forcedWindow_ = now; p_->forcedCount_ = 0; }
            if (p_->forcedCount_ < 40 && p_->js_->takeDirty()) {
                ++p_->forcedCount_;
                p_->inForcedLayout_ = true;
                p_->layoutNow(true, false);
                p_->inForcedLayout_ = false;
            }
        }
        auto it = p_->rects_.find(el);
        if (it == p_->rects_.end()) return false;
        x = it->second.x; y = it->second.y; w = it->second.w; h = it->second.h;
        return true;
    }

    void alert(const std::string& message) override { dialog(message, false); }
    int imageInfo(const std::string& absUrl, int& w, int& h) override {
        if (ImageCache::instance().size(absUrl, p_->imgCtx_, w, h)) return 1;
        return ImageCache::instance().failed(absUrl) ? 2 : 0;
    }
    void console(int level, const std::string& message) override {
        // tryb diagnostyczny --zrzut: dziennik konsoli JS obok zrzutu
        const ShotConfig& sc = shotConfig();
        if (sc.png.empty() || level < 2) return;
        static std::mutex mu;
        std::lock_guard<std::mutex> lk(mu);
        appendFile(sc.png + L".log", "[" + std::to_string(level) + "] " + message.substr(0, 2000) + "\n");
    }
    bool confirm(const std::string& message) override { return dialog(message, true); }

    static gm::HttpResponse fetchFor(PageCtx& p, const gm::HttpRequest& req0) {
        gm::HttpResponse r;
        gm::HttpRequest req = req0;
        std::string h = hostOf(req.url);
        if (h.empty()) { r.error = "Nieobsługiwany adres"; return r; }
        if (shield().isDangerous(h)) {
            shield().countDangerous();
            r.error = "groźna strona";
            return r;
        }
        if (shield().blockRequest(req.url, p.host_, req.type)) {
            r.error = "zablokowane";
            return r;
        }
        gm::Fetcher* f = Loader::instance().fetcher();
        if (!f) { r.error = "brak sieci"; return r; }
        if (req.referrer.empty()) req.referrer = p.url();
        if (req.timeoutMs <= 0 || req.timeoutMs > 30000) req.timeoutMs = 20000;
        if (req.maxBytes == 0 || req.maxBytes > 16u * 1024 * 1024) req.maxBytes = 16u * 1024 * 1024;
        return f->fetch(req, Loader::instance().jarFor(p.priv()));
    }

private:
    gm::HttpResponse doFetch(const gm::HttpRequest& req) { return fetchFor(*p_, req); }

    bool dialog(const std::string& message, bool isConfirm) {
        if (++p_->dialogs_ > 3) return false;   // ochrona przed scareware (pętle alertów)
        auto prom = std::make_shared<std::promise<bool>>();
        std::future<bool> fut = prom->get_future();
        auto self = p_->shared_from_this();
        postUi([self, prom, message, isConfirm] {
            bool r = false;
            if (g_ui && !self->closed_) r = g_ui->pageDialog(self.get(), message, isConfirm);
            prom->set_value(r);
        });
        // Czekamy na użytkownika; przerywamy, gdy strona zamknięta lub aplikacja kończy pracę.
        while (fut.wait_for(std::chrono::milliseconds(100)) != std::future_status::ready) {
            if (p_->closed_ || appQuitting()) return false;
        }
        return fut.get();
    }

    PageCtx* p_;
};

// ================================================================ PageCtx

std::shared_ptr<PageCtx> PageCtx::create(const PageSetup& s) {
    std::shared_ptr<PageCtx> p(new PageCtx(s));
    return p;
}

PageCtx::PageCtx(const PageSetup& s) : setup_(s), strand_(std::make_shared<Strand>()) {
    host_ = hostOf(s.url);
    vw_ = s.viewportW;
    vh_ = s.viewportH;
    scroll_ = s.scrollY;
    imgCtx_.tabId = s.tabId;
    imgCtx_.pageUrl = s.url;
    imgCtx_.pageHost = host_;
    imgCtx_.jar = Loader::instance().jarFor(s.priv);
    std::lock_guard<std::mutex> lk(g_pagesMu);
    g_pages.insert(this);
}

PageCtx::~PageCtx() {
    {
        std::lock_guard<std::mutex> lk(g_pagesMu);
        g_pages.erase(this);
    }
    // Ostatnia referencja może zniknąć na dowolnym wątku; silnik JS niszczymy przed DOM.
    js_.reset();
    host_impl_.reset();
    doc_.reset();
}

size_t PageCtx::totalJsMemory() {
    std::lock_guard<std::mutex> lk(g_pagesMu);
    size_t t = 0;
    for (auto* p : g_pages) t += p->jsMem_;
    return t;
}

void PageCtx::post(std::function<void()> fn) {
    auto self = shared_from_this();
    strand_->post([self, fn] {
        if (self->closed_) return;
        fn();
    });
}

void PageCtx::postDelayed(int64_t ms, std::function<void()> fn) {
    auto self = shared_from_this();
    strand_->postDelayed(ms, [self, fn] {
        if (self->closed_) return;
        fn();
    });
}

void PageCtx::toUi(std::function<void(PageUi*)> fn) {
    auto self = shared_from_this();
    postUi([self, fn] {
        if (g_ui && !self->closed_) fn(g_ui);
    });
}

void PageCtx::start(std::shared_ptr<std::string> html) {
    auto self = shared_from_this();
    post([self, html] { self->build(std::move(*html)); });
}

void PageCtx::shutdown() {
    if (closed_.exchange(true)) return;
    jsActive_ = false;
    auto self = shared_from_this();
    // Zwolnienie DOM i silnika JS na wątku strony (po zakończeniu bieżącego zadania).
    strand_->post([self] {
        self->js_.reset();
        self->host_impl_.reset();
        self->doc_.reset();
        self->sheets_.clear();
        self->rects_.clear();
        self->frame_.reset();
        self->jsMem_ = 0;
    });
}

// ---------------------------------------------------------------- budowa strony

void PageCtx::build(std::string html) {
    const std::string& url = setup_.url;
    doc_ = gm::parseHtml(html, url);
    std::string().swap(html);
    if (!doc_) doc_.reset(new gm::Document());
    gm::Document& doc = *doc_;
    gm::CookieJar* jar = imgCtx_.jar;
    const std::string base = doc.baseUrl.empty() ? url : doc.baseUrl;

    // --- arkusze stylów: zewnętrzne pobierane równolegle (max 6 naraz)
    struct SheetSlot {
        bool isLink;
        std::string href, css, media;
        std::vector<std::pair<std::string, std::string>> imports;
    };
    std::vector<SheetSlot> slots;
    for (auto& s : doc.styles) {
        if (!mediaIsScreen(s.media)) continue;
        SheetSlot slot{s.isLink, {}, {}, s.media, {}};
        if (s.isLink) {
            slot.href = gm::resolveUrl(base, s.content);
            if (slot.href.empty() || !startsWith(slot.href, "http")) continue;
        } else {
            slot.css = s.content;
        }
        slots.push_back(std::move(slot));
    }
    std::string pageHost = host_;
    auto fetchSlot = [&](SheetSlot& s) {
        if (s.isLink) s.css = Loader::instance().fetchCss(s.href, url, pageHost, jar);
        std::string sheetBase = s.isLink ? s.href : base;
        if (s.css.find("@import") != std::string::npos) {
            for (auto& imp : gm::StyleEngine::findImports(s.css, sheetBase)) {
                if (s.imports.size() >= 8) break;
                s.imports.push_back({imp, Loader::instance().fetchCss(imp, url, pageHost, jar)});
            }
        }
    };
    if (!setup_.internal) {
        std::vector<size_t> idx;
        for (size_t i = 0; i < slots.size(); ++i)
            if (slots[i].isLink || slots[i].css.find("@import") != std::string::npos) idx.push_back(i);
        for (size_t b = 0; b < idx.size(); b += 6) {
            std::vector<std::thread> th;
            for (size_t k = b; k < std::min(idx.size(), b + 6); ++k) {
                SheetSlot* sp = &slots[idx[k]];
                th.emplace_back([sp, &fetchSlot] { fetchSlot(*sp); });
            }
            for (auto& t : th) t.join();
            if (appQuitting() || closed_) return;
        }
    }
    for (auto& s : slots) {
        for (auto& imp : s.imports) {
            if (imp.second.empty()) continue;
            sheets_.push_back({std::move(imp.second), imp.first, s.media, false});
        }
        if (s.css.empty()) continue;
        sheets_.push_back({std::move(s.css), s.isLink ? s.href : base, s.media, false});
    }
    slots.clear();
    if (!setup_.internal && !setup_.wrapper) {
        extraCss_ = shield().cosmeticCss(pageHost);
        // Okna zgód na ciasteczka (CMP): CZO nie wyraża zgody na śledzenie, więc ich nie pokazujemy.
        extraCss_ +=
            "#onetrust-consent-sdk,#onetrust-banner-sdk,#didomi-host,#didomi-popup,.didomi-popup-container,"
            "#usercentrics-root,#usercentrics-cmp-ui,#CybotCookiebotDialog,#CybotCookiebotDialogBodyUnderlay,"
            ".qc-cmp2-container,#qc-cmp2-container,[id^=sp_message_container],.fc-consent-root,#cmpbox,#cmpbox2,"
            "#cmpwrapper,.cmpboxBG,#truste-consent-track,#consent_blackbar,.truste_overlay,#iubenda-cs-banner,"
            "#cookiescript_injected,.cc-window,.cc-banner,#cookie-law-info-bar,.cky-consent-container,.cky-overlay,"
            "#cookie-notice,#moove_gdpr_cookie_info_bar,#gdpr-cookie-message,.osano-cm-window,#termly-code-snippet-support,"
            "#rodo-popup,.rodo-popup,#cmp-app-container,.cmp-root,#privacy-consent,.privacy-consent-banner"
            "{display:none!important}";
        // Puste miejsca po zablokowanych reklamach (rezerwują wysokość i przesuwają/zasłaniają treść):
        // zwijamy je tak jak uBlock Origin.
        extraCss_ +=
            "ad-placeholder,.ad-ph,[class*=AdSlotPlaceholder_],.onet-ad,[id^=div-gpt-ad],ins.adsbygoogle,"
            "[id^=google_ads_iframe],[id^=aswift_],.ad-slot,.adslot,.ad-placeholder,.advertisement-placeholder"
            "{display:none!important}";
    }

    // --- JavaScript (opcjonalny; nigdy dla stron czo:// i otoczek)
    bool scripts = hasJsScripts(doc);
    if (setup_.jsEnabled && !setup_.internal && !setup_.wrapper && scripts) {
        host_impl_.reset(new PageHost(this));
        gm::JsOptions opt;
        opt.isPrivate = setup_.priv;
        opt.userAgent = kUserAgent;
        js_ = gm::ScriptEngine::create(doc, *host_impl_, opt);
        if (js_) {
            jsActive_ = true;
            js_->runScripts();
            if (closed_) return;
            js_->takeDirty();   // i tak liczymy style od zera
            jsMem_ = js_->memoryUsage();
        } else {
            host_impl_.reset();
        }
    }
    layoutNow(true, true);
}

void PageCtx::collectLiveSheets(std::vector<gm::StyleSheetInput>& out) {
    if (!doc_) return;
    const std::string& url = setup_.url;
    const std::string base = doc_->baseUrl.empty() ? url : doc_->baseUrl;
    gm::CookieJar* jar = imgCtx_.jar;
    std::vector<gm::Node*> stack{doc_.get()};
    size_t linkFetches = 0;
    while (!stack.empty()) {
        gm::Node* n = stack.back();
        stack.pop_back();
        if (n->isElement()) {
            if (n->is("template") || n->is("noscript")) continue;
            if (n->is("style")) {
                std::string type = lower(gm::trim(n->attrOr("type")));
                std::string media = n->attrOr("media");
                if ((type.empty() || type == "text/css") && mediaIsScreen(media)) {
                    std::string css = n->textContent();
                    if (css.find("@import") != std::string::npos)
                        for (auto& imp : gm::StyleEngine::findImports(css, base)) {
                            std::string ic = Loader::instance().fetchCss(imp, url, host_, jar);
                            if (!ic.empty()) out.push_back({std::move(ic), imp, media, false});
                        }
                    if (!css.empty()) out.push_back({std::move(css), base, media, false});
                }
                continue;
            }
            if (n->is("link")) {
                std::string rel = " " + lower(n->attrOr("rel")) + " ";
                std::string media = n->attrOr("media");
                if (rel.find(" stylesheet ") != std::string::npos && rel.find(" alternate ") == std::string::npos &&
                    !n->hasAttr("disabled") && mediaIsScreen(media) && linkFetches < 64) {
                    std::string href = gm::resolveUrl(base, gm::trim(n->attrOr("href")));
                    if (startsWith(href, "http")) {
                        ++linkFetches;
                        std::string css = Loader::instance().fetchCss(href, url, host_, jar);   // z pamięci podręcznej
                        if (!css.empty()) out.push_back({std::move(css), href, media, false});
                    }
                }
                continue;
            }
        }
        for (auto it = n->children.rbegin(); it != n->children.rend(); ++it) stack.push_back(it->get());
    }
}

std::vector<ControlState> PageCtx::buildStates(const gm::LayoutResult& L) {
    std::vector<ControlState> out;
    out.reserve(L.controls.size());
    for (auto& c : L.controls) {
        ControlState s;
        if (gm::Node* n = c.element) {
            s.value = controlValue(n);
            s.checked = controlChecked(n);
            s.selected = controlSelected(n);
            s.disabled = n->hasAttr("disabled");
            s.readonly = n->hasAttr("readonly");
            std::string ml = n->attrOr("maxlength");
            if (!ml.empty()) s.maxLength = atoi(ml.c_str());
        }
        out.push_back(std::move(s));
    }
    return out;
}

void PageCtx::layoutNow(bool restyle, bool first) {
    if (!doc_) return;
    float vw = vw_, vh = vh_;
    if (restyle || !stylesDone_ || vw != layoutW_ || vh != layoutH_) {
        gm::StyleOptions opt;
        opt.viewportWidth = vw;
        opt.viewportHeight = vh;
        opt.extraCss = extraCss_;
        opt.scriptingEnabled = js_ != nullptr;
        if (js_) {
            std::vector<gm::StyleSheetInput> live;
            collectLiveSheets(live);
            gm::StyleEngine::computeStyles(*doc_, live, opt);
        } else {
            gm::StyleEngine::computeStyles(*doc_, sheets_, opt);
        }
        stylesDone_ = true;
    }
    PageImages imgs(imgCtx_);
    gm::LayoutResult lr = js_ ? gm::LayoutEngine::layout(*doc_, vw, vh, DWriteMeasurer::instance(), imgs, true)
                              : gm::LayoutEngine::layout(*doc_, vw, vh, DWriteMeasurer::instance(), imgs);
    rects_.clear();
    if (js_) {
        rects_.reserve(lr.elementRects.size());
        for (auto& e : lr.elementRects) rects_[e.first] = e.second;
    }
    std::vector<std::pair<gm::Node*, gm::Rect>>().swap(lr.elementRects);   // UI ich nie potrzebuje
    lr.items.shrink_to_fit();
    layoutW_ = vw;
    layoutH_ = vh;
    lastLayoutMs_ = tickMs();

    auto frame = std::make_shared<PageFrame>();
    frame->id = ++frameCounter_;
    auto layout = std::make_shared<gm::LayoutResult>(std::move(lr));
    frame->states = buildStates(*layout);
    frame->layout = layout;
    frame->title = gm::trim(doc_->title);
    frame_ = frame;

    std::shared_ptr<FirstInfo> info;
    if (first) {
        info = std::make_shared<FirstInfo>();
        if (!setup_.internal && !setup_.wrapper) {
            info->faviconUrl = findFavicon(*doc_);
            info->metaRefresh = doc_->metaRefresh;
            info->hasScripts = hasJsScripts(*doc_);
            if (info->hasScripts && !js_) info->jsOnly = visibleTextLen(doc_->body(), 120) < 120;
        }
    }
    std::shared_ptr<const PageFrame> cf = frame;
    toUi([this, cf, info](PageUi* ui) { ui->pageFrame(this, cf, info.get()); });
}

void PageCtx::publishStates() {
    if (!frame_ || !frame_->layout) return;
    auto f = std::make_shared<PageFrame>(*frame_);
    f->states = buildStates(*f->layout);
    if (doc_) f->title = gm::trim(doc_->title);
    frame_ = f;
    std::shared_ptr<const PageFrame> cf = f;
    toUi([this, cf](PageUi* ui) { ui->pageFrame(this, cf, nullptr); });
}

void PageCtx::scheduleRelayout(bool restyle, int minIntervalMs) {
    pendingRestyle_ |= restyle;
    if (relayoutScheduled_) return;
    relayoutScheduled_ = true;
    int64_t since = (int64_t)(tickMs() - lastLayoutMs_);
    int64_t delay = std::max<int64_t>(0, minIntervalMs - since);
    postDelayed(delay, [this] {
        relayoutScheduled_ = false;
        bool r = pendingRestyle_;
        pendingRestyle_ = false;
        layoutNow(r, false);
    });
}

void PageCtx::scheduleRun(int64_t delayMs) {
    if (!js_) return;
    if (delayMs < 0) return;
    uint64_t due = tickMs() + (uint64_t)delayMs;
    if (runScheduled_ && runDue_ <= due) return;
    runScheduled_ = true;
    runDue_ = due;
    uint64_t tok = ++runToken_;
    postDelayed(delayMs, [this, tok] {
        if (tok != runToken_ || !js_) return;
        runScheduled_ = false;
        int64_t next = js_->runPending();
        afterJs();
        if (next >= 0) scheduleRun(next);
    });
}

void PageCtx::afterJs() {
    if (!js_) return;
    jsMem_ = js_->memoryUsage();
    if (js_->takeDirty()) scheduleRelayout(true, 33);
    else maybeCollect();
}

void PageCtx::maybeCollect() {
    // Bezpiecznie tylko gdy UI ma najnowszą ramkę i DOM nie zmienił się od jej zbudowania.
    if (!js_ || relayoutScheduled_ || acked_ != frameCounter_ || lastCollect_ == frameCounter_) return;
    js_->collectDetached();
    lastCollect_ = frameCounter_;
    jsMem_ = js_->memoryUsage();
}

// ---------------------------------------------------------------- wywołania z UI

void PageCtx::setViewport(float vw, float vh) {
    vw_ = vw;
    vh_ = vh;
    post([this, vw, vh] {
        if (!doc_ || (vw == layoutW_ && vh == layoutH_)) return;
        if (js_) {
            js_->dispatchResize();
            afterJs();
        }
        scheduleRelayout(true, 0);
    });
}

void PageCtx::setScroll(float y) {
    scroll_ = y;
    if (!jsActive_) return;
    post([this] {
        if (!js_ || scrollEventPending_) return;
        scrollEventPending_ = true;
        postDelayed(100, [this] {
            scrollEventPending_ = false;
            if (!js_) return;
            js_->dispatchScroll();
            afterJs();
        });
    });
}

void PageCtx::imagesChanged() {
    post([this] { scheduleRelayout(false, 300); });
}

void PageCtx::ackFrame(uint64_t frameId) {
    post([this, frameId] {
        if (frameId > acked_) acked_ = frameId;
        maybeCollect();
    });
}

void PageCtx::clickLink(uint64_t frameId, gm::Node* el, float x, float y, const NavRequest& def) {
    post([this, frameId, el, x, y, def] {
        bool prevented = false;
        if (js_ && el && valid(frameId)) {
            prevented = js_->dispatchClick(el, x, y);
            afterJs();
        }
        if (!prevented) toUi([this, def](PageUi* ui) { ui->pageNavigate(this, def); });
    });
}

void PageCtx::clickAt(float x, float y) {
    post([this, x, y] {
        if (!js_ || !doc_) return;
        gm::Node* best = nullptr;
        float bestArea = 0;
        for (auto& kv : rects_) {
            const gm::Rect& r = kv.second;
            if (!r.contains(x, y)) continue;
            float a = r.w * r.h;
            if (!best || a < bestArea) { best = kv.first; bestArea = a; }
        }
        if (!best) best = doc_->body();
        if (!best) return;
        js_->dispatchClick(best, x, y);
        afterJs();
    });
}

void PageCtx::clickControl(uint64_t frameId, gm::Node* n, gm::ControlKind kind, float x, float y) {
    post([this, frameId, n, kind, x, y] {
        if (!doc_ || !n || !valid(frameId)) return;
        if (n->hasAttr("disabled")) return;
        if (js_) {
            bool prevented = js_->dispatchClick(n, x, y);
            afterJs();
            if (prevented) return;
        }
        using K = gm::ControlKind;
        if (isTextControl(kind) || kind == K::Select) return;   // fokus / lista obsługuje UI
        switch (kind) {
            case K::Checkbox: {
                gm::FormState& f = ensureFormState(n);
                f.checked = !f.checked;
                f.dirty = true;
                break;
            }
            case K::Radio: {
                std::string name = n->attrOr("name");
                gm::Node* form = gm::findForm(n, doc_.get());
                if (!name.empty()) {
                    forEachNode(form ? form : (gm::Node*)doc_.get(), [&](gm::Node* q) {
                        if (q != n && q->is("input") && lower(q->attrOr("type")) == "radio" && q->attrOr("name") == name) {
                            gm::FormState& f = ensureFormState(q);
                            f.checked = false;
                            f.dirty = true;
                        }
                    });
                }
                gm::FormState& f = ensureFormState(n);
                f.checked = true;
                f.dirty = true;
                break;
            }
            case K::Reset: {
                gm::Node* form = gm::findForm(n, doc_.get());
                if (form) forEachNode(form, [](gm::Node* q) { q->form.reset(); });
                break;
            }
            case K::Submit:
            case K::ImageButton: {
                gm::Node* form = gm::findForm(n, doc_.get());
                if (js_ && form) {
                    bool prevented = js_->dispatchSubmit(form);
                    afterJs();
                    if (prevented) return;
                }
                std::string base = doc_->baseUrl.empty() ? doc_->url : doc_->baseUrl;
                gm::FormSubmission fs = gm::buildFormSubmission(form, n, base);
                if (fs.url.empty()) return;
                NavRequest nav;
                nav.url = fs.url;
                nav.method = fs.method;
                if (fs.method == "POST") { nav.body = fs.body; nav.contentType = fs.contentType; }
                nav.fromInternal = setup_.internal;
                toUi([this, nav](PageUi* ui) { ui->pageNavigate(this, nav); });
                return;
            }
            default:
                return;
        }
        if (js_ && (kind == K::Checkbox || kind == K::Radio)) {
            js_->dispatchInput(n);
            afterJs();
        }
        publishStates();
    });
}

void PageCtx::setValue(uint64_t frameId, gm::Node* n, const std::string& value) {
    post([this, frameId, n, value] {
        if (!doc_ || !n || !valid(frameId)) return;
        setControlValue(n, value);
        if (js_) {
            js_->dispatchInput(n);
            afterJs();
        }
        publishStates();
    });
}

void PageCtx::selectOption(uint64_t frameId, gm::Node* n, int idx) {
    post([this, frameId, n, idx] {
        if (!doc_ || !n || !valid(frameId)) return;
        gm::FormState& f = ensureFormState(n);
        f.selected = idx;
        f.dirty = true;
        int k = 0;
        bool done = false;
        forEachNode(n, [&](gm::Node* q) {
            if (done || !q->is("option")) return;
            if (k == idx) {
                f.value = q->hasAttr("value") ? q->attrOr("value") : gm::trim(q->textContent());
                done = true;
            }
            k++;
        });
        if (js_) {
            js_->dispatchInput(n);
            afterJs();
        }
        publishStates();
    });
}

void PageCtx::submit(uint64_t frameId, gm::Node* n, bool fromEnter) {
    post([this, frameId, n, fromEnter] {
        if (!doc_ || !n || !valid(frameId)) return;
        gm::Node* form = gm::findForm(n, doc_.get());
        if (js_ && form) {
            bool prevented = js_->dispatchSubmit(form);
            afterJs();
            if (prevented) return;
        }
        std::string base = doc_->baseUrl.empty() ? doc_->url : doc_->baseUrl;
        gm::FormSubmission fs = gm::buildFormSubmission(form, fromEnter ? nullptr : n, base);
        if (fs.url.empty()) return;
        NavRequest nav;
        nav.url = fs.url;
        nav.method = fs.method;
        if (fs.method == "POST") { nav.body = fs.body; nav.contentType = fs.contentType; }
        nav.fromInternal = setup_.internal;
        toUi([this, nav](PageUi* ui) { ui->pageNavigate(this, nav); });
    });
}

}  // namespace app
