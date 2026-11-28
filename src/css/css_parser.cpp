// CZO Engine — CSS: parser arkuszy (reguły, deklaracje, @-reguły), zapytania @media, pamięć podręczna arkuszy.
#include <cmath>
#include <list>
#include <mutex>
#include "css_internal.h"

namespace gm {
namespace css {

bool parseTopSelectorList(sv s, std::vector<ComplexSel>& out);

// ------------------------------------------------------------ preprocessing
// Usuwa komentarze (poza łańcuchami). Zachowuje resztę bez zmian.
static std::string stripComments(sv s) {
    std::string out;
    out.reserve(s.size());
    size_t i = 0, n = s.size();
    while (i < n) {
        char c = s[i];
        if (c == '/' && i + 1 < n && s[i + 1] == '*') {
            size_t e = s.find("*/", i + 2);
            i = e == sv::npos ? n : e + 2;
            out += ' ';
            continue;
        }
        if (c == '"' || c == '\'') {
            size_t j = i + 1;
            while (j < n && s[j] != c && s[j] != '\n') {
                if (s[j] == '\\' && j + 1 < n) j++;
                j++;
            }
            if (j < n && s[j] == c) j++;
            out.append(s.data() + i, j - i);
            i = j;
            continue;
        }
        if (c == '\\' && i + 1 < n) { out += c; out += s[i + 1]; i += 2; continue; }
        out += c;
        i++;
    }
    return out;
}

// Skanuje do jednego ze znaków stop na poziomie 0 (pomija łańcuchy, nawiasy () i []).
static size_t scanTo(sv s, size_t i, const char* stops) {
    size_t n = s.size();
    while (i < n) {
        char c = s[i];
        for (const char* p = stops; *p; p++) if (c == *p) return i;
        if (c == '"' || c == '\'') { std::string t; i = readString(s, i, t); continue; }
        if (c == '\\') { i += 2; continue; }
        if (c == '(' || c == '[') { i = findClose(s, i) + 1; continue; }
        i++;
    }
    return n;
}

// ------------------------------------------------------------ declarations
static void addDecl(sv name, sv value, std::vector<Decl>& out) {
    name = trimv(name);
    if (name.empty()) return;
    value = trimv(value);
    bool imp = false;
    // !important na końcu
    size_t bang = value.rfind('!');
    if (bang != sv::npos) {
        sv tail = trimv(value.substr(bang + 1));
        if (ieq(tail, "important")) { imp = true; value = trimv(value.substr(0, bang)); }
    }
    Decl d;
    d.important = imp;
    if (name.size() > 2 && name[0] == '-' && name[1] == '-') {
        d.prop = P_Custom;
        d.name = std::string(name);
        d.value = std::string(value);
        out.push_back(std::move(d));
        return;
    }
    std::string ln = lowerStr(name);
    int id = propId(ln);
    if (id < 0) return;
    if (value.empty()) return;
    d.prop = (uint16_t)id;
    d.value = std::string(value);
    out.push_back(std::move(d));
}

void parseDeclarations(sv blockIn, std::vector<Decl>& out) {
    std::string stripped;
    sv block = blockIn;
    if (blockIn.find("/*") != sv::npos) { stripped = stripComments(blockIn); block = stripped; }
    size_t i = 0, n = block.size();
    while (i < n) {
        while (i < n && (isWs(block[i]) || block[i] == ';')) i++;
        if (i >= n) break;
        size_t e = scanTo(block, i, ";{}");
        if (e < n && block[e] == '{') {   // zagnieżdżona reguła — pomiń
            size_t cl = findClose(block, e);
            i = cl + 1;
            continue;
        }
        sv d = block.substr(i, e - i);
        size_t colon = scanTo(d, 0, ":");
        if (colon < d.size()) addDecl(d.substr(0, colon), d.substr(colon + 1), out);
        i = e + 1;
    }
}

// ------------------------------------------------------------ media queries
static bool parseMediaLen(sv v, float& px) {
    v = trimv(v);
    float num;
    size_t l = parseNumber(v, num);
    if (l == 0) return false;
    sv u = trimv(v.substr(l));
    if (u.empty() || ieq(u, "px")) px = num;
    else if (ieq(u, "em") || ieq(u, "rem")) px = num * 16;
    else if (ieq(u, "pt")) px = num * 96.f / 72.f;
    else if (ieq(u, "cm")) px = num * 96.f / 2.54f;
    else if (ieq(u, "mm")) px = num * 96.f / 25.4f;
    else if (ieq(u, "in")) px = num * 96.f;
    else if (ieq(u, "dppx") || ieq(u, "x")) px = num;
    else if (ieq(u, "dpi")) px = num / 96.f;
    else if (ieq(u, "dpcm")) px = num * 2.54f / 96.f;
    else return false;
    return true;
}

static bool parseRatio(sv v, float& r) {
    v = trimv(v);
    size_t sl = v.find('/');
    float a, b = 1;
    if (sl == sv::npos) return parseNumber(v, a) > 0 ? (r = a, true) : false;
    if (parseNumber(trimv(v.substr(0, sl)), a) == 0 || parseNumber(trimv(v.substr(sl + 1)), b) == 0 || b == 0) return false;
    r = a / b;
    return true;
}

// Ocena pojedynczej cechy, np. "min-width: 600px" albo zakresu "width >= 600px".
static bool evalFeature(sv f, const StyleOptions& o) {
    f = trimv(f);
    if (f.empty()) return false;
    float W = o.viewportWidth, H = o.viewportHeight;
    auto featVal = [&](sv name, float& v) -> int {   // 1 = długość, 2 = ratio, 3 = resolution, 0 = nieznana
        if (ieq(name, "width") || ieq(name, "device-width")) { v = W; return 1; }
        if (ieq(name, "height") || ieq(name, "device-height")) { v = H; return 1; }
        if (ieq(name, "aspect-ratio") || ieq(name, "device-aspect-ratio")) { v = H > 0 ? W / H : 1; return 2; }
        if (ieq(name, "resolution")) { v = 1; return 3; }
        if (ieq(name, "-webkit-device-pixel-ratio") || ieq(name, "device-pixel-ratio")) { v = 1; return 2; }
        if (ieq(name, "color")) { v = 8; return 2; }
        if (ieq(name, "monochrome")) { v = 0; return 2; }
        return 0;
    };
    // range syntax
    size_t opPos = f.find_first_of("<>=");
    size_t colon = f.find(':');
    if (opPos != sv::npos && (colon == sv::npos || opPos < colon)) {
        // tokens: a op b [op c]
        struct Part { sv text; };
        std::vector<sv> vals;
        std::vector<std::string> ops;
        size_t i = 0;
        size_t st = 0;
        while (i < f.size()) {
            if (f[i] == '<' || f[i] == '>' || f[i] == '=') {
                vals.push_back(trimv(f.substr(st, i - st)));
                std::string op(1, f[i]);
                if (i + 1 < f.size() && f[i + 1] == '=') { op += '='; i++; }
                ops.push_back(op);
                st = i + 1;
            }
            i++;
        }
        vals.push_back(trimv(f.substr(st)));
        if (vals.size() < 2 || vals.size() != ops.size() + 1) return false;
        auto valueOf = [&](sv t, float& out, int& kind) -> bool {
            int k = featVal(t, out);
            if (k) { kind = -k; return true; }
            kind = 1;
            if (parseMediaLen(t, out)) return true;
            if (parseRatio(t, out)) return true;
            return false;
        };
        for (size_t k = 0; k < ops.size(); k++) {
            float a, b;
            int ka, kb;
            if (!valueOf(vals[k], a, ka) || !valueOf(vals[k + 1], b, kb)) return false;
            const std::string& op = ops[k];
            bool r;
            if (op == "<") r = a < b;
            else if (op == "<=") r = a <= b;
            else if (op == ">") r = a > b;
            else if (op == ">=") r = a >= b;
            else r = std::abs(a - b) < 0.01f;
            if (!r) return false;
        }
        return true;
    }
    sv name = colon == sv::npos ? f : trimv(f.substr(0, colon));
    sv val = colon == sv::npos ? sv() : trimv(f.substr(colon + 1));
    std::string ln = lowerStr(name);
    std::string lv = lowerStr(val);
    if (colon == sv::npos) {
        // cecha bez wartości: prawdziwa gdy niezerowa
        return ln == "color" || ln == "hover" || ln == "pointer" || ln == "any-hover" || ln == "any-pointer" ||
               ln == "width" || ln == "height" || ln == "orientation" || ln == "prefers-color-scheme" ||
               ln == "aspect-ratio" || ln == "resolution";
    }
    bool isMin = ln.compare(0, 4, "min-") == 0, isMax = ln.compare(0, 4, "max-") == 0;
    std::string base = (isMin || isMax) ? ln.substr(4) : ln;
    if (base == "-webkit-device-pixel-ratio" || base == "-webkit-min-device-pixel-ratio") {}
    if (ln == "-webkit-min-device-pixel-ratio" || ln == "min--moz-device-pixel-ratio") { isMin = true; base = "device-pixel-ratio"; }
    if (ln == "-webkit-max-device-pixel-ratio" || ln == "max--moz-device-pixel-ratio") { isMax = true; base = "device-pixel-ratio"; }
    if (base == "orientation") return lv == (W >= H ? "landscape" : "portrait") || (lv == "landscape" && W == H);
    if (base == "prefers-color-scheme") return lv == (o.prefersDark ? "dark" : "light");
    // CZO nie odtwarza animacji — deklarujemy „reduce”, wtedy strony nie ukrywają treści czekającej na animację wejścia
    if (base == "prefers-reduced-motion") return lv.empty() || lv == "reduce";
    if (base == "prefers-contrast" || base == "prefers-reduced-transparency" ||
        base == "prefers-reduced-data")
        return lv == "no-preference";
    if (base == "forced-colors" || base == "inverted-colors") return lv == "none";
    if (base == "hover" || base == "any-hover") return lv == "hover";
    if (base == "pointer" || base == "any-pointer") return lv == "fine";
    if (base == "display-mode") return lv == "browser";
    if (base == "scripting") return lv == (o.scriptingEnabled ? "enabled" : "none");
    if (base == "update") return lv == "fast";
    if (base == "scan" || base == "grid") return false;
    float fv;
    int kind = featVal(base, fv);
    if (!kind) return false;
    float x;
    if (kind == 1) { if (!parseMediaLen(val, x)) return false; }
    else if (kind == 2) { if (!parseRatio(val, x)) return false; }
    else { if (!parseMediaLen(val, x)) return false; }
    if (isMin) return fv >= x - 0.001f;
    if (isMax) return fv <= x + 0.001f;
    return std::abs(fv - x) < 0.01f;
}

// Warunek z and/or/not i nawiasami (Media Queries 4).
static bool evalCondition(sv s, const StyleOptions& o) {
    s = trimv(s);
    if (s.empty()) return true;
    if (istarts(s, "not") && s.size() > 3 && (isWs(s[3]) || s[3] == '(')) return !evalCondition(s.substr(3), o);
    // podziel na człony na poziomie 0
    std::vector<sv> terms;
    std::vector<int> joins;   // 0 = and, 1 = or
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && isWs(s[i])) i++;
        if (i >= s.size()) break;
        if (s[i] == '(') {
            size_t cl = findClose(s, i);
            terms.push_back(s.substr(i + 1, cl > i ? cl - i - 1 : 0));
            i = cl + 1;
        } else {
            size_t j = i;
            while (j < s.size() && !isWs(s[j]) && s[j] != '(') j++;
            sv w = s.substr(i, j - i);
            if (ieq(w, "and")) joins.push_back(0);
            else if (ieq(w, "or")) joins.push_back(1);
            else return false;
            i = j;
        }
    }
    if (terms.empty()) return false;
    auto evalTerm = [&](sv t) -> bool {
        sv tt = trimv(t);
        if (!tt.empty() && (tt[0] == '(' || istarts(tt, "not "))) return evalCondition(tt, o);
        // może być złożonym warunkiem wewnątrz nawiasu, np. ((a) and (b))
        for (size_t k = 0; k + 4 < tt.size(); k++)
            if (tt[k] == ')' ) return evalCondition(tt, o);
        return evalFeature(tt, o);
    };
    bool r = evalTerm(terms[0]);
    for (size_t k = 1; k < terms.size(); k++) {
        bool v = evalTerm(terms[k]);
        int j = k - 1 < joins.size() ? joins[k - 1] : 0;
        r = j == 0 ? (r && v) : (r || v);
    }
    return r;
}

