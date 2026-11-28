// CZO Engine — CSS: kaskada i obliczanie stylów (StyleEngine::computeStyles).
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include "css_internal.h"

namespace gm {

namespace css {

namespace {

// ------------------------------------------------------------ ancestor Bloom filter
struct AncestorFilter {
    static const uint32_t kBits = 1u << 14;
    uint16_t counts[kBits];
    AncestorFilter() { memset(counts, 0, sizeof(counts)); }
    void add(uint32_t h) { counts[h & (kBits - 1)]++; counts[(h >> 14) & (kBits - 1)]++; }
    void remove(uint32_t h) { counts[h & (kBits - 1)]--; counts[(h >> 14) & (kBits - 1)]--; }
    bool mayContain(uint32_t h) const { return counts[h & (kBits - 1)] && counts[(h >> 14) & (kBits - 1)]; }
};

// Rozbija atrybut class na unikalne nazwy.
void splitClasses(const std::string* cls, std::vector<sv>& out) {
    out.clear();
    if (!cls) return;
    const std::string& s = *cls;
    size_t i = 0, n = s.size();
    while (i < n) {
        while (i < n && isWs(s[i])) i++;
        size_t j = i;
        while (j < n && !isWs(s[j])) j++;
        if (j > i) {
            sv c(s.data() + i, j - i);
            bool dup = false;
            for (auto& o : out) if (o == c) { dup = true; break; }
            if (!dup) out.push_back(c);
        }
        i = j;
    }
}

struct SheetRef {
    std::shared_ptr<const ParsedSheet> sheet;
    std::vector<char> mediaOk;   // per ParsedSheet::medias
    std::vector<char> ruleHasImportant;
    bool userAgent = false;
    bool extra = false;   // extraCss (filtry reklam): !important wygrywa ze wszystkim
};

struct Matched {
    uint64_t key;          // level<<56 | spec<<24 ... (patrz makeKey)
    const StyleRule* rule;
    bool important;
    const std::string* base;   // baseUrl arkusza (dla url(...))
};

inline uint64_t makeKey(int level, uint32_t spec, uint32_t sheetIdx, uint32_t ruleIdx) {
    // level: 3 bity, spec: 30 bitów (a,b,c po 10), sheet: 8 bitów, rule: 23 bity
    uint64_t sp = std::min<uint32_t>(spec, (1u << 30) - 1);
    return (uint64_t(level) << 61) | (sp << 31) | (uint64_t(std::min<uint32_t>(sheetIdx, 255)) << 23) |
           uint64_t(std::min<uint32_t>(ruleIdx, (1u << 23) - 1));
}

enum Level { L_UA = 0, L_Hint = 1, L_Author = 2, L_Inline = 3, L_AuthorImp = 4, L_InlineImp = 5, L_UAImp = 6 };

using CustomMap = std::map<std::string, std::string>;

struct Engine {
    Document& doc;
    const StyleOptions& opt;
    std::vector<SheetRef> sheets;
    MatchCtx mc;
    AncestorFilter* bloom;
    ComputedStyle initial;
    float rootFontSize = 16.f;
    std::string baseUrl;

    // bufory wielokrotnego użytku
    std::vector<sv> classes;
    std::vector<uint32_t> cand;

    Engine(Document& d, const StyleOptions& o) : doc(d), opt(o) {}

    void addSheet(const std::string& css, const std::string& base, bool ua, bool extra = false) {
        SheetRef r;
        r.sheet = getSheet(css, base);
        r.userAgent = ua;
        r.extra = extra;
        r.mediaOk.resize(r.sheet->medias.size());
        for (size_t i = 0; i < r.sheet->medias.size(); i++) {
            bool ok = true;
            for (auto& q : r.sheet->medias[i]) if (!evalMediaList(q, opt)) { ok = false; break; }
            r.mediaOk[i] = ok;
        }
        r.ruleHasImportant.resize(r.sheet->rules.size());
        for (size_t i = 0; i < r.sheet->rules.size(); i++) {
            char h = 0;
            for (auto& d : r.sheet->rules[i].decls) if (d.important) { h = 1; break; }
            r.ruleHasImportant[i] = h;
        }
        sheets.push_back(std::move(r));
    }

    bool bloomOk(const ComplexSel& cs) const {
        for (uint8_t i = 0; i < cs.nAnc; i++) if (!bloom->mayContain(cs.anc[i])) return false;
        return true;
    }

