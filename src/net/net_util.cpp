// CZO Engine — pomocnicze funkcje modułu net.
#include "net_util.h"

#include <cstdlib>
#include <cstring>
#include <vector>

namespace gm {
namespace netutil {

std::string toLower(std::string_view s) {
    std::string r(s);
    for (auto& c : r) c = lowerChar(c);
    return r;
}

std::string_view trim(std::string_view s) {
    size_t a = 0, b = s.size();
    while (a < b && isSpace(s[a])) ++a;
    while (b > a && isSpace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (lowerChar(a[i]) != lowerChar(b[i])) return false;
    return true;
}

bool startsWith(std::string_view s, std::string_view p) { return s.size() >= p.size() && s.compare(0, p.size(), p) == 0; }
bool endsWith(std::string_view s, std::string_view p) {
    return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0;
}

UrlParts parseUrl(std::string_view url) {
    UrlParts u;
    url = trim(url);
    size_t colon = url.find(':');
    if (colon == std::string_view::npos || colon == 0) return u;
    for (size_t i = 0; i < colon; ++i) {
        char c = url[i];
        if (!(isAlnum((unsigned char)c) || c == '+' || c == '-' || c == '.')) return u;
    }
    u.scheme = toLower(url.substr(0, colon));
    std::string_view rest = url.substr(colon + 1);
    if (!startsWith(rest, "//")) {
        u.path = std::string(rest);
        u.ok = true;
        return u;
    }
    rest.remove_prefix(2);
    size_t end = rest.find_first_of("/?#");
    std::string_view auth = rest.substr(0, end);
    std::string_view tail = end == std::string_view::npos ? std::string_view() : rest.substr(end);
    size_t at = auth.rfind('@');
    if (at != std::string_view::npos) auth.remove_prefix(at + 1);
    std::string_view hostPart = auth;
    if (!auth.empty() && auth[0] == '[') {
        size_t rb = auth.find(']');
        if (rb == std::string_view::npos) return u;
        hostPart = auth.substr(1, rb - 1);
        std::string_view after = auth.substr(rb + 1);
        if (startsWith(after, ":")) u.port = std::atoi(std::string(after.substr(1)).c_str());
    } else {
        size_t pc = auth.rfind(':');
        if (pc != std::string_view::npos) {
            hostPart = auth.substr(0, pc);
            u.port = std::atoi(std::string(auth.substr(pc + 1)).c_str());
        }
    }
    u.host = toLower(hostPart);
    while (!u.host.empty() && u.host.back() == '.') u.host.pop_back();
    size_t hash = tail.find('#');
    if (hash != std::string_view::npos) tail = tail.substr(0, hash);
    if (tail.empty() || tail[0] != '/') u.path = "/" + std::string(tail);
    else u.path = std::string(tail);
    u.ok = !u.host.empty();
    return u;
}

std::string hostOf(std::string_view url) {
    if (url.find("://") == std::string_view::npos) {
        // już sam host?
        std::string h = toLower(trim(url));
        size_t p = h.find_first_of(":/");
        if (p != std::string::npos) h.resize(p);
        return h;
    }
    return parseUrl(url).host;
}

static std::string removeDotSegments(const std::string& path) {
    std::vector<std::string> segs;
    size_t i = 0;
    bool trailing = false;
    while (i <= path.size()) {
        size_t j = path.find('/', i);
        if (j == std::string::npos) j = path.size();
        std::string seg = path.substr(i, j - i);
        trailing = false;
        if (seg == "..") {
            if (!segs.empty()) segs.pop_back();
            trailing = true;
        } else if (seg == ".") {
            trailing = true;
        } else if (!(seg.empty() && i == 0)) {
            segs.push_back(seg);
        }
        i = j + 1;
    }
    std::string out;
    for (auto& s : segs) out += "/" + s;
    if (trailing || out.empty()) out += "/";
    return out;
}

std::string resolveRelative(const std::string& base, const std::string& relIn) {
    std::string rel(trim(relIn));
    if (rel.empty()) return base;
    // ma schemat?
    size_t colon = rel.find(':');
    size_t slash = rel.find_first_of("/?#");
    if (colon != std::string::npos && (slash == std::string::npos || colon < slash)) return rel;
    UrlParts b = parseUrl(base);
    if (!b.ok) return rel;
    std::string authority = b.scheme + "://" + (b.host.find(':') != std::string::npos ? "[" + b.host + "]" : b.host);
    if (b.port) authority += ":" + std::to_string(b.port);
    if (startsWith(rel, "//")) return b.scheme + ":" + rel;
    if (rel[0] == '/') {
        size_t q = rel.find_first_of("?#");
        std::string p = rel.substr(0, q), suffix = q == std::string::npos ? "" : rel.substr(q);
        return authority + removeDotSegments(p) + suffix;
    }
    std::string bpath = b.path;
    size_t q = bpath.find('?');
    std::string bpathNoQ = bpath.substr(0, q);
    if (rel[0] == '?') return authority + bpathNoQ + rel;
    if (rel[0] == '#') return authority + bpath + rel;
    size_t ls = bpathNoQ.rfind('/');
    std::string dir = ls == std::string::npos ? "/" : bpathNoQ.substr(0, ls + 1);
    size_t rq = rel.find_first_of("?#");
    std::string rp = rel.substr(0, rq), suffix = rq == std::string::npos ? "" : rel.substr(rq);
    return authority + removeDotSegments(dir + rp) + suffix;
}

bool isIpAddress(std::string_view host) {
    if (host.find(':') != std::string_view::npos) return true;  // IPv6
    if (host.empty()) return false;
    int dots = 0;
    for (char c : host) {
        if (c == '.') ++dots;
        else if (c < '0' || c > '9') return false;
    }
    return dots == 3;
}

// Popularne sufiksy dwupoziomowe (przybliżenie listy PSL wystarczające dla PL/UK/AU itd.).
static const char* const kTwoLevel[] = {
    "com.pl", "net.pl", "org.pl", "gov.pl", "edu.pl", "info.pl", "biz.pl", "waw.pl", "krakow.pl", "wroclaw.pl",
    "poznan.pl", "gda.pl", "gdansk.pl", "lodz.pl", "szczecin.pl", "katowice.pl", "lublin.pl", "bialystok.pl",
    "slask.pl", "pomorze.pl", "mazowsze.pl", "malopolska.pl", "wielun.pl", "media.pl", "mil.pl", "nom.pl",
    "shop.pl", "sklep.pl", "priv.pl", "warszawa.pl", "olsztyn.pl", "torun.pl", "bydgoszcz.pl", "rzeszow.pl",
    "co.uk", "org.uk", "gov.uk", "ac.uk", "me.uk", "ltd.uk", "plc.uk", "net.uk", "nhs.uk", "sch.uk",
    "com.au", "net.au", "org.au", "edu.au", "gov.au", "co.nz", "org.nz", "net.nz", "govt.nz",
    "co.jp", "ne.jp", "or.jp", "ac.jp", "go.jp", "co.kr", "or.kr", "com.br", "net.br", "org.br", "gov.br",
    "com.cn", "net.cn", "org.cn", "gov.cn", "com.tw", "com.hk", "com.sg", "com.my", "co.in", "net.in", "org.in",
    "gov.in", "co.za", "org.za", "com.mx", "com.ar", "com.tr", "gov.tr", "com.ua", "net.ua", "org.ua", "co.il",
    "com.ru", "net.ru", "org.ru", "co.id", "or.id", "com.vn", "com.ph", "co.th", "in.th", "com.eg", "com.sa",
    "github.io", "gitlab.io", "blogspot.com", "herokuapp.com", "netlify.app", "vercel.app", "pages.dev",
    "workers.dev", "web.app", "firebaseapp.com", "appspot.com", "azurewebsites.net", "cloudfront.net",
    "wordpress.com", "blogspot.co.uk", "s3.amazonaws.com", "co.at", "or.at", "com.es", "com.pt", "com.gr",
    "co.hu", "com.ro", "com.hr", "co.rs", "com.cy", "eu.org", "us.com", "uk.com", "de.com", "pl.ua",
};

static bool inTwoLevel(std::string_view d) {
    // Mała liczba wpisów — liniowe porównanie jest szybkie, ale używamy prostego hasha w pamięci.
    for (const char* s : kTwoLevel)
        if (d == s) return true;
    return false;
}

bool isPublicSuffix(std::string_view d) {
    if (d.empty()) return true;
    if (d.find('.') == std::string_view::npos) return true;
    return inTwoLevel(d);
}

std::string baseDomain(std::string_view hostIn) {
    std::string host = toLower(trim(hostIn));
    while (!host.empty() && host.back() == '.') host.pop_back();
    if (host.empty() || isIpAddress(host)) return host;
    // ostatnie trzy etykiety
    size_t p1 = host.rfind('.');
    if (p1 == std::string::npos) return host;
    size_t p2 = p1 == 0 ? std::string::npos : host.rfind('.', p1 - 1);
    if (p2 == std::string::npos) return host;  // już dwie etykiety
    std::string_view last2(host.data() + p2 + 1, host.size() - p2 - 1);
    if (inTwoLevel(last2)) {
        size_t p3 = p2 == 0 ? std::string::npos : host.rfind('.', p2 - 1);
        if (p3 == std::string::npos) return host;
        return host.substr(p3 + 1);
    }
    return std::string(last2);
}

bool domainMatch(std::string_view host, std::string_view domain) {
    if (domain.empty()) return false;
    if (host.size() == domain.size()) return host == domain;
    if (host.size() < domain.size()) return false;
    return endsWith(host, domain) && host[host.size() - domain.size() - 1] == '.';
}

int64_t daysFromCivil(int64_t y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

static int monthFromName(std::string_view t) {
    static const char* names[] = {"jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"};
    if (t.size() < 3) return 0;
    char b[3] = {lowerChar(t[0]), lowerChar(t[1]), lowerChar(t[2])};
    for (int i = 0; i < 12; ++i)
        if (std::memcmp(b, names[i], 3) == 0) return i + 1;
    return 0;
}

static bool readInt(std::string_view s, size_t& i, int maxDigits, int& out) {
    size_t st = i;
    int v = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9' && int(i - st) < maxDigits) v = v * 10 + (s[i++] - '0');
    if (i == st) return false;
    out = v;
    return true;
}

static int64_t parseIso8601(std::string_view s) {
    size_t i = 0;
    int y, mo = 1, d = 1, h = 0, mi = 0, se = 0;
    if (!readInt(s, i, 4, y) || i != 4) return -1;
    if (i < s.size() && s[i] == '-') ++i;
    if (!readInt(s, i, 2, mo)) return -1;
    if (i < s.size() && s[i] == '-') ++i;
    if (!readInt(s, i, 2, d)) return -1;
    int64_t offset = 0;
    if (i < s.size() && (s[i] == 'T' || s[i] == 't' || s[i] == ' ')) {
        ++i;
        if (!readInt(s, i, 2, h)) return -1;
        if (i < s.size() && s[i] == ':') ++i;
        readInt(s, i, 2, mi);
        if (i < s.size() && s[i] == ':') {
            ++i;
            readInt(s, i, 2, se);
        }
        if (i < s.size() && (s[i] == '.' || s[i] == ',')) {
            ++i;
            while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
        }
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
            int sign = s[i] == '-' ? -1 : 1;
            ++i;
            int oh = 0, om = 0;
            readInt(s, i, 2, oh);
            if (i < s.size() && s[i] == ':') ++i;
            readInt(s, i, 2, om);
            offset = sign * (oh * 3600 + om * 60);
        }
    }
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 24 || mi > 59 || se > 60) return -1;
    return daysFromCivil(y, mo, d) * 86400 + h * 3600 + mi * 60 + se - offset;
}

int64_t parseDate(std::string_view sIn) {
    std::string_view s = trim(sIn);
    if (s.size() >= 10 && s[4] == '-' && s[0] >= '0' && s[0] <= '9') return parseIso8601(s);
    // Ogólny algorytm (jak RFC 6265 5.1.1) + strefa czasowa.
    int year = -1, month = 0, day = -1, h = -1, mi = 0, se = 0;
    int64_t offset = 0;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && !(isAlnum((unsigned char)s[i]) || s[i] == ':' || s[i] == '+' || s[i] == '-')) ++i;
        size_t st = i;
        if (i < s.size() && (s[i] == '+' || s[i] == '-') && st > 0) {
            // strefa liczbowa +0200 / -05:00
            int sign = s[i] == '-' ? -1 : 1;
            ++i;
            size_t ds = i;
            int v = 0, n = 0;
            while (i < s.size() && ((s[i] >= '0' && s[i] <= '9') || s[i] == ':')) {
                if (s[i] != ':') {
                    v = v * 10 + (s[i] - '0');
                    ++n;
                }
                ++i;
            }
            if (n == 4 && h >= 0) offset = sign * ((v / 100) * 3600 + (v % 100) * 60);
            else if (n == 2 && h >= 0) offset = sign * v * 3600;
            else if (i == ds) continue;
            continue;
        }
        while (i < s.size() && (isAlnum((unsigned char)s[i]) || s[i] == ':')) ++i;
        std::string_view tok = s.substr(st, i - st);
        if (tok.empty()) {
            if (i < s.size()) ++i;
            continue;
        }
        if (h < 0 && tok.find(':') != std::string_view::npos) {
            size_t k = 0;
            int a = 0, b = 0, c = 0;
            if (readInt(tok, k, 2, a) && k < tok.size() && tok[k] == ':') {
                ++k;
                readInt(tok, k, 2, b);
                if (k < tok.size() && tok[k] == ':') {
                    ++k;
                    readInt(tok, k, 2, c);
                }
                h = a, mi = b, se = c;
                continue;
            }
        }
        if (tok[0] >= '0' && tok[0] <= '9') {
            size_t k = 0;
            int v = 0;
            readInt(tok, k, 4, v);
            size_t nd = k;
            if (day < 0 && nd <= 2) {
                day = v;
            } else if (year < 0 && (nd == 2 || nd == 4)) {
                year = v;
                if (nd == 2) year += v < 70 ? 2000 : 1900;
            }
            // "02-Jan-2024" (format ciasteczek z myślnikami)
            if (k < tok.size()) continue;
            continue;
        }
        if (!month) {
            int m = monthFromName(tok);
            if (m) {
                month = m;
                continue;
            }
        }
        // strefy tekstowe
        if (h >= 0) {
            std::string t = toLower(tok);
            if (t == "gmt" || t == "utc" || t == "ut" || t == "z") offset = 0;
            else if (t == "cet") offset = 3600;
            else if (t == "cest") offset = 7200;
            else if (t == "est") offset = -5 * 3600;
            else if (t == "edt") offset = -4 * 3600;
            else if (t == "cst") offset = -6 * 3600;
            else if (t == "cdt") offset = -5 * 3600;
            else if (t == "mst") offset = -7 * 3600;
            else if (t == "mdt") offset = -6 * 3600;
            else if (t == "pst") offset = -8 * 3600;
            else if (t == "pdt") offset = -7 * 3600;
        }
    }
    if (year < 0 || !month || day < 1 || day > 31) return -1;
    if (h < 0) h = 0;
    if (h > 23 || mi > 59 || se > 60) return -1;
    return daysFromCivil(year, month, day) * 86400 + h * 3600 + mi * 60 + se - offset;
}

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
    if (cp < 0x80) {
        out += char(cp);
    } else if (cp < 0x800) {
        out += char(0xC0 | (cp >> 6));
        out += char(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += char(0xE0 | (cp >> 12));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    } else {
        out += char(0xF0 | (cp >> 18));
        out += char(0x80 | ((cp >> 12) & 0x3F));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    }
}

}  // namespace netutil
}  // namespace gm