static bool evalMediaQuery(sv q, const StyleOptions& o) {
    q = trimv(q);
    if (q.empty()) return true;
    bool neg = false;
    if (istarts(q, "only") && q.size() > 4 && isWs(q[4])) q = trimv(q.substr(4));
    else if (istarts(q, "not") && q.size() > 3 && isWs(q[3])) {
        sv rest = trimv(q.substr(3));
        if (!rest.empty() && rest[0] != '(') { neg = true; q = rest; }
    }
    if (q[0] == '(') return evalCondition(q, o) != neg;
    size_t j = 0;
    while (j < q.size() && !isWs(q[j]) && q[j] != '(') j++;
    std::string type = lowerStr(q.substr(0, j));
    bool typeOk = type == "all" || type == "screen";
    sv rest = trimv(q.substr(j));
    bool r = typeOk;
    if (r && !rest.empty()) {
        if (!istarts(rest, "and")) return neg ? true : false;
        r = evalCondition(rest.substr(3), o);
    }
    return r != neg;
}

bool evalMediaList(sv query, const StyleOptions& opt) {
    query = trimv(query);
    if (query.empty()) return true;
    size_t i = 0, st = 0;
    while (true) {
        size_t e = scanTo(query, i, ",");
        if (evalMediaQuery(query.substr(st, e - st), opt)) return true;
        if (e >= query.size()) break;
        i = st = e + 1;
    }
    return false;
}

