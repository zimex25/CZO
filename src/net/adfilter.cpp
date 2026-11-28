// CZO Engine — filtr reklam (podzbiór składni Adblock Plus / uBlock Origin + pliki hosts) i lista zagrożeń.
//
// Reguły sieciowe są indeksowane:
//  * ||domena/... z dosłowną domeną -> tablica haszująca domen; zapytanie przechodzi po sufiksach hosta,
//  * pozostałe -> token (najdłuższy fragment alfanumeryczny >= 3 znaki, ograniczony separatorami),
//    URL dzielony na tokeny i sprawdzane są tylko łańcuchy reguł dla jego tokenów,
//  * reguły bez tokenu -> krótka lista ogólna.
// Wzorce i domeny trzymane są w jednym buforze (arena), reguła to ~24 bajty.
#include <algorithm>
#include <cstring>
#include <string_view>

#include "gm/net.h"
#include "net_util.h"

namespace gm {
using namespace netutil;

namespace {

enum : uint8_t {
    T_DOCUMENT = 1 << 0,
    T_STYLESHEET = 1 << 1,
    T_IMAGE = 1 << 2,
    T_FONT = 1 << 3,
    T_SCRIPT = 1 << 4,
    T_OTHER = 1 << 5,
    T_ALL = 0x3F,
    T_DEFAULT = T_ALL & ~T_DOCUMENT,
};

enum : uint8_t {
    F_HOSTANCHOR = 1 << 0,  // ||
    F_START = 1 << 1,       // |...
    F_END = 1 << 2,         // ...|
    F_THIRD = 1 << 3,       // $third-party
    F_FIRST = 1 << 4,       // $~third-party
    F_HOSTINDEX = 1 << 5,   // wzorzec = reszta po domenie (klucz w hostKey)
};

inline uint8_t typeBit(ResourceType t) {
    switch (t) {
        case ResourceType::Document: return T_DOCUMENT;
        case ResourceType::Stylesheet: return T_STYLESHEET;
        case ResourceType::Image: return T_IMAGE;
        case ResourceType::Font: return T_FONT;
        case ResourceType::Script: return T_SCRIPT;
        default: return T_OTHER;
    }
}

inline bool isSeparatorChar(unsigned char c) {
    // '^' w ABP: wszystko poza literą, cyfrą i _ - . %
    return !(isAlnum(c) || c == '_' || c == '-' || c == '.' || c == '%');
}

inline uint32_t fnv(const char* s, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; ++i) h = (h ^ (unsigned char)s[i]) * 16777619u;
    return h;
}

struct DomOpt {
    uint32_t off;
    uint16_t len;
    uint8_t neg;
};

// Dopasowanie segmentu (bez '*') na pozycji pos. '^' na końcu ostatniego segmentu może dopasować koniec URL.
inline bool segAt(std::string_view seg, std::string_view url, size_t pos, bool lastSeg) {
    size_t n = seg.size();
    for (size_t i = 0; i < n; ++i) {
        char c = seg[i];
        size_t k = pos + i;
        if (k >= url.size()) return c == '^' && i == n - 1 && lastSeg;
        if (c == '^') {
            if (!isSeparatorChar((unsigned char)url[k])) return false;
        } else if (c != url[k]) {
            return false;
        }
    }
    return true;
}

// Wzorzec z '*' i '^'. Zachłanne dopasowanie segmentów od lewej jest poprawne dla takich wzorców.
bool globMatch(std::string_view pat, std::string_view url, size_t from, bool anchorStart, bool anchorEnd) {
    size_t pos = from;
    bool first = true;
    size_t i = 0;
    if (pat.empty()) return !anchorEnd || from == url.size() || anchorStart == false;
    while (i <= pat.size()) {
        size_t star = pat.find('*', i);
        bool lastSeg = star == std::string_view::npos;
        std::string_view seg = pat.substr(i, lastSeg ? std::string_view::npos : star - i);
        bool anchored = anchorStart && first;
        first = false;
        if (seg.empty()) {
            if (lastSeg) return true;
            i = star + 1;
            continue;
        }
        if (lastSeg && anchorEnd) {
            if (seg.size() > url.size()) return false;
            size_t p = url.size() - seg.size();
            if (p < pos || (anchored && p != pos)) return false;
            return segAt(seg, url, p, true);
        }
        if (anchored) {
            if (!segAt(seg, url, pos, lastSeg)) return false;
            pos += seg.size();
        } else {
            size_t limit = url.size() + ((lastSeg && seg.back() == '^') ? 1 : 0);
            if (seg.size() > limit) return false;
            size_t maxP = limit - seg.size();
            bool found = false;
            char c0 = seg[0];
            size_t p = pos;
            while (p <= maxP) {
                if (c0 != '^') {
                    size_t f = url.find(c0, p);
                    if (f == std::string_view::npos || f > maxP) break;
                    p = f;
                }
                if (segAt(seg, url, p, lastSeg)) {
                    found = true;
                    break;
                }
                ++p;
            }
            if (!found) return false;
            pos = p + seg.size();
        }
        if (lastSeg) return true;
        i = star + 1;
    }
    return true;
}

bool isCommonToken(std::string_view t) {
    return t == "http" || t == "https" || t == "www" || t == "com" || t == "net" || t == "org" || t == "html" ||
           t == "php" || t == "js";
}

const uint32_t kNone = 0xFFFFFFFFu;

struct MatchCtx {
    std::string_view url;      // małe litery, bez fragmentu
    size_t hostStart = 0, hostEnd = 0;
    std::string_view host;
    std::string pageHost;
    uint8_t typeBit = 0;
    int third = -1;            // leniwie
    std::vector<uint32_t> tokens;

