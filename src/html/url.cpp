// CZO Engine — adresy URL: parsowanie, rozwiązywanie względnych (RFC 3986 / WHATWG w uproszczeniu),
// kodowanie procentowe, domena bazowa (przybliżenie Public Suffix List).
#include "gm/html.h"
#include "html_internal.h"

#include <cstring>
#include <string_view>
#include <unordered_set>

namespace gm {

using namespace detail;

namespace {

bool isSpecialScheme(const std::string& s) {
    return s == "http" || s == "https" || s == "czo" || s == "file" || s == "ftp" || s == "ws" || s == "wss";
}

int defaultPort(const std::string& scheme) {
    if (scheme == "http" || scheme == "ws") return 80;
    if (scheme == "https" || scheme == "wss") return 443;
    if (scheme == "ftp") return 21;
    return -1;
}

/// Usuwa z adresu spacje/sterujące na końcach oraz tab/CR/LF ze środka (jak WHATWG).
std::string cleanInput(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && (unsigned char)s[b] <= 0x20) b++;
    while (e > b && (unsigned char)s[e - 1] <= 0x20) e--;
    std::string out;
    out.reserve(e - b);
    for (size_t i = b; i < e; i++) {
        char c = s[i];
        if (c == '\t' || c == '\n' || c == '\r') continue;
        out.push_back(c);
    }
    return out;
}

/// Długość schematu (bez ':') gdy s zaczyna się od "scheme:", inaczej 0.
size_t schemeLength(std::string_view s) {
    if (s.empty() || !isAsciiAlpha(s[0])) return 0;
    for (size_t i = 1; i < s.size(); i++) {
        char c = s[i];
        if (c == ':') return i;
        if (!(isAsciiAlnum(c) || c == '+' || c == '-' || c == '.')) return 0;
    }
    return 0;
}

const char kHex[] = "0123456789ABCDEF";

/// Koduje procentowo znaki niedozwolone w ścieżce/query (spacje, sterujące, nie-ASCII, " < > `).
void appendPercentEncoded(std::string& out, std::string_view s, bool isQuery) {
    for (char ch : s) {
        unsigned char c = (unsigned char)ch;
        bool enc = c <= 0x20 || c >= 0x7F || c == '"' || c == '<' || c == '>' || (!isQuery && c == '`');
        if (enc) {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 15]);
        } else {
            out.push_back(ch);
        }
    }
}

/// Usuwa segmenty "." i ".." (RFC 3986 5.2.4) — ścieżka zaczyna się od "/".
std::string removeDotSegments(const std::string& path) {
    if (path.find('.') == std::string::npos) return path;
    std::vector<std::string_view> segs;
    std::string_view p(path);
    size_t i = 0;
    if (!p.empty() && p[0] == '/') i = 1;
    bool trailingSlash = false;
    while (i <= p.size()) {
        size_t j = p.find('/', i);
        if (j == std::string_view::npos) j = p.size();
        std::string_view seg = p.substr(i, j - i);
        bool last = (j == p.size());
        if (seg == "." || iequals(seg, "%2e")) {
            trailingSlash = last;
        } else if (seg == ".." || iequals(seg, ".%2e") || iequals(seg, "%2e.") || iequals(seg, "%2e%2e")) {
            if (!segs.empty()) segs.pop_back();
            trailingSlash = last;
        } else {
            segs.push_back(seg);
            trailingSlash = false;
        }
        i = j + 1;
    }
    std::string out;
    out.reserve(path.size());
    for (auto& s : segs) {
        out.push_back('/');
        out.append(s.data(), s.size());
    }
    if (trailingSlash || out.empty()) out.push_back('/');
    return out;
}

/// Dzieli "ścieżka?query#fragment" na części.
void splitPathQueryFragment(std::string_view rest, std::string& path, std::string& query, std::string& fragment,
                            bool& hasQuery, bool& hasFragment) {
    hasQuery = hasFragment = false;
    size_t h = rest.find('#');
    if (h != std::string_view::npos) {
        fragment.assign(rest.substr(h + 1));
        hasFragment = true;
        rest = rest.substr(0, h);
    }
    size_t q = rest.find('?');
    if (q != std::string_view::npos) {
        query.clear();
        appendPercentEncoded(query, rest.substr(q + 1), true);
        hasQuery = true;
        rest = rest.substr(0, q);
    }
    path.clear();
    appendPercentEncoded(path, rest, false);
}

}  // namespace

