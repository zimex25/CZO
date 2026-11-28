// GM Engine — sieć, ciasteczka, filtry reklam i zagrożeń, RSS i JSON.
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace gm {

// ---------------------------------------------------------------- HTTP
enum class ResourceType : uint8_t { Document, Stylesheet, Image, Font, Script, Other };

struct HttpRequest {
    std::string method = "GET";
    std::string url;                                             // absolutny http(s)
    std::vector<std::pair<std::string, std::string>> headers;    // dodatkowe nagłówki
    std::string body;
    std::string referrer;                                        // pełny URL strony (wysyłany tylko jako origin)
    ResourceType type = ResourceType::Document;
    int timeoutMs = 20000;
    size_t maxBytes = 40u * 1024 * 1024;
};

struct HttpResponse {
    int status = 0;                                              // 0 = błąd sieci
    std::string finalUrl;                                        // po przekierowaniach
    std::vector<std::pair<std::string, std::string>> headers;    // nazwy małymi literami; Set-Cookie wiele razy
    std::string body;                                            // surowe bajty (już rozpakowane gzip/deflate/br)
    std::string error;                                           // opis błędu po polsku
    std::string header(const std::string& lowerName) const {
        for (auto& h : headers) if (h.first == lowerName) return h.second;
        return "";
    }
    std::string mimeType() const;                                // "text/html" (bez parametrów, małe litery)
    std::string charset() const;                                 // z Content-Type albo ""
};

class CookieJar;

/// Pobieranie HTTP(S). Implementacja Windows: WinHTTP (TLS, HTTP/2, rozpakowywanie, przekierowania do 10).
/// Metoda fetch jest blokująca i bezpieczna wątkowo — aplikacja woła ją z wątków roboczych.
class Fetcher {
public:
    virtual ~Fetcher() = default;
    virtual HttpResponse fetch(const HttpRequest& req, CookieJar* jar) = 0;
};

/// Tworzy fetcher WinHTTP (tylko w kompilacji Windows). userAgent np. "Mozilla/5.0 ... GMBrowser/3.0".
std::unique_ptr<Fetcher> createWinHttpFetcher(const std::string& userAgent);

// ---------------------------------------------------------------- ciasteczka
struct Cookie {
    std::string name, value, domain, path = "/";
    bool hostOnly = true, secure = false, httpOnly = false, session = true;
    int64_t expires = 0;          // unix s (0 = sesyjne)
    std::string sameSite;         // "lax" / "strict" / "none" / ""
};

/// Słoik ciasteczek (RFC 6265, uproszczony). Bezpieczny wątkowo.
/// Ciasteczka stron trzecich są odrzucane (wysyłane i przyjmowane tylko dla tej samej domeny co strona).
class CookieJar {
public:
    void setFromHeader(const std::string& requestUrl, const std::string& setCookieValue, const std::string& topLevelHost);
    std::string headerFor(const std::string& requestUrl, const std::string& topLevelHost);
    /// Usuwa ciasteczka domen bazowych, których nie ma w keepBases ani na białej liście. Zwraca liczbę usuniętych.
    int sweep(const std::set<std::string>& keepBases, const std::vector<std::string>& whitelist);
    int removeBase(const std::string& base);
    void clear();
    size_t size();
    /// Zapis/odczyt tylko ciasteczek trwałych domen z białej listy (reszta żyje tylko w pamięci).
    bool save(const std::string& path, const std::vector<std::string>& whitelist);
    bool load(const std::string& path);

private:
    std::mutex mu_;
    std::vector<Cookie> cookies_;
};

// ---------------------------------------------------------------- filtry
/// Blokowanie reklam/trackerów: składnia Adblock Plus / uBlock Origin (podzbiór) i pliki hosts.
/// Reguły sieciowe: ||domena^, |http..., *, ^, $third-party, $~third-party, $domain=, $script/$image/$stylesheet,
/// @@ wyjątki, plain substring. Reguły kosmetyczne: ##selektor (ogólne), domena##selektor, domena#@#selektor.
class AdFilter {
public:
    void addList(const std::string& text);        // można wołać wiele razy (EasyList, polskie, ABU, uBO...)
    void finalize();                              // budowa indeksów po dodaniu list
    bool shouldBlock(const std::string& url, const std::string& pageHost, ResourceType type) const;
    /// CSS do ukrycia elementów reklamowych na danej stronie: "sel1,sel2{display:none!important}".
    /// Zawiera reguły dla domeny + ograniczony zestaw reguł ogólnych (tylko #id i .klasa, szybkie dopasowanie).
    std::string cosmeticCss(const std::string& pageHost) const;
    size_t ruleCount() const { return ruleCount_; }

private:
    struct NetRule;
    struct Impl;
    std::shared_ptr<Impl> impl_;
    size_t ruleCount_ = 0;
};

/// Lista groźnych domen (CERT Polska, URLhaus, phishing). Plik: domena w linii, hosts albo ||domena^.
class ThreatList {
public:
    void addList(const std::string& text);
    bool isDangerous(const std::string& host) const;   // sprawdza też domeny nadrzędne
    size_t size() const { return set_.size(); }
private:
    std::unordered_set<std::string> set_;
};

// ---------------------------------------------------------------- RSS i JSON
struct NewsItem {
    std::string title, link, source, description;
    int64_t published = 0;     // unix s (0 = nieznane)
    std::string imageUrl;
};
/// Parsuje RSS 2.0 i Atom (UTF-8). Usuwa znaczniki HTML z opisu, dekoduje encje i CDATA.
std::vector<NewsItem> parseFeed(const std::string& xmlUtf8, const std::string& defaultSource);

/// Minimalny parser JSON (do pogody Open-Meteo i innych prostych API).
struct Json {
    enum Type : uint8_t { Null, Bool, Number, String, Array, Object } type = Null;
    bool b = false;
    double num = 0;
    std::string str;
    std::vector<Json> arr;
    std::vector<std::pair<std::string, Json>> obj;
    const Json& operator[](const std::string& key) const;   // brak klucza -> Null
    const Json& operator[](size_t i) const;                 // poza zakresem -> Null
    static Json parse(const std::string& text, bool* ok = nullptr);
};

}  // namespace gm
