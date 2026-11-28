// CZO — potok ładowania stron.
#include "app/win.h"
#include "app/loader.h"

#include <algorithm>
#include <list>
#include <thread>
#include <unordered_map>

#include "app/images.h"
#include "app/shield.h"
#include "app/tasks.h"
#include "app/text_measurer.h"
#include "app/util.h"
#include "gm/html.h"

namespace app {

const char* kUserAgent =
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/142.0.0.0 Safari/537.36";

const char* kSearchUrl = "https://html.duckduckgo.com/html/?q=";

Loader& Loader::instance() {
    static Loader l;
    return l;
}

gm::CookieJar* Loader::jarFor(bool priv) { return priv ? &shield().privateJar : &shield().normalJar; }

bool isRiskyExtension(const std::string& fileName) {
    static const char* risky[] = {".exe", ".msi", ".msix", ".appx", ".bat", ".cmd", ".com", ".scr", ".pif", ".js",
                                  ".jse", ".vbs", ".vbe", ".wsf", ".wsh", ".ps1", ".psm1", ".hta", ".jar", ".lnk",
                                  ".iso", ".img", ".vhd", ".vhdx", ".reg", ".dll", ".cpl", ".msc", ".scf", ".url",
                                  ".application", ".gadget", ".inf", ".sys", ".chm", ".docm", ".xlsm", ".pptm"};
    std::string l = lower(fileName);
    for (auto r : risky) if (endsWith(l, r)) return true;
    return false;
}

// ---------------------------------------------------------------- cache CSS (LRU ~8 MB)
namespace {
struct CssCache {
    std::mutex mu;
    std::list<std::string> order;   // front = najnowszy
    std::unordered_map<std::string, std::pair<std::string, std::list<std::string>::iterator>> map;
    size_t bytes = 0;
    static constexpr size_t kCap = 8u * 1024 * 1024;