// ---------------------------------------------------------------- Url::parse

bool Url::parse(const std::string& input, Url& out) {
    std::string s = cleanInput(input);
    size_t sl = schemeLength(s);
    if (sl == 0) return false;
    Url u;
    u.scheme = toLower(s.substr(0, sl));
    std::string_view rest(s);
    rest = rest.substr(sl + 1);

    bool special = isSpecialScheme(u.scheme);
    bool hasAuthority = false;
    if (special) {
        // http:\\host, http:/host i http:host traktujemy jak http://host (WHATWG), poza file:
        size_t k = 0;
        while (k < rest.size() && (rest[k] == '/' || rest[k] == '\\')) k++;
        if (u.scheme == "file") {
            // file:///C:/x -> host "", ścieżka "/C:/x"; file://host/x -> host "host"
            if (k >= 2) {
                rest = rest.substr(2);
                hasAuthority = true;
            } else {
                rest = rest.substr(k);
                hasAuthority = false;
            }
        } else {
            rest = rest.substr(k);
            hasAuthority = true;
        }
    } else if (rest.size() >= 2 && rest[0] == '/' && rest[1] == '/') {
        rest = rest.substr(2);
        hasAuthority = true;
    }

    if (hasAuthority) {
        size_t end = 0;
        while (end < rest.size()) {
            char c = rest[end];
            if (c == '/' || c == '?' || c == '#' || (special && c == '\\')) break;
            end++;
        }
        std::string_view auth = rest.substr(0, end);
        rest = rest.substr(end);
        size_t at = auth.rfind('@');
        if (at != std::string_view::npos) auth = auth.substr(at + 1);  // userinfo pomijamy
        std::string_view hostPart = auth;
        if (!auth.empty() && auth[0] == '[') {
            size_t rb = auth.find(']');
            if (rb == std::string_view::npos) return false;
            hostPart = auth.substr(0, rb + 1);
            std::string_view after = auth.substr(rb + 1);
            if (!after.empty() && after[0] == ':') {
                std::string_view ps = after.substr(1);
                if (!ps.empty()) {
                    long v = 0;
                    for (char c : ps) {
                        if (!isAsciiDigit(c)) return false;
                        v = v * 10 + (c - '0');
                        if (v > 65535) return false;
                    }
                    u.port = (int)v;
                }
            }
        } else {
            size_t colon = auth.rfind(':');
            if (colon != std::string_view::npos) {
                hostPart = auth.substr(0, colon);
                std::string_view ps = auth.substr(colon + 1);
                if (!ps.empty()) {
                    long v = 0;
                    for (char c : ps) {
                        if (!isAsciiDigit(c)) return false;
                        v = v * 10 + (c - '0');
                        if (v > 65535) return false;
                    }
                    u.port = (int)v;
                }
            }
        }
        u.host.assign(hostPart);
        for (auto& c : u.host) c = lowerAscii(c);
        while (!u.host.empty() && u.host.back() == '.' && u.host.size() > 1) u.host.pop_back();
        for (char c : u.host)
            if (c == ' ' || c == '<' || c == '>' || c == '"' || c == '^' || c == '|') return false;
        if (special && u.scheme != "file" && u.host.empty()) return false;
        if (u.port == defaultPort(u.scheme)) u.port = -1;
    }

    bool hq, hf;
    if (u.scheme == "data" || u.scheme == "javascript") {
        // Cała reszta (bez fragmentu w przypadku data:) to "ścieżka".
        if (u.scheme == "data") {
            size_t h = rest.find('#');
            if (h != std::string_view::npos) {
                u.fragment.assign(rest.substr(h + 1));
                rest = rest.substr(0, h);
            }
        }
        u.path.assign(rest);
    } else {
        std::string p;
        if (special) {
            std::string tmp(rest);
            for (auto& c : tmp) {
                if (c == '#') break;
                if (c == '\\') c = '/';
            }
            splitPathQueryFragment(tmp, p, u.query, u.fragment, hq, hf);
        } else {
            splitPathQueryFragment(rest, p, u.query, u.fragment, hq, hf);
        }
        if (hasAuthority || special) {
            if (p.empty() || p[0] != '/') p.insert(p.begin(), '/');
            u.path = removeDotSegments(p);
        } else {
            u.path = p;  // mailto:, about: itd. — ścieżka nieprzezroczysta
        }
    }
    out = std::move(u);
    return true;
}

