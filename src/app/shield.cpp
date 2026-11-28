// CZO — Tarcza.
#include "app/win.h"
#include "app/shield.h"

#include "app/tasks.h"
#include "app/util.h"
#include "gm/html.h"

namespace app {

Shield& shield() {
    static Shield s;
    return s;
}

namespace {
struct ListSrc {
    const char* url;
    const wchar_t* file;
};

const ListSrc kAdLists[] = {
    {"https://easylist.to/easylist/easylist.txt", L"easylist.txt"},
    {"https://easylist.to/easylist/easyprivacy.txt", L"easyprivacy.txt"},
    {"https://raw.githubusercontent.com/MajkiIT/polish-ads-filter/master/polish-adblock-filters/adblock.txt", L"polish.txt"},
    {"https://raw.githubusercontent.com/uBlockOrigin/uAssets/master/filters/filters.txt", L"ubo_filters.txt"},
    {"https://raw.githubusercontent.com/uBlockOrigin/uAssets/master/filters/privacy.txt", L"ubo_privacy.txt"},
    {"https://raw.githubusercontent.com/AdAvoid-Ltd/AdBlocker-Ultimate-for-Browsers/master/src/resources/filters/firefox/filter_1.txt",
     L"abu.txt"},
    // banery zgód na ciasteczka (CZO nie wyraża zgody — strony traktują to jak brak zgody na śledzenie)
    {"https://secure.fanboy.co.nz/fanboy-cookiemonster.txt", L"cookies_easylist.txt"},
    {"https://raw.githubusercontent.com/MajkiIT/polish-ads-filter/master/cookies_filters/adblock_cookies.txt", L"cookies_polish.txt"},
};

const ListSrc kThreatLists[] = {
    {"https://hole.cert.pl/domains/v2/domains.txt", L"cert_pl.txt"},
    {"https://malware-filter.gitlab.io/urlhaus-filter/urlhaus-filter-ag-online.txt", L"urlhaus.txt"},
    {"https://malware-filter.gitlab.io/phishing-filter/phishing-filter.txt", L"phishing.txt"},
};

constexpr int64_t kRefreshSec = 24 * 3600;

/// Zwraca treść listy: z cache, a gdy go brak lub jest stary — z sieci (zapisując cache).
/// allowNetwork=false: tylko cache (pierwsza, szybka faza).
bool obtainList(gm::Fetcher* fetcher, const ListSrc& src, bool allowNetwork, std::string& out, bool& wasStale) {
    std::wstring path = dataDir() + L"\\lists\\" + src.file;
    int64_t age = fileAgeSeconds(path);
    wasStale = age < 0 || age > kRefreshSec;
    if (!allowNetwork) return readFile(path, out);
    if (!wasStale) return readFile(path, out);
    if (fetcher) {
        gm::HttpRequest req;
        req.url = src.url;
        req.type = gm::ResourceType::Other;
        req.timeoutMs = 60000;
        req.maxBytes = 30u * 1024 * 1024;
        gm::HttpResponse r = fetcher->fetch(req, nullptr);
        if (r.status == 200 && r.body.size() > 64) {
            writeFileAtomic(path, r.body);
            out = std::move(r.body);
            return true;
        }
    }
    return readFile(path, out);  // sieć zawiodła — stary cache lepszy niż nic
}
}  // namespace

std::shared_ptr<const gm::AdFilter> Shield::adFilter() const { return std::atomic_load(&ad_); }
std::shared_ptr<const gm::ThreatList> Shield::threats() const { return std::atomic_load(&threat_); }

void Shield::startBackgroundLoad(gm::Fetcher* fetcher) {
    runAsync([this, fetcher] { loadAll(fetcher); }, false);
}

void Shield::loadAll(gm::Fetcher* fetcher) {
    // Faza 1: tylko cache z dysku (szybko). Faza 2: odświeżenie z sieci, jeśli coś było przestarzałe.
    for (int phase = 0; phase < 2; ++phase) {
        bool anyStale = false;
        {
            auto tl = std::make_shared<gm::ThreatList>();
            for (auto& s : kThreatLists) {
                std::string text;
                bool stale = false;
                if (obtainList(fetcher, s, phase == 1, text, stale)) tl->addList(text);
                anyStale |= stale;
                if (appQuitting()) return;
            }
            threatEntries = tl->size();
            std::shared_ptr<const gm::ThreatList> c = tl;
            std::atomic_store(&threat_, c);
        }
        {
            auto af = std::make_shared<gm::AdFilter>();
            // Built-in CZO rules: anti-adblock "walls" that wipe the page or redirect when ads are blocked
            // (Ad-Shield and similar). Blocking their scripts lets the article load normally.
            af->addList(
                "||html-load.com^\n||content-loader.com^\n||css-load.com^\n||img-load.com^\n"
                "||error-report.com^\n||07c225f3.online^\n||getadmiral.com^$third-party\n");
            for (auto& s : kAdLists) {
                std::string text;
                bool stale = false;
                if (obtainList(fetcher, s, phase == 1, text, stale)) af->addList(text);
                anyStale |= stale;
                if (appQuitting()) return;
            }
            af->finalize();
            adRules = af->ruleCount();
            std::shared_ptr<const gm::AdFilter> c = af;
            std::atomic_store(&ad_, c);
        }
        listsReady = true;
        if (phase == 0 && !anyStale) break;
    }
}

static bool hostIn(const std::string& host, const char* dom) {
    size_t n = strlen(dom);
    if (host.size() < n) return false;
    if (host.compare(host.size() - n, n, dom) != 0) return false;
    return host.size() == n || host[host.size() - n - 1] == '.';
}

bool Shield::facebookContainerBlocks(const std::string& reqHost, const std::string& pageHost) {
    static const char* fb[] = {"facebook.com", "facebook.net", "fbcdn.net", "instagram.com", "cdninstagram.com", "fbsbx.com"};
    bool reqFb = false, pageFb = false;
    for (auto d : fb) {
        if (hostIn(reqHost, d)) reqFb = true;
        if (hostIn(pageHost, d)) pageFb = true;
    }
    return reqFb && !pageFb && !pageHost.empty();
}

bool Shield::blockRequest(const std::string& url, const std::string& pageHost, gm::ResourceType type) {
    std::string h = hostOf(url);
    bool block = false;
    if (type != gm::ResourceType::Document && facebookContainerBlocks(h, pageHost)) block = true;
    if (!block) {
        auto af = adFilter();
        if (af && af->shouldBlock(url, pageHost, type)) block = true;
    }
    if (block) counters.blockedSession++;
    return block;
}

bool Shield::isDangerous(const std::string& host) const {
    auto t = threats();
    return t && !host.empty() && t->isDangerous(host);
}

std::string Shield::cosmeticCss(const std::string& pageHost) const {
    auto af = adFilter();
    return af ? af->cosmeticCss(pageHost) : std::string();
}

void Shield::countDangerous() { counters.dangerousSession++; }
void Shield::countCookies(int n) {
    if (n > 0) counters.cookiesSession += (uint64_t)n;
}

}  // namespace app