    bool get(const std::string& url, std::string& out) {
        std::lock_guard<std::mutex> lk(mu);
        auto it = map.find(url);
        if (it == map.end()) return false;
        order.splice(order.begin(), order, it->second.second);
        out = it->second.first;
        return true;
    }
    void put(const std::string& url, const std::string& css) {
        if (css.size() > kCap / 2) return;
        std::lock_guard<std::mutex> lk(mu);
        if (map.count(url)) return;
        order.push_front(url);
        map.emplace(url, std::make_pair(css, order.begin()));
        bytes += css.size() + url.size();
        while (bytes > kCap && !order.empty()) {
            auto me = map.find(order.back());
            if (me != map.end()) {
                bytes -= me->second.first.size() + me->first.size();
                map.erase(me);
            }
            order.pop_back();
        }
    }
};
CssCache& cssCache() {
    static CssCache c;
    return c;
}

std::string fileNameFromResponse(const gm::HttpResponse& r, const std::string& url) {
    std::string cd = r.header("content-disposition");
    size_t p = lower(cd).find("filename");
    if (p != std::string::npos) {
        size_t eq = cd.find('=', p);
        if (eq != std::string::npos) {
            std::string v = gm::trim(cd.substr(eq + 1));
            if (startsWith(lower(v), "utf-8''")) v = gm::urlDecode(v.substr(7));
            size_t sc = v.find(';');
            if (sc != std::string::npos) v = v.substr(0, sc);
            if (!v.empty() && v.front() == '"') v.erase(v.begin());
            if (!v.empty() && v.back() == '"') v.pop_back();
            if (!v.empty()) return v;
        }
    }
    gm::Url u;
    if (gm::Url::parse(url, u)) {
        std::string path = u.path;
        size_t s = path.rfind('/');
        std::string n = s == std::string::npos ? path : path.substr(s + 1);
        n = gm::urlDecode(n);
        if (!n.empty()) return n;
    }
    return "pobrany_plik";
}

}  // namespace

std::string Loader::fetchCss(const std::string& url, const std::string& pageUrl, const std::string& pageHost,
                             gm::CookieJar* jar) {
    std::string css;
    if (cssCache().get(url, css)) return css;
    if (shield().blockRequest(url, pageHost, gm::ResourceType::Stylesheet)) return {};
    if (!fetcher_) return {};
    gm::HttpRequest req;
    req.url = url;
    req.type = gm::ResourceType::Stylesheet;
    req.referrer = pageUrl;
    req.timeoutMs = 15000;
    req.maxBytes = 4u * 1024 * 1024;
    req.headers.push_back({"Accept", "text/css,*/*;q=0.1"});
    gm::HttpResponse r = fetcher_->fetch(req, jar);
    if (r.status < 200 || r.status >= 300) return {};
    css = gm::decodeToUtf8(r.body, r.charset());
    cssCache().put(url, css);
    return css;
}

LoadResult Loader::runLoad(const LoadRequest& req) {
    LoadResult res;
    res.tabId = req.tabId;
    res.navId = req.navId;
    res.requestedUrl = req.url;
    res.finalUrl = req.url;

    gm::Url u;
    if (!gm::Url::parse(req.url, u) || !u.isHttp()) {
        res.kind = LoadResult::Error;
        res.error = "Nieprawidłowy adres: " + req.url;
        return res;
    }
    if (!req.bypassThreat && shield().isDangerous(u.host)) {
        shield().countDangerous();
        res.kind = LoadResult::Dangerous;
        return res;
    }
    if (!fetcher_) {
        res.kind = LoadResult::Error;
        res.error = "Moduł sieci jest niedostępny.";
        return res;
    }
    gm::CookieJar* jar = jarFor(req.priv);
    gm::HttpRequest hr;
    hr.method = req.method;
    hr.body = req.body;
    hr.referrer = req.referrer;
    hr.type = gm::ResourceType::Document;
    hr.headers.push_back({"Accept", "text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8"});
    hr.headers.push_back({"Accept-Language", "pl-PL,pl;q=0.9,en-US;q=0.6,en;q=0.4"});
    if (!req.contentType.empty() && req.method == "POST") hr.headers.push_back({"Content-Type", req.contentType});

    gm::HttpResponse r;
    if (u.scheme == "http") {
        // Tylko HTTPS: najpierw spróbuj https://
        gm::Url su = u;
        su.scheme = "https";
        if (su.port == 80) su.port = -1;
        hr.url = su.toString();
        hr.timeoutMs = 8000;
        r = fetcher_->fetch(hr, jar);
        if (r.status == 0) {
            hr.url = req.url;
            hr.timeoutMs = 20000;
            r = fetcher_->fetch(hr, jar);
        }
    } else {
        hr.url = req.url;
        r = fetcher_->fetch(hr, jar);
    }
    if (r.status == 0) {
        res.kind = LoadResult::Error;
        res.error = r.error.empty() ? "Nie udało się połączyć z serwerem." : r.error;
        return res;
    }
    res.finalUrl = r.finalUrl.empty() ? hr.url : r.finalUrl;
    // zachowaj #fragment z pierwotnego adresu
    if (!u.fragment.empty() && res.finalUrl.find('#') == std::string::npos) res.finalUrl += "#" + u.fragment;
    std::string finalHost = hostOf(res.finalUrl);
    if (!req.bypassThreat && finalHost != u.host && shield().isDangerous(finalHost)) {
        shield().countDangerous();
        res.kind = LoadResult::Dangerous;
        return res;
    }

    std::string mime = r.mimeType();
    if (mime.empty()) mime = "text/html";
    bool isHtml = mime == "text/html" || mime == "application/xhtml+xml";
    std::string cd = lower(r.header("content-disposition"));
    bool attachment = startsWith(cd, "attachment");
    if (isHtml && !attachment) {
        std::string html = gm::decodeToUtf8(r.body, r.charset());
        std::string().swap(r.body);
        if (r.status >= 400 && html.size() < 64) {
            res.kind = LoadResult::Error;
            res.error = "Serwer zwrócił błąd " + std::to_string(r.status) + ".";
            return res;
        }
        res.html = std::make_shared<std::string>(std::move(html));
        res.kind = LoadResult::Ok;
        return res;
    }
    if (!attachment && (mime == "text/plain" || mime == "text/css" || mime == "application/json" || mime == "text/xml" ||
                        mime == "application/xml" || mime == "application/rss+xml" || mime == "text/csv")) {
        std::string text = gm::decodeToUtf8(r.body, r.charset());
        std::string html = "<!doctype html><html><head><title>" + gm::escapeHtml(fileNameFromResponse(r, res.finalUrl)) +
                           "</title></head><body style=\"margin:12px\"><pre style=\"white-space:pre-wrap;font-family:Consolas,monospace;font-size:13px\">" +
                           gm::escapeHtml(text) + "</pre></body></html>";
        res.html = std::make_shared<std::string>(std::move(html));
        res.wrapper = true;
        res.kind = LoadResult::Ok;
        return res;
    }
    if (!attachment && startsWith(mime, "image/")) {
        ImageRequestCtx ctx;
        ctx.tabId = req.tabId;
        ctx.pageUrl = res.finalUrl;
        ctx.pageHost = finalHost;
        ImageCache::instance().seed(res.finalUrl, std::move(r.body), ctx);
        std::string name = fileNameFromResponse(r, res.finalUrl);
        std::string html = "<!doctype html><html><head><title>" + gm::escapeHtml(name) +
                           "</title></head><body style=\"margin:0;background:#0e0e11;text-align:center\"><img src=\"" +
                           gm::escapeHtml(res.finalUrl) + "\" style=\"max-width:100%;margin:16px auto;display:block\"></body></html>";
        res.html = std::make_shared<std::string>(std::move(html));
        res.wrapper = true;
        res.kind = LoadResult::Ok;
        return res;
    }
    // Pozostałe typy: pobieranie pliku.
    res.kind = LoadResult::Download;
    res.mime = mime;
    res.fileName = fileNameFromResponse(r, res.finalUrl);
    res.bytes = std::make_shared<std::string>(std::move(r.body));
    return res;
}

void Loader::load(const LoadRequest& req, std::function<void(LoadResult&)> done) {
    runAsync([this, req, done] {
        auto res = std::make_shared<LoadResult>(runLoad(req));
        postUi([res, done] { done(*res); });
    });
}

}  // namespace app
