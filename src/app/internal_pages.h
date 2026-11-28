// CZO — strony wewnętrzne czo:// (HTML renderowany naszym silnikiem) + dane pogody i wiadomości.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "gm/net.h"

namespace app {

struct WeatherDay {
    std::string label;   // "Dziś", "Jutro", "Pt"
    int code = 0;
    double tmax = 0, tmin = 0;
};

struct WeatherData {
    bool ok = false;
    std::string place;
    double temp = 0, feels = 0, wind = 0, humidity = 0;
    int code = 0;
    std::vector<WeatherDay> days;
    int64_t fetched = 0;
    std::string error;
};

struct NewsData {
    bool ok = false;
    std::vector<gm::NewsItem> items;
    int64_t fetched = 0;
};

/// Pogoda i wiadomości: pobierane w tle, cache w pamięci (20 / 15 min). Wątek UI.
class StartData {
public:
    static StartData& instance();
    void setFetcher(gm::Fetcher* f) { fetcher_ = f; }
    /// Rozpoczyna odświeżenie, jeśli dane są nieaktualne. onChange (wątek UI) po nadejściu nowych danych.
    void refreshIfStale();
    void invalidateWeather();   // np. po zmianie miasta
    const WeatherData& weather() const { return weather_; }
    const NewsData& news() const { return news_; }
    std::function<void()> onChange;
    uint64_t version() const { return version_; }
private:
    uint64_t version_ = 1;
    gm::Fetcher* fetcher_ = nullptr;
    WeatherData weather_;
    NewsData news_;
    bool weatherBusy_ = false, newsBusy_ = false;
};

/// Stan potrzebny do wygenerowania strony (bez zależności od okna).
struct PageEnv {
    bool dark = true;
    bool priv = false;
    uint64_t blockedSession = 0, blockedTotal = 0, dangerousTotal = 0, cookiesTotal = 0;
    size_t adRules = 0, threatEntries = 0, cookieCount = 0;
};

/// Generuje HTML dla adresu czo://... (start, history, settings, warning, error). Pusty = nieznana strona.
std::string internalPageHtml(const std::string& url, const PageEnv& env);
/// Opis WMO kodu pogody po polsku i symbol.
const char* weatherText(int code);
const char* weatherSymbol(int code);
/// "12 min temu", "3 godz. temu", "wczoraj"
std::string relativeTime(int64_t unixTime);

}  // namespace app