    // Zbiera pasujące reguły dla elementu (i pseudo-elementów).
    void collect(const Node* e, std::vector<Matched>& out, std::vector<Matched>& before, std::vector<Matched>& after) {
        const std::string* id = e->attr("id");
        splitClasses(e->attr("class"), classes);
        uint32_t th = tagHash(e->tag);
        for (uint32_t si = 0; si < sheets.size(); si++) {
            const SheetRef& sr = sheets[si];
            const ParsedSheet& sh = *sr.sheet;
            cand.clear();
            auto addBucket = [&](const std::unordered_map<uint32_t, std::vector<uint32_t>>& m, uint32_t h) {
                auto it = m.find(h);
                if (it != m.end()) cand.insert(cand.end(), it->second.begin(), it->second.end());
            };
            if (id && !id->empty()) addBucket(sh.byId, idHash(*id));
            for (auto c : classes) addBucket(sh.byClass, classHash(c));
            addBucket(sh.byTag, th);
            if (!sh.byAttr.empty())
                for (auto& a : e->attrs) addBucket(sh.byAttr, attrHash(a.first));
            cand.insert(cand.end(), sh.universal.begin(), sh.universal.end());
            for (uint32_t ei : cand) {
                const RuleEntry& en = sh.entries[ei];
                const StyleRule& rule = sh.rules[en.rule];
                if (!sr.mediaOk[rule.media]) continue;
                const ComplexSel& cs = rule.sels[en.sel];
                if (!bloomOk(cs)) continue;
                if (!matchComplex(cs, e, mc)) continue;
                std::vector<Matched>& dst = en.pe == PseudoEl::Before ? before : en.pe == PseudoEl::After ? after : out;
                int lvN = sr.userAgent ? L_UA : L_Author;
                int lvI = (sr.userAgent || sr.extra) ? L_UAImp : L_AuthorImp;
                dst.push_back(Matched{makeKey(lvN, en.spec, si, en.rule), &rule, false, &sh.baseUrl});
                if (sr.ruleHasImportant[en.rule]) dst.push_back(Matched{makeKey(lvI, en.spec, si, en.rule), &rule, true, &sh.baseUrl});
            }
        }
        auto srt = [](std::vector<Matched>& v) {
            std::sort(v.begin(), v.end(), [](const Matched& a, const Matched& b) { return a.key < b.key; });
            // duplikaty (ta sama reguła z kilku selektorów) — zostaw ostatni o najwyższej specyficzności
        };
        srt(out);
        if (!before.empty()) srt(before);
        if (!after.empty()) srt(after);
    }
};

// ------------------------------------------------------------ var()
bool substituteVars(sv in, const CustomMap* vars, std::string& out, int depth) {
    if (depth > 24) return false;
    size_t i = 0;
    out.clear();
    out.reserve(in.size());
    while (i < in.size()) {
        size_t p = in.find("var(", i);
        if (p == sv::npos) { out.append(in.data() + i, in.size() - i); break; }
        if (p > 0 && (isNameChar(in[p - 1]))) {
            out.append(in.data() + i, p + 4 - i);
            i = p + 4;
            continue;
        }
        out.append(in.data() + i, p - i);
        size_t cl = findClose(in, p + 3);
        if (cl >= in.size()) return false;
        sv inner = in.substr(p + 4, cl - p - 4);
        size_t comma = sv::npos;
        for (size_t k = 0; k < inner.size(); k++) {
            if (inner[k] == '(') { k = findClose(inner, k); continue; }
            if (inner[k] == ',') { comma = k; break; }
        }
        std::string name(trimv(comma == sv::npos ? inner : inner.substr(0, comma)));
        const std::string* val = nullptr;
        if (vars) {
            auto it = vars->find(name);
            if (it != vars->end()) val = &it->second;
        }
        std::string rep;
        if (val && !trimv(*val).empty() && !ieq(trimv(*val), "initial")) {
            if (!substituteVars(*val, vars, rep, depth + 1)) return false;
        } else if (comma != sv::npos) {
            if (!substituteVars(inner.substr(comma + 1), vars, rep, depth + 1)) return false;
            // pusty fallback jest prawidłowy
        } else return false;
        out += trimv(rep);
        i = cl + 1;
    }
    return true;
}

// ------------------------------------------------------------ presentational hints
std::string attrLen(const std::string& v, bool allowPct = true) {
    sv s = trimv(v);
    float f;
    size_t n = parseNumber(s, f);
    if (n == 0 || f < 0) return std::string();
    char buf[32];
    if (allowPct && n < s.size() && s[n] == '%') snprintf(buf, sizeof(buf), "%g%%", f);
    else snprintf(buf, sizeof(buf), "%gpx", f);
    return buf;
}

void hint(std::vector<Decl>& out, int prop, std::string value) {
    if (value.empty()) return;
    Decl d;
    d.prop = (uint16_t)prop;
    d.value = std::move(value);
    out.push_back(std::move(d));
}

std::string legacyColor(const std::string& v) {
    sv s = trimv(v);
    if (s.empty()) return std::string();
    Color c;
    if (parseColorV(s, c, Color{}, false)) return std::string(s);
    // "ff0000" bez '#'
    bool hex = s.size() == 6 || s.size() == 3;
    for (char ch : s) if (!isHex(ch)) hex = false;
    if (hex) return "#" + std::string(s);
    return std::string();
}

const Node* ancestorTable(const Node* e) {
    for (const Node* p = e->parent; p; p = p->parent)
        if (p->isElement() && p->tag == "table") return p;
    return nullptr;
}

void presentationalHints(const Node* e, std::vector<Decl>& out) {
    const std::string& t = e->tag;
    if (e->attrs.empty()) return;
    auto A = [&](const char* n) { return e->attr(n); };
    if (const std::string* bg = A("bgcolor")) hint(out, P_BackgroundColor, legacyColor(*bg));
    if (const std::string* bgi = A("background")) {
        if (t == "body" || t == "table" || t == "td" || t == "th" || t == "tr")
            hint(out, P_BackgroundImage, "url(\"" + *bgi + "\")");
    }
    if (t == "font") {
        if (const std::string* c = A("color")) hint(out, P_Color, legacyColor(*c));
        if (const std::string* f = A("face")) hint(out, P_FontFamily, *f);
        if (const std::string* sz = A("size")) {
            sv s = trimv(*sz);
            float n;
            size_t l = parseNumber(s, n);
            if (l > 0) {
                int v = int(n);
                if (s[0] == '+' || s[0] == '-') v = 3 + v;
                v = std::max(1, std::min(7, v));
                static const char* kSizes[] = {"x-small", "small", "medium", "large", "x-large", "xx-large", "xxx-large"};
                hint(out, P_FontSize, kSizes[v - 1]);
            }
        }
    }
    if (t == "body") {
        if (const std::string* c = A("text")) hint(out, P_Color, legacyColor(*c));
        if (const std::string* m = A("marginwidth")) { hint(out, P_MarginLeft, attrLen(*m)); hint(out, P_MarginRight, attrLen(*m)); }
        if (const std::string* m = A("marginheight")) { hint(out, P_MarginTop, attrLen(*m)); hint(out, P_MarginBottom, attrLen(*m)); }
        if (const std::string* m = A("leftmargin")) hint(out, P_MarginLeft, attrLen(*m));
        if (const std::string* m = A("rightmargin")) hint(out, P_MarginRight, attrLen(*m));
        if (const std::string* m = A("topmargin")) hint(out, P_MarginTop, attrLen(*m));
        if (const std::string* m = A("bottommargin")) hint(out, P_MarginBottom, attrLen(*m));
    }
    bool sized = t == "img" || t == "table" || t == "td" || t == "th" || t == "iframe" || t == "video" ||
                 t == "canvas" || t == "embed" || t == "object" || t == "col" || t == "colgroup" || t == "svg" ||
                 t == "hr" || t == "tr" || t == "applet" || t == "marquee" || t == "picture" ||
                 (t == "input" && ieq(e->attrOr("type"), "image"));
    if (sized) {
        if (const std::string* w = A("width")) {
            std::string v = attrLen(*w);
            if (!v.empty() && !(t == "td" || t == "th") ) hint(out, P_Width, v);
            else if (!v.empty() && v != "0px") hint(out, P_Width, v);
        }
        if (t != "hr" && t != "col" && t != "colgroup") {
            if (const std::string* h = A("height")) {
                std::string v = attrLen(*h);
                if (!v.empty() && !(t == "td" || t == "th" || t == "tr") ) hint(out, P_Height, v);
                else if (!v.empty() && v != "0px") hint(out, P_Height, v);
            }
        }
    }
    if (const std::string* al = A("align")) {
        std::string a = lowerStr(trimv(*al));
        if (t == "table") {
            if (a == "center") { hint(out, P_MarginLeft, "auto"); hint(out, P_MarginRight, "auto"); }
            else if (a == "left" || a == "right") hint(out, P_Float, a);
        } else if (t == "img" || t == "object" || t == "embed" || t == "iframe" || t == "input" || t == "applet") {
            if (a == "left" || a == "right") hint(out, P_Float, a);
            else if (a == "middle" || a == "absmiddle" || a == "center") hint(out, P_VerticalAlign, "middle");
            else if (a == "top" || a == "texttop") hint(out, P_VerticalAlign, "top");
            else if (a == "bottom" || a == "baseline" || a == "absbottom") hint(out, P_VerticalAlign, "baseline");
        } else if (t == "hr") {
            if (a == "left") { hint(out, P_MarginLeft, "0"); hint(out, P_MarginRight, "auto"); }
            else if (a == "right") { hint(out, P_MarginLeft, "auto"); hint(out, P_MarginRight, "0"); }
        } else if (t == "caption") {
            if (a == "left" || a == "right" || a == "center") hint(out, P_TextAlign, a);
        } else if (t == "div" || t == "p" || t == "td" || t == "th" || t == "tr" || t == "thead" || t == "tbody" ||
                   t == "tfoot" || t == "h1" || t == "h2" || t == "h3" || t == "h4" || t == "h5" || t == "h6" ||
                   t == "legend" || t == "center" || t == "section" || t == "col") {
            if (a == "center" || a == "middle") hint(out, P_TextAlign, "center");
            else if (a == "left" || a == "right" || a == "justify") hint(out, P_TextAlign, a);
        }
    }
    if (const std::string* va = A("valign")) {
        if (t == "td" || t == "th" || t == "tr" || t == "tbody" || t == "thead" || t == "tfoot" || t == "col") {
            std::string a = lowerStr(trimv(*va));
            if (a == "top" || a == "middle" || a == "bottom" || a == "baseline") hint(out, P_VerticalAlign, a);
        }
    }
    if ((t == "td" || t == "th") && e->hasAttr("nowrap")) hint(out, P_WhiteSpace, "nowrap");
    if (t == "table") {
        if (const std::string* b = A("border")) {
            sv bv = trimv(*b);
            float n = 1;
            if (bv.empty() || parseNumber(bv, n) > 0) {
                if (n > 0) {
                    char buf[48];
                    snprintf(buf, sizeof(buf), "%gpx outset gray", n);
                    hint(out, P_Border, buf);
                }
            }
        }
        if (const std::string* bc = A("bordercolor")) hint(out, P_BorderColor, legacyColor(*bc));
    }
    if (t == "td" || t == "th") {
        if (const Node* tb = ancestorTable(e)) {
            if (const std::string* b = tb->attr("border")) {
                float n = 1;
                sv bv = trimv(*b);
                if (bv.empty() || (parseNumber(bv, n) > 0 && n > 0)) hint(out, P_Border, "1px inset gray");
            }
            if (const std::string* cp = tb->attr("cellpadding")) hint(out, P_Padding, attrLen(*cp, false));
        }
    }
    if (t == "img" || t == "object" || t == "embed" || t == "applet") {
        if (const std::string* hs = A("hspace")) { std::string v = attrLen(*hs); hint(out, P_MarginLeft, v); hint(out, P_MarginRight, v); }
        if (const std::string* vs = A("vspace")) { std::string v = attrLen(*vs); hint(out, P_MarginTop, v); hint(out, P_MarginBottom, v); }
        if (t == "img") {
            if (const std::string* b = A("border")) {
                std::string v = attrLen(*b, false);
                if (!v.empty()) hint(out, P_Border, v + " solid");
            }
        }
    }
    if (t == "hr") {
        if (const std::string* c = A("color")) {
            std::string col = legacyColor(*c);
            if (!col.empty()) { hint(out, P_BorderColor, col); hint(out, P_BackgroundColor, col); }
        }
        if (e->hasAttr("noshade")) { hint(out, P_BorderStyle, "solid"); hint(out, P_BackgroundColor, "gray"); }
        if (const std::string* sz = A("size")) {
            float n;
            if (parseNumber(trimv(*sz), n) > 0 && n > 1) {
                char buf[32];
                snprintf(buf, sizeof(buf), "%gpx", n - 2 > 0 ? n - 2 : 0);
                hint(out, P_Height, buf);
            }
        }
    }
    if (t == "ul" || t == "ol" || t == "li") {
        if (const std::string* ty = A("type")) {
            const std::string& v = *ty;
            const char* ls = nullptr;
            if (v == "1") ls = "decimal";
            else if (v == "a") ls = "lower-alpha";
            else if (v == "A") ls = "upper-alpha";
            else if (v == "i") ls = "lower-roman";
            else if (v == "I") ls = "upper-roman";
            else if (ieq(v, "disc")) ls = "disc";
            else if (ieq(v, "circle")) ls = "circle";
            else if (ieq(v, "square")) ls = "square";
            else if (ieq(v, "none")) ls = "none";
            if (ls) hint(out, P_ListStyleType, ls);
        }
    }
    if (t == "pre" && (e->hasAttr("wrap"))) hint(out, P_WhiteSpace, "pre-wrap");
    if ((t == "input" || t == "textarea" || t == "select") ) {
        // size/cols — przybliżona szerokość
        if (t == "input") {
            if (const std::string* sz = A("size")) {
                float n;
                std::string ty = lowerStr(e->attrOr("type", "text"));
                if ((ty == "text" || ty == "search" || ty == "email" || ty == "url" || ty == "password" || ty == "tel" ||
                     ty == "number") && parseNumber(trimv(*sz), n) > 0 && n > 0) {
                    char buf[32];
                    snprintf(buf, sizeof(buf), "%gpx", std::min(n, 200.f) * 7.f + 4.f);
                    hint(out, P_Width, buf);
                }
            }
        } else if (t == "textarea") {
            float n;
            if (const std::string* cols = A("cols")) if (parseNumber(trimv(*cols), n) > 0 && n > 0) {
                char buf[32]; snprintf(buf, sizeof(buf), "%gpx", std::min(n, 300.f) * 7.f + 4.f); hint(out, P_Width, buf);
            }
            if (const std::string* rows = A("rows")) if (parseNumber(trimv(*rows), n) > 0 && n > 0) {
                char buf[32]; snprintf(buf, sizeof(buf), "%gpx", std::min(n, 200.f) * 16.f + 4.f); hint(out, P_Height, buf);
            }
        }
    }
}

// ------------------------------------------------------------ cascade application

bool isWideKeyword(sv v, int& kw) {
    if (ieq(v, "inherit")) { kw = 1; return true; }
    if (ieq(v, "initial")) { kw = 2; return true; }
    if (ieq(v, "unset")) { kw = 3; return true; }
    if (ieq(v, "revert") || ieq(v, "revert-layer")) { kw = 3; return true; }
    return false;
}

struct ElemCascade {
    ComputedStyle& s;
    ApplyCtx& c;
    const CustomMap* vars;
    std::string tmp;

