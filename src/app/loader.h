// CZO — pobieranie dokumentów (wątki robocze). Parsowanie, JS, style i układ robi PageCtx na „wątku strony”.
#pragma once
#include <functional>
#include <memory>
#include <string>

#include "gm/net.h"

namespace app {

struct LoadRequest {
    int tabId = 0;
    uint64_t navId = 0;
    std::string url;
    std::string method = "GET", body, contentType;
    std::string referrer;
    bool priv = false;
    bool bypassThreat = false;    // użytkownik kliknął „Wejdź mimo to”
};

struct LoadResult {
    enum Kind { Ok, Error, Dangerous, Download } kind = Ok;
    int tabId = 0;
    uint64_t navId = 0;
    std::string requestedUrl, finalUrl;
    // Ok:
    std::shared_ptr<std::string> html;   // UTF-8
    bool wrapper = false;                // wygenerowana otoczka (tekst/obrazek) — bez JS i favicony
    // Error:
    std::string error;                   // opis po polsku
    // Download:
    std::string mime, fileName;
    std::shared_ptr<std::string> bytes;
};

class Loader {
public:
    static Loader& instance();
    void setFetcher(gm::Fetcher* f) { fetcher_ = f; }
    gm::Fetcher* fetcher() const { return fetcher_; }

    /// Pobiera dokument w tle; done wywoływane na wątku UI.
    void load(const LoadRequest& req, std::function<void(LoadResult&)> done);
    /// Arkusz CSS (cache LRU ~8 MB, AdFilter). Blokujące — wołać z wątku roboczego / strony.
    std::string fetchCss(const std::string& url, const std::string& pageUrl, const std::string& pageHost, gm::CookieJar* jar);

    gm::CookieJar* jarFor(bool priv);

private:
    LoadResult runLoad(const LoadRequest& req);
    gm::Fetcher* fetcher_ = nullptr;
};

/// Wbudowany user agent.
extern const char* kUserAgent;
/// Wyszukiwarka: DuckDuckGo w wersji HTML — działa bez JavaScriptu i nie profiluje użytkownika.
extern const char* kSearchUrl;

/// Rozszerzenia plików uznawane za ryzykowne przy pobieraniu.
bool isRiskyExtension(const std::string& fileName);

}  // namespace app