// ------------------------------------------------------------ @supports
static bool evalSupports(sv cond) {
    cond = trimv(cond);
    if (istarts(cond, "not") && cond.size() > 3 && (isWs(cond[3]) || cond[3] == '(')) return false;
    // selector(...) z nieobsługiwanym :has → false
    if (cond.find(":has(") != sv::npos) return false;
    return true;
}

// ------------------------------------------------------------ sheet parser
namespace {

struct SheetParser {
    ParsedSheet& sh;
    sv s;
    std::vector<std::string> mediaStack;
    std::vector<uint32_t> mediaIdxStack;

    uint32_t currentMedia() {
        if (mediaStack.empty()) return 0;
        if (!mediaIdxStack.empty() && mediaIdxStack.back() != UINT32_MAX) return mediaIdxStack.back();
        sh.medias.push_back(mediaStack);
        uint32_t idx = (uint32_t)sh.medias.size() - 1;
        if (!mediaIdxStack.empty()) mediaIdxStack.back() = idx;
        return idx;
    }
    void pushMedia(sv q) {
        mediaStack.emplace_back(trimv(q));
        mediaIdxStack.push_back(UINT32_MAX);
    }
    void popMedia() { mediaStack.pop_back(); mediaIdxStack.pop_back(); }

    void addRule(std::vector<ComplexSel>&& sels, std::vector<Decl>&& decls) {
        if (sels.empty() || decls.empty()) return;
        StyleRule r;
        r.sels = std::move(sels);
        r.decls = std::move(decls);
        r.media = currentMedia();
        sh.rules.push_back(std::move(r));
    }