    void applyDecl(const Decl& d) {
        sv v = d.value;
        if (v.find("var(") != sv::npos) {
            if (!substituteVars(v, vars, tmp, 0)) {
                // nieprawidłowe w czasie obliczania => unset
                unset(d.prop);
                return;
            }
            v = tmp;
            if (trimv(v).empty()) { unset(d.prop); return; }
        }
        int kw;
        if (isWideKeyword(trimv(v), kw)) {
            if (kw == 3) { unset(d.prop); return; }
            if (kw == 1) { if (c.parent) copyProp(d.prop, s, *c.parent, c, true); else copyProp(d.prop, s, *c.initial, c, false); return; }
            copyProp(d.prop, s, *c.initial, c, false);
            return;
        }
        applyProp(s, d.prop, v, c);
    }

    void unset(int prop) {
        if (prop == P_All) {
            for (int p = P_Display; p < P_Count; p++) {
                if (p == P_Content) continue;
                unset(p);
            }
            return;
        }
        if (propInherited(prop) && c.parent) copyProp(prop, s, *c.parent, c, true);
        else copyProp(prop, s, *c.initial, c, false);
    }
};

void inheritFrom(ComputedStyle& s, const ComputedStyle& p) {
    s.color = p.color;
    s.fontFamily = p.fontFamily;
    s.fontSize = p.fontSize;
    s.fontWeight = p.fontWeight;
    s.italic = p.italic;
    s.lineHeight = p.lineHeight;
    s.textAlign = p.textAlign;
    s.whiteSpace = p.whiteSpace;
    s.textTransform = p.textTransform;
    s.letterSpacing = p.letterSpacing;
    s.wordSpacing = p.wordSpacing;
    s.textIndent = p.textIndent;
    s.visible = p.visible;
    s.listStyle = p.listStyle;
    s.listInside = p.listInside;
    // text-decoration nie jest dziedziczone w CSS, ale jest propagowane do potomków w linii —
    // w naszym modelu tekst używa stylu rodzica, więc przenosimy flagi.
    s.underline = p.underline;
    s.lineThrough = p.lineThrough;
    s.overline = p.overline;
}

Display blockify(Display d) {
    switch (d) {
        case Display::Inline: case Display::InlineBlock: case Display::TableRowGroup: case Display::TableHeaderGroup:
        case Display::TableFooterGroup: case Display::TableRow: case Display::TableCell: case Display::TableCaption:
        case Display::TableColumn: case Display::TableColumnGroup:
            return Display::Block;
        case Display::InlineFlex: return Display::Flex;
        case Display::InlineTable: return Display::Table;
        default: return d;
    }
}

struct NodeState {
    float lhFactor = -1;
    std::shared_ptr<const CustomMap> vars;
    Display containerDisplay = Display::Block;   // display najbliższego przodka nie-contents
};

struct Walker {
    Engine& eng;
    std::vector<Matched> matched, before, after;
    std::vector<Decl> hints, inlineDecls;
    std::vector<const Decl*> phase2;