    bool isThird() {
        if (third < 0) third = (!pageHost.empty() && baseDomain(host) != baseDomain(pageHost)) ? 1 : 0;
        return third == 1;
    }
};


}  // namespace

// ---------------------------------------------------------------- struktury
struct AdFilter::NetRule {
    uint32_t patOff = 0;
    uint32_t keyOff = 0;     // domena-klucz (F_HOSTINDEX)
    uint32_t domStart = 0;   // indeks w domOpts
    uint16_t patLen = 0;
    uint16_t keyLen = 0;
    uint16_t domCount = 0;
    uint8_t typeMask = T_DEFAULT;
    uint8_t flags = 0;
};

struct AdFilter::Impl {
    std::string arena;   // wzorce, domeny opcji, klucze
    std::vector<DomOpt> domOpts;

    struct RuleSet {
        std::vector<NetRule> rules;
        std::unordered_map<std::string_view, uint32_t> hostHead;
        std::unordered_map<uint32_t, uint32_t> tokenHead;
        std::vector<uint32_t> next;
        std::vector<uint32_t> generic;
        void clearIndex() {
            hostHead.clear();
            tokenHead.clear();
            next.clear();
            generic.clear();
        }
    };
    RuleSet block, important, allow;
    std::unordered_set<std::string_view> docAllowHosts;   // @@||domena^$document
    std::vector<std::pair<uint32_t, uint16_t>> docAllowKeys;
    bool finalized = false;

    // kosmetyka
    std::string cosArena;
    struct Sel {
        uint32_t off;
        uint32_t len;
    };
    std::vector<Sel> genericSel;                       // proste #id / .klasa (przed limitem)
    std::vector<Sel> genericExcept;                    // #@#sel bez domeny
    std::unordered_map<std::string, std::vector<Sel>> domainSel;
    std::unordered_map<std::string, std::vector<Sel>> domainExcept;
    std::vector<std::string_view> genericFinal;        // po filtracji i limicie
    std::string genericCss;                            // gotowy CSS dla genericFinal

    std::string_view str(uint32_t off, uint32_t len) const { return std::string_view(arena).substr(off, len); }
    std::string_view cos(const Sel& s) const { return std::string_view(cosArena).substr(s.off, s.len); }

    uint32_t put(std::string_view s) {
        uint32_t off = uint32_t(arena.size());
        arena.append(s.data(), s.size());
        return off;
    }

    bool addNetwork(std::string_view line);
    void addCosmetic(std::string_view domains, std::string_view sel, bool exception);
    void index(RuleSet& rs);
    void buildCosmetic();
    bool ruleMatches(const NetRule& r, MatchCtx& m) const;
    bool matchSet(const RuleSet& rs, MatchCtx& m) const;
};

// ---------------------------------------------------------------- parsowanie reguł sieciowych
namespace {

bool parseTypeOption(std::string_view name, uint8_t& bit, bool& ignoredType) {
    ignoredType = false;
    bit = 0;
    if (name == "script") bit = T_SCRIPT;
    else if (name == "image") bit = T_IMAGE;
    else if (name == "stylesheet" || name == "css") bit = T_STYLESHEET;
    else if (name == "font") bit = T_FONT;
    else if (name == "document" || name == "doc") bit = T_DOCUMENT;
    else if (name == "xmlhttprequest" || name == "xhr" || name == "subdocument" || name == "frame" ||
             name == "media" || name == "object" || name == "object-subrequest" || name == "ping" ||
             name == "beacon" || name == "websocket" || name == "webrtc" || name == "other")
        ignoredType = true;
    else
        return false;
    return true;
}

bool looksLikeHostname(std::string_view s) {
    if (s.size() < 4 || s.find('.') == std::string_view::npos) return false;
    if (!isAlnum((unsigned char)s.front()) || !isAlnum((unsigned char)s.back())) return false;
    for (char c : s)
        if (!(isAlnum((unsigned char)c) || c == '.' || c == '-' || c == '_')) return false;
    if (s.find("..") != std::string_view::npos) return false;
    std::string_view tld = s.substr(s.rfind('.') + 1);
    for (char c : tld)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) return false;
    static const char* ext[] = {"js", "css", "php", "html", "htm", "gif", "jpg", "jpeg", "png", "swf", "aspx", "asp",
                                "cgi", "json", "xml", "txt", "webp", "svg", "mp4", "ashx", "jsp", "pl"};
    for (const char* e : ext)
        if (iequals(tld, e)) return false;
    return true;
}

}  // namespace

