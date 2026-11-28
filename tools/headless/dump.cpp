// Narzędzie diagnostyczne (Windows): pobiera stronę, liczy style i layout silnikiem CZO bez okna
// i wypisuje drzewo elementów z prostokątami oraz listę rysowania w JSON (do tools/preview/render.py).
// Użycie: czo_dump <url> [js|nojs] [szerokość] [out.json|-] [głębokość drzewa]
#include <windows.h>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <filesystem>
#include <thread>
#include <unordered_map>

#include "gm/html.h"
#include "gm/js.h"
#include "gm/layout.h"
#include "gm/net.h"
#include "gm/style.h"
#include "net/net_util.h"

static const char* kUA =
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/142.0.0.0 Safari/537.36";

struct Measurer : gm::TextMeasurer {
    float width(const gm::FontDesc& f, const std::string& s) override {
        size_t n = 0;
        for (unsigned char c : s) if ((c & 0xC0) != 0x80) n++;
        return n * f.size * 0.52f;
    }
    gm::FontMetrics metrics(const gm::FontDesc& f) override { return {f.size * 0.9f, f.size * 0.25f, 0}; }
};
struct Images : gm::ImageProvider {
    bool imageSize(const std::string&, int& w, int& h) override { w = 300; h = 150; return true; }
};

static gm::AdFilter g_ads;
static bool g_useAds = false;
static bool blocked(const std::string& u, const std::string& page, gm::ResourceType t) {
    return g_useAds && g_ads.shouldBlock(u, gm::netutil::hostOf(page), t);
}
struct Host : gm::JsHost {
    gm::Fetcher* f; gm::CookieJar* jar; std::string url;
    std::map<uint64_t, gm::HttpRequest> pending;
    std::map<gm::Node*, gm::Rect> rects;
    int64_t runDelay = -1;
    gm::HttpResponse fetchBlocking(const gm::HttpRequest& r0) override {
        gm::HttpRequest r = r0; if (r.referrer.empty()) r.referrer = url;
        if (blocked(r.url, url, r.type)) { gm::HttpResponse b; b.error = "zablokowane"; return b; }
        auto resp = f->fetch(r, jar);
        fprintf(stderr, "  [script] %d %s (%zu B) %s\n", resp.status, r.url.c_str(), resp.body.size(), resp.error.c_str());
        return resp;
    }
    void fetchAsync(uint64_t id, const gm::HttpRequest& r) override { pending[id] = r; }
    void requestRun(int64_t d) override { if (runDelay < 0 || d < runDelay) runDelay = d; }
    std::string getDocumentCookie() override { return jar->headerFor(url, gm::netutil::hostOf(url)); }
    void setDocumentCookie(const std::string& v) override { jar->setFromHeader(url, v, gm::netutil::hostOf(url)); }
    void navigate(const std::string& u, bool) override { fprintf(stderr, "  [navigate] %s\n", u.c_str()); }
    void openWindow(const std::string&, bool) override {}
    float viewportWidth() override { return 1280; }
    float viewportHeight() override { return 800; }
    float scrollY() override { return 0; }
    void scrollTo(float) override {}
    bool elementRect(gm::Node* e, float& x, float& y, float& w, float& h) override {
        auto it = rects.find(e); if (it == rects.end()) return false;
        x = it->second.x; y = it->second.y; w = it->second.w; h = it->second.h; return true;
    }
    void console(int lvl, const std::string& m) override { if (lvl >= 2) fprintf(stderr, "  [console %d] %.300s\n", lvl, m.c_str()); }
};

static void dumpTree(gm::Node* n, const std::map<gm::Node*, gm::Rect>& rects, int depth, int maxDepth, FILE* out) {
    if (!n || depth > maxDepth) return;
    if (n->isElement()) {
        auto it = rects.find(n);
        std::string id = n->attrOr("id"), cls = n->attrOr("class");
        if (cls.size() > 60) cls = cls.substr(0, 60) + "…";
        std::string dispS = n->style ? (n->style->display == gm::Display::None ? " NONE" : " d=" + std::to_string((int)n->style->display) + " pos=" + std::to_string((int)n->style->position) + " vis=" + std::to_string((int)n->style->visible) + " op=" + std::to_string(n->style->opacity)) : " nostyle";
        const char* disp = dispS.c_str();
        if (it != rects.end())
            fprintf(out, "%*s<%s id=%s class=%s> [%.0f,%.0f %.0fx%.0f]%s\n", depth * 2, "", n->tag.c_str(), id.c_str(), cls.c_str(),
                    it->second.x, it->second.y, it->second.w, it->second.h, disp);
        else
            fprintf(out, "%*s<%s id=%s class=%s> (brak pudełka)%s\n", depth * 2, "", n->tag.c_str(), id.c_str(), cls.c_str(), disp);
        if (n->style && n->style->display == gm::Display::None) return;
    }
    for (auto& c : n->children) dumpTree(c.get(), rects, depth + 1, maxDepth, out);
}