    // Reguła stylu; parentSel: tekst selektora rodzica (dla zagnieżdżania), pusty na najwyższym poziomie.
    void styleRule(sv prelude, sv block, const std::string& parentSel) {
        std::string selText;
        if (!parentSel.empty()) selText = nestSelector(prelude, parentSel);
        else selText = std::string(trimv(prelude));
        std::vector<ComplexSel> sels;
        bool selOk = parseTopSelectorList(selText, sels);
        std::vector<Decl> decls;
        // deklaracje i zagnieżdżone reguły
        size_t i = 0, n = block.size();
        std::vector<std::pair<sv, sv>> nested;   // (prelude, block)
        while (i < n) {
            while (i < n && (isWs(block[i]) || block[i] == ';')) i++;
            if (i >= n) break;
            size_t e = scanTo(block, i, ";{}");
            if (e < n && block[e] == '{') {
                size_t cl = findClose(block, e);
                nested.emplace_back(block.substr(i, e - i), block.substr(e + 1, cl > e ? cl - e - 1 : 0));
                i = cl + 1;
                continue;
            }
            if (e < n && block[e] == '}') { i = e + 1; continue; }
            sv d = block.substr(i, e - i);
            size_t colon = scanTo(d, 0, ":");
            if (colon < d.size()) addDecl(d.substr(0, colon), d.substr(colon + 1), decls);
            i = e + 1;
        }
        if (selOk) addRule(std::move(sels), std::move(decls));
        if (!nested.empty() && selOk) {
            for (auto& nb : nested) {
                sv pre = trimv(nb.first);
                if (!pre.empty() && pre[0] == '@') atRule(pre, nb.second, true, selText);
                else styleRule(pre, nb.second, selText);
            }
        }
    }