bool AdFilter::Impl::addNetwork(std::string_view line) {
    bool exception = false;
    if (startsWith(line, "@@")) {
        exception = true;
        line.remove_prefix(2);
    }
    uint8_t typeMask = 0, negTypeMask = 0;
    bool anyType = false, onlyIgnoredTypes = false, important = false;
    uint8_t flags = 0;
    uint32_t domStart = uint32_t(domOpts.size());
    uint16_t domCount = 0;

    // opcje
    std::string_view pattern = line;
    size_t dollar = line.rfind('$');
    if (dollar != std::string_view::npos && dollar + 1 < line.size() &&
        !(line.size() > 1 && line[0] == '/' && line.find('/', dollar) != std::string_view::npos)) {
        std::string_view opts = line.substr(dollar + 1);
        pattern = line.substr(0, dollar);
        size_t p = 0;
        while (p <= opts.size()) {
            size_t c = opts.find(',', p);
            std::string_view opt = opts.substr(p, c == std::string_view::npos ? std::string_view::npos : c - p);
            p = c == std::string_view::npos ? opts.size() + 1 : c + 1;
            opt = trim(opt);
            if (opt.empty()) continue;
            std::string o = toLower(opt);
            bool neg = !o.empty() && o[0] == '~';
            std::string_view name(o);
            if (neg) name.remove_prefix(1);
            uint8_t bit;
            bool ignored;
            if (name == "third-party" || name == "3p") {
                flags |= neg ? F_FIRST : F_THIRD;
            } else if (name == "first-party" || name == "1p" || name == "strict1p") {
                flags |= neg ? F_THIRD : F_FIRST;
            } else if (name == "strict3p") {
                flags |= F_THIRD;
            } else if (name == "important") {
                important = true;
            } else if (name == "match-case") {
                // ignorujemy (porównujemy bez rozróżniania wielkości liter)
            } else if (name == "all") {
                typeMask |= T_ALL;
                anyType = true;
            } else if (startsWith(name, "domain=") || startsWith(name, "from=")) {
                std::string_view list = opt.substr(opt.find('=') + 1);
                size_t q = 0;
                while (q <= list.size()) {
                    size_t bar = list.find('|', q);
                    std::string_view d = list.substr(q, bar == std::string_view::npos ? std::string_view::npos : bar - q);
                    q = bar == std::string_view::npos ? list.size() + 1 : bar + 1;
                    d = trim(d);
                    bool dn = !d.empty() && d[0] == '~';
                    if (dn) d.remove_prefix(1);
                    if (d.empty() || d.size() > 255) continue;
                    if (d.find('/') != std::string_view::npos) return false;  // regex w domain= — pomijamy regułę
                    DomOpt dom;
                    dom.off = put(toLower(d));
                    dom.len = uint16_t(d.size());
                    dom.neg = dn;
                    domOpts.push_back(dom);
                    ++domCount;
                }
            } else if (parseTypeOption(name, bit, ignored)) {
                if (ignored) {
                    if (!neg) onlyIgnoredTypes = true;
                    continue;
                }
                if (neg) negTypeMask |= bit;
                else {
                    typeMask |= bit;
                    anyType = true;
                }
            } else {
                // redirect=, removeparam, csp, popup, badfilter, generichide, elemhide, denyallow, to=, method= ...
                domOpts.resize(domStart);
                return false;
            }
        }
    }
    uint8_t mask;
    if (anyType) mask = typeMask;
    else if (onlyIgnoredTypes) {
        domOpts.resize(domStart);
        return false;  // tylko typy, których nie obsługujemy (xhr, subdocument, ...)
    } else if (negTypeMask) mask = T_ALL & ~negTypeMask & ~T_DOCUMENT;
    else mask = T_DEFAULT;
    if (negTypeMask && anyType) mask &= ~negTypeMask;
    if (!mask) {
        domOpts.resize(domStart);
        return false;
    }

    // wzorzec
    if (pattern.size() >= 2 && pattern.front() == '/' && pattern.back() == '/') {
        domOpts.resize(domStart);
        return false;  // wyrażenia regularne nieobsługiwane
    }
    if (startsWith(pattern, "||")) {
        flags |= F_HOSTANCHOR;
        pattern.remove_prefix(2);
    } else if (startsWith(pattern, "|")) {
        flags |= F_START;
        pattern.remove_prefix(1);
    }
    if (!pattern.empty() && pattern.back() == '|') {
        flags |= F_END;
        pattern.remove_suffix(1);
    }
    while (!pattern.empty() && pattern.front() == '*') {
        pattern.remove_prefix(1);
        flags &= uint8_t(~(F_HOSTANCHOR | F_START));
    }
    while (!pattern.empty() && pattern.back() == '*') {
        pattern.remove_suffix(1);
        flags &= uint8_t(~F_END);
    }
    if (pattern.size() > 2000) {
        domOpts.resize(domStart);
        return false;
    }
    if (pattern.empty() && domCount == 0 && !(flags & (F_THIRD | F_FIRST)) && !exception) {
        // reguła pasująca do wszystkiego bez ograniczeń — zbyt niebezpieczna
        domOpts.resize(domStart);
        return false;
    }
    std::string pat = toLower(pattern);

    NetRule r;
    r.typeMask = mask;
    r.domStart = domStart;
    r.domCount = domCount;
    if (flags & F_HOSTANCHOR) {
        size_t k = 0;
        while (k < pat.size() && (isAlnum((unsigned char)pat[k]) || pat[k] == '.' || pat[k] == '-' || pat[k] == '_')) ++k;
        bool literalHost = k > 0 && pat[k - 1] != '.' && pat[0] != '.' &&
                           (k == pat.size() || pat[k] == '^' || pat[k] == '/');
        if (literalHost) {
            r.keyOff = put(std::string_view(pat).substr(0, k));
            r.keyLen = uint16_t(k);
            std::string_view rest = std::string_view(pat).substr(k);
            if (rest == "^" && !(flags & F_END)) rest = std::string_view();  // ||domena^ — sam host
            r.patOff = put(rest);
            r.patLen = uint16_t(rest.size());
            flags |= F_HOSTINDEX;
        }
    }
    if (!(flags & F_HOSTINDEX)) {
        r.patOff = put(pat);
        r.patLen = uint16_t(pat.size());
    }
    r.flags = flags;

    if (exception && (flags & F_HOSTINDEX) && r.patLen == 0 && mask == T_DOCUMENT && domCount == 0) {
        docAllowKeys.push_back({r.keyOff, r.keyLen});
        return true;
    }
    RuleSet& rs = exception ? allow : (important ? this->important : block);
    rs.rules.push_back(r);
    return true;
}

