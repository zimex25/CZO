// Podgląd silnika GM Engine na Linuksie: HTML -> CSS -> layout -> lista rysowania (tekst) do narysowania w render.py.
// Użycie: preview <plik.html|start|settings> <url> <szerokość> <widths.txt> [dark]
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <unordered_map>

#include "gm/html.h"
#include "gm/layout.h"
#include "gm/style.h"
#define private public
#include "app/internal_pages.h"
#include "app/storage.h"
#undef private

// ---- zaślepki części aplikacji zależnych od Windows (tylko to, czego używa internal_pages.cpp)
namespace app {
static Settings g_settings;
Settings& settings() { return g_settings; }
void Settings::save() const {}
static History g_history;
History& history() { return g_history; }
const std::vector<HistoryEntry>& History::entries() { return items_; }
int64_t unixNow() { return (int64_t)time(nullptr); }
std::string lower(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }
std::string replaceAll(std::string s, const std::string& from, const std::string& to) {
    if (from.empty()) return s;
    for (size_t p = 0; (p = s.find(from, p)) != std::string::npos; p += to.size()) s.replace(p, from.size(), to);
    return s;
}
std::map<std::string, std::string> parseQuery(const std::string& q) {
    std::map<std::string, std::string> m;
    size_t i = 0;
    while (i <= q.size()) {
        size_t a = q.find('&', i); if (a == std::string::npos) a = q.size();
        std::string kv = q.substr(i, a - i); size_t e = kv.find('=');
        if (!kv.empty()) m[gm::urlDecode(kv.substr(0, e))] = e == std::string::npos ? "" : gm::urlDecode(kv.substr(e + 1));
        i = a + 1;
    }
    return m;
}
std::string hostOf(const std::string& url) { gm::Url u; return gm::Url::parse(url, u) ? u.host : ""; }
void runAsync(std::function<void()>, bool) {}
void postUi(std::function<void()>) {}
std::string formatCount(uint64_t n) {
    std::string s = std::to_string(n), o;
    int c = 0;
    for (int i = (int)s.size() - 1; i >= 0; --i) { o.insert(o.begin(), s[i]); if (++c % 3 == 0 && i) o.insert(o.begin(), ' '); }
    return o;
}
}  // namespace app

struct Measurer : gm::TextMeasurer {
    struct Face { float asc, desc; std::unordered_map<uint32_t, float> w; };
    std::map<std::string, Face> faces;
    explicit Measurer(const char* file) {
        std::ifstream in(file);
        std::string line, key;
        while (std::getline(in, line)) {
            if (line.rfind("F ", 0) == 0) {
                std::istringstream ss(line.substr(2));
                std::string fam; int b, i; float a, d;
                ss >> fam >> b >> i >> a >> d;
                key = fam + std::to_string(b) + std::to_string(i);
                faces[key] = Face{a / 100.f, d / 100.f, {}};
            } else {
                std::istringstream ss(line);
                std::string tok;
                while (ss >> tok) {
                    auto p = tok.find(':');
                    faces[key].w[(uint32_t)std::stoul(tok.substr(0, p))] = std::stof(tok.substr(p + 1)) / 100.f;
                }
            }
        }
    }
    static std::string fam(const std::string& f) {
        std::string l;
        for (char c : f) l += (char)tolower((unsigned char)c);
        if (l.find("consol") != std::string::npos || l.find("mono") != std::string::npos || l.find("courier") != std::string::npos) return "mono";
        if (l.find("georgia") != std::string::npos || l.find("times") != std::string::npos || l == "serif") return "serif";
        return "sans";
    }
    Face& face(const gm::FontDesc& f) { return faces[fam(f.family) + (f.weight >= 600 ? "1" : "0") + (f.italic ? "1" : "0")]; }
    float width(const gm::FontDesc& f, const std::string& s) override {
        Face& fc = face(f);
        float w = 0;
        for (size_t i = 0; i < s.size();) {
            unsigned char c = s[i];
            uint32_t cp; int n;
            if (c < 0x80) { cp = c; n = 1; }
            else if ((c >> 5) == 6) { cp = c & 31; n = 2; }
            else if ((c >> 4) == 14) { cp = c & 15; n = 3; }
            else { cp = c & 7; n = 4; }
            for (int k = 1; k < n && i + k < s.size(); k++) cp = (cp << 6) | (s[i + k] & 63);
            i += n;
            auto it = fc.w.find(cp);
            w += (it != fc.w.end() ? it->second : 0.6f) * f.size;
        }
        return w;
    }
    gm::FontMetrics metrics(const gm::FontDesc& f) override {
        Face& fc = face(f);
        return {fc.asc * f.size, fc.desc * f.size, 0};
    }
};

