// CZO — globalny cache obrazków: pobieranie i dekodowanie WIC w tle, bitmapy D2D na wątku UI.
#pragma once
#include <windows.h>
#include <d2d1.h>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "app/util.h"
#include "gm/layout.h"
#include "gm/net.h"

namespace app {

/// Kontekst żądania obrazka (kto prosi, z jaką stroną, którym słoikiem ciasteczek).
struct ImageRequestCtx {
    int tabId = 0;
    std::string pageUrl, pageHost;
    gm::CookieJar* jar = nullptr;
    int preferSize = 0;   // dla faviconów: preferowany rozmiar klatki ICO (px)
};

class ImageCache {
public:
    static ImageCache& instance();
    void setFetcher(gm::Fetcher* f) { fetcher_ = f; }
    /// Wywoływane na wątku UI, gdy obrazek z listy tabId jest gotowy (albo nie dał się pobrać).
    std::function<void(int tabId, const std::string& url)> onReady;

    /// Rozmiar naturalny; false = nieznany (rozpoczyna pobieranie, jeśli trzeba). Bezpieczne wątkowo.
    bool size(const std::string& url, const ImageRequestCtx& ctx, int& w, int& h);
    /// Wstawia już pobrane bajty (np. dokument będący obrazkiem). Dekoduje w tle.
    void seed(const std::string& url, std::string bytes, const ImageRequestCtx& ctx);
    /// Zapewnia pobranie (np. favicon) bez czekania na wynik.
    void request(const std::string& url, const ImageRequestCtx& ctx);
    bool failed(const std::string& url);

    /// Tylko wątek UI: bitmapa dla danego render targetu (generation zmienia się przy utracie urządzenia).
    ID2D1Bitmap* bitmap(const std::string& url, ID2D1RenderTarget* rt, uint64_t generation, int* natW = nullptr,
                        int* natH = nullptr);
    /// Tylko wątek UI: zwalnia bitmapy nieużywane od maxIdleMs i przycina pamięć do limitu.
    void housekeeping(uint64_t maxIdleMs);
    /// Tylko wątek UI: zwalnia wszystkie bitmapy (utrata urządzenia D2D).
    void dropAllBitmaps();
    size_t memoryBytes();

private:
    enum class State : uint8_t { Loading, Decoding, Ready, Failed };
    struct Entry {
        State state = State::Loading;
        int w = 0, h = 0;             // rozmiar naturalny
        std::string encoded;          // skompresowane bajty (do ponownego dekodowania)
        std::vector<uint8_t> pixels;  // PBGRA (przeskalowane do max 2048)
        int pw = 0, ph = 0;
        Com<ID2D1Bitmap> bmp;         // tylko wątek UI
        uint64_t bmpGen = 0;
        uint64_t lastUse = 0;
        bool redecodeQueued = false;
        int preferSize = 0;
        std::set<int> waiters;        // tabId czekające na wynik
        std::list<std::string>::iterator lru;
    };

    void startFetch(const std::string& url, const ImageRequestCtx& ctx);
    void decodeInto(const std::string& url, bool keepPixels);
    void finish(const std::string& url);
    void touch(Entry& e, const std::string& url);
    void enforceBudgetLocked(bool uiThread);
    size_t entryBytes(const Entry& e) const;

    gm::Fetcher* fetcher_ = nullptr;
    std::mutex mu_;
    std::unordered_map<std::string, Entry> map_;
    std::list<std::string> lru_;   // front = najnowszy
};

/// Dekoduje obraz WIC do PBGRA (z przeskalowaniem do maxDim). Wątek z zainicjalizowanym COM.
bool wicDecode(const std::string& bytes, int maxDim, int preferSize, int& natW, int& natH, int& outW, int& outH,
               std::vector<uint8_t>& pixels);

}  // namespace app
