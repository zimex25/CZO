// CZO Engine — HttpResponse (typ MIME) i słoik ciasteczek (uproszczony RFC 6265).
#include <algorithm>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>

#include "gm/net.h"
#include "net_util.h"

namespace gm {
using namespace netutil;

// ---------------------------------------------------------------- HttpResponse
std::string HttpResponse::mimeType() const {
    std::string ct = header("content-type");
    size_t semi = ct.find(';');
    return toLower(trim(std::string_view(ct).substr(0, semi)));
}

std::string HttpResponse::charset() const {
    std::string ct = header("content-type");
    std::string lower = toLower(ct);
    size_t p = 0;
    while ((p = lower.find("charset", p)) != std::string::npos) {
        size_t i = p + 7;
        while (i < lower.size() && (lower[i] == ' ' || lower[i] == '\t')) ++i;
        if (i < lower.size() && lower[i] == '=') {
            ++i;
            while (i < lower.size() && (lower[i] == ' ' || lower[i] == '\t')) ++i;
            bool quoted = i < lower.size() && (lower[i] == '"' || lower[i] == '\'');
            char q = quoted ? lower[i++] : 0;
            size_t st = i;
            while (i < lower.size() && (quoted ? lower[i] != q : (lower[i] != ';' && lower[i] != ' ' && lower[i] != ',')))
                ++i;
            return lower.substr(st, i - st);
        }
        p = i;
    }
    return "";
}

// ---------------------------------------------------------------- CookieJar
namespace {

const size_t kMaxCookies = 3000;
const size_t kMaxPerBase = 180;
const size_t kMaxCookieBytes = 4096;

int64_t nowUnix() { return static_cast<int64_t>(std::time(nullptr)); }

std::string defaultPath(const std::string& urlPath) {
    std::string p = urlPath.substr(0, urlPath.find('?'));
    if (p.empty() || p[0] != '/') return "/";
    size_t ls = p.rfind('/');
    if (ls == 0) return "/";
    return p.substr(0, ls);
}

bool pathMatch(const std::string& reqPath, const std::string& cookiePath) {
    if (reqPath == cookiePath) return true;
    if (!startsWith(reqPath, cookiePath)) return false;
    if (!cookiePath.empty() && cookiePath.back() == '/') return true;
    return reqPath.size() > cookiePath.size() && reqPath[cookiePath.size()] == '/';
}

bool isThirdParty(const std::string& reqHost, const std::string& topLevelHost) {
    if (topLevelHost.empty()) return false;
    std::string top = hostOf(topLevelHost);
    if (top.empty()) return false;
    return baseDomain(reqHost) != baseDomain(top);
}

bool whitelisted(const std::string& base, const std::vector<std::string>& whitelist) {
    for (auto& w : whitelist) {
        std::string wl = toLower(trim(w));
        while (!wl.empty() && wl[0] == '.') wl.erase(0, 1);
        if (wl.empty()) continue;
        if (base == wl || baseDomain(wl) == base || domainMatch(base, wl)) return true;
    }
    return false;
}

}  // namespace

void CookieJar::setFromHeader(const std::string& requestUrl, const std::string& setCookieValue,
                              const std::string& topLevelHost) {
    UrlParts u = parseUrl(requestUrl);
    if (!u.ok || (u.scheme != "http" && u.scheme != "https")) return;
    if (isThirdParty(u.host, topLevelHost)) return;
    if (setCookieValue.size() > kMaxCookieBytes) return;

    std::string_view sv(setCookieValue);
    size_t semi = sv.find(';');
    std::string_view pair = trim(sv.substr(0, semi));
    Cookie c;
    size_t eq = pair.find('=');
    if (eq == std::string_view::npos) {
        c.value = std::string(pair);  // "Set-Cookie: wartość" -> pusta nazwa
    } else {
        c.name = std::string(trim(pair.substr(0, eq)));
        c.value = std::string(trim(pair.substr(eq + 1)));
    }
    if (c.name.empty() && c.value.empty()) return;
    for (char ch : c.name + c.value)
        if ((unsigned char)ch < 0x20 && ch != '\t') return;

    bool haveMaxAge = false, haveExpires = false;
    int64_t maxAge = 0, expires = 0;
    std::string domainAttr;
    bool havePath = false;
    std::string pathAttr;
    while (semi != std::string_view::npos) {
        sv.remove_prefix(semi + 1);
        semi = sv.find(';');
        std::string_view av = trim(sv.substr(0, semi));
        size_t e = av.find('=');
        std::string_view key = trim(av.substr(0, e));
        std::string_view val = e == std::string_view::npos ? std::string_view() : trim(av.substr(e + 1));
        if (iequals(key, "expires")) {
            int64_t t = parseDate(val);
            if (t != -1) {
                haveExpires = true;
                expires = t;
            }
        } else if (iequals(key, "max-age")) {
            if (val.empty()) continue;
            bool neg = val[0] == '-';
            std::string_view digits = neg ? val.substr(1) : val;
            if (digits.empty() || digits.find_first_not_of("0123456789") != std::string_view::npos) continue;
            int64_t v = 0;
            for (char ch : digits) {
                if (v < 100000000000LL) v = v * 10 + (ch - '0');
            }
            haveMaxAge = true;
            maxAge = neg ? -v : v;
        } else if (iequals(key, "domain")) {
            domainAttr = toLower(val);
            while (!domainAttr.empty() && domainAttr[0] == '.') domainAttr.erase(0, 1);
            while (!domainAttr.empty() && domainAttr.back() == '.') domainAttr.pop_back();
        } else if (iequals(key, "path")) {
            if (!val.empty() && val[0] == '/') {
                havePath = true;
                pathAttr = std::string(val);
            }
        } else if (iequals(key, "secure")) {
            c.secure = true;
        } else if (iequals(key, "httponly")) {
            c.httpOnly = true;
        } else if (iequals(key, "samesite")) {
            std::string s = toLower(val);
            if (s == "lax" || s == "strict" || s == "none") c.sameSite = s;
        }
    }

    // domena
    if (!domainAttr.empty()) {
        if (isIpAddress(u.host)) {
            if (domainAttr != u.host) return;
            c.hostOnly = true;
            c.domain = u.host;
        } else {
            if (isPublicSuffix(domainAttr)) {
                if (domainAttr != u.host) return;
                c.hostOnly = true;
                c.domain = u.host;
            } else {
                if (!domainMatch(u.host, domainAttr)) return;
                c.hostOnly = false;
                c.domain = domainAttr;
            }
        }
    } else {
        c.hostOnly = true;
        c.domain = u.host;
    }
    c.path = havePath ? pathAttr : defaultPath(u.path);

    // Secure tylko z HTTPS; prefiksy __Secure- / __Host-
    bool https = u.scheme == "https";
    if (c.secure && !https) return;
    if (startsWith(c.name, "__Secure-") && !c.secure) return;
    if (startsWith(c.name, "__Host-") && (!c.secure || !c.hostOnly || c.path != "/")) return;

    int64_t now = nowUnix();
    if (haveMaxAge) {
        c.session = false;
        c.expires = maxAge <= 0 ? 1 : now + maxAge;
    } else if (haveExpires) {
        c.session = false;
        c.expires = expires <= 0 ? 1 : expires;
    }
    bool expired = !c.session && c.expires <= now;

    std::lock_guard<std::mutex> lock(mu_);
    for (size_t i = 0; i < cookies_.size(); ++i) {
        Cookie& o = cookies_[i];
        if (o.name == c.name && o.domain == c.domain && o.path == c.path && o.hostOnly == c.hostOnly) {
            if (o.secure && !https) return;  // nie nadpisuj bezpiecznego z HTTP
            if (expired) {
                cookies_.erase(cookies_.begin() + i);
            } else {
                o = std::move(c);
            }
            return;
        }
    }
    if (expired) return;

    // limity
    std::string base = baseDomain(c.domain);
    size_t perBase = 0, oldestIdx = cookies_.size();
    for (size_t i = 0; i < cookies_.size(); ++i) {
        if (baseDomain(cookies_[i].domain) == base) {
            if (oldestIdx == cookies_.size()) oldestIdx = i;
            ++perBase;
        }
    }
    if (perBase >= kMaxPerBase && oldestIdx < cookies_.size()) cookies_.erase(cookies_.begin() + oldestIdx);
    if (cookies_.size() >= kMaxCookies) cookies_.erase(cookies_.begin());
    cookies_.push_back(std::move(c));
}

std::string CookieJar::headerFor(const std::string& requestUrl, const std::string& topLevelHost) {
    UrlParts u = parseUrl(requestUrl);
    if (!u.ok || (u.scheme != "http" && u.scheme != "https")) return "";
    if (isThirdParty(u.host, topLevelHost)) return "";
    bool https = u.scheme == "https";
    std::string reqPath = u.path.substr(0, u.path.find('?'));
    if (reqPath.empty()) reqPath = "/";
    int64_t now = nowUnix();

    std::lock_guard<std::mutex> lock(mu_);
    std::vector<const Cookie*> hits;
    for (size_t i = 0; i < cookies_.size();) {
        const Cookie& c = cookies_[i];
        if (!c.session && c.expires <= now) {
            cookies_.erase(cookies_.begin() + i);
            continue;
        }
        ++i;
    }
    for (const Cookie& c : cookies_) {
        if (c.hostOnly ? (c.domain != u.host) : !domainMatch(u.host, c.domain)) continue;
        if (!pathMatch(reqPath, c.path)) continue;
        if (c.secure && !https) continue;
        hits.push_back(&c);
    }
    std::stable_sort(hits.begin(), hits.end(),
                     [](const Cookie* a, const Cookie* b) { return a->path.size() > b->path.size(); });
    std::string out;
    for (const Cookie* c : hits) {
        if (!out.empty()) out += "; ";
        if (!c->name.empty()) {
            out += c->name;
            out += '=';
        }
        out += c->value;
    }
    return out;
}

int CookieJar::sweep(const std::set<std::string>& keepBases, const std::vector<std::string>& whitelist) {
    std::lock_guard<std::mutex> lock(mu_);
    int removed = 0;
    std::vector<Cookie> kept;
    kept.reserve(cookies_.size());
    for (auto& c : cookies_) {
        std::string base = baseDomain(c.domain);
        if (keepBases.count(base) || whitelisted(base, whitelist)) kept.push_back(std::move(c));
        else ++removed;
    }
    cookies_.swap(kept);
    return removed;
}

int CookieJar::removeBase(const std::string& baseIn) {
    std::string base = baseDomain(baseIn);
    std::lock_guard<std::mutex> lock(mu_);
    size_t before = cookies_.size();
    cookies_.erase(std::remove_if(cookies_.begin(), cookies_.end(),
                                  [&](const Cookie& c) { return baseDomain(c.domain) == base; }),
                   cookies_.end());
    return int(before - cookies_.size());
}

void CookieJar::clear() {
    std::lock_guard<std::mutex> lock(mu_);
    cookies_.clear();
}

size_t CookieJar::size() {
    std::lock_guard<std::mutex> lock(mu_);
    return cookies_.size();
}

// Format: "# GMCOOKIES 1", potem wiersze:
// domena \t hostOnly \t ścieżka \t secure \t httpOnly \t expires \t sameSite \t nazwa \t wartość
bool CookieJar::save(const std::string& path, const std::vector<std::string>& whitelist) {
    std::string out = "# GMCOOKIES 1\n";
    {
        std::lock_guard<std::mutex> lock(mu_);
        int64_t now = nowUnix();
        for (auto& c : cookies_) {
            if (c.session || c.expires <= now) continue;
            if (!whitelisted(baseDomain(c.domain), whitelist)) continue;
            bool bad = false;
            for (const std::string* s : {&c.domain, &c.path, &c.name, &c.value})
                if (s->find_first_of("\t\r\n") != std::string::npos) bad = true;
            if (bad) continue;
            out += c.domain + '\t' + (c.hostOnly ? "1" : "0") + '\t' + c.path + '\t' + (c.secure ? "1" : "0") + '\t' +
                   (c.httpOnly ? "1" : "0") + '\t' + std::to_string(c.expires) + '\t' + c.sameSite + '\t' + c.name +
                   '\t' + c.value + '\n';
        }
    }
    std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f.write(out.data(), std::streamsize(out.size()));
        if (!f) return false;
    }
    std::remove(path.c_str());
    if (std::rename(tmp.c_str(), path.c_str()) != 0) return false;
    return true;
}