std::string Url::toString(bool withFragment) const {
    std::string out;
    out.reserve(scheme.size() + host.size() + path.size() + query.size() + fragment.size() + 16);
    out += scheme;
    out += ':';
    bool hier = isSpecialScheme(scheme) || !host.empty();
    if (hier) {
        out += "//";
        out += host;
        if (port >= 0 && port != defaultPort(scheme)) {
            out += ':';
            out += std::to_string(port);
        }
        if (path.empty() || path[0] != '/') out += '/';
    }
    out += path;
    if (!query.empty()) {
        out += '?';
        out += query;
    }
    if (withFragment && !fragment.empty()) {
        out += '#';
        out += fragment;
    }
    return out;
}

std::string Url::origin() const {
    if (host.empty()) return "null";
    std::string out = scheme + "://" + host;
    if (port >= 0 && port != defaultPort(scheme)) out += ":" + std::to_string(port);
    return out;
}

// ---------------------------------------------------------------- resolveUrl

std::string resolveUrl(const std::string& baseIn, const std::string& relativeIn) {
    std::string rel = cleanInput(relativeIn);
    size_t sl = schemeLength(rel);
    Url base;
    bool baseOk = Url::parse(baseIn, base);

    if (sl > 0) {
        std::string scheme = toLower(rel.substr(0, sl));
        if (scheme == "javascript" || scheme == "vbscript") return "";
        // "http:foo" przy bazie http — WHATWG traktuje jak względny
        bool relativeSpecial = baseOk && scheme == base.scheme && isSpecialScheme(scheme) && scheme != "file" &&
                               (rel.size() <= sl + 1 || (rel[sl + 1] != '/' && rel[sl + 1] != '\\'));
        if (!relativeSpecial) {
            Url u;
            if (!Url::parse(rel, u)) return "";
            return u.toString();
        }
        rel = rel.substr(sl + 1);
    }
    if (!baseOk) return "";

    bool special = isSpecialScheme(base.scheme);
    bool hierBase = special || !base.host.empty() || (!base.path.empty() && base.path[0] == '/');
    if (special) {
        for (auto& c : rel) {
            if (c == '?' || c == '#') break;
            if (c == '\\') c = '/';
        }
    }

    if (rel.empty()) return base.toString(false);
    if (rel[0] == '#') {
        Url u = base;
        u.fragment = rel.substr(1);
        return u.toString();
    }
    if (!hierBase) return "";  // data:, mailto:, about: nie mogą być bazą dla ścieżek względnych

    if (rel.size() >= 2 && rel[0] == '/' && rel[1] == '/') {
        Url u;
        if (!Url::parse(base.scheme + ":" + rel, u)) return "";
        return u.toString();
    }

    Url u = base;
    u.fragment.clear();
    std::string path, query, fragment;
    bool hq = false, hf = false;
    splitPathQueryFragment(rel, path, query, fragment, hq, hf);
    if (path.empty()) {
        // tylko ?query (i ewentualnie #fragment)
        if (hq) u.query = query;
    } else if (path[0] == '/') {
        u.path = removeDotSegments(path);
        u.query = hq ? query : std::string();
    } else {
        std::string merged;
        size_t slash = base.path.rfind('/');
        if (slash == std::string::npos) merged = "/";
        else merged = base.path.substr(0, slash + 1);
        merged += path;
        u.path = removeDotSegments(merged);
        u.query = hq ? query : std::string();
    }
    if (hf) u.fragment = fragment;
    return u.toString();
}