void AdFilter::Impl::index(RuleSet& rs) {
    rs.clearIndex();
    rs.next.assign(rs.rules.size(), kNone);
    rs.hostHead.reserve(rs.rules.size());
    for (uint32_t i = 0; i < rs.rules.size(); ++i) {
        const NetRule& r = rs.rules[i];
        if (r.flags & F_HOSTINDEX) {
            std::string_view key = str(r.keyOff, r.keyLen);
            auto it = rs.hostHead.find(key);
            if (it == rs.hostHead.end()) {
                rs.hostHead.emplace(key, i);
            } else {
                rs.next[i] = it->second;
                it->second = i;
            }
            continue;
        }
        // wybór tokenu
        std::string_view pat = str(r.patOff, r.patLen);
        size_t bestPos = 0, bestLen = 0;
        bool bestCommon = true;
        size_t k = 0;
        while (k < pat.size()) {
            if (!isAlnum((unsigned char)pat[k])) {
                ++k;
                continue;
            }
            size_t st = k;
            while (k < pat.size() && isAlnum((unsigned char)pat[k])) ++k;
            size_t len = k - st;
            if (len < 3) continue;
            bool leftOk = st > 0 ? pat[st - 1] != '*' : (r.flags & (F_START | F_HOSTANCHOR)) != 0;
            bool rightOk = k < pat.size() ? pat[k] != '*' : (r.flags & F_END) != 0;
            if (!leftOk || !rightOk) continue;
            bool common = isCommonToken(pat.substr(st, len));
            if (bestLen == 0 || (bestCommon && !common) || (common == bestCommon && len > bestLen)) {
                bestPos = st;
                bestLen = len;
                bestCommon = common;
            }
        }
        if (bestLen == 0) {
            rs.generic.push_back(i);
            continue;
        }
        uint32_t h = fnv(pat.data() + bestPos, bestLen);
        auto it = rs.tokenHead.find(h);
        if (it == rs.tokenHead.end()) {
            rs.tokenHead.emplace(h, i);
        } else {
            rs.next[i] = it->second;
            it->second = i;
        }
    }
}