    explicit Walker(Engine& e) : eng(e) {}

    // Sygnatura do współdzielenia stylu z poprzednim rodzeństwem.
    struct Share {
        const Node* parent = nullptr;
        std::string tag;
        std::vector<const StyleRule*> rules;
        std::vector<bool> imp;
        std::shared_ptr<ComputedStyle> style;
        float lhFactor = -1;
        std::shared_ptr<const CustomMap> vars;
    };

    void applyList(ElemCascade& ec, const std::vector<Matched>& list, const std::vector<Decl>& hintsV,
                   const std::vector<Decl>& inl, bool phase1) {
        // Kolejność poziomów: UA, hints, author, inline, author!imp, inline!imp, UA!imp
        size_t mi = 0;
        const std::string* docBase = ec.c.baseUrl;
        auto runMatched = [&](int levelLimit) {
            while (mi < list.size() && int(list[mi].key >> 61) <= levelLimit) {
                const Matched& m = list[mi++];
                ec.c.baseUrl = m.base->empty() ? docBase : m.base;
                for (auto& d : m.rule->decls) {
                    if (d.important != m.important || d.prop == P_Custom || d.prop == P_Content) continue;
                    if (propPhase1(d.prop) != phase1) continue;
                    ec.applyDecl(d);
                }
            }
        };
        runMatched(L_UA);
        ec.c.baseUrl = docBase;
        for (auto& d : hintsV) if (propPhase1(d.prop) == phase1) ec.applyDecl(d);
        runMatched(L_Author);
        ec.c.baseUrl = docBase;
        for (auto& d : inl) if (!d.important && d.prop != P_Custom && propPhase1(d.prop) == phase1) ec.applyDecl(d);
        runMatched(L_AuthorImp);
        ec.c.baseUrl = docBase;
        for (auto& d : inl) if (d.important && d.prop != P_Custom && propPhase1(d.prop) == phase1) ec.applyDecl(d);
        runMatched(L_UAImp);
        ec.c.baseUrl = docBase;
        // 'all' wpływa na obie fazy — w fazie 2 dla właściwości nie z fazy 1 (obsługiwane przez copyProp(P_All))
    }

