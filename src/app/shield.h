// CZO — Tarcza: filtry reklam, lista zagrożeń, ciasteczka, liczniki.
#pragma once
#include <atomic>
#include <memory>
#include <string>

#include "gm/net.h"

namespace app {

struct ShieldCounters {
    std::atomic<uint64_t> blockedSession{0};
    std::atomic<uint64_t> dangerousSession{0};
    std::atomic<uint64_t> cookiesSession{0};
};

class Shield {
public:
    /// Ładuje listy z dysku (w tle) i odświeża je z sieci, gdy są starsze niż 24 h.
    void startBackgroundLoad(gm::Fetcher* fetcher);

    std::shared_ptr<const gm::AdFilter> adFilter() const;
    std::shared_ptr<const gm::ThreatList> threats() const;

    /// true = żądanie zablokowane (AdFilter albo kontener Facebooka). Liczy statystyki.
    bool blockRequest(const std::string& url, const std::string& pageHost, gm::ResourceType type);
    bool isDangerous(const std::string& host) const;
    std::string cosmeticCss(const std::string& pageHost) const;
    void countDangerous();
    void countCookies(int n);

    /// Kontener Facebooka: zasoby FB/IG na stronach spoza FB.
    static bool facebookContainerBlocks(const std::string& reqHost, const std::string& pageHost);

    ShieldCounters counters;
    std::atomic<size_t> adRules{0}, threatEntries{0};
    std::atomic<bool> listsReady{false};

    gm::CookieJar normalJar, privateJar;

private:
    void loadAll(gm::Fetcher* fetcher);
    mutable std::shared_ptr<const gm::AdFilter> ad_;
    mutable std::shared_ptr<const gm::ThreatList> threat_;
};

Shield& shield();

}  // namespace app