    static std::string nestSelector(sv prelude, const std::string& parent) {
        // każdy człon listy: & -> :is(parent), brak & -> ":is(parent) człon"
        std::string out;
        std::string par = parent;
        bool simpleParent = par.find(',') == std::string::npos && par.find("::") == std::string::npos &&
                            par.find(":before") == std::string::npos && par.find(":after") == std::string::npos;
        std::string rep = simpleParent ? par : ":is(" + par + ")";
        size_t i = 0, st = 0;
        auto handle = [&](sv part) {
            part = trimv(part);
            if (part.empty()) return;
            if (!out.empty()) out += ", ";
            if (part.find('&') == sv::npos) {
                out += rep;
                out += ' ';
                out.append(part.data(), part.size());
            } else {
                for (char c : part) {
                    if (c == '&') out += rep;
                    else out += c;
                }
            }
        };
        while (i < prelude.size()) {
            size_t e = scanTo(prelude, i, ",");
            handle(prelude.substr(st, e - st));
            if (e >= prelude.size()) break;
            i = st = e + 1;
        }
        return out;
    }

    void atRule(sv prelude, sv block, bool hasBlock, const std::string& parentSel) {
        // prelude zaczyna się od '@'
        size_t j = 1;
        while (j < prelude.size() && (isNameChar(prelude[j]))) j++;
        std::string name = lowerStr(prelude.substr(1, j - 1));
        sv rest = trimv(prelude.substr(j));
        if (name == "import") {
            if (hasBlock || !parentSel.empty()) return;
            std::string url;
            size_t k = 0;
            if (k < rest.size() && (rest[k] == '"' || rest[k] == '\'')) k = readString(rest, k, url);
            else if (istarts(rest, "url(")) {
                size_t cl = findClose(rest, 3);
                sv in = trimv(rest.substr(4, cl > 4 ? cl - 4 : 0));
                if (!in.empty() && (in[0] == '"' || in[0] == '\'')) readString(in, 0, url);
                else url = std::string(in);
                k = cl + 1;
            }
            if (url.empty()) return;
            std::string abs = resolveUrlLocal(sh.baseUrl, url);
            sv mq = trimv(rest.substr(k < rest.size() ? k : rest.size()));
            // layer(...) / supports(...) przed zapytaniem media
            while (istarts(mq, "layer") || istarts(mq, "supports(")) {
                size_t p = 0;
                while (p < mq.size() && isNameChar(mq[p])) p++;
                if (p < mq.size() && mq[p] == '(') {
                    size_t cl = findClose(mq, p);
                    if (istarts(mq, "supports(") && !evalSupports(mq.substr(p + 1, cl - p - 1))) return;
                    p = cl + 1;
                }
                mq = trimv(mq.substr(p < mq.size() ? p : mq.size()));
            }
            sh.imports.push_back(abs);
            return;
        }
        if (!hasBlock) return;   // @charset, @namespace, @layer a, b; ...
        if (name == "keyframes" || name == "-webkit-keyframes" || name == "-moz-keyframes") {
            std::string kname(trimv(rest));
            if (kname.size() >= 2 && (kname[0] == '"' || kname[0] == '\'')) kname = kname.substr(1, kname.size() - 2);
            if (kname.empty()) return;
            // ostatnia klatka: "to" albo największy procent
            float bestPct = -1;
            sv bestBlock;
            size_t i = 0, n = block.size();
            while (i < n) {
                while (i < n && (isWs(block[i]) || block[i] == ';')) i++;
                if (i >= n) break;
                size_t e = scanTo(block, i, "{}");
                if (e >= n || block[e] != '{') break;
                size_t cl = findClose(block, e);
                sv sel = block.substr(i, e - i);
                float pct = -1;
                size_t a = 0;
                while (a < sel.size()) {
                    size_t c2 = scanTo(sel, a, ",");
                    sv one = trimv(sel.substr(a, c2 - a));
                    float p = -1;
                    if (ieq(one, "to")) p = 100;
                    else if (ieq(one, "from")) p = 0;
                    else if (!one.empty() && one.back() == '%') p = (float)std::atof(std::string(one.substr(0, one.size() - 1)).c_str());
                    if (p > pct) pct = p;
                    if (c2 >= sel.size()) break;
                    a = c2 + 1;
                }
                if (pct >= bestPct) { bestPct = pct; bestBlock = block.substr(e + 1, cl > e ? cl - e - 1 : 0); }
                i = cl + 1;
            }
            if (bestPct >= 0) {
                std::vector<Decl> decls;
                parseDeclarations(bestBlock, decls);
                sh.keyframesEnd[kname] = std::move(decls);
            }
            return;
        }
        if (name == "media") {
            pushMedia(rest);
            parseBlockContents(block, parentSel);
            popMedia();
        } else if (name == "supports") {
            if (evalSupports(rest)) parseBlockContents(block, parentSel);
        } else if (name == "layer" || name == "container" || name == "scope" || name == "-moz-document" ||
                   name == "document") {
            parseBlockContents(block, parentSel);
        }
        // @font-face, @keyframes, @page, @counter-style, @property, @font-feature-values, @starting-style: pomijane
    }

