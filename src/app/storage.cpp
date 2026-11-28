// CZO — ustawienia i historia.
#include "app/win.h"
#include "app/storage.h"

#include <algorithm>
#include <cstdio>

#include "app/util.h"
#include "gm/html.h"
#include "gm/net.h"

namespace app {

std::wstring settingsPath() { return dataDir() + L"\\settings.json"; }
std::wstring historyPath() { return dataDir() + L"\\history.tsv"; }
std::wstring cookiesPath() { return dataDir() + L"\\cookies.txt"; }

Settings& settings() {
    static Settings s;
    return s;
}

static std::vector<Tile> defaultTiles() {
    return {
        {"Facebook", "https://www.facebook.com/"},
        {"Twitter", "https://x.com/"},
        {"YouTube", "https://www.youtube.com/"},
        {"f1wm", "https://www.f1wm.pl/"},
        {"pl.motorsport", "https://pl.motorsport.com/"},
        {"igcd", "https://www.igcd.net/"},
        {"Spotify", "https://open.spotify.com/"},
        {"Discord", "https://discord.com/app"},
    };
}

void Settings::load() {
    tiles = defaultTiles();
    std::string text;
    if (!readFile(settingsPath(), text)) return;
    bool ok = false;
    gm::Json j = gm::Json::parse(text, &ok);
    if (!ok || j.type != gm::Json::Object) return;
    auto str = [&](const char* k, std::string& dst) {
        const gm::Json& v = j[k];
        if (v.type == gm::Json::String) dst = v.str;
    };
    auto num = [&](const char* k, double& dst) {
        const gm::Json& v = j[k];
        if (v.type == gm::Json::Number) dst = v.num;
    };
    str("theme", theme);
    str("city", city);
    str("geoCity", geoCity);
    str("geoName", geoName);
    num("lat", lat);
    num("lon", lon);
    if (j["autoDeleteCookies"].type == gm::Json::Bool) autoDeleteCookies = j["autoDeleteCookies"].b;
    if (j["suggestions"].type == gm::Json::Bool) suggestions = j["suggestions"].b;
    double d = 0;
    d = 0; num("totalBlocked", d); totalBlocked = (uint64_t)d;
    d = 0; num("totalDangerous", d); totalDangerous = (uint64_t)d;
    d = 0; num("totalCookies", d); totalCookies = (uint64_t)d;
    const gm::Json& tr = j["trusted"];
    if (tr.type == gm::Json::Array) {
        trusted.clear();
        for (auto& e : tr.arr) if (e.type == gm::Json::String && !e.str.empty()) trusted.push_back(e.str);
    }
    str("jsMode", jsMode);
    if (jsMode != "off" && jsMode != "sites" && jsMode != "all") jsMode = "off";
    const gm::Json& js = j["jsSites"];
    if (js.type == gm::Json::Array) {
        jsSites.clear();
        for (auto& e : js.arr) if (e.type == gm::Json::String && !e.str.empty()) jsSites.push_back(e.str);
    }
    const gm::Json& jb = j["jsBlocked"];
    if (jb.type == gm::Json::Array) {
        jsBlocked.clear();
        for (auto& e : jb.arr) if (e.type == gm::Json::String && !e.str.empty()) jsBlocked.push_back(e.str);
    }
    const gm::Json& ti = j["tiles"];
    if (ti.type == gm::Json::Array) {
        tiles.clear();
        for (auto& e : ti.arr) {
            if (e.type != gm::Json::Object) continue;
            Tile t{e["title"].str, e["url"].str};
            if (!t.url.empty()) tiles.push_back(std::move(t));
        }
    }
    if (theme != "dark" && theme != "light" && theme != "auto") theme = "dark";
}

void Settings::save() const {
    std::string o = "{\n";
    auto kv = [&](const char* k, const std::string& v) { o += "  \"" + std::string(k) + "\": \"" + jsonEscape(v) + "\",\n"; };
    auto kn = [&](const char* k, double v) {
        char b[64];
        snprintf(b, sizeof b, "%.6f", v);
        o += "  \"" + std::string(k) + "\": " + b + ",\n";
    };
    auto ku = [&](const char* k, uint64_t v) { o += "  \"" + std::string(k) + "\": " + std::to_string(v) + ",\n"; };
    kv("theme", theme);
    kv("city", city);
    kv("geoCity", geoCity);
    kv("geoName", geoName);
    kn("lat", lat);
    kn("lon", lon);
    o += std::string("  \"autoDeleteCookies\": ") + (autoDeleteCookies ? "true" : "false") + ",\n";
    o += std::string("  \"suggestions\": ") + (suggestions ? "true" : "false") + ",\n";
    ku("totalBlocked", totalBlocked);
    ku("totalDangerous", totalDangerous);
    ku("totalCookies", totalCookies);
    o += "  \"trusted\": [";
    for (size_t i = 0; i < trusted.size(); ++i) o += (i ? ", \"" : "\"") + jsonEscape(trusted[i]) + "\"";
    o += "],\n";
    kv("jsMode", jsMode);
    o += "  \"jsSites\": [";
    for (size_t i = 0; i < jsSites.size(); ++i) o += (i ? ", \"" : "\"") + jsonEscape(jsSites[i]) + "\"";
    o += "],\n  \"jsBlocked\": [";
    for (size_t i = 0; i < jsBlocked.size(); ++i) o += (i ? ", \"" : "\"") + jsonEscape(jsBlocked[i]) + "\"";
    o += "],\n  \"tiles\": [\n";
    for (size_t i = 0; i < tiles.size(); ++i) {
        o += "    {\"title\": \"" + jsonEscape(tiles[i].title) + "\", \"url\": \"" + jsonEscape(tiles[i].url) + "\"}";
        o += i + 1 < tiles.size() ? ",\n" : "\n";
    }
    o += "  ]\n}\n";
    writeFileAtomic(settingsPath(), o);
}

bool Settings::isDark() const {
    if (theme == "light") return false;
    if (theme == "auto") return systemPrefersDark();
    return true;
}

bool Settings::isTrusted(const std::string& host) const {
    if (host.empty()) return false;
    std::string b = gm::baseDomain(host);
    for (auto& t : trusted) if (t == b || t == host) return true;
    return false;
}

void Settings::setTrusted(const std::string& host, bool on) {
    std::string b = gm::baseDomain(host);
    if (b.empty()) return;
    trusted.erase(std::remove_if(trusted.begin(), trusted.end(), [&](const std::string& t) { return t == b || t == host; }),
                  trusted.end());
    if (on) trusted.push_back(b);
    save();
}

bool Settings::jsAllowed(const std::string& host) const {
    if (host.empty()) return false;
    if (shotConfig().forceJs) return true;   // tryb diagnostyczny --zrzut --js
    std::string b = gm::baseDomain(host);
    if (jsMode == "all") {
        for (auto& s : jsBlocked) if (s == b || s == host) return false;
        return true;
    }
    if (jsMode != "sites") return false;
    for (auto& s : jsSites) if (s == b || s == host) return true;
    return false;
}

void Settings::setJsSite(const std::string& host, bool on) {
    std::string b = gm::baseDomain(host);
    if (b.empty()) return;
    auto drop = [&](std::vector<std::string>& v) {
        v.erase(std::remove_if(v.begin(), v.end(), [&](const std::string& s) { return s == b || s == host; }), v.end());
    };
    if (jsMode == "all") {
        drop(jsBlocked);
        if (!on) jsBlocked.push_back(b);
    } else {
        drop(jsSites);
        if (on) {
            jsSites.push_back(b);
            jsMode = "sites";
        }
    }
    save();
}

// ---------------------------------------------------------------- historia

History& history() {
    static History h;
    return h;
}

static constexpr size_t kHistoryCap = 20000;

static std::string sanitizeField(std::string s) {
    for (auto& c : s) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return s;
}

void History::ensureLoaded() {
    if (loaded_) return;
    loaded_ = true;
    std::string data;
    if (!readFile(historyPath(), data)) return;
    size_t i = 0;
    fileLines_ = 0;
    while (i < data.size()) {
        size_t e = data.find('\n', i);
        if (e == std::string::npos) e = data.size();
        std::string line = data.substr(i, e - i);
        i = e + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        fileLines_++;
        // format: czas \t url \t tytuł   albo   "D" \t url (usunięcie)  albo  "T" \t url \t tytuł
        auto parts = split(line, '\t');
        if (parts.size() >= 2 && parts[0] == "D") {
            const std::string& u = parts[1];
            items_.erase(std::remove_if(items_.begin(), items_.end(), [&](const HistoryEntry& h) { return h.url == u; }),
                         items_.end());
            continue;
        }
        if (parts.size() >= 3 && parts[0] == "T") {
            for (auto it = items_.rbegin(); it != items_.rend(); ++it)
                if (it->url == parts[1]) { it->title = parts[2]; break; }
            continue;
        }
        if (parts.size() < 2) continue;
        HistoryEntry h;
        h.time = atoll(parts[0].c_str());
        h.url = parts[1];
        if (parts.size() >= 3) h.title = parts[2];
        items_.push_back(std::move(h));
    }
    if (items_.size() > kHistoryCap) items_.erase(items_.begin(), items_.begin() + (items_.size() - kHistoryCap));
    // Kompaktowanie, gdy plik ma dużo więcej linii niż wpisów.
    if (fileLines_ > items_.size() + 2000) rewrite();
}

void History::rewrite() {
    std::string o;
    o.reserve(items_.size() * 80);
    for (auto& h : items_) o += std::to_string(h.time) + "\t" + sanitizeField(h.url) + "\t" + sanitizeField(h.title) + "\n";
    writeFileAtomic(historyPath(), o);
    fileLines_ = items_.size();
}

void History::add(const std::string& url, const std::string& title) {
    if (url.empty() || startsWith(url, "czo:") || startsWith(url, "data:")) return;
    HistoryEntry h{url, title, unixNow()};
    // Ta sama strona odwiedzona w ciągu 30 s — nie dubluj.
    if (lastUrl_ == url && h.time - lastTime_ < 30) {
        if (!title.empty()) updateTitle(url, title);
        return;
    }
    lastUrl_ = url;
    lastTime_ = h.time;
    // Wpisy w pamięci tylko gdy już wczytane (np. otwarta strona historii); inaczej sam dopis do pliku.
    if (loaded_) items_.push_back(h);
    appendFile(historyPath(), std::to_string(h.time) + "\t" + sanitizeField(url) + "\t" + sanitizeField(title) + "\n");
    fileLines_++;
    if (items_.size() > kHistoryCap + 1000) {
        items_.erase(items_.begin(), items_.begin() + (items_.size() - kHistoryCap));
        rewrite();
    }
}

void History::updateTitle(const std::string& url, const std::string& title) {
    if (title.empty()) return;
    if (loaded_) {
        for (auto it = items_.rbegin(); it != items_.rend(); ++it) {
            if (it->url == url) {
                if (it->title == title) return;
                it->title = title;
                break;
            }
        }
    }
    appendFile(historyPath(), "T\t" + sanitizeField(url) + "\t" + sanitizeField(title) + "\n");
    fileLines_++;
}

const std::vector<HistoryEntry>& History::entries() {
    ensureLoaded();
    return items_;
}

void History::removeUrl(const std::string& url) {
    ensureLoaded();
    items_.erase(std::remove_if(items_.begin(), items_.end(), [&](const HistoryEntry& h) { return h.url == url; }),
                 items_.end());
    appendFile(historyPath(), "D\t" + sanitizeField(url) + "\n");
    fileLines_++;
}

void History::clear() {
    lastUrl_.clear();
    items_.clear();
    items_.shrink_to_fit();
    loaded_ = true;
    writeFileAtomic(historyPath(), "");
    fileLines_ = 0;
}

std::vector<HistoryEntry> History::search(const std::string& text, size_t limit) {
    ensureLoaded();
    std::vector<HistoryEntry> out;
    std::string t = lower(text);
    if (t.empty()) return out;
    for (auto it = items_.rbegin(); it != items_.rend() && out.size() < limit; ++it) {
        std::string u = lower(it->url);
        size_t p = u.find("://");
        std::string bare = p == std::string::npos ? u : u.substr(p + 3);
        if (startsWith(bare, "www.")) bare = bare.substr(4);
        bool match = startsWith(bare, t.c_str()) || lower(it->title).find(t) != std::string::npos;
        if (!match) continue;
        bool dup = false;
        for (auto& o : out) if (o.url == it->url) dup = true;
        if (!dup) out.push_back(*it);
    }
    return out;
}

void History::unload() {
    items_.clear();
    items_.shrink_to_fit();
    loaded_ = false;
}

}  // namespace app