int wmain(int argc, wchar_t** argvw) {
    SetConsoleOutputCP(CP_UTF8);
    std::vector<std::string> argv;
    for (int i = 0; i < argc; i++) { char b[2048]; WideCharToMultiByte(CP_UTF8, 0, argvw[i], -1, b, sizeof b, 0, 0); argv.push_back(b); }
    if (argc < 2) { fprintf(stderr, "uzycie: czo_dump <url> [js] [szer] [out.json] [glebokosc]\n"); return 1; }
    std::string url = argv[1];
    bool js = argc > 2 && argv[2] == "js";
    float vw = argc > 3 ? std::stof(argv[3]) : 1280;
    std::string outJson = argc > 4 ? argv[4] : "";
    if (outJson == "-") outJson.clear();   // "-" = bez pliku JSON
    int maxDepth = argc > 5 ? std::stoi(argv[5]) : 12;

    auto fetcher = gm::createWinHttpFetcher(kUA);
    {
        wchar_t la[MAX_PATH]; GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH);
        std::wstring dir = std::wstring(la) + L"\\GM Browser\\lists\\";
        for (const wchar_t* n : {L"easylist.txt", L"easyprivacy.txt", L"polish.txt", L"abu.txt", L"ubo_filters.txt", L"ubo_privacy.txt"}) {
            std::ifstream in(std::filesystem::path(dir + n), std::ios::binary);
            if (!in) continue;
            std::stringstream ss; ss << in.rdbuf(); g_ads.addList(ss.str()); g_useAds = true;
        }
        g_ads.finalize();
        fprintf(stderr, "reguly blokowania: %zu\n", g_ads.ruleCount());
    }
    gm::CookieJar jar;
    gm::HttpRequest req; req.url = url; req.type = gm::ResourceType::Document;
    auto t0 = std::chrono::steady_clock::now();
    auto r = fetcher->fetch(req, &jar);
    fprintf(stderr, "dokument: %d %s, %zu B, typ %s %s\n", r.status, r.finalUrl.c_str(), r.body.size(), r.mimeType().c_str(), r.error.c_str());
    if (r.status == 0) return 2;
    std::string html = gm::decodeToUtf8(r.body, r.charset());
    std::string final = r.finalUrl.empty() ? url : r.finalUrl;
    auto doc = gm::parseHtml(html, final);
    std::string base = doc->baseUrl.empty() ? final : doc->baseUrl;
    std::vector<gm::StyleSheetInput> sheets;
    for (auto& s : doc->styles) {
        if (!s.isLink) { sheets.push_back({s.content, base, s.media, false}); continue; }
        std::string href = gm::resolveUrl(base, s.content);
        gm::HttpRequest cr; cr.url = href; cr.type = gm::ResourceType::Stylesheet; cr.referrer = final;
        auto c = fetcher->fetch(cr, &jar);
        fprintf(stderr, "  [css] %d %s (%zu B) media=%s\n", c.status, href.c_str(), c.body.size(), s.media.c_str());
        if (c.status >= 200 && c.status < 300) sheets.push_back({gm::decodeToUtf8(c.body, c.charset()), href, s.media, false});
    }
    Host host; host.f = fetcher.get(); host.jar = &jar; host.url = final;
    std::unique_ptr<gm::ScriptEngine> eng;
    Measurer m; Images im;
    auto relayout = [&](gm::LayoutResult& lr) {
        gm::StyleOptions so; so.viewportWidth = vw; so.viewportHeight = 800; so.scriptingEnabled = eng != nullptr;
        if (std::getenv("CZO_COSMETIC")) so.extraCss = g_ads.cosmeticCss(gm::netutil::hostOf(final));
        if (std::getenv("CZO_NOPRINT")) {
            std::vector<gm::StyleSheetInput> f2;
            for (auto& sh : sheets) if (sh.media.find("print") == std::string::npos) f2.push_back(sh);
            gm::StyleEngine::computeStyles(*doc, f2, so);
            lr = gm::LayoutEngine::layout(*doc, vw, 800, m, im, true);
            host.rects.clear();
            for (auto& e : lr.elementRects) host.rects[e.first] = e.second;
            return;
        }
        gm::StyleEngine::computeStyles(*doc, sheets, so);
        lr = gm::LayoutEngine::layout(*doc, vw, 800, m, im, true);
        host.rects.clear();
        for (auto& e : lr.elementRects) host.rects[e.first] = e.second;
    };
    gm::LayoutResult lr;
    if (js) {
        gm::JsOptions o; o.userAgent = kUA;
        eng = gm::ScriptEngine::create(*doc, host, o);
        relayout(lr);
        eng->runScripts();
        for (int round = 0; round < 30; round++) {
            auto p = std::move(host.pending); host.pending.clear();
            for (auto& kv : p) {
                gm::HttpRequest rr = kv.second; if (rr.referrer.empty()) rr.referrer = final;
                gm::HttpResponse resp;
                if (blocked(rr.url, final, rr.type)) resp.error = "zablokowane"; else resp = fetcher->fetch(rr, &jar);
                fprintf(stderr, "  [fetch] %d %s (%zu B)\n", resp.status, rr.url.c_str(), resp.body.size());
                eng->onFetchComplete(kv.first, resp);
            }
            int64_t next = eng->runPending();
            if (eng->takeDirty()) relayout(lr);
            if (host.pending.empty() && (next < 0 || next > 2000)) break;
        }
    }
    relayout(lr);
    auto t1 = std::chrono::steady_clock::now();
    fprintf(stderr, "czas %.0f ms; elementy listy %zu, linki %zu, wysokość %.0f\n",
            std::chrono::duration<double, std::milli>(t1 - t0).count(), lr.items.size(), lr.links.size(), lr.contentHeight);
    size_t textChars = 0, visibleText = 0;
    for (auto& it : lr.items) if (it.type == gm::DLType::Text) { textChars += it.text.size(); if (it.rect.y < 3000) visibleText += it.text.size(); }
    fprintf(stderr, "tekst: %zu znaków, w pierwszych 3000 px: %zu\n", textChars, visibleText);
    // duże prostokąty, które mogą zasłaniać treść (rysowane po tekście)
    {
        size_t textSeen = 0;
        for (size_t i = 0; i < lr.items.size(); ++i) {
            auto& it = lr.items[i];
            if (it.type == gm::DLType::Text) { ++textSeen; continue; }
            if (it.type != gm::DLType::Rect) continue;
            float area = it.rect.w * std::min(it.rect.h, 800.f);
            bool inView = it.rect.y < 800 || it.fixed;
            if (inView && area > vw * 800 * 0.4f && it.color.a > 200 && textSeen > 5)
                fprintf(stderr, "  [zaslona] item %zu po %zu tekstach: [%.0f,%.0f %.0fx%.0f] rgba(%d,%d,%d,%d) op=%.2f fixed=%d\n", i,
                        textSeen, it.rect.x, it.rect.y, it.rect.w, it.rect.h, it.color.r, it.color.g, it.color.b, it.color.a,
                        it.opacity, it.fixed ? 1 : 0);
        }
    }
    dumpTree(doc->html(), host.rects, 0, maxDepth, stdout);
    if (!outJson.empty()) {
        std::ofstream o(outJson);
        o << "{\"w\":" << vw << ",\"h\":" << lr.contentHeight << ",\"items\":[";
        bool first = true;
        for (auto& it : lr.items) {
            if (it.type != gm::DLType::Text && it.type != gm::DLType::Rect && it.type != gm::DLType::Image) continue;
            if (!first) o << ",\n"; first = false;
            std::string t;
            for (char c : it.text) { if (c == '"' || c == '\\') t += '\\'; if ((unsigned char)c >= 0x20) t += c; }
            o << "{\"t\":" << int(it.type) << ",\"r\":[" << it.rect.x << "," << it.rect.y << "," << it.rect.w << "," << it.rect.h
              << "],\"c\":[" << int(it.color.r) << "," << int(it.color.g) << "," << int(it.color.b) << "," << int(it.color.a)
              << "],\"s\":\"" << t << "\",\"fs\":" << it.font.size << ",\"bl\":" << it.baseline << ",\"op\":" << it.opacity << "}";
        }
        o << "]}";
    }
    return 0;
}