// ---------------------------------------------------------------- kosmetyka
namespace {

bool selectorSupported(std::string_view sel) {
    if (sel.empty() || sel.size() > 1000) return false;
    if (sel[0] == '^' || sel[0] == '+' || startsWith(sel, "+js(")) return false;
    if (sel.find('{') != std::string_view::npos || sel.find('}') != std::string_view::npos) return false;
    if (sel.find("/*") != std::string_view::npos) return false;
    static const char* okPseudo[] = {":not(", ":nth-child(", ":nth-of-type(", ":nth-last-child(", ":first-child",
                                     ":last-child", ":only-child", ":first-of-type", ":last-of-type", ":empty",
                                     ":root", ":only-of-type"};
    int bracket = 0;
    char quote = 0;
    for (size_t i = 0; i < sel.size(); ++i) {
        char c = sel[i];
        if (quote) {
            if (c == '\\') ++i;
            else if (c == quote) quote = 0;
            continue;
        }
        if (c == '"' || c == '\'') {
            quote = c;
        } else if (c == '[') {
            ++bracket;
        } else if (c == ']') {
            --bracket;
        } else if (c == '\\') {
            ++i;
        } else if (c == ':' && bracket == 0) {
            std::string_view rest = sel.substr(i);
            bool ok = false;
            for (const char* p : okPseudo) {
                size_t n = std::strlen(p);
                if (rest.size() >= n && iequals(rest.substr(0, n), p)) {
                    // pseudo bez nawiasu nie może być prefiksem dłuższej nazwy
                    if (p[n - 1] != '(' && rest.size() > n && (isAlnum((unsigned char)rest[n]) || rest[n] == '-'))
                        continue;
                    ok = true;
                    break;
                }
            }
            if (!ok) return false;
        }
    }
    return quote == 0 && bracket == 0;
}

bool isSimpleSelector(std::string_view sel) {
    if (sel.size() < 2 || (sel[0] != '#' && sel[0] != '.')) return false;
    if (!(isAlnum((unsigned char)sel[1]) || sel[1] == '_' || sel[1] == '-')) return false;
    for (size_t i = 1; i < sel.size(); ++i) {
        unsigned char c = (unsigned char)sel[i];
        if (!(isAlnum(c) || c == '_' || c == '-')) return false;
    }
    if (sel[1] == '-' && sel.size() > 2 && sel[2] >= '0' && sel[2] <= '9') return false;
    if (sel[1] >= '0' && sel[1] <= '9') return false;
    return true;
}

const size_t kMaxGeneric = 4000;
const size_t kChunk = 500;

void appendChunks(std::string& out, const std::vector<std::string_view>& sels) {
    for (size_t i = 0; i < sels.size(); i += kChunk) {
        size_t end = std::min(sels.size(), i + kChunk);
        for (size_t j = i; j < end; ++j) {
            if (j > i) out += ',';
            out.append(sels[j].data(), sels[j].size());
        }
        out += "{display:none!important}\n";
    }
}

}  // namespace

void AdFilter::Impl::addCosmetic(std::string_view domains, std::string_view sel, bool exception) {
    sel = trim(sel);
    if (!selectorSupported(sel)) return;
    Sel s{uint32_t(cosArena.size()), uint32_t(sel.size())};
    cosArena.append(sel.data(), sel.size());
    domains = trim(domains);
    if (domains.empty()) {
        if (exception) genericExcept.push_back(s);
        else if (isSimpleSelector(sel)) genericSel.push_back(s);
        else cosArena.resize(s.off);  // złożone reguły ogólne pomijamy (wydajność)
        return;
    }
    bool anyPositive = false;
    size_t p = 0;
    while (p <= domains.size()) {
        size_t c = domains.find(',', p);
        std::string_view d = trim(domains.substr(p, c == std::string_view::npos ? std::string_view::npos : c - p));
        p = c == std::string_view::npos ? domains.size() + 1 : c + 1;
        bool neg = !d.empty() && d[0] == '~';
        if (neg) d.remove_prefix(1);
        if (d.empty() || d.find('/') != std::string_view::npos) continue;
        std::string key = toLower(d);
        if (exception || neg) {
            domainExcept[key].push_back(s);
        } else {
            domainSel[key].push_back(s);
            anyPositive = true;
        }
    }
    // "~a.com##.x" (tylko negacje) = reguła ogólna z wyjątkiem
    if (!exception && !anyPositive && isSimpleSelector(sel)) genericSel.push_back(s);
}

void AdFilter::Impl::buildCosmetic() {
    std::unordered_set<std::string_view> except;
    for (auto& s : genericExcept) except.insert(cos(s));
    std::unordered_set<std::string_view> seen;
    std::vector<std::string_view> prio, rest;
    static const char* hot[] = {"ad", "banner", "sponsor", "reklam", "promo", "advert", "baner", "partner"};
    for (auto& s : genericSel) {
        std::string_view v = cos(s);
        if (except.count(v) || !seen.insert(v).second) continue;
        std::string low = toLower(v);
        bool isHot = false;
        for (const char* h : hot)
            if (low.find(h) != std::string::npos) {
                isHot = true;
                break;
            }
        (isHot ? prio : rest).push_back(v);
    }
    genericFinal.clear();
    for (auto& v : prio) {
        if (genericFinal.size() >= kMaxGeneric) break;
        genericFinal.push_back(v);
    }
    for (auto& v : rest) {
        if (genericFinal.size() >= kMaxGeneric) break;
        genericFinal.push_back(v);
    }
    genericCss.clear();
    appendChunks(genericCss, genericFinal);
}