// ---------------------------------------------------------------- kodowanie procentowe

std::string urlEncode(const std::string& s, bool spaceAsPlus) {
    std::string out;
    out.reserve(s.size() + s.size() / 4);
    for (char ch : s) {
        unsigned char c = (unsigned char)ch;
        if (isAsciiAlnum(ch) || c == '*' || c == '-' || c == '.' || c == '_' || (!spaceAsPlus && c == '~')) {
            out.push_back(ch);
        } else if (c == ' ' && spaceAsPlus) {
            out.push_back('+');
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 15]);
        }
    }
    return out;
}

static int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string urlDecode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (c == '+') {
            out.push_back(' ');
        } else if (c == '%' && i + 2 < s.size() && hexVal(s[i + 1]) >= 0 && hexVal(s[i + 2]) >= 0) {
            out.push_back((char)(hexVal(s[i + 1]) * 16 + hexVal(s[i + 2])));
            i += 2;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

// ---------------------------------------------------------------- baseDomain

static const std::unordered_set<std::string_view>& publicSuffixes() {
    static const std::unordered_set<std::string_view> set = {
        // Polska — funkcjonalne
        "com.pl", "net.pl", "org.pl", "gov.pl", "edu.pl", "info.pl", "biz.pl", "mil.pl", "priv.pl", "tm.pl",
        "media.pl", "shop.pl", "sklep.pl", "pc.pl", "mail.pl", "nom.pl", "ngo.pl", "art.pl", "agro.pl", "atm.pl",
        "auto.pl", "gsm.pl", "med.pl", "rel.pl", "sos.pl", "targi.pl", "travel.pl", "turystyka.pl", "tourism.pl",
        "realestate.pl", "gmina.pl", "powiat.pl", "miasta.pl", "aid.pl", "beskidy.pl", "sex.pl", "erotyka.pl",
        "lapy.pl", "nieruchomosci.pl", "olawa.pl", "pila.pl", "sejny.pl", "so.gov.pl", "home.pl",
        // Polska — regionalne
        "waw.pl", "warszawa.pl", "krakow.pl", "wroclaw.pl", "wroc.pl", "poznan.pl", "gda.pl", "gdansk.pl",
        "gdynia.pl", "sopot.pl", "lodz.pl", "szczecin.pl", "katowice.pl", "lublin.pl", "bialystok.pl", "torun.pl",
        "olsztyn.pl", "rzeszow.pl", "kielce.pl", "opole.pl", "zgora.pl", "gorzow.pl", "bydgoszcz.pl", "czest.pl",
        "gliwice.pl", "bielsko.pl", "elk.pl", "slupsk.pl", "radom.pl", "nysa.pl", "warmia.pl", "mazury.pl",
        "pomorze.pl", "pomorskie.pl", "slask.pl", "malopolska.pl", "wielkopolska.pl", "podhale.pl", "mazowsze.pl",
        "zachpomor.pl", "kaszuby.pl", "kutno.pl", "legnica.pl", "lomza.pl", "lowicz.pl", "mielec.pl",
        "pisz.pl", "plock.pl", "przemysl.pl", "pulawy.pl", "skoczow.pl", "starachowice.pl", "suwalki.pl",
        "tarnobrzeg.pl", "tychy.pl", "ustka.pl", "walbrzych.pl", "wloclawek.pl", "zakopane.pl", "zarow.pl",
        "zagan.pl", "konin.pl", "jgora.pl", "karpacz.pl", "kalisz.pl", "glogow.pl", "gniezno.pl", "augustow.pl",
        "babia-gora.pl", "bedzin.pl", "bieszczady.pl", "bilgoraj.pl", "boleslawiec.pl", "brodnica.pl",
        "dlugoleka.pl", "ilawa.pl", "jaworzno.pl", "jelenia-gora.pl", "kepno.pl", "klodzko.pl", "kolobrzeg.pl",
        "koszalin.pl", "krasnik.pl", "leczna.pl", "lubartow.pl", "lubin.pl", "mragowo.pl", "naklo.pl",
        "nowaruda.pl", "ostroda.pl", "ostroleka.pl", "ostrowiec.pl", "ostrowwlkp.pl", "pruszkow.pl",
        "rybnik.pl", "sanok.pl", "sieradz.pl", "sklep.pl", "sosnowiec.pl", "stalowa-wola.pl", "swidnica.pl",
        "szczytno.pl", "tgory.pl", "turek.pl", "wegrow.pl", "wodzislaw.pl", "zgorzelec.pl", "limanowa.pl",
        // Wielka Brytania
        "co.uk", "org.uk", "ac.uk", "gov.uk", "me.uk", "ltd.uk", "plc.uk", "net.uk", "sch.uk", "nhs.uk",
        "police.uk", "mod.uk",
        // Australia / Nowa Zelandia
        "com.au", "net.au", "org.au", "edu.au", "gov.au", "asn.au", "id.au", "co.nz", "net.nz", "org.nz",
        "govt.nz", "ac.nz",
        // Azja
        "co.jp", "ne.jp", "or.jp", "ac.jp", "go.jp", "ad.jp", "com.cn", "net.cn", "org.cn", "gov.cn", "edu.cn",
        "com.hk", "com.tw", "com.sg", "com.my", "co.in", "net.in", "org.in", "gov.in", "co.id", "co.il",
        "co.kr", "or.kr", "co.th", "com.vn", "com.ph", "com.pk",
        // Ameryki, Afryka, inne
        "com.br", "net.br", "org.br", "gov.br", "com.ar", "com.mx", "org.mx", "gob.mx", "com.co", "co.za",
        "org.za", "gov.za", "com.tr", "gov.tr", "com.ua", "kiev.ua", "org.ua", "com.ru", "msk.ru", "spb.ru",
        "com.eg", "com.sa", "co.ke", "com.ng", "com.pe", "com.ve", "com.uy", "com.ec", "com.gr", "co.at",
        "or.at", "gv.at", "com.es", "org.es", "com.pt", "co.hu", "com.cy", "com.mt",
        // Hostingi (prywatna część PSL)
        "github.io", "gitlab.io", "blogspot.com", "herokuapp.com", "appspot.com", "netlify.app", "vercel.app",
        "pages.dev", "workers.dev", "azurewebsites.net", "cloudfront.net", "firebaseapp.com", "web.app",
        "wordpress.com", "tumblr.com", "eu.org", "neocities.org", "glitch.me", "onrender.com", "fly.dev",
        "repl.co", "readthedocs.io", "wixsite.com", "weebly.com", "blogspot.pl", "sites.google.com",
        "s3.amazonaws.com", "translate.goog",
    };
    return set;
}

std::string baseDomain(const std::string& hostIn) {
    std::string host = toLower(trim(hostIn));
    while (!host.empty() && host.back() == '.') host.pop_back();
    if (host.empty()) return host;
    if (host.find(':') != std::string::npos || host[0] == '[') return host;  // IPv6
    bool allDigits = true;
    for (char c : host)
        if (!(isAsciiDigit(c) || c == '.')) { allDigits = false; break; }
    if (allDigits) return host;  // IPv4

    // pozycje kropek od końca
    std::vector<size_t> dots;
    for (size_t i = host.size(); i-- > 0;)
        if (host[i] == '.') dots.push_back(i);
    if (dots.empty()) return host;
    const auto& ps = publicSuffixes();
    std::string_view h(host);
    // Najdłuższy pasujący sufiks (do 3 etykiet), potem jedna etykieta więcej.
    size_t suffixLabels = 1;
    for (size_t n = 3; n >= 2; n--) {
        if (dots.size() >= n - 1) {
            std::string_view suf = (dots.size() >= n) ? h.substr(dots[n - 1] + 1) : h;
            if (ps.count(suf)) { suffixLabels = n; break; }
        }
    }
    // registrable = suffixLabels + 1 etykiet
    if (dots.size() < suffixLabels) return host;  // host sam jest sufiksem
    if (dots.size() > suffixLabels) return host.substr(dots[suffixLabels] + 1);
    return host;
}

}  // namespace gm