    std::shared_ptr<const CustomMap> customProps(const std::vector<Matched>& list, const std::vector<Decl>& inl,
                                                 const std::shared_ptr<const CustomMap>& parentVars) {
        bool any = false;
        for (auto& m : list) for (auto& d : m.rule->decls) if (d.prop == P_Custom) { any = true; break; }
        for (auto& d : inl) if (d.prop == P_Custom) any = true;
        if (!any) return parentVars;
        auto map = std::make_shared<CustomMap>(parentVars ? *parentVars : CustomMap());
        auto setVar = [&](const Decl& d) {
            int kw;
            sv v = trimv(d.value);
            if (isWideKeyword(v, kw)) {
                if (kw == 2) map->erase(d.name);
                else if (parentVars) {
                    auto it = parentVars->find(d.name);
                    if (it != parentVars->end()) (*map)[d.name] = it->second; else map->erase(d.name);
                } else map->erase(d.name);
                return;
            }
            (*map)[d.name] = d.value;
        };
        // kolejność kaskady: normalne, potem !important
        for (int pass = 0; pass < 2; pass++) {
            size_t mi = 0;
            bool imp = pass == 1;
            auto run = [&](int lim) {
                while (mi < list.size() && int(list[mi].key >> 61) <= lim) {
                    const Matched& m = list[mi++];
                    if (m.important != imp) continue;
                    for (auto& d : m.rule->decls) if (d.prop == P_Custom && d.important == imp) setVar(d);
                }
            };
            if (!imp) {
                run(L_Author);
                for (auto& d : inl) if (d.prop == P_Custom && !d.important) setVar(d);
            } else {
                run(L_AuthorImp);
                for (auto& d : inl) if (d.prop == P_Custom && d.important) setVar(d);
                run(L_UAImp);
            }
        }
        // rozwiąż var() wewnątrz wartości zmiennych (z ochroną przed cyklami)
        bool hasRefs = false;
        for (auto& kv : *map) if (kv.second.find("var(") != std::string::npos) { hasRefs = true; break; }
        if (hasRefs) {
            CustomMap resolved;
            for (auto& kv : *map) {
                if (kv.second.find("var(") == std::string::npos) { resolved.emplace(kv.first, kv.second); continue; }
                std::string out;
                if (substituteVars(kv.second, map.get(), out, 0)) resolved.emplace(kv.first, out);
            }
            *map = std::move(resolved);
        }
        return map;
    }