bool CookieJar::load(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::string line;
    std::vector<Cookie> loaded;
    int64_t now = nowUnix();
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> parts;
        size_t st = 0;
        for (int k = 0; k < 8; ++k) {
            size_t t = line.find('\t', st);
            if (t == std::string::npos) break;
            parts.push_back(line.substr(st, t - st));
            st = t + 1;
        }
        if (parts.size() != 8) continue;
        parts.push_back(line.substr(st));
        Cookie c;
        c.domain = parts[0];
        c.hostOnly = parts[1] == "1";
        c.path = parts[2].empty() ? "/" : parts[2];
        c.secure = parts[3] == "1";
        c.httpOnly = parts[4] == "1";
        c.expires = std::strtoll(parts[5].c_str(), nullptr, 10);
        c.sameSite = parts[6];
        c.name = parts[7];
        c.value = parts[8];
        c.session = false;
        if (c.domain.empty() || c.expires <= now) continue;
        loaded.push_back(std::move(c));
    }
    std::lock_guard<std::mutex> lock(mu_);
    for (auto& c : loaded) {
        bool replaced = false;
        for (auto& o : cookies_)
            if (o.name == c.name && o.domain == c.domain && o.path == c.path && o.hostOnly == c.hostOnly) {
                o = c;
                replaced = true;
                break;
            }
        if (!replaced && cookies_.size() < kMaxCookies) cookies_.push_back(std::move(c));
    }
    return true;
}

}  // namespace gm