    void parseBlockContents(sv b, const std::string& parentSel) {
        if (!parentSel.empty()) {
            // wewnątrz reguły stylu (zagnieżdżanie): deklaracje odnoszą się do rodzica
            styleRule("&", b, parentSel);
            return;
        }
        parseList(b);
    }

    void parseList(sv b) {
        size_t i = 0, n = b.size();
        while (i < n) {
            while (i < n && (isWs(b[i]) || b[i] == ';')) i++;
            if (i >= n) break;
            // pozostałości HTML w <style>
            if (b.compare(i, 4, "<!--") == 0) { i += 4; continue; }
            if (b.compare(i, 3, "-->") == 0) { i += 3; continue; }
            if (b[i] == '}') { i++; continue; }   // nadmiarowy nawias
            if (b[i] == '@') {
                size_t e = scanTo(b, i, ";{}");
                if (e >= n || b[e] == ';') {
                    atRule(b.substr(i, e - i), sv(), false, std::string());
                    i = e + 1;
                    continue;
                }
                if (b[e] == '}') { i = e + 1; continue; }
                size_t cl = findClose(b, e);
                atRule(b.substr(i, e - i), b.substr(e + 1, cl > e ? cl - e - 1 : 0), true, std::string());
                i = cl + 1;
                continue;
            }
            size_t e = scanTo(b, i, "{;}");
            if (e >= n) break;
            if (b[e] != '{') { i = e + 1; continue; }   // błąd: śmieci bez bloku — pomiń
            size_t cl = findClose(b, e);
            styleRule(b.substr(i, e - i), b.substr(e + 1, cl > e ? cl - e - 1 : 0), std::string());
            i = cl + 1;
        }
    }
};

void buildIndex(ParsedSheet& sh) {
    for (uint32_t r = 0; r < sh.rules.size(); r++) {
        auto& rule = sh.rules[r];
        for (uint16_t si = 0; si < rule.sels.size() && si < 65535; si++) {
            const ComplexSel& cs = rule.sels[si];
            if (cs.pe == PseudoEl::Other) continue;
            uint32_t ei = (uint32_t)sh.entries.size();
            sh.entries.push_back(RuleEntry{r, si, cs.pe, cs.spec});
            const Compound& c = cs.parts[0];
            const std::string* id = nullptr;
            const std::string* cls = nullptr;
            const std::string* attr = nullptr;
            for (auto& ss : c.simples) {
                if (ss.kind == SimpleSel::Id && !id) id = &ss.name;
                else if (ss.kind == SimpleSel::Class) cls = &ss.name;   // ostatnia klasa (zwykle najbardziej szczegółowa)
                else if (ss.kind == SimpleSel::Attr && !attr) attr = &ss.name;
            }
            if (id) sh.byId[idHash(*id)].push_back(ei);
            else if (cls) sh.byClass[classHash(*cls)].push_back(ei);
            else if (!c.tag.empty()) sh.byTag[tagHash(c.tag)].push_back(ei);
            else if (attr) sh.byAttr[attrHash(*attr)].push_back(ei);
            else sh.universal.push_back(ei);
        }
    }
}

}  // namespace