// ---------------------------------------------------------------- AdFilter API
void AdFilter::addList(const std::string& text) {
    if (!impl_) impl_ = std::make_shared<Impl>();
    Impl& im = *impl_;
    im.finalized = false;
    if (im.arena.capacity() < im.arena.size() + text.size() / 2) im.arena.reserve(im.arena.size() + text.size() / 2);
    size_t pos = 0;
    const size_t n = text.size();
    while (pos < n) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string::npos) eol = n;
        std::string_view line = trim(std::string_view(text).substr(pos, eol - pos));
        pos = eol + 1;
        if (line.empty() || line[0] == '!' || line[0] == '[') continue;
        if (line[0] == '#') {
            if (line.size() < 2 || (line[1] != '#' && line[1] != '@' && line[1] != '?' && line[1] != '$' &&
                                    line[1] != '%'))
                continue;  // komentarz hosts
        }
        // kosmetyka
        size_t h = line.find('#');
        if (h != std::string_view::npos && h + 1 < line.size()) {
            std::string_view after = line.substr(h + 1);
            if (after[0] == '#') {
                std::string_view sel = after.substr(1);
                if (!sel.empty() && sel[0] != '+' && sel[0] != '^') im.addCosmetic(line.substr(0, h), sel, false);
                ++ruleCount_;
                continue;
            }
            if (startsWith(after, "@#")) {
                im.addCosmetic(line.substr(0, h), after.substr(2), true);
                ++ruleCount_;
                continue;
            }
            if (startsWith(after, "?#") || startsWith(after, "$#") || startsWith(after, "%#") ||
                startsWith(after, "@?#") || startsWith(after, "@$#") || startsWith(after, "@%#"))
                continue;  // proceduralne / skryptlety / style — nieobsługiwane
        }
        if (line.find("$$") != std::string_view::npos || line.find("$@$") != std::string_view::npos) continue;
        // hosts: "0.0.0.0 domena" / "127.0.0.1 domena"
        if ((line[0] >= '0' && line[0] <= '9') || startsWith(line, "::")) {
            size_t sp = line.find_first_of(" \t");
            if (sp != std::string_view::npos) {
                std::string_view ip = line.substr(0, sp);
                if (ip == "0.0.0.0" || ip == "127.0.0.1" || ip == "::" || ip == "::1" || ip == "0") {
                    std::string_view rest = line.substr(sp);
                    size_t hc = rest.find('#');
                    if (hc != std::string_view::npos) rest = rest.substr(0, hc);
                    size_t q = 0;
                    while (q < rest.size()) {
                        while (q < rest.size() && isSpace(rest[q])) ++q;
                        size_t st = q;
                        while (q < rest.size() && !isSpace(rest[q])) ++q;
                        std::string_view d = rest.substr(st, q - st);
                        if (d.empty() || d == "localhost" || d == "localhost.localdomain" || d == "broadcasthost" ||
                            d == "local" || d == "0.0.0.0" || d.find('.') == std::string_view::npos)
                            continue;
                        std::string r = "||" + std::string(d) + "^";
                        if (im.addNetwork(r)) ++ruleCount_;
                    }
                    continue;
                }
            }
        }
        if (looksLikeHostname(line)) {
            std::string r = "||" + std::string(line) + "^";
            if (im.addNetwork(r)) ++ruleCount_;
            continue;
        }
        if (im.addNetwork(line)) ++ruleCount_;
    }
}

void AdFilter::finalize() {
    if (!impl_) impl_ = std::make_shared<Impl>();
    Impl& im = *impl_;
    // arena już się nie zmieni — można tworzyć string_view do niej
    im.arena.shrink_to_fit();
    im.cosArena.shrink_to_fit();
    im.domOpts.shrink_to_fit();
    for (auto* rs : {&im.block, &im.important, &im.allow}) {
        rs->rules.shrink_to_fit();
        im.index(*rs);
    }
    im.docAllowHosts.clear();
    for (auto& k : im.docAllowKeys) im.docAllowHosts.insert(im.str(k.first, k.second));
    im.buildCosmetic();
    im.finalized = true;
}


static bool ruleMatchesImpl(const std::string& arena, const std::vector<DomOpt>& domOpts, uint32_t patOff, uint16_t patLen,
                     uint32_t domStart, uint16_t domCount, uint8_t typeMask, uint8_t flags, MatchCtx& m) {
    if (!(typeMask & m.typeBit)) return false;
    if ((flags & F_THIRD) && !m.isThird()) return false;
    if ((flags & F_FIRST) && m.isThird()) return false;
    if (domCount) {
        bool anyInclude = false, included = false;
        for (uint32_t i = domStart; i < domStart + domCount; ++i) {
            const DomOpt& d = domOpts[i];
            std::string_view dv(arena.data() + d.off, d.len);
            bool match;
            if (dv.size() > 2 && dv.substr(dv.size() - 2) == ".*") {
                // encja "google.*"
                std::string_view label = dv.substr(0, dv.size() - 2);
                std::string base = baseDomain(m.pageHost);
                size_t dot = base.find('.');
                std::string_view baseLabel = std::string_view(base).substr(0, dot);
                std::string_view ph(m.pageHost);
                std::string_view prefix = ph.substr(0, ph.size() - (base.size() - baseLabel.size()));
                match = domainMatch(prefix, label);
            } else {
                match = domainMatch(m.pageHost, dv);
            }
            if (d.neg) {
                if (match) return false;
            } else {
                anyInclude = true;
                if (match) included = true;
            }
        }
        if (anyInclude && !included) return false;
    }
    std::string_view pat(arena.data() + patOff, patLen);
    bool anchorEnd = (flags & F_END) != 0;
    if (flags & F_HOSTINDEX) {
        if (pat.empty()) return true;
        return globMatch(pat, m.url, m.hostEnd, true, anchorEnd);
    }
    if (flags & F_HOSTANCHOR) {
        // początek hosta albo po kropce w hoście
        if (globMatch(pat, m.url, m.hostStart, true, anchorEnd)) return true;
        for (size_t i = m.hostStart; i < m.hostEnd; ++i)
            if (m.url[i] == '.' && globMatch(pat, m.url, i + 1, true, anchorEnd)) return true;
        return false;
    }
    if (flags & F_START) return globMatch(pat, m.url, 0, true, anchorEnd);
    return globMatch(pat, m.url, 0, false, anchorEnd);
}

