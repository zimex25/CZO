// CZO — strony wewnętrzne czo://.
#include "app/czo_logo_data.h"
#include "app/win.h"
#include "app/internal_pages.h"

#include <cstdio>
#include <ctime>
#include <algorithm>
#include <memory>

#include "app/storage.h"
#include "app/tasks.h"
#include "app/ui_theme.h"
#include "app/util.h"
#include "gm/html.h"

namespace app {

// ================================================================ pogoda i wiadomości

StartData& StartData::instance() {
    static StartData d;
    return d;
}

const char* weatherText(int c) {
    switch (c) {
        case 0: return "Bezchmurnie";
        case 1: return "Przeważnie słonecznie";
        case 2: return "Częściowe zachmurzenie";
        case 3: return "Pochmurno";
        case 45: case 48: return "Mgła";
        case 51: case 53: case 55: return "Mżawka";
        case 56: case 57: return "Marznąca mżawka";
        case 61: return "Słaby deszcz";
        case 63: return "Deszcz";
        case 65: return "Ulewny deszcz";
        case 66: case 67: return "Marznący deszcz";
        case 71: return "Słaby śnieg";
        case 73: return "Śnieg";
        case 75: return "Intensywny śnieg";
        case 77: return "Ziarna śniegu";
        case 80: case 81: return "Przelotne opady deszczu";
        case 82: return "Gwałtowne ulewy";
        case 85: case 86: return "Przelotne opady śniegu";
        case 95: return "Burza";
        case 96: case 99: return "Burza z gradem";
        default: return "—";
    }
}

const char* weatherSymbol(int c) {
    if (c == 0 || c == 1) return "\xE2\x98\x80";           // ☀
    if (c == 2) return "\xE2\x9B\x85";                     // ⛅
    if (c == 3 || c == 45 || c == 48) return "\xE2\x98\x81";  // ☁
    if (c >= 71 && c <= 77) return "\xE2\x9D\x84";         // ❄
    if (c == 85 || c == 86) return "\xE2\x9D\x84";
    if (c >= 95) return "\xE2\x9A\xA1";                    // ⚡
    if (c >= 51) return "\xE2\x98\x82";                    // ☂
    return "\xE2\x98\x81";
}

std::string relativeTime(int64_t t) {
    if (t <= 0) return "";
    int64_t d = unixNow() - t;
    if (d < 60) return "przed chwilą";
    if (d < 3600) return std::to_string(d / 60) + " min temu";
    if (d < 86400) return std::to_string(d / 3600) + " godz. temu";
    if (d < 2 * 86400) return "wczoraj";
    return std::to_string(d / 86400) + " dni temu";
}

static const char* kDayShort[] = {"Nd", "Pn", "Wt", "Śr", "Cz", "Pt", "So"};

void StartData::invalidateWeather() {
    weather_.fetched = 0;
    weather_.ok = false;
}

void StartData::refreshIfStale() {
    int64_t now = unixNow();
    gm::Fetcher* f = fetcher_;
    if (!f) return;
    if (!weatherBusy_ && (weather_.fetched == 0 || now - weather_.fetched > 20 * 60)) {
        weatherBusy_ = true;
        Settings& s = settings();
        std::string city = s.city.empty() ? "Warszawa" : s.city;
        bool haveGeo = s.geoCity == city && (s.lat != 0 || s.lon != 0);
        double lat = s.lat, lon = s.lon;
        std::string place = s.geoName.empty() ? city : s.geoName;
        runAsync([this, f, city, haveGeo, lat, lon, place] {
            auto w = std::make_shared<WeatherData>();
            double la = lat, lo = lon;
            std::string pl = place;
            bool geoOk = haveGeo, geoNew = false;
            if (!geoOk) {
                gm::HttpRequest rq;
                rq.url = "https://geocoding-api.open-meteo.com/v1/search?name=" + gm::urlEncode(city, false) +
                         "&count=1&language=pl&format=json";
                rq.type = gm::ResourceType::Other;
                gm::HttpResponse r = f->fetch(rq, nullptr);
                if (r.status == 200) {
                    gm::Json j = gm::Json::parse(r.body);
                    const gm::Json& g = j["results"][0];
                    if (g["latitude"].type == gm::Json::Number) {
                        la = g["latitude"].num;
                        lo = g["longitude"].num;
                        pl = g["name"].str;
                        if (!g["admin1"].str.empty()) pl += ", " + g["admin1"].str;
                        geoOk = geoNew = true;
                    }
                }
                if (!geoOk) w->error = "Nie znaleziono miasta „" + city + "”.";
            }
            if (geoOk) {
                char buf[512];
                snprintf(buf, sizeof buf,
                         "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f&current=temperature_2m,"
                         "apparent_temperature,weather_code,wind_speed_10m,relative_humidity_2m&daily=weather_code,"
                         "temperature_2m_max,temperature_2m_min&timezone=auto&forecast_days=4",
                         la, lo);
                gm::HttpRequest rq;
                rq.url = buf;
                rq.type = gm::ResourceType::Other;
                gm::HttpResponse r = f->fetch(rq, nullptr);
                if (r.status == 200) {
                    gm::Json j = gm::Json::parse(r.body);
                    const gm::Json& c = j["current"];
                    if (c["temperature_2m"].type == gm::Json::Number) {
                        w->ok = true;
                        w->place = pl;
                        w->temp = c["temperature_2m"].num;
                        w->feels = c["apparent_temperature"].num;
                        w->wind = c["wind_speed_10m"].num;
                        w->humidity = c["relative_humidity_2m"].num;
                        w->code = (int)c["weather_code"].num;
                        const gm::Json& d = j["daily"];
                        for (size_t i = 0; i < d["time"].arr.size() && i < 4; ++i) {
                            WeatherDay day;
                            day.code = (int)d["weather_code"][i].num;
                            day.tmax = d["temperature_2m_max"][i].num;
                            day.tmin = d["temperature_2m_min"][i].num;
                            if (i == 0) day.label = "Dziś";
                            else if (i == 1) day.label = "Jutro";
                            else {
                                // data "YYYY-MM-DD" -> dzień tygodnia
                                int y = 0, m = 0, dd = 0;
                                sscanf(d["time"][i].str.c_str(), "%d-%d-%d", &y, &m, &dd);
                                std::tm tm{};
                                tm.tm_year = y - 1900; tm.tm_mon = m - 1; tm.tm_mday = dd; tm.tm_hour = 12;
                                mktime(&tm);
                                day.label = kDayShort[tm.tm_wday % 7];
                            }
                            w->days.push_back(day);
                        }
                    }
                }
                if (!w->ok && w->error.empty()) w->error = "Nie udało się pobrać prognozy.";
            }
            w->fetched = unixNow();
            postUi([this, w, geoNew, city, la, lo, pl] {
                weatherBusy_ = false;
                if (geoNew) {
                    Settings& s = settings();
                    s.geoCity = city;
                    s.lat = la;
                    s.lon = lo;
                    s.geoName = pl;
                    s.save();
                }
                weather_ = *w;
                if (!weather_.ok) weather_.fetched = unixNow() - 17 * 60;   // ponów za ~3 min
                version_++;
                if (onChange) onChange();
            });
        }, true);
    }
    if (!newsBusy_ && (news_.fetched == 0 || now - news_.fetched > 15 * 60)) {
        newsBusy_ = true;
        runAsync([this, f] {
            auto n = std::make_shared<NewsData>();
            struct Src { const char* url; const char* name; };
            const Src srcs[] = {{"https://news.google.com/rss?hl=pl&gl=PL&ceid=PL:pl", "Google News"},
                                {"https://www.polsatnews.pl/rss/wszystkie.xml", "Polsat News"}};
            for (auto& s : srcs) {
                gm::HttpRequest rq;
                rq.url = s.url;
                rq.type = gm::ResourceType::Other;
                rq.timeoutMs = 15000;
                gm::HttpResponse r = f->fetch(rq, nullptr);
                if (r.status != 200) continue;
                std::string xml = gm::decodeToUtf8(r.body, r.charset());
                auto items = gm::parseFeed(xml, s.name);
                for (auto& it : items) {
                    it.description.clear();
                    it.description.shrink_to_fit();
                    n->items.push_back(std::move(it));
                }
                if (n->items.size() >= 10) break;   // podstawowe źródło wystarczyło
            }
            // najnowsze pierwsze, max 10
            std::stable_sort(n->items.begin(), n->items.end(),
                             [](const gm::NewsItem& a, const gm::NewsItem& b) { return a.published > b.published; });
            if (n->items.size() > 10) n->items.resize(10);
            n->ok = !n->items.empty();
            n->fetched = unixNow();
            postUi([this, n] {
                newsBusy_ = false;
                news_ = std::move(*n);
                if (!news_.ok) news_.fetched = unixNow() - 12 * 60;
                version_++;
                if (onChange) onChange();
            });
        }, true);
    }
}

// ================================================================ HTML

namespace {

std::string hex(Rgb c) {
    char b[8];
    snprintf(b, sizeof b, "#%02x%02x%02x", c.r, c.g, c.b);
    return b;
}

std::string esc(const std::string& s) { return gm::escapeHtml(s); }
std::string enc(const std::string& s) { return gm::urlEncode(s, true); }

/// Wspólny arkusz stron wewnętrznych.
std::string baseCss(const PageEnv& env) {
    const Theme& t = env.dark ? themeDark() : themeLight();
    std::string bg = env.dark ? "#121216" : "#f3f3f6";
    std::string card = env.dark ? "#1e1e25" : "#ffffff";
    std::string cardBorder = env.dark ? "#2c2c35" : "#e2e2e8";
    std::string css = R"(
html{background:BG;}
body{margin:0;padding:0;background:BG;color:TEXT;font-family:"Segoe UI",sans-serif;font-size:15px;line-height:1.45;}
a{color:ACCENT;text-decoration:none;}
.wrap{max-width:980px;margin:0 auto;padding:28px 24px 48px 24px;}
.card{background:CARD;border:1px solid CBORDER;border-radius:14px;padding:18px 20px;margin-bottom:18px;}
.muted{color:MUTED;}
.small{font-size:12px;}
h1{font-size:26px;margin:0 0 18px 0;font-weight:600;}
h2{font-size:17px;margin:0 0 12px 0;font-weight:600;}
.btn{display:inline-block;background:ACCENT;color:#ffffff;border-radius:8px;padding:7px 14px;font-weight:600;border:0;font-size:14px;}
.btn2{display:inline-block;background:FIELD;color:TEXT;border-radius:8px;padding:7px 14px;border:1px solid CBORDER;font-size:14px;}
input,select,textarea{background:FIELD;color:TEXT;border:1px solid CBORDER;border-radius:8px;padding:7px 10px;font-size:14px;font-family:"Segoe UI",sans-serif;}
label{display:block;margin:10px 0 4px 0;font-weight:600;font-size:13px;}
.row{display:flex;flex-wrap:wrap;gap:10px;align-items:center;}
.priv{background:#2a1f45;color:#e8dcff;border-radius:10px;padding:10px 14px;margin-bottom:18px;border:1px solid #9a5cff;}
)";
    css = replaceAll(css, "BG", bg);
    css = replaceAll(css, "CBORDER", cardBorder);
    css = replaceAll(css, "CARD", card);
    css = replaceAll(css, "TEXT", hex(t.text));
    css = replaceAll(css, "MUTED", hex(t.muted));
    css = replaceAll(css, "ACCENT", hex(t.accent));
    css = replaceAll(css, "FIELD", env.dark ? "#2a2a33" : "#f0f0f4");
    return css;
}

std::string pageHead(const std::string& title, const PageEnv& env, const std::string& extraCss = "") {
    return "<!doctype html><html lang=\"pl\"><head><meta charset=\"utf-8\"><title>" + esc(title) + "</title><style>" +
           baseCss(env) + extraCss + "</style></head><body>";
}

std::string fmtTemp(double v) {
    char b[16];
    snprintf(b, sizeof b, "%.0f°", v);
    std::string s = b;
    if (s == "-0°") s = "0°";
    return s;
}

std::string originOf(const std::string& url) {
    gm::Url u;
    if (gm::Url::parse(url, u)) return u.origin();
    return url;
}

// ---------------------------------------------------------------- czo://start
std::string startPage(const PageEnv& env) {
    Settings& s = settings();
    std::string css = R"(
.hero{text-align:center;padding:34px 0 22px 0;}
.logo{display:inline-flex;align-items:center;gap:14px;}
.logoimg{display:inline-block;width:72px;height:72px;vertical-align:middle;margin-right:10px}.badge{display:inline-block;width:58px;height:58px;line-height:58px;border-radius:16px;background:linear-gradient(135deg,#ff5e3a,#ff3d7f);background-color:#ff5e3a;color:#ffffff;font-weight:800;font-size:24px;text-align:center;}
.brand{font-size:38px;font-weight:700;letter-spacing:-0.5px;}
.search{margin:22px auto 0 auto;max-width:620px;display:flex;gap:8px;}
.search input[type=search]{flex-grow:1;font-size:16px;padding:11px 16px;border-radius:24px;}
.search .btn{border-radius:24px;padding:11px 20px;}
.tiles{display:grid;grid-template-columns:repeat(4,1fr);gap:12px;margin:26px 0 22px 0;}
.tile{display:block;background:CARD;border:1px solid CBORDER;border-radius:14px;padding:14px 10px 12px 10px;text-align:center;position:relative;}
.tile img{width:32px;height:32px;display:block;margin:2px auto 8px auto;}
.tile .t{color:TEXT;font-size:13px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;}
.tile .x{position:absolute;top:4px;right:9px;font-size:11px;color:MUTED;}
.tile .plus{font-size:28px;line-height:32px;height:32px;margin:2px 0 8px 0;color:MUTED;}
.cols{display:flex;gap:18px;align-items:flex-start;}
.colL{flex-grow:1;flex-basis:0;min-width:0;}
.colR{width:300px;flex-shrink:0;}
.news a{color:TEXT;font-weight:600;}
.ni{padding:9px 0;border-bottom:1px solid CBORDER;}
.ni:last-child{border-bottom:0;}
.wnow{display:flex;align-items:center;gap:14px;}
.wsym{font-size:44px;font-family:"Segoe UI Symbol","Segoe UI",sans-serif;color:ACCENT;}
.wtemp{font-size:34px;font-weight:700;}
.wdays{display:flex;gap:6px;margin-top:12px;}
.wd{flex-grow:1;flex-basis:0;text-align:center;background:FIELD;border-radius:10px;padding:6px 2px;font-size:12px;}
.wd .s{font-family:"Segoe UI Symbol","Segoe UI",sans-serif;font-size:18px;color:ACCENT;}
.ph{background:FIELD;border-radius:6px;height:14px;margin:10px 0;}
.stats{text-align:center;margin-top:8px;}
)";
    const Theme& t = env.dark ? themeDark() : themeLight();
    css = replaceAll(css, "CBORDER", env.dark ? "#2c2c35" : "#e2e2e8");
    css = replaceAll(css, "CARD", env.dark ? "#1e1e25" : "#ffffff");
    css = replaceAll(css, "TEXT", hex(t.text));
    css = replaceAll(css, "MUTED", hex(t.muted));
    css = replaceAll(css, "ACCENT", hex(t.accent));
    css = replaceAll(css, "FIELD", env.dark ? "#2a2a33" : "#f0f0f4");

    std::string h = pageHead(env.priv ? "Nowa karta prywatna" : "Nowa karta", env, css);
    h += "<div class=\"wrap\">";
    if (env.priv)
        h += "<div class=\"priv\"><b>Karta prywatna.</b> Historia nie jest zapisywana, a ciasteczka znikną po zamknięciu "
             "ostatniej karty prywatnej.</div>";
    h += "<div class=\"hero\"><div class=\"logo\"><img class=\"logoimg\" alt=\"Jan Czochralski\" title=\"Jan Czochralski\" width=\"72\" height=\"72\" src=\"" + std::string(env.dark ? kCzoLogoLight : kCzoLogoDark) + "\"><span class=\"brand\">CZO</span></div>";
    h += "<form class=\"search\" action=\"czo://action/search\" method=\"get\"><input type=\"search\" name=\"q\" "
         "placeholder=\"Szukaj w DuckDuckGo (bez śledzenia)\" autofocus><input class=\"btn\" type=\"submit\" value=\"Szukaj\"></form></div>";

    // kafelki
    h += "<div class=\"tiles\">";
    for (size_t i = 0; i < s.tiles.size(); ++i) {
        const Tile& tl = s.tiles[i];
        std::string fav = originOf(tl.url) + "/favicon.ico";   // wprost ze strony — bez wysyłania listy kafelków do Google
        h += "<div class=\"tile\"><a class=\"x\" href=\"czo://action/unpin?i=" + std::to_string(i) +
             "\" title=\"Odepnij\">✕</a><a href=\"" + esc(tl.url) + "\"><img src=\"" + esc(fav) +
             "\" alt=\"\"><div class=\"t\">" + esc(tl.title.empty() ? hostOf(tl.url) : tl.title) + "</div></a></div>";
    }
    h += "<div class=\"tile\"><a href=\"czo://settings#kafelki\"><div class=\"plus\">+</div><div class=\"t\">Dodaj</div></a></div>";
    h += "</div>";

    // wiadomości + pogoda
    const NewsData& nd = StartData::instance().news();
    const WeatherData& wd = StartData::instance().weather();
    h += "<div class=\"cols\"><div class=\"colL\"><div class=\"card news\"><h2>Najważniejsze wiadomości</h2>";
    if (nd.ok) {
        for (auto& it : nd.items) {
            std::string src = it.source;
            std::string title = it.title;
            // Google News dokleja " - Źródło" do tytułu
            size_t dash = title.rfind(" - ");
            if (dash != std::string::npos && dash > title.size() / 3) {
                if (src.empty() || src == "Google News") src = title.substr(dash + 3);
                title = title.substr(0, dash);
            }
            h += "<div class=\"ni\"><a href=\"" + esc(it.link) + "\">" + esc(title) + "</a><div class=\"muted small\">" +
                 esc(src);
            std::string rt = relativeTime(it.published);
            if (!rt.empty()) h += " • " + rt;
            h += "</div></div>";
        }
    } else {
        for (int i = 0; i < 6; ++i) h += "<div class=\"ph\" style=\"width:" + std::to_string(60 + (i * 7) % 35) + "%\"></div>";
        h += "<div class=\"muted small\">Wczytywanie wiadomości…</div>";
    }
    h += "</div></div><div class=\"colR\"><div class=\"card\"><h2>Pogoda</h2>";
    if (wd.ok) {
        h += "<div class=\"muted small\">" + esc(wd.place) + "</div>";
        h += "<div class=\"wnow\"><span class=\"wsym\">" + std::string(weatherSymbol(wd.code)) +
             "</span><div><div class=\"wtemp\">" + fmtTemp(wd.temp) + "</div><div>" + weatherText(wd.code) + "</div></div></div>";
        char b[160];
        snprintf(b, sizeof b, "Odczuwalna %s • wiatr %.0f km/h • wilgotność %.0f%%", fmtTemp(wd.feels).c_str(), wd.wind,
                 wd.humidity);
        h += "<div class=\"muted small\" style=\"margin-top:6px\">" + std::string(b) + "</div><div class=\"wdays\">";
        for (auto& d : wd.days) {
            h += "<div class=\"wd\"><div>" + esc(d.label) + "</div><div class=\"s\">" + weatherSymbol(d.code) + "</div><div><b>" +
                 fmtTemp(d.tmax) + "</b> <span class=\"muted\">" + fmtTemp(d.tmin) + "</span></div></div>";
        }
        h += "</div>";
    } else if (!wd.error.empty() && wd.fetched) {
        h += "<div class=\"muted\">" + esc(wd.error) + "</div><div class=\"small\"><a href=\"czo://settings\">Zmień miasto</a></div>";
    } else {
        h += "<div class=\"ph\" style=\"width:40%\"></div><div class=\"ph\" style=\"width:70%;height:30px\"></div>"
             "<div class=\"muted small\">Wczytywanie pogody…</div>";
    }
    h += "<div class=\"muted small\" style=\"margin-top:10px\">Pogoda: Open-Meteo.com</div></div></div></div>";

    // statystyki tarczy
    h += "<div class=\"stats muted small\">Tarcza: zablokowano " + formatCount(env.blockedSession) + " elementów w tej sesji • " +
         formatCount(env.blockedTotal) + " łącznie • zatrzymane groźne strony: " + formatCount(env.dangerousTotal) +
         " • usunięte ciasteczka: " + formatCount(env.cookiesTotal) + "</div>";
    h += "</div></body></html>";
    return h;
}

// ---------------------------------------------------------------- czo://history
std::string dayLabel(int64_t t) {
    time_t tt = (time_t)t;
    std::tm lt{};
    localtime_s(&lt, &tt);
    time_t now = time(nullptr);
    std::tm ln{};
    localtime_s(&ln, &now);
    if (lt.tm_year == ln.tm_year && lt.tm_yday == ln.tm_yday) return "Dzisiaj";
    time_t y = now - 86400;
    std::tm ly{};
    localtime_s(&ly, &y);
    if (lt.tm_year == ly.tm_year && lt.tm_yday == ly.tm_yday) return "Wczoraj";
    static const char* months[] = {"stycznia", "lutego", "marca", "kwietnia", "maja", "czerwca", "lipca",
                                   "sierpnia", "września", "października", "listopada", "grudnia"};
    static const char* days[] = {"niedziela", "poniedziałek", "wtorek", "środa", "czwartek", "piątek", "sobota"};
    return std::string(days[lt.tm_wday]) + ", " + std::to_string(lt.tm_mday) + " " + months[lt.tm_mon] + " " +
           std::to_string(lt.tm_year + 1900);
}

std::string historyPage(const PageEnv& env, const std::string& query) {
    std::string css = R"(
.he{display:flex;align-items:center;gap:12px;padding:6px 0;}
.he .tm{width:46px;flex-shrink:0;font-size:12px;}
.he .tt{flex-grow:1;min-width:0;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;}
.he .tt a{color:TEXT;}
.he .u{font-size:12px;}
.he .del{font-size:12px;flex-shrink:0;}
.day{margin:18px 0 6px 0;font-weight:700;}
)";
    const Theme& t = env.dark ? themeDark() : themeLight();
    css = replaceAll(css, "TEXT", hex(t.text));
    std::string h = pageHead("Historia", env, css);
    h += "<div class=\"wrap\"><h1>Historia</h1><div class=\"card\"><form class=\"row\" action=\"czo://history\" method=\"get\">"
         "<input type=\"search\" name=\"q\" value=\"" + esc(query) +
         "\" placeholder=\"Szukaj w historii\" style=\"flex-grow:1\"><input class=\"btn\" type=\"submit\" value=\"Szukaj\">"
         "<a class=\"btn2\" href=\"czo://action/history-clear\">Wyczyść całą historię</a></form></div><div class=\"card\">";
    const auto& all = history().entries();
    std::string q = lower(query);
    std::string curDay;
    int shown = 0;
    for (auto it = all.rbegin(); it != all.rend() && shown < 500; ++it) {
        if (!q.empty() && lower(it->url).find(q) == std::string::npos && lower(it->title).find(q) == std::string::npos)
            continue;
        std::string d = dayLabel(it->time);
        if (d != curDay) {
            curDay = d;
            h += "<div class=\"day\">" + esc(d) + "</div>";
        }
        time_t tt = (time_t)it->time;
        std::tm lt{};
        localtime_s(&lt, &tt);
        char tm[16];
        snprintf(tm, sizeof tm, "%02d:%02d", lt.tm_hour, lt.tm_min);
        h += "<div class=\"he\"><span class=\"tm muted\">" + std::string(tm) + "</span><div class=\"tt\"><a href=\"" +
             esc(it->url) + "\">" + esc(it->title.empty() ? it->url : it->title) + "</a> <span class=\"u muted\">" +
             esc(hostOf(it->url)) + "</span></div><a class=\"del\" href=\"czo://action/history-delete?url=" + enc(it->url) +
             "\">Usuń</a></div>";
        shown++;
    }
    if (!shown) h += "<div class=\"muted\">" + std::string(q.empty() ? "Historia jest pusta." : "Brak wyników.") + "</div>";
    h += "</div></div></body></html>";
    return h;
}

// ---------------------------------------------------------------- czo://settings
std::string settingsPage(const PageEnv& env) {
    Settings& s = settings();
    std::string h = pageHead("Ustawienia", env, ".tl{display:flex;gap:10px;padding:6px 0;align-items:center;}.tl .n{width:160px;font-weight:600;}.tl .u{flex-grow:1;min-width:0;overflow:hidden;white-space:nowrap;text-overflow:ellipsis;}");
    h += "<div class=\"wrap\"><h1>Ustawienia</h1>";
    // ogólne
    h += "<form class=\"card\" action=\"czo://action/settings\" method=\"get\"><h2>Wygląd i prywatność</h2>";
    h += "<label>Motyw</label><select name=\"theme\">";
    auto opt = [&](const char* v, const char* label) {
        h += std::string("<option value=\"") + v + "\"" + (s.theme == v ? " selected" : "") + ">" + label + "</option>";
    };
    opt("dark", "Ciemny");
    opt("light", "Jasny");
    opt("auto", "Jak w systemie");
    h += "</select>";
    h += "<label>Miasto dla pogody</label><input type=\"text\" name=\"city\" value=\"" + esc(s.city) + "\" style=\"width:280px\">";
    h += "<label>Ciasteczka</label><div><input type=\"checkbox\" name=\"autodel\" value=\"1\"" +
         std::string(s.autoDeleteCookies ? " checked" : "") +
         "> Usuwaj ciasteczka strony po zamknięciu jej ostatniej karty</div>";
    h += "<label>Podpowiedzi wyszukiwania</label><div><input type=\"checkbox\" name=\"suggest\" value=\"1\"" +
         std::string(s.suggestions ? " checked" : "") +
         "> Pokazuj podpowiedzi DuckDuckGo podczas pisania (wpisywany tekst trafia do DuckDuckGo)</div>";
    std::string trusted;
    for (auto& t : s.trusted) trusted += t + "\n";
    h += "<label>Zaufane strony (ciasteczka zostają) — jedna domena w wierszu</label><textarea name=\"trusted\" rows=\"5\" "
         "style=\"width:100%;box-sizing:border-box\">" + esc(trusted) + "</textarea>";
    h += "<div style=\"margin-top:14px\"><input class=\"btn\" type=\"submit\" value=\"Zapisz ustawienia\"></div></form>";

    // JavaScript (domyślnie wyłączony)
    h += "<form class=\"card\" id=\"javascript\" action=\"czo://action/settings-js\" method=\"get\"><h2>JavaScript</h2>"
         "<p class=\"muted small\" style=\"margin-top:0\">CZO domyślnie nie wykonuje JavaScriptu. Włączenie go "
         "pozwala działać stronom, które bez skryptów są puste (np. YouTube, Discord), ale zwiększa zużycie pamięci RAM "
         "i pozwala stronom uruchamiać własny kod na Twoim komputerze. Blokowanie reklam i śledzenia działa nadal — "
         "na poziomie sieci, zanim skrypt w ogóle zostanie pobrany. Strony wewnętrzne czo:// nigdy nie wykonują JavaScriptu.</p>";
    auto jsOpt = [&](const char* v, const char* label) {
        h += std::string("<div style=\"margin:6px 0\"><input type=\"radio\" name=\"js\" value=\"") + v + "\"" +
             (s.jsMode == v ? " checked" : "") + "> " + label + "</div>";
    };
    jsOpt("off", "Wyłączony (najlżej i najbezpieczniej)");
    jsOpt("sites", "Włączony tylko na wybranych stronach");
    jsOpt("all", "Włączony na wszystkich stronach");
    std::string jsl;
    for (auto& d : s.jsSites) jsl += d + "\n";
    h += "<label>Strony z włączonym JavaScriptem — jedna domena w wierszu</label><textarea name=\"jssites\" rows=\"4\" "
         "style=\"width:100%;box-sizing:border-box\">" + esc(jsl) + "</textarea>";
    if (!s.jsBlocked.empty()) {
        std::string bl;
        for (auto& d : s.jsBlocked) bl += d + "\n";
        h += "<label>Wyjątki przy „wszystkich stronach” (JavaScript wyłączony)</label><textarea name=\"jsblocked\" rows=\"3\" "
             "style=\"width:100%;box-sizing:border-box\">" + esc(bl) + "</textarea>";
    }
    h += "<div class=\"muted small\" style=\"margin-top:6px\">JavaScript dla bieżącej strony włączysz też w panelu Tarczy "
         "albo w menu kontekstowym strony.</div>"
         "<div style=\"margin-top:14px\"><input class=\"btn\" type=\"submit\" value=\"Zapisz ustawienia JavaScriptu\"></div></form>";

    // kafelki
    h += "<div class=\"card\" id=\"kafelki\"><h2>Przypięte strony</h2>";
    for (size_t i = 0; i < s.tiles.size(); ++i) {
        h += "<div class=\"tl\"><span class=\"n\">" + esc(s.tiles[i].title) + "</span><span class=\"u muted\">" +
             esc(s.tiles[i].url) + "</span><a href=\"czo://action/unpin?i=" + std::to_string(i) + "&back=settings\">Usuń</a></div>";
    }
    if (s.tiles.empty()) h += "<div class=\"muted\">Brak przypiętych stron.</div>";
    h += "<form class=\"row\" action=\"czo://action/pin\" method=\"get\" style=\"margin-top:12px\">"
         "<input type=\"text\" name=\"title\" placeholder=\"Nazwa\" style=\"width:160px\">"
         "<input type=\"text\" name=\"url\" placeholder=\"Adres, np. https://www.wp.pl/\" style=\"flex-grow:1\">"
         "<input type=\"hidden\" name=\"back\" value=\"settings\"><input class=\"btn\" type=\"submit\" value=\"Dodaj\"></form></div>";

    // dane
    h += "<div class=\"card\"><h2>Dane przeglądania</h2><div class=\"row\">"
         "<a class=\"btn2\" href=\"czo://action/history-clear?back=settings\">Wyczyść historię</a>"
         "<a class=\"btn2\" href=\"czo://action/cookies-clear\">Usuń wszystkie ciasteczka</a></div>"
         "<div class=\"muted small\" style=\"margin-top:10px\">Wpisy historii: " + formatCount(history().entries().size()) +
         " • ciasteczka w pamięci: " + formatCount(env.cookieCount) + "</div></div>";

    // tarcza
    h += "<div class=\"card\"><h2>Ochrona</h2><div>Reguły blokowania reklam i śledzenia: <b>" + formatCount(env.adRules) +
         "</b></div><div>Groźne domeny (CERT Polska, URLhaus, phishing): <b>" + formatCount(env.threatEntries) +
         "</b></div><div class=\"muted small\" style=\"margin-top:6px\">Listy: EasyList, EasyPrivacy, polskie filtry (MajkiIT), "
         "uBlock Origin, AdBlocker Ultimate. Odświeżane co 24 godziny. Facebook i Instagram są blokowane jako strony "
         "trzecie.</div><div style=\"margin-top:8px\">Zablokowano łącznie: " + formatCount(env.blockedTotal) +
         " • zatrzymane groźne strony: " + formatCount(env.dangerousTotal) + " • usunięte ciasteczka: " +
         formatCount(env.cookiesTotal) + "</div></div>";

    h += "<div class=\"muted small\" style=\"text-align:center\">CZO 3.0 • CZO Engine (własny silnik) • bez JavaScriptu</div>";
    h += "</div></body></html>";
    return h;
}

// ---------------------------------------------------------------- czo://warning, czo://error
std::string warningPage(const PageEnv& env, const std::string& target) {
    std::string css = "html,body{background:#7a1010;color:#ffffff;}.box{max-width:640px;margin:70px auto;padding:0 24px;}"
                      ".ic{font-size:64px;font-family:\"Segoe UI Symbol\",sans-serif;}h1{font-size:30px;}"
                      ".u{background:#5c0b0b;border-radius:8px;padding:8px 12px;font-family:Consolas,monospace;font-size:13px;}"
                      ".b1{display:inline-block;background:#ffffff;color:#7a1010;border-radius:8px;padding:10px 20px;font-weight:700;}"
                      ".b2{color:#ffd0d0;text-decoration:underline;margin-left:20px;}";
    std::string h = pageHead("Groźna strona!", env, css);
    h += "<div class=\"box\"><div class=\"ic\">⚠</div><h1>Ta strona może być niebezpieczna</h1>"
         "<p>CZO zatrzymał wczytywanie, ponieważ adres znajduje się na liście stron oszukańczych lub "
         "rozprowadzających złośliwe oprogramowanie (CERT Polska, URLhaus, phishing-filter).</p><div class=\"u\">" +
         esc(target) +
         "</div><p>Takie strony mogą wyłudzać hasła, dane kart płatniczych lub instalować wirusy.</p>"
         "<p style=\"margin-top:28px\"><a class=\"b1\" href=\"czo://action/back\">Wróć</a><a class=\"b2\" "
         "href=\"czo://action/proceed?u=" + enc(target) + "\">Wejdź mimo to (niezalecane)</a></p></div></body></html>";
    return h;
}

std::string errorPage(const PageEnv& env, const std::string& msg, const std::string& target) {
    std::string h = pageHead("Nie można otworzyć strony", env, ".box{max-width:640px;margin:80px auto;padding:0 24px;}");
    h += "<div class=\"box\"><h1>Nie można otworzyć strony</h1><p>" + esc(msg.empty() ? "Wystąpił nieznany błąd." : msg) +
         "</p>";
    if (!target.empty())
        h += "<p class=\"muted small\">" + esc(target) + "</p><p><a class=\"btn\" href=\"" + esc(target) +
             "\">Spróbuj ponownie</a> &nbsp; <a class=\"btn2\" href=\"czo://action/external?u=" + enc(target) +
             "\">Otwórz w zwykłej przeglądarce</a></p>";
    h += "<p class=\"muted small\">Sprawdź połączenie z internetem i poprawność adresu.</p></div></body></html>";
    return h;
}

}  // namespace

std::string internalPageHtml(const std::string& url, const PageEnv& env) {
    gm::Url u;
    std::string page, query;
    if (gm::Url::parse(url, u)) {
        page = u.host;
        query = u.query;
        if (page.empty()) {
            page = u.path;
            while (!page.empty() && page.front() == '/') page.erase(page.begin());
        }
    } else {
        page = url.substr(std::min(url.size(), (size_t)6));
        size_t q = page.find('?');
        if (q != std::string::npos) { query = page.substr(q + 1); page = page.substr(0, q); }
    }
    size_t hashPos = page.find('#');
    if (hashPos != std::string::npos) page = page.substr(0, hashPos);
    while (!page.empty() && page.back() == '/') page.pop_back();
    auto q = parseQuery(query);
    if (page == "start" || page == "newtab" || page.empty()) return startPage(env);
    if (page == "history") return historyPage(env, q["q"]);
    if (page == "settings") return settingsPage(env);
    if (page == "warning") return warningPage(env, q["u"]);
    if (page == "error") return errorPage(env, q["msg"], q["u"]);
    return errorPage(env, "Nieznana strona wewnętrzna: " + url, "");
}

}  // namespace app
