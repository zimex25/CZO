// CZO — ustawienia (settings.json) i historia (history.tsv). Używać tylko z wątku UI.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace app {

struct Tile {
    std::string title, url;
};

struct Settings {
    std::string theme = "dark";        // "dark" / "light" / "auto"
    std::string city = "Warszawa";
    std::string geoCity;               // miasto, dla którego zapisano lat/lon
    double lat = 0, lon = 0;
    std::string geoName;               // nazwa z geokodera (np. "Warszawa, Mazowieckie")
    bool autoDeleteCookies = true;
    bool suggestions = true;           // podpowiedzi wyszukiwania (DuckDuckGo) podczas pisania w pasku adresu
    std::vector<std::string> trusted;  // bazowe domeny zaufane (ciasteczka zostają)
    std::vector<Tile> tiles;
    std::string jsMode = "off";        // "off" (domyślnie) / "sites" / "all"
    std::vector<std::string> jsSites;  // bazowe domeny z włączonym JS (tryb "sites")
    std::vector<std::string> jsBlocked;  // wyjątki w trybie "all" (JS wyłączony na tych domenach)
    uint64_t totalBlocked = 0, totalDangerous = 0, totalCookies = 0;

    void load();
    void save() const;
    bool isDark() const;               // rozstrzyga "auto"
    bool isTrusted(const std::string& host) const;
    void setTrusted(const std::string& host, bool on);
    /// Czy JavaScript ma działać na stronie o danym hoście (nigdy dla czo://).
    bool jsAllowed(const std::string& host) const;
    /// Przełącza JS dla domeny bazowej (w trybie "off" przechodzi na "sites"; w "all" używa listy wyjątków).
    void setJsSite(const std::string& host, bool on);
};

Settings& settings();

struct HistoryEntry {
    std::string url, title;
    int64_t time = 0;   // unix s
};

class History {
public:
    void add(const std::string& url, const std::string& title);
    void updateTitle(const std::string& url, const std::string& title);
    const std::vector<HistoryEntry>& entries();   // najstarsze pierwsze (ładuje leniwie)
    void removeUrl(const std::string& url);
    void clear();
    /// Do podpowiedzi w pasku adresu: wpisy pasujące do tekstu (najnowsze, bez duplikatów).
    std::vector<HistoryEntry> search(const std::string& text, size_t limit);
    /// Zwalnia pamięć wpisów (zostają na dysku).
    void unload();
private:
    void ensureLoaded();
    void rewrite();
    bool loaded_ = false;
    std::string lastUrl_;
    int64_t lastTime_ = 0;
    size_t fileLines_ = 0;
    std::vector<HistoryEntry> items_;
};

History& history();

/// Ścieżki plików danych.
std::wstring settingsPath();
std::wstring historyPath();
std::wstring cookiesPath();

}  // namespace app