bool AdFilter::Impl::ruleMatches(const NetRule& r, MatchCtx& m) const {
    return ruleMatchesImpl(arena, domOpts, r.patOff, r.patLen, r.domStart, r.domCount, r.typeMask, r.flags, m);
}

bool AdFilter::Impl::matchSet(const RuleSet& rs, MatchCtx& m) const {
    if (rs.rules.empty()) return false;
    // 1) domeny: host i domeny nadrzędne
    if (!rs.hostHead.empty()) {
        std::string_view h = m.host;
        while (!h.empty()) {
            auto it = rs.hostHead.find(h);
            if (it != rs.hostHead.end()) {
                for (uint32_t i = it->second; i != kNone; i = rs.next[i])
                    if (ruleMatches(rs.rules[i], m)) return true;
            }
            size_t dot = h.find('.');
            if (dot == std::string_view::npos) break;
            h.remove_prefix(dot + 1);
        }
    }
    // 2) tokeny URL
    if (!rs.tokenHead.empty()) {
        for (uint32_t t : m.tokens) {
            auto it = rs.tokenHead.find(t);
            if (it == rs.tokenHead.end()) continue;
            for (uint32_t i = it->second; i != kNone; i = rs.next[i])
                if (ruleMatches(rs.rules[i], m)) return true;
        }
    }
    // 3) reguły bez tokenu
    for (uint32_t i : rs.generic)
        if (ruleMatches(rs.rules[i], m)) return true;
    return false;
}

bool AdFilter::shouldBlock(const std::string& url, const std::string& pageHost, ResourceType type) const {
    if (!impl_ || !impl_->finalized) return false;
    const Impl& im = *impl_;
    // URL małymi literami, bez fragmentu
    std::string lower;
    lower.reserve(url.size());
    for (char c : url) {
        if (c == '#') break;
        lower += lowerChar(c);
    }
    MatchCtx m;
    m.url = lower;
    size_t ss = lower.find("://");
    if (ss == std::string::npos) return false;
    if (lower.compare(0, ss, "http") != 0 && lower.compare(0, ss, "https") != 0 && lower.compare(0, ss, "ws") != 0 &&
        lower.compare(0, ss, "wss") != 0)
        return false;
    m.hostStart = ss + 3;
    size_t he = lower.find_first_of("/?:", m.hostStart);
    if (he == std::string::npos) he = lower.size();
    size_t at = lower.find('@', m.hostStart);
    if (at != std::string::npos && at < he) {
        m.hostStart = at + 1;
        he = lower.find_first_of("/?:", m.hostStart);
        if (he == std::string::npos) he = lower.size();
    }
    m.hostEnd = he;
    m.host = std::string_view(lower).substr(m.hostStart, he - m.hostStart);
    while (!m.host.empty() && m.host.back() == '.') m.host.remove_suffix(1);
    m.pageHost = hostOf(pageHost);
    m.typeBit = typeBit(type);
    // tokeny
    m.tokens.reserve(24);
    for (size_t i = 0; i < lower.size();) {
        if (!isAlnum((unsigned char)lower[i])) {
            ++i;
            continue;
        }
        size_t st = i;
        while (i < lower.size() && isAlnum((unsigned char)lower[i])) ++i;
        if (i - st >= 3) m.tokens.push_back(fnv(lower.data() + st, i - st));
    }
    std::sort(m.tokens.begin(), m.tokens.end());
    m.tokens.erase(std::unique(m.tokens.begin(), m.tokens.end()), m.tokens.end());

    if (im.matchSet(im.important, m)) return true;
    // strona na białej liście (@@||domena^$document)
    if (!m.pageHost.empty() && !im.docAllowHosts.empty()) {
        std::string_view h(m.pageHost);
        while (!h.empty()) {
            if (im.docAllowHosts.count(h)) return false;
            size_t dot = h.find('.');
            if (dot == std::string_view::npos) break;
            h.remove_prefix(dot + 1);
        }
    }
    if (!im.matchSet(im.block, m)) return false;
    return !im.matchSet(im.allow, m);
}