struct Images : gm::ImageProvider {
    bool imageSize(const std::string& url, int& w, int& h) override {
        if (url.find("favicon") != std::string::npos) { w = h = 64; return true; }
        w = 640; h = 360;
        return true;
    }
};

static std::string esc(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if ((unsigned char)c < 0x20) o += ' ';
        else o += c;
    }
    return o;
}
static std::string col(const gm::Color& c) {
    char b[32];
    snprintf(b, sizeof b, "[%d,%d,%d,%d]", c.r, c.g, c.b, c.a);
    return b;
}

int main(int argc, char** argv) {
    if (argc < 5) { fprintf(stderr, "usage\n"); return 1; }
    std::string src = argv[1], url = argv[2];
    float vw = std::stof(argv[3]);
    bool dark = argc > 5 && std::string(argv[5]) == "dark";
    std::string html;
    auto t0 = std::chrono::steady_clock::now();
    if (src == "start" || src == "settings" || src == "history") {
        auto& s = app::settings();
        s.tiles = {{"Facebook", "https://www.facebook.com/"}, {"Twitter", "https://x.com/"}, {"YouTube", "https://www.youtube.com/"},
                   {"f1wm", "https://www.f1wm.pl/"}, {"pl.motorsport", "https://pl.motorsport.com/"}, {"igcd", "https://www.igcd.net/"},
                   {"Spotify", "https://open.spotify.com/"}, {"Discord", "https://discord.com/app"}};
        s.theme = dark ? "dark" : "light";
        auto& d = app::StartData::instance();
        d.weather_.ok = true; d.weather_.place = "Warszawa"; d.weather_.temp = 6.4; d.weather_.feels = 3.1;
        d.weather_.wind = 14; d.weather_.humidity = 81; d.weather_.code = 3; d.weather_.fetched = time(nullptr);
        d.weather_.days = {{"Dziś", 3, 8, 2}, {"Jutro", 61, 7, 3}, {"Sob", 2, 9, 1}, {"Nd", 71, 3, -2}};
        d.news_.ok = true; d.news_.fetched = time(nullptr);
        const char* heads[][2] = {{"Sejm przyjął ustawę budżetową na 2027 rok", "Polsat News"},
                                  {"Orlen obniża ceny paliw na stacjach od piątku", "Money.pl"},
                                  {"Verstappen najszybszy w treningach przed GP Las Vegas", "Sport.pl"},
                                  {"IMGW ostrzega przed pierwszym śniegiem w górach", "TVN24"},
                                  {"Nowa linia tramwajowa na Kasprzaka otwarta", "Warszawa Nasze Miasto"},
                                  {"NBP pozostawił stopy procentowe bez zmian", "Bankier.pl"}};
        int i = 0;
        for (auto& h : heads) {
            gm::NewsItem n; n.title = h[0]; n.source = h[1]; n.link = "https://example.com/" + std::to_string(i);
            n.published = time(nullptr) - 60 * (7 + i * 23); i++;
            d.news_.items.push_back(n);
        }
        app::PageEnv env; env.dark = dark; env.blockedSession = 214; env.blockedTotal = 18234; env.cookiesTotal = 3120;
        env.dangerousTotal = 2; env.adRules = 141876; env.threatEntries = 52344;
        url = "gm://" + src;
        html = app::internalPageHtml(url, env);
        std::ofstream("preview_" + src + ".html") << html;   // kopia wygenerowanego HTML do podglądu
    } else {
        std::ifstream in(src, std::ios::binary);
        std::stringstream ss; ss << in.rdbuf();
        html = gm::decodeToUtf8(ss.str(), "");
    }
    auto doc = gm::parseHtml(html, url);
    auto t1 = std::chrono::steady_clock::now();
    std::vector<gm::StyleSheetInput> sheets;
    for (auto& st : doc->styles)
        if (!st.isLink) sheets.push_back({st.content, doc->baseUrl, st.media, false});
    gm::StyleOptions so; so.viewportWidth = vw; so.viewportHeight = 900; so.prefersDark = dark;
    gm::StyleEngine::computeStyles(*doc, sheets, so);
    auto t2 = std::chrono::steady_clock::now();
    Measurer m(argv[4]);
    Images im;
    auto r = gm::LayoutEngine::layout(*doc, vw, 900, m, im);
    auto t3 = std::chrono::steady_clock::now();
    auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    fprintf(stderr, "parse %.1f ms, style %.1f ms, layout %.1f ms; items %zu links %zu controls %zu height %.0f\n",
            ms(t0, t1), ms(t1, t2), ms(t2, t3), r.items.size(), r.links.size(), r.controls.size(), r.contentHeight);

    printf("{\"bg\":%s,\"w\":%.0f,\"h\":%.0f,\"items\":[\n", col(r.canvasBackground).c_str(), vw, r.contentHeight);
    bool first = true;
    for (auto& it : r.items) {
        printf("%s{\"t\":%d,\"r\":[%.1f,%.1f,%.1f,%.1f],\"c\":%s,\"rad\":%.1f,\"op\":%.2f,\"fx\":%d",
               first ? "" : ",\n", (int)it.type, it.rect.x, it.rect.y, it.rect.w, it.rect.h, col(it.color).c_str(), it.radius,
               it.opacity, it.fixed ? 1 : 0);
        first = false;
        if (it.type == gm::DLType::Text || it.type == gm::DLType::ListMarker)
            printf(",\"s\":\"%s\",\"f\":\"%s\",\"fs\":%.1f,\"b\":%d,\"i\":%d,\"bl\":%.1f,\"u\":%d,\"lt\":%d", esc(it.text).c_str(),
                   esc(it.font.family).c_str(), it.font.size, it.font.weight >= 600, it.font.italic ? 1 : 0, it.baseline,
                   it.underline ? 1 : 0, it.lineThrough ? 1 : 0);
        if (it.type == gm::DLType::Border) {
            printf(",\"sd\":[");
            for (int k = 0; k < 4; k++) printf("%s[%.1f,%d,%s]", k ? "," : "", it.sides[k].width, (int)it.sides[k].style, col(it.sides[k].color).c_str());
            printf("]");
        }
        if (it.type == gm::DLType::Image) printf(",\"url\":\"%s\"", esc(it.url).c_str());
        printf("}");
    }
    printf("],\"controls\":[");
    first = true;
    for (auto& c : r.controls) {
        printf("%s{\"k\":%d,\"r\":[%.1f,%.1f,%.1f,%.1f],\"l\":\"%s\",\"fs\":%.1f,\"c\":%s,\"bg\":%s}", first ? "" : ",", (int)c.kind,
               c.rect.x, c.rect.y, c.rect.w, c.rect.h, esc(c.label).c_str(), c.font.size, col(c.color).c_str(), col(c.background).c_str());
        first = false;
    }
    printf("]}\n");
    std::ifstream st("/proc/self/status");
    for (std::string l; std::getline(st, l);)
        if (l.rfind("VmHWM", 0) == 0 || l.rfind("VmRSS", 0) == 0) fprintf(stderr, "%s\n", l.c_str());
}
