// CZO Engine — CSS: pomocnicze funkcje tekstowe i lokalne rozwiązywanie adresów URL.
#include "css_internal.h"

namespace gm {
namespace css {

bool ieq(sv a, sv b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++)
        if (lowerc(a[i]) != lowerc(b[i])) return false;
    return true;
}

bool istarts(sv s, sv p) { return s.size() >= p.size() && ieq(s.substr(0, p.size()), p); }

std::string lowerStr(sv s) {
    std::string r(s);
    for (auto& c : r) c = lowerc(c);
    return r;
}

sv trimv(sv s) {
    size_t a = 0, b = s.size();
    while (a < b && isWs(s[a])) a++;
    while (b > a && isWs(s[b - 1])) b--;
    return s.substr(a, b - a);
}

uint64_t hashStr(sv s, uint64_t salt) {
    uint64_t h = 1469598103934665603ULL ^ (salt * 0x9E3779B97F4A7C15ULL);
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; }
    h ^= h >> 29;
    return h;
}

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
    if (cp < 0x80) out += char(cp);
    else if (cp < 0x800) { out += char(0xC0 | (cp >> 6)); out += char(0x80 | (cp & 63)); }
    else if (cp < 0x10000) {
        out += char(0xE0 | (cp >> 12)); out += char(0x80 | ((cp >> 6) & 63)); out += char(0x80 | (cp & 63));
    } else {
        out += char(0xF0 | (cp >> 18)); out += char(0x80 | ((cp >> 12) & 63));
        out += char(0x80 | ((cp >> 6) & 63)); out += char(0x80 | (cp & 63));
    }
}

// Escape: s[pos] == '\\'. Zwraca pozycję za nim.
static size_t readEscape(sv s, size_t pos, std::string& out) {
    pos++;
    if (pos >= s.size()) { appendUtf8(out, 0xFFFD); return pos; }
    if (isHex(s[pos])) {
        uint32_t cp = 0;
        size_t n = 0;
        while (pos < s.size() && n < 6 && isHex(s[pos])) {
            char c = s[pos];
            cp = cp * 16 + (isDigit(c) ? c - '0' : (lowerc(c) - 'a' + 10));
            pos++; n++;
        }
        if (pos < s.size() && isWs(s[pos])) {
            if (s[pos] == '\r' && pos + 1 < s.size() && s[pos + 1] == '\n') pos++;
            pos++;
        }
        appendUtf8(out, cp);
        return pos;
    }
    out += s[pos];
    return pos + 1;
}

size_t readString(sv s, size_t pos, std::string& out) {
    char q = s[pos++];
    while (pos < s.size()) {
        char c = s[pos];
        if (c == q) return pos + 1;
        if (c == '\n') return pos;   // niezamknięty łańcuch
        if (c == '\\') {
            if (pos + 1 < s.size() && s[pos + 1] == '\n') { pos += 2; continue; }
            pos = readEscape(s, pos, out);
            continue;
        }
        out += c;
        pos++;
    }
    return pos;
}

size_t readIdent(sv s, size_t pos, std::string& out) {
    size_t start = pos;
    // dopuszczalny początek: -- , -x, x, \esc
    if (pos < s.size() && s[pos] == '-') {
        out += '-';
        pos++;
        if (pos < s.size() && s[pos] == '-') { out += '-'; pos++; }
        else if (!(pos < s.size() && (isNameStart(s[pos]) || s[pos] == '\\'))) { out.pop_back(); return start; }
    } else if (!(pos < s.size() && (isNameStart(s[pos]) || s[pos] == '\\'))) {
        return start;
    }
    while (pos < s.size()) {
        char c = s[pos];
        if (c == '\\') {
            if (pos + 1 < s.size() && s[pos + 1] == '\n') break;
            pos = readEscape(s, pos, out);
        } else if (isNameChar(c)) {
            out += c; pos++;
        } else break;
    }
    return pos;
}

size_t findClose(sv s, size_t open) {
    char o = s[open];
    char cl = o == '(' ? ')' : o == '[' ? ']' : '}';
    int depth = 0;
    size_t i = open;
    while (i < s.size()) {
        char c = s[i];
        if (c == '"' || c == '\'') {
            std::string tmp;
            i = readString(s, i, tmp);
            continue;
        }
        if (c == '\\') { i += 2; continue; }
        if (c == o) depth++;
        else if (c == cl) { depth--; if (depth == 0) return i; }
        i++;
    }
    return s.size();
}