std::string AdFilter::cosmeticCss(const std::string& pageHostIn) const {
    if (!impl_ || !impl_->finalized) return "";
    const Impl& im = *impl_;
    std::string host = hostOf(pageHostIn);
    // klucze do sprawdzenia: host i domeny nadrzędne + encje "nazwa.*"
    std::vector<std::string> keys;
    std::string base = baseDomain(host);
    size_t baseDot = base.find('.');
    size_t suffixLen = baseDot == std::string::npos ? 0 : base.size() - baseDot;  // ".pl" / ".com.pl"
    {
        std::string_view h(host);
        while (!h.empty()) {
            keys.emplace_back(h);
            if (suffixLen && h.size() > suffixLen) keys.push_back(std::string(h.substr(0, h.size() - suffixLen)) + ".*");
            size_t dot = h.find('.');
            if (dot == std::string_view::npos) break;
            h.remove_prefix(dot + 1);
        }
    }
    std::unordered_set<std::string_view> except;
    for (auto& k : keys) {
        auto it = im.domainExcept.find(k);
        if (it != im.domainExcept.end())
            for (auto& s : it->second) except.insert(im.cos(s));
    }
    std::vector<std::string_view> specific;
    std::unordered_set<std::string_view> seen;
    for (auto& k : keys) {
        auto it = im.domainSel.find(k);
        if (it == im.domainSel.end()) continue;
        for (auto& s : it->second) {
            std::string_view v = im.cos(s);
            if (except.count(v) || !seen.insert(v).second) continue;
            specific.push_back(v);
        }
    }
    std::string out;
    appendChunks(out, specific);
    if (except.empty()) {
        out += im.genericCss;
    } else {
        std::vector<std::string_view> gen;
        gen.reserve(im.genericFinal.size());
        for (auto& v : im.genericFinal)
            if (!except.count(v) && !seen.count(v)) gen.push_back(v);
        appendChunks(out, gen);
    }
    return out;
}

// ---------------------------------------------------------------- ThreatList
void ThreatList::addList(const std::string& text) {
    size_t pos = 0;
    const size_t n = text.size();
    while (pos < n) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string::npos) eol = n;
        std::string_view line = trim(std::string_view(text).substr(pos, eol - pos));
        pos = eol + 1;
        if (line.empty() || line[0] == '#' || line[0] == '!' || line[0] == '[' || startsWith(line, "//")) continue;
        size_t hc = line.find('#');
        if (hc != std::string_view::npos) line = trim(line.substr(0, hc));
        std::string_view d = line;
        // hosts
        size_t sp = line.find_first_of(" \t");
        if (sp != std::string_view::npos) {
            std::string_view ip = line.substr(0, sp);
            if (ip == "0.0.0.0" || ip == "127.0.0.1" || ip == "::" || ip == "::1") d = trim(line.substr(sp));
            else continue;
            size_t sp2 = d.find_first_of(" \t");
            if (sp2 != std::string_view::npos) d = d.substr(0, sp2);
        }
        if (startsWith(d, "||")) {
            d.remove_prefix(2);
            size_t caret = d.find('^');
            std::string_view tail = caret == std::string_view::npos ? std::string_view() : d.substr(caret);
            if (caret != std::string_view::npos) d = d.substr(0, caret);
            if (!(tail.empty() || tail == "^" || startsWith(tail, "^$"))) continue;
            if (d.find_first_of("/*") != std::string_view::npos) continue;
        } else {
            size_t ss = d.find("://");
            if (ss != std::string_view::npos) {
                // pełny URL: dodajemy tylko, gdy nie ma ścieżki
                std::string_view rest = d.substr(ss + 3);
                size_t sl = rest.find('/');
                if (sl != std::string_view::npos && sl + 1 < rest.size()) continue;
                d = rest.substr(0, sl);
            }
            if (d.find('/') != std::string_view::npos) continue;  // ścieżki pomijamy
        }
        while (!d.empty() && d.back() == '.') d.remove_suffix(1);
        if (startsWith(d, "*.")) d.remove_prefix(2);
        if (startsWith(d, ".")) d.remove_prefix(1);
        size_t colon = d.find(':');
        if (colon != std::string_view::npos && d.find(':', colon + 1) == std::string_view::npos) d = d.substr(0, colon);
        if (d.empty() || d == "localhost" || d.find('.') == std::string_view::npos) continue;
        bool ok = true;
        for (char c : d)
            if (!(isAlnum((unsigned char)c) || c == '.' || c == '-' || c == '_' || (unsigned char)c >= 0x80)) ok = false;
        if (!ok) continue;
        set_.insert(toLower(d));
    }
}

bool ThreatList::isDangerous(const std::string& hostIn) const {
    if (set_.empty()) return false;
    std::string host = hostOf(hostIn);
    while (!host.empty() && host.back() == '.') host.pop_back();
    std::string_view h(host);
    while (!h.empty()) {
        if (set_.count(std::string(h))) return true;
        size_t dot = h.find('.');
        if (dot == std::string_view::npos) break;
        h.remove_prefix(dot + 1);
        if (h.find('.') == std::string_view::npos) break;  // nie sprawdzamy samego TLD
    }
    return false;
}

}  // namespace gm