std::shared_ptr<const ParsedSheet> parseSheet(const std::string& cssIn, const std::string& baseUrl) {
    auto sh = std::make_shared<ParsedSheet>();
    sh->baseUrl = baseUrl;
    sh->medias.emplace_back();
    std::string css = stripComments(cssIn);
    SheetParser p{*sh, css, {}, {}};
    p.parseList(css);
    // wartości deklaracji muszą przetrwać — Decl przechowuje std::string, więc css może zniknąć
    buildIndex(*sh);
    return sh;
}

// ------------------------------------------------------------ LRU cache
namespace {
struct CacheEntry {
    uint64_t key;
    size_t len;
    std::shared_ptr<const ParsedSheet> sheet;
};
std::mutex g_cacheMu;
std::list<CacheEntry> g_cache;
}  // namespace

std::shared_ptr<const ParsedSheet> getSheet(const std::string& css, const std::string& baseUrl) {
    uint64_t key = hashStr(css, 1) ^ (hashStr(baseUrl, 2) * 31);
    {
        std::lock_guard<std::mutex> lk(g_cacheMu);
        for (auto it = g_cache.begin(); it != g_cache.end(); ++it) {
            if (it->key == key && it->len == css.size()) {
                g_cache.splice(g_cache.begin(), g_cache, it);
                return g_cache.front().sheet;
            }
        }
    }
    auto sh = parseSheet(css, baseUrl);
    std::lock_guard<std::mutex> lk(g_cacheMu);
    g_cache.push_front(CacheEntry{key, css.size(), sh});
    while (g_cache.size() > 32) g_cache.pop_back();
    return sh;
}

}  // namespace css

std::vector<std::string> StyleEngine::findImports(const std::string& cssText, const std::string& baseUrl) {
    return css::getSheet(cssText, baseUrl)->imports;
}

}  // namespace gm