    void pseudoContent(const Node* e, const std::vector<Matched>& list, const CustomMap* vars, bool& has,
                       std::string& content) {
        has = false;
        content.clear();
        if (list.empty()) return;
        const Decl* win = nullptr;
        bool hidden = false;
        for (auto& m : list) {
            for (auto& d : m.rule->decls) {
                if (d.important != m.important) continue;
                if (d.prop == P_Content) win = &d;
                else if (d.prop == P_Display) hidden = ieq(trimv(d.value), "none");
            }
        }
        if (!win || hidden) return;
        std::string tmp;
        sv v = win->value;
        if (v.find("var(") != sv::npos) {
            if (!substituteVars(v, vars, tmp, 0)) return;
            v = tmp;
        }
        std::string out;
        if (!parseContent(v, e, out)) return;
        has = true;
        content = std::move(out);
    }

    /// Stan końcowy animacji: z ostatniej klatki @keyframes bierzemy opacity i visibility (CZO nie animuje).
    void applyAnimationEnd(ElemCascade& ec) {
        std::string names = ec.s.animationNames;
        size_t p = 0;
        while (p <= names.size()) {
            size_t q = names.find(',', p);
            if (q == std::string::npos) q = names.size();
            std::string nm = names.substr(p, q - p);
            const std::vector<Decl>* found = nullptr;
            for (auto& sr : eng.sheets) {   // późniejszy arkusz wygrywa
                auto it = sr.sheet->keyframesEnd.find(nm);
                if (it != sr.sheet->keyframesEnd.end()) found = &it->second;
            }
            if (found)
                for (auto& d : *found)
                    if (d.prop == P_Opacity || d.prop == P_Visibility) ec.applyDecl(d);
            p = q + 1;
        }
    }