size_t parseNumber(sv s, float& out) {
    size_t i = 0;
    bool neg = false;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) { neg = s[i] == '-'; i++; }
    double v = 0;
    bool any = false;
    while (i < s.size() && isDigit(s[i])) { v = v * 10 + (s[i] - '0'); i++; any = true; }
    if (i < s.size() && s[i] == '.' && i + 1 < s.size() && isDigit(s[i + 1])) {
        i++;
        double f = 0.1;
        while (i < s.size() && isDigit(s[i])) { v += (s[i] - '0') * f; f *= 0.1; i++; any = true; }
    }
    if (!any) return 0;
    if (i + 1 < s.size() && (s[i] == 'e' || s[i] == 'E') &&
        (isDigit(s[i + 1]) || ((s[i + 1] == '-' || s[i + 1] == '+') && i + 2 < s.size() && isDigit(s[i + 2])))) {
        size_t j = i + 1;
        bool eneg = false;
        if (s[j] == '-' || s[j] == '+') { eneg = s[j] == '-'; j++; }
        int e = 0;
        while (j < s.size() && isDigit(s[j])) { if (e < 400) e = e * 10 + (s[j] - '0'); j++; }
        double m = 1;
        for (int k = 0; k < e && k < 40; k++) m *= 10;
        v = eneg ? v / m : v * m;
        i = j;
    }
    if (v > 1e9) v = 1e9;
    out = float(neg ? -v : v);
    return i;
}

// ------------------------------------------------------------ URL
static size_t schemeLen(sv s) {
    if (s.empty() || !isAlpha(s[0])) return 0;
    for (size_t i = 1; i < s.size(); i++) {
        char c = s[i];
        if (c == ':') return i;
        if (!(isAlpha(c) || isDigit(c) || c == '+' || c == '-' || c == '.')) return 0;
    }
    return 0;
}

static std::string removeDots(const std::string& path) {
    std::vector<std::string> segs;
    size_t i = 0;
    bool trailing = false;
    while (i <= path.size()) {
        size_t j = path.find('/', i);
        if (j == std::string::npos) j = path.size();
        std::string seg = path.substr(i, j - i);
        trailing = false;
        if (seg == "..") { if (!segs.empty()) segs.pop_back(); trailing = true; }
        else if (seg == ".") trailing = true;
        else if (!seg.empty() || j == path.size()) segs.push_back(seg);
        else segs.push_back(seg);
        i = j + 1;
    }
    std::string out;
    for (size_t k = 0; k < segs.size(); k++) {
        if (k == 0 && segs[k].empty()) continue;   // wiodący '/'
        out += '/';
        out += segs[k];
    }
    if (trailing && (out.empty() || out.back() != '/')) out += '/';
    if (out.empty()) out = "/";
    return out;
}

std::string resolveUrlLocal(const std::string& base, sv relIn) {
    std::string rel(trimv(relIn));
    // usuń znaki nowej linii/tabulatory (jak parser URL)
    std::string clean;
    clean.reserve(rel.size());
    for (char c : rel) if (c != '\n' && c != '\r' && c != '\t') clean += c;
    rel.swap(clean);
    if (rel.empty()) return base;
    if (schemeLen(rel) > 0) return rel;   // absolutny (http:, data:, ...)

    size_t bs = schemeLen(base);
    if (bs == 0) return rel;
    std::string scheme = base.substr(0, bs);
    std::string rest = base.substr(bs + 1);
    std::string authority, path, query;
    bool hasAuth = rest.compare(0, 2, "//") == 0;
    if (hasAuth) {
        size_t e = rest.find_first_of("/?#", 2);
        if (e == std::string::npos) e = rest.size();
        authority = rest.substr(2, e - 2);
        rest = rest.substr(e);
    }
    size_t f = rest.find('#');
    if (f != std::string::npos) rest.resize(f);
    size_t q = rest.find('?');
    if (q != std::string::npos) { query = rest.substr(q); rest.resize(q); }
    path = rest.empty() && hasAuth ? "/" : rest;

    if (rel.compare(0, 2, "//") == 0) return scheme + ":" + rel;
    std::string prefix = scheme + ":" + (hasAuth ? "//" + authority : "");
    if (rel[0] == '#') return prefix + path + query + rel;
    if (rel[0] == '?') return prefix + path + rel;

    std::string relPath = rel, relTail;
    size_t t = relPath.find_first_of("?#");
    if (t != std::string::npos) { relTail = relPath.substr(t); relPath.resize(t); }
    std::string merged;
    if (!relPath.empty() && relPath[0] == '/') merged = relPath;
    else {
        size_t slash = path.rfind('/');
        merged = (slash == std::string::npos ? "/" : path.substr(0, slash + 1)) + relPath;
    }
    return prefix + removeDots(merged) + relTail;
}

}  // namespace css
}  // namespace gm