    void finalize(ComputedStyle& s, ApplyCtx& c, const NodeState& parentState, bool isRoot) {
        resolveLineHeight(s, c);
        BorderSide* b[4] = {&s.borderTop, &s.borderRight, &s.borderBottom, &s.borderLeft};
        for (int i = 0; i < 4; i++) {
            if (!c.bcSet[i]) b[i]->color = s.color;
            if (!c.bwSet[i]) b[i]->width = 3;
            if (b[i]->style == BorderStyle::None) b[i]->width = 0;
        }
        if (c.radiusPct >= 0 && s.width.unit == Length::Px) s.borderRadius = s.width.value * c.radiusPct / 100.f;
        // blockifikacja
        if (s.position == Position::Absolute || s.position == Position::Fixed) s.floatMode = FloatMode::None;
        if (s.display != Display::None && s.display != Display::Contents) {
            bool blockify = isRoot || s.floatMode != FloatMode::None || s.position == Position::Absolute ||
                            s.position == Position::Fixed;
            Display pd = parentState.containerDisplay;
            if (pd == Display::Flex || pd == Display::InlineFlex || pd == Display::Grid) blockify = true;
            if (blockify) s.display = blockify ? css::blockify(s.display) : s.display;
        } else if (isRoot && s.display == Display::Contents) {
            s.display = Display::Block;
        }
        if (s.display == Display::ListItem && s.floatMode == FloatMode::None) {}
    }

    void visit(Node* e, const std::shared_ptr<ComputedStyle>& parentStyle, const NodeState& ps, Share& prev) {
        matched.clear(); before.clear(); after.clear();
        eng.collect(e, matched, before, after);
        hints.clear();
        presentationalHints(e, hints);
        inlineDecls.clear();
        if (const std::string* st = e->attr("style")) parseDeclarations(*st, inlineDecls);

        bool isRoot = e->parent && e->parent->type == NodeType::Document;
        bool shareable = hints.empty() && inlineDecls.empty() && before.empty() && after.empty() && !isRoot;
        std::shared_ptr<ComputedStyle> style;
        NodeState ns;
        if (shareable && prev.style && prev.parent == e->parent && prev.tag == e->tag &&
            prev.rules.size() == matched.size()) {
            bool same = true;
            for (size_t i = 0; i < matched.size(); i++)
                if (prev.rules[i] != matched[i].rule || prev.imp[i] != matched[i].important) { same = false; break; }
            if (same) {
                style = prev.style;
                ns.lhFactor = prev.lhFactor;
                ns.vars = prev.vars;
            }
        }
        if (!style) {
            style = std::make_shared<ComputedStyle>(eng.initial);
            ComputedStyle& s = *style;
            const ComputedStyle* parent = parentStyle.get();
            if (parent) inheritFrom(s, *parent);
            ApplyCtx c;
            c.parent = parent;
            c.initial = &eng.initial;
            c.opt = &eng.opt;
            c.baseUrl = &eng.baseUrl;
            c.rootFontSize = isRoot ? 16.f : eng.rootFontSize;
            c.parentLhFactor = ps.lhFactor;
            c.lhFactor = ps.lhFactor;
            ns.vars = customProps(matched, inlineDecls, ps.vars);
            ElemCascade ec{s, c, ns.vars.get(), {}};
            applyList(ec, matched, hints, inlineDecls, true);
            // line-height zależy od font-size — rozwiąż teraz, by 'lh' i em były spójne
            applyList(ec, matched, hints, inlineDecls, false);
            finalize(s, c, ps, isRoot);
            if (!s.animationNames.empty()) applyAnimationEnd(ec);
            ns.lhFactor = c.lhFactor;
            pseudoContent(e, before, ns.vars.get(), s.hasBefore, s.beforeContent);
            pseudoContent(e, after, ns.vars.get(), s.hasAfter, s.afterContent);
            if (isRoot) eng.rootFontSize = s.fontSize;
            if (shareable) {
                prev.parent = e->parent;
                prev.tag = e->tag;
                prev.rules.clear();
                prev.imp.clear();
                for (auto& m : matched) { prev.rules.push_back(m.rule); prev.imp.push_back(m.important); }
                prev.style = style;
                prev.lhFactor = ns.lhFactor;
                prev.vars = ns.vars;
            } else {
                prev.style.reset();
            }
        }
        e->style = style;
        ns.containerDisplay = style->display == Display::Contents ? ps.containerDisplay : style->display;

        // dzieci
        if (e->children.empty()) return;
        uint32_t hashes[64];
        int nh = 0;
        hashes[nh++] = tagHash(e->tag);
        if (const std::string* id = e->attr("id")) if (!id->empty()) hashes[nh++] = idHash(*id);
        {
            std::vector<sv> cls;
            splitClasses(e->attr("class"), cls);
            for (auto c : cls) { if (nh >= 64) break; hashes[nh++] = classHash(c); }
        }
        for (int i = 0; i < nh; i++) eng.bloom->add(hashes[i]);
        Share childPrev;
        for (auto& ch : e->children) {
            Node* n = ch.get();
            if (n->isElement()) visit(n, style, ns, childPrev);
            else n->style = style;
        }
        for (int i = 0; i < nh; i++) eng.bloom->remove(hashes[i]);
    }
};

}  // namespace
}  // namespace css

void StyleEngine::computeStyles(Document& doc, const std::vector<StyleSheetInput>& sheets, const StyleOptions& opt) {
    using namespace css;
    Engine eng(doc, opt);
    eng.baseUrl = doc.baseUrl.empty() ? doc.url : doc.baseUrl;
    std::unique_ptr<AncestorFilter> bloom(new AncestorFilter());
    eng.bloom = bloom.get();
    bool haveUA = false;
    for (auto& sh : sheets) if (sh.userAgent) haveUA = true;
    if (!haveUA) eng.addSheet(userAgentCss(), std::string(), true);
    if (opt.scriptingEnabled) {
        static const std::string kScriptOn = "noscript { display: none !important }";
        eng.addSheet(kScriptOn, std::string(), true);
    }
    for (auto& sh : sheets) {
        if (!sh.userAgent) continue;
        if (!evalMediaList(sh.media, opt)) continue;
        eng.addSheet(sh.css, sh.baseUrl, true);
    }
    for (auto& sh : sheets) {
        if (sh.userAgent) continue;
        if (!evalMediaList(sh.media, opt)) continue;
        if (sh.css.empty()) continue;
        eng.addSheet(sh.css, sh.baseUrl.empty() ? eng.baseUrl : sh.baseUrl, false);
    }
    if (!opt.extraCss.empty()) eng.addSheet(opt.extraCss, eng.baseUrl, false, true);

    auto docStyle = std::make_shared<ComputedStyle>();
    docStyle->display = Display::Block;
    doc.style = docStyle;
    Walker w(eng);
    NodeState root;
    root.containerDisplay = Display::Block;
    Walker::Share prev;
    for (auto& ch : doc.children) {
        Node* n = ch.get();
        if (n->isElement()) w.visit(n, nullptr, root, prev);
        else n->style = docStyle;
    }
}

}  // namespace gm
