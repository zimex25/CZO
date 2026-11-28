// CZO Engine — layout: budowa drzewa pudełek z DOM + pomocnicze funkcje tekstowe/URL.
#include <cstdlib>
#include <cstring>
#include <cctype>
#include "layout_internal.h"

namespace gm {
namespace lay {

// ------------------------------------------------------------------ UTF-8
uint32_t utf8Next(std::string_view s, size_t& i) {
    unsigned char c = (unsigned char)s[i];
    if (c < 0x80) { ++i; return c; }
    int n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (n == 0) { ++i; return 0xFFFD; }
    uint32_t cp = n == 3 ? (c & 7u) : n == 2 ? (c & 15u) : (c & 31u);
    size_t j = i + 1;
    for (int k = 0; k < n; ++k) {
        if (j >= s.size() || ((unsigned char)s[j] & 0xC0) != 0x80) { i = j; return 0xFFFD; }
        cp = (cp << 6) | ((unsigned char)s[j] & 63u);
        ++j;
    }
    i = j;
    return cp;
}

static void utf8Append(std::string& o, uint32_t cp) {
    if (cp < 0x80) o += (char)cp;
    else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 63)); }
    else if (cp < 0x10000) {
        o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 63)); o += (char)(0x80 | (cp & 63));
    } else {
        o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 63));
        o += (char)(0x80 | ((cp >> 6) & 63)); o += (char)(0x80 | (cp & 63));
    }
}

size_t utf8Count(std::string_view s) {
    size_t n = 0;
    for (char ch : s) if (((unsigned char)ch & 0xC0) != 0x80) ++n;
    return n;
}

static uint32_t upperCp(uint32_t c) {
    if (c < 0x80) return (c >= 'a' && c <= 'z') ? c - 32 : c;
    if (c >= 0xE0 && c <= 0xFE && c != 0xF7) return c - 0x20;
    if (c == 0xFF) return 0x178;
    if ((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177)) return c & ~1u;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) return (c & 1u) ? c : c - 1;
    if (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2) return c - 0x20;
    if (c >= 0x430 && c <= 0x44F) return c - 0x20;
    if (c >= 0x450 && c <= 0x45F) return c - 0x50;
    return c;
}
static uint32_t lowerCp(uint32_t c) {
    if (c < 0x80) return (c >= 'A' && c <= 'Z') ? c + 32 : c;
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 0x20;
    if (c == 0x178) return 0xFF;
    if ((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177)) return c | 1u;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) return (c & 1u) ? c + 1 : c;
    if (c >= 0x391 && c <= 0x3A9 && c != 0x3A2) return c + 0x20;
    if (c >= 0x410 && c <= 0x42F) return c + 0x20;
    if (c >= 0x400 && c <= 0x40F) return c + 0x50;
    return c;
}
static bool isWordCp(uint32_t c) {
    if (c >= 0x80) return c != 0xA0;
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

std::string transformText(std::string_view s, TextTransform t, bool& wordStart) {
    std::string o;
    o.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        uint32_t cp = utf8Next(s, i);
        uint32_t r = cp;
        if (t == TextTransform::Uppercase) r = upperCp(cp);
        else if (t == TextTransform::Lowercase) r = lowerCp(cp);
        else if (t == TextTransform::Capitalize) {
            bool w = isWordCp(cp);
            if (w && wordStart) r = upperCp(cp);
            wordStart = !w && cp != '\'' && cp != 0x2019;
        }
        utf8Append(o, r);
    }
    return o;
}

// ------------------------------------------------------------------ URL (tiny local resolver)
static std::string removeDots(const std::string& path) {
    std::vector<std::string> segs;
    size_t i = 0;
    bool abs = !path.empty() && path[0] == '/';
    if (abs) i = 1;
    bool trailing = false;
    while (i <= path.size()) {
        size_t j = path.find('/', i);
        if (j == std::string::npos) j = path.size();
        std::string seg = path.substr(i, j - i);
        trailing = false;
        if (seg == ".") trailing = true;
        else if (seg == "..") { if (!segs.empty()) segs.pop_back(); trailing = true; }
        else segs.push_back(seg);
        i = j + 1;
    }
    std::string out = abs ? "/" : "";
    for (size_t k = 0; k < segs.size(); ++k) {
        if (k) out += '/';
        out += segs[k];
    }
    if (trailing && (out.empty() || out.back() != '/')) out += '/';
    return out;
}

std::string resolveUrlLocal(const std::string& base, const std::string& relIn) {
    size_t a = 0, b = relIn.size();
    while (a < b && (unsigned char)relIn[a] <= ' ') ++a;
    while (b > a && (unsigned char)relIn[b - 1] <= ' ') --b;
    std::string rel = relIn.substr(a, b - a);
    // remove tabs/newlines inside
    if (rel.find_first_of("\t\n\r") != std::string::npos) {
        std::string t;
        for (char ch : rel) if (ch != '\t' && ch != '\n' && ch != '\r') t += ch;
        rel.swap(t);
    }
    for (char& ch : rel) if (ch == '\\') ch = '/';
    // absolute?
    for (size_t i = 0; i < rel.size(); ++i) {
        char ch = rel[i];
        if (ch == ':') {
            if (i > 0) return rel;
            break;
        }
        if (!(std::isalnum((unsigned char)ch) || ch == '+' || ch == '-' || ch == '.')) break;
    }
    if (base.empty()) return rel;
    size_t se = base.find(':');
    if (se == std::string::npos) return rel;
    std::string scheme = base.substr(0, se);
    size_t frag = base.find('#');
    std::string baseNoFrag = frag == std::string::npos ? base : base.substr(0, frag);
    if (rel.empty()) return baseNoFrag;
    if (rel[0] == '#') return baseNoFrag + rel;
    if (rel.size() >= 2 && rel[0] == '/' && rel[1] == '/') return scheme + ":" + rel;
    // split base into authority and path
    size_t pathStart;
    std::string authority;
    if (base.compare(se, 3, "://") == 0) {
        size_t as = se + 3;
        pathStart = baseNoFrag.find_first_of("/?", as);
        if (pathStart == std::string::npos) pathStart = baseNoFrag.size();
        authority = baseNoFrag.substr(0, pathStart);
    } else {
        // non-hierarchical base (about:, data:) — cannot resolve relative paths
        return rel[0] == '?' ? baseNoFrag.substr(0, baseNoFrag.find('?')) + rel : rel;
    }
    size_t q = baseNoFrag.find('?', pathStart);
    std::string bpath = baseNoFrag.substr(pathStart, (q == std::string::npos ? baseNoFrag.size() : q) - pathStart);
    if (bpath.empty()) bpath = "/";
    if (rel[0] == '?') return authority + bpath + rel;
    // split rel suffix (query/fragment) from path
    size_t rs = rel.find_first_of("?#");
    std::string rpath = rs == std::string::npos ? rel : rel.substr(0, rs);
    std::string rsuf = rs == std::string::npos ? "" : rel.substr(rs);
    std::string merged;
    if (!rpath.empty() && rpath[0] == '/') merged = rpath;
    else {
        size_t sl = bpath.rfind('/');
        merged = (sl == std::string::npos ? "/" : bpath.substr(0, sl + 1)) + rpath;
    }
    return authority + removeDots(merged) + rsuf;
}

// ------------------------------------------------------------------ helpers
bool isWsOnlyText(const Box* b) {
    if (b->inner != Inner::Text) return false;
    if (b->st->whiteSpace == WhiteSpace::Pre || b->st->whiteSpace == WhiteSpace::PreWrap) return false;
    for (char ch : b->text)
        if (!(ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f')) return false;
    return true;
}


static float parseNumAttr(const Node* n, const char* name) {
    const std::string* v = n->attr(name);
    if (!v || v->empty()) return -1;
    const char* p = v->c_str();
    while (*p == ' ') ++p;
    char* end = nullptr;
    double d = std::strtod(p, &end);
    if (end == p || !(d >= 0) || d > 1e5) return -1;
    if (*end == '%') return -1;
    return (float)d;
}

static std::string collapseWs(const std::string& s) {
    std::string o;
    bool sp = false;
    for (char ch : s) {
        if (ch == ' ' || ch == '\n' || ch == '\t' || ch == '\r' || ch == '\f') { sp = true; continue; }
        if (sp && !o.empty()) o += ' ';
        sp = false;
        o += ch;
    }
    return o;
}

static bool allPrivateUse(const std::string& s) {
    if (s.empty()) return true;
    size_t i = 0;
    while (i < s.size()) {
        uint32_t cp = utf8Next(s, i);
        bool pua = (cp >= 0xE000 && cp <= 0xF8FF) || cp >= 0xF0000;
        if (!pua && cp != ' ') return false;
    }
    return true;
}

static std::string toRoman(int n, bool upper) {
    if (n <= 0 || n >= 4000) return std::to_string(n);
    static const int vals[] = {1000, 900, 500, 400, 100, 90, 50, 40, 10, 9, 5, 4, 1};
    static const char* syms[] = {"m", "cm", "d", "cd", "c", "xc", "l", "xl", "x", "ix", "v", "iv", "i"};
    std::string o;
    for (int i = 0; i < 13; ++i)
        while (n >= vals[i]) { o += syms[i]; n -= vals[i]; }
    if (upper) for (char& ch : o) ch = (char)std::toupper((unsigned char)ch);
    return o;
}
static std::string toAlpha(int n, bool upper) {
    if (n <= 0) return std::to_string(n);
    std::string o;
    while (n > 0) {
        --n;
        o.insert(o.begin(), (char)((upper ? 'A' : 'a') + n % 26));
        n /= 26;
    }
    return o;
}
static std::string markerText(ListStyle ls, int ord) {
    switch (ls) {
        case ListStyle::Disc: return "\xE2\x80\xA2";     // •
        case ListStyle::Circle: return "\xE2\x97\xA6";   // ◦
        case ListStyle::Square: return "\xE2\x96\xAA";   // ▪
        case ListStyle::Decimal: return std::to_string(ord) + ".";
        case ListStyle::LowerAlpha: return toAlpha(ord, false) + ".";
        case ListStyle::UpperAlpha: return toAlpha(ord, true) + ".";
        case ListStyle::LowerRoman: return toRoman(ord, false) + ".";
        case ListStyle::UpperRoman: return toRoman(ord, true) + ".";
        default: return "";
    }
}

// ------------------------------------------------------------------ builder
namespace {

struct Counter {
    int next = 1;
    int step = 1;
};

static bool tagIn(const std::string& t, std::initializer_list<const char*> l) {
    for (const char* s : l) if (t == s) return true;
    return false;
}

struct Builder {
    Ctx& c;

    const ComputedStyle* anonStyle(const ComputedStyle* p, Display d) {
        auto key = std::make_pair(p, (int)d);
        auto it = c.anonCache.find(key);
        if (it != c.anonCache.end()) return it->second;
        ComputedStyle s;
        s.display = d;
        s.visible = p->visible;
        s.color = p->color;
        s.fontFamily = p->fontFamily;
        s.fontSize = p->fontSize;
        s.fontWeight = p->fontWeight;
        s.italic = p->italic;
        s.lineHeight = p->lineHeight;
        s.textAlign = p->textAlign;
        s.whiteSpace = p->whiteSpace;
        s.textTransform = p->textTransform;
        s.letterSpacing = p->letterSpacing;
        s.wordSpacing = p->wordSpacing;
        s.listStyle = p->listStyle;
        s.listInside = p->listInside;
        s.verticalAlign = p->verticalAlign;
        c.styles.push_back(std::move(s));
        const ComputedStyle* r = &c.styles.back();
        c.anonCache[key] = r;
        return r;
    }

    Box* anonBox(Box* parent, Inner inner, Display d) {
        Box* a = c.newBox();
        a->anon = true;
        a->inner = inner;
        a->st = anonStyle(parent->st, d);
        a->parent = parent;
        a->link = parent->link;
        a->deco = parent->deco;
        if (inner == Inner::Table || inner == Inner::Cell) a->bfcRoot = true;
        return a;
    }

    static bool blockLevel(const Box* k) { return !k->inlineLevel && !k->isFloat && !k->isAbs; }
    static bool tablePart(const Box* k) {
        return k->inner == Inner::Row || k->inner == Inner::RowGroup || k->inner == Inner::Cell;
    }

    void setParents(Box* b) {
        for (Box* k : b->kids) k->parent = b;
    }

    void normalizeFlow(Box* b) {
        bool anyBlock = false;
        for (Box* k : b->kids) if (blockLevel(k)) { anyBlock = true; break; }
        if (!anyBlock) {
            b->hasInline = true;
            return;
        }
        b->hasInline = false;
        std::vector<Box*> out;
        out.reserve(b->kids.size());
        Box* run = nullptr;
        bool runSig = false;
        Box* tbl = nullptr;
        auto finishRun = [&]() {
            if (!run) return;
            if (runSig) {
                run->hasInline = true;
                setParents(run);
                out.push_back(run);
            } else {
                for (Box* k : run->kids) if (k->isFloat || k->isAbs) out.push_back(k);
            }
            run = nullptr;
            runSig = false;
        };
        for (Box* k : b->kids) {
            if (blockLevel(k)) {
                finishRun();
                if (tablePart(k)) {
                    if (!tbl) {
                        tbl = anonBox(b, Inner::Table, Display::Table);
                        out.push_back(tbl);
                    }
                    tbl->kids.push_back(k);
                    continue;
                }
                if (tbl) { normalizeTable(tbl); tbl = nullptr; }
                out.push_back(k);
            } else if (k->isFloat || k->isAbs) {
                if (run) run->kids.push_back(k);
                else out.push_back(k);
            } else {
                if (tbl && isWsOnlyText(k)) continue;
                if (tbl) { normalizeTable(tbl); tbl = nullptr; }
                if (!run) run = anonBox(b, Inner::Flow, Display::Block);
                run->kids.push_back(k);
                if (!isWsOnlyText(k)) runSig = true;
            }
        }
        finishRun();
        if (tbl) normalizeTable(tbl);
        b->kids.swap(out);
        setParents(b);
    }

    void blockifyItem(Box* k) {
        k->bfcRoot = true;
        k->isFloat = false;
        if (k->inlineLevel) {
            k->inlineLevel = false;
            if (k->inner == Inner::Inline) {
                k->inner = Inner::Flow;
                normalizeFlow(k);
            }
        }
        if (k->inner == Inner::Row || k->inner == Inner::Cell || k->inner == Inner::RowGroup) {
            k->inner = Inner::Flow;
            normalizeFlow(k);
        }
    }

    void normalizeFlexItems(Box* b) {
        std::vector<Box*> out;
        out.reserve(b->kids.size());
        Box* run = nullptr;
        bool runSig = false;
        auto finishRun = [&]() {
            if (run && runSig) {
                run->hasInline = true;
                run->bfcRoot = true;
                setParents(run);
                out.push_back(run);
            }
            run = nullptr;
            runSig = false;
        };
        for (Box* k : b->kids) {
            if (k->isAbs) { out.push_back(k); continue; }
            if (k->inner == Inner::Text || k->inner == Inner::Br) {
                if (!run) run = anonBox(b, Inner::Flow, Display::Block);
                run->kids.push_back(k);
                if (!isWsOnlyText(k)) runSig = true;
                continue;
            }
            finishRun();
            blockifyItem(k);
            out.push_back(k);
        }
        finishRun();
        b->kids.swap(out);
        setParents(b);
    }

    Box* ensureCell(Box* row) {
        if (!row->kids.empty() && row->kids.back()->anon && row->kids.back()->inner == Inner::Cell)
            return row->kids.back();
        Box* cell = anonBox(row, Inner::Cell, Display::TableCell);
        row->kids.push_back(cell);
        return cell;
    }

    void finishAnonCells(Box* row) {
        for (Box* k : row->kids)
            if (k->anon && k->inner == Inner::Cell) { setParents(k); normalizeFlow(k); }
        setParents(row);
    }

    // Wraps non-row content of a table / row group into anonymous rows/cells.
    void normalizeRowsIn(Box* b, bool isTable) {
        std::vector<Box*> out;
        out.reserve(b->kids.size());
        Box* row = nullptr;
        for (Box* k : b->kids) {
            if (k->isAbs) { out.push_back(k); continue; }
            if (k->inner == Inner::Row) {
                if (row) { finishAnonCells(row); row = nullptr; }
                out.push_back(k);
                continue;
            }
            if (isTable && (k->inner == Inner::RowGroup || (k->inner == Inner::Flow && k->st->display == Display::TableCaption))) {
                if (row) { finishAnonCells(row); row = nullptr; }
                out.push_back(k);
                continue;
            }
            if (k->inner == Inner::Text && isWsOnlyText(k)) continue;
            if (!row) {
                row = anonBox(b, Inner::Row, Display::TableRow);
                out.push_back(row);
            }
            if (k->inner == Inner::Cell) row->kids.push_back(k);
            else if (k->inner == Inner::RowGroup) {  // group in group: flatten as content
                Box* cell = ensureCell(row);
                k->inner = Inner::Flow;
                normalizeFlow(k);
                cell->kids.push_back(k);
            } else {
                Box* cell = ensureCell(row);
                k->isFloat = false;
                cell->kids.push_back(k);
            }
        }
        if (row) finishAnonCells(row);
        b->kids.swap(out);
        setParents(b);
    }

    void normalizeTable(Box* t) {
        setParents(t);
        normalizeRowsIn(t, true);
    }

    void normalizeCells(Box* r) {
        std::vector<Box*> out;
        out.reserve(r->kids.size());
        Box* cell = nullptr;
        for (Box* k : r->kids) {
            if (k->isAbs) { out.push_back(k); continue; }
            if (k->inner == Inner::Cell) {
                if (cell) { setParents(cell); normalizeFlow(cell); cell = nullptr; }
                out.push_back(k);
                continue;
            }
            if (k->inner == Inner::Text && isWsOnlyText(k)) continue;
            if (!cell) {
                cell = anonBox(r, Inner::Cell, Display::TableCell);
                out.push_back(cell);
            }
            if (k->inner == Inner::Row || k->inner == Inner::RowGroup) {
                k->inner = Inner::Flow;
                normalizeFlow(k);
            }
            k->isFloat = false;
            cell->kids.push_back(k);
        }
        if (cell) { setParents(cell); normalizeFlow(cell); }
        r->kids.swap(out);
        setParents(r);
    }

    void normalize(Box* b) {
        setParents(b);
        switch (b->inner) {
            case Inner::Inline: {
                bool anyBlock = false;
                for (Box* k : b->kids) if (blockLevel(k)) { anyBlock = true; break; }
                if (anyBlock) {  // block-in-inline: blockify the inline (approximation)
                    b->inner = Inner::Flow;
                    b->inlineLevel = false;
                    normalizeFlow(b);
                }
                break;
            }
            case Inner::Flow:
            case Inner::Cell: normalizeFlow(b); break;
            case Inner::Flex:
            case Inner::Grid: normalizeFlexItems(b); break;
            case Inner::Table: normalizeTable(b); break;
            case Inner::RowGroup: normalizeRowsIn(b, false); break;
            case Inner::Row: normalizeCells(b); break;
            default: break;
        }
    }

    Box* textBox(Box* parent, const ComputedStyle* st, Node* n, std::string text) {
        Box* t = c.newBox();
        t->inner = Inner::Text;
        t->inlineLevel = true;
        t->st = st;
        t->node = n;
        t->text = std::move(text);
        t->link = parent->link;
        t->deco = parent->deco;
        t->parent = parent;
        return t;
    }

    const ComputedStyle* fallbackStyle(const ComputedStyle* p, const std::string& tag) {
        bool block = tagIn(tag, {"html", "body", "div", "p", "ul", "ol", "li", "h1", "h2", "h3", "h4", "h5", "h6",
                                 "section", "article", "header", "footer", "nav", "main", "aside", "form",
                                 "blockquote", "pre", "hr", "figure", "dl", "dt", "dd", "address", "fieldset", "center"});
        Display d = block ? (tag == "li" ? Display::ListItem : Display::Block) : Display::Inline;
        if (tag == "table") d = Display::Table;
        else if (tag == "tr") d = Display::TableRow;
        else if (tag == "td" || tag == "th") d = Display::TableCell;
        else if (tag == "tbody" || tag == "thead" || tag == "tfoot") d = Display::TableRowGroup;
        return anonStyle(p, d);
    }

    void setupControl(Box* b, Node* n) {
        const std::string& tag = n->tag;
        b->inner = Inner::Control;
        if (tag == "select") {
            b->ctl = ControlKind::Select;
            return;  // label/options filled in paint (needs options list); compute width here
        }
        if (tag == "textarea") {
            b->ctl = ControlKind::TextArea;
            std::string v = (n->form && n->form->dirty) ? n->form->value : n->textContent();
            b->text = v.empty() ? n->attrOr("placeholder") : v;
            return;
        }
        if (tag == "button") {
            std::string type = n->attrOr("type", "submit");
            for (char& ch : type) ch = (char)std::tolower((unsigned char)ch);
            b->ctl = type == "reset" ? ControlKind::Reset : type == "button" ? ControlKind::Button : ControlKind::Submit;
            b->text = collapseWs(n->textContent());
            return;
        }
        std::string type = n->attrOr("type", "text");
        for (char& ch : type) ch = (char)std::tolower((unsigned char)ch);
        std::string value = (n->form && n->form->dirty) ? n->form->value : n->attrOr("value");
        if (type == "checkbox") b->ctl = ControlKind::Checkbox;
        else if (type == "radio") b->ctl = ControlKind::Radio;
        else if (type == "submit") { b->ctl = ControlKind::Submit; b->text = n->hasAttr("value") ? value : "Wyślij"; }
        else if (type == "reset") { b->ctl = ControlKind::Reset; b->text = n->hasAttr("value") ? value : "Resetuj"; }
        else if (type == "button") { b->ctl = ControlKind::Button; b->text = value; }
        else if (type == "image") {
            b->ctl = ControlKind::ImageButton;
            std::string src = n->attrOr("src");
            if (!src.empty()) b->url = resolveUrlLocal(c.baseUrl, src);
            b->text = n->attrOr("alt", "Wyślij");
        } else if (type == "file") { b->ctl = ControlKind::File; b->text = "Wybierz plik"; }
        else {
            b->ctl = type == "password" ? ControlKind::Password
                   : type == "search" ? ControlKind::Search
                   : type == "email" ? ControlKind::Email
                   : type == "number" ? ControlKind::Number : ControlKind::Text;
            if (value.empty()) b->text = n->attrOr("placeholder");
            else if (b->ctl == ControlKind::Password) {
                b->text.clear();
                size_t cnt = utf8Count(value);
                for (size_t i = 0; i < cnt && i < 256; ++i) b->text += "\xE2\x80\xA2";
            } else b->text = value;
        }
    }

    // ---- wybór źródła obrazka: <picture><source>, srcset (w/x), leniwe data-src/data-srcset
    static bool badImageType(const std::string& typeOrUrl) {
        std::string t = typeOrUrl;
        for (auto& ch : t) ch = (char)std::tolower((unsigned char)ch);
        size_t q = t.find_first_of("?#");
        std::string path = q == std::string::npos ? t : t.substr(0, q);
        return t.find("avif") != std::string::npos || t.find("jxl") != std::string::npos ||
               (path.size() > 5 && path.compare(path.size() - 5, 5, ".avif") == 0);
    }
    static std::string bestFromSrcset(const std::string& set) {
        // "a.jpg 480w, b.jpg 1080w" albo "a.jpg 1x, b.jpg 2x"; wybieramy ~1280w / 1x (rozsądna jakość i rozmiar)
        std::string best;
        float bestScore = 1e9f;
        size_t i = 0;
        while (i < set.size()) {
            while (i < set.size() && (std::isspace((unsigned char)set[i]) || set[i] == ',')) i++;
            size_t st = i;
            while (i < set.size() && !std::isspace((unsigned char)set[i])) i++;
            std::string url = set.substr(st, i - st);
            if (!url.empty() && url.back() == ',') url.pop_back();
            while (i < set.size() && std::isspace((unsigned char)set[i])) i++;
            size_t ds = i;
            while (i < set.size() && set[i] != ',') i++;
            std::string d = set.substr(ds, i - ds);
            if (url.empty() || url.compare(0, 5, "data:") == 0 || badImageType(url)) continue;
            float v = (float)std::atof(d.c_str());
            float score;
            if (!d.empty() && d.find('w') != std::string::npos && v > 0) score = v <= 1280 ? 1280 - v : (v - 1280) * 2;
            else if (!d.empty() && d.find('x') != std::string::npos && v > 0) score = std::fabs(v - 1) * 1000;
            else score = 500;   // bez deskryptora = 1x
            if (score < bestScore) { bestScore = score; best = url; }
        }
        return best;
    }
    static bool placeholderSrc(const std::string& s) {
        if (s.empty() || s.compare(0, 5, "data:") == 0) return true;
        std::string l = s;
        for (auto& ch : l) ch = (char)std::tolower((unsigned char)ch);
        return l.find("blank.gif") != std::string::npos || l.find("spacer.gif") != std::string::npos ||
               l.find("placeholder") != std::string::npos || l.find("lazy.png") != std::string::npos;
    }
    static std::string pickImageSource(const Node* n) {
        // <picture>: pierwsze <source> w formacie, który umiemy zdekodować
        if (n->parent && n->parent->is("picture")) {
            for (auto& ch : n->parent->children) {
                if (ch.get() == n) break;
                if (!ch->is("source")) continue;
                if (badImageType(ch->attrOr("type"))) continue;
                std::string m = ch->attrOr("media");
                if (m.find("max-width") != std::string::npos) continue;   // zwykle warianty mobilne
                std::string set = ch->attrOr("srcset");
                if (set.empty()) set = ch->attrOr("data-srcset");
                std::string u = bestFromSrcset(set);
                if (!u.empty()) return u;
            }
        }
        std::string src = n->attrOr("src");
        if (badImageType(src)) src.clear();
        if (placeholderSrc(src)) {
            for (const char* a : {"data-src", "data-lazy-src", "data-original", "data-lazy", "data-url"}) {
                const std::string* v = n->attr(a);
                if (v && !v->empty() && !badImageType(*v)) return *v;
            }
            for (const char* a : {"srcset", "data-srcset", "data-lazy-srcset"}) {
                const std::string* v = n->attr(a);
                if (v && !v->empty()) {
                    std::string u = bestFromSrcset(*v);
                    if (!u.empty()) return u;
                }
            }
        }
        if (src.empty()) {
            const std::string* v = n->attr("srcset");
            if (v) return bestFromSrcset(*v);
        }
        return src;
    }

    void setupReplaced(Box* b, Node* n) {        b->inner = Inner::Replaced;
        b->attrW = parseNumAttr(n, "width");
        b->attrH = parseNumAttr(n, "height");
        if (n->tag == "img") {
            std::string src = pickImageSource(n);
            if (!src.empty()) {
                b->url = resolveUrlLocal(c.baseUrl, src);
                int w = 0, h = 0;
                if (c.img.imageSize(b->url, w, h) && w > 0 && h > 0) {
                    b->imgW = (float)w;
                    b->imgH = (float)h;
                }
            }
        } else if (n->tag == "svg") {
            // wbudowany <svg>: znaczniki do zrasteryzowania (Direct2D SVG w aplikacji, adres czo-svg:)
            std::string markup;
            markup.reserve(1024);
            serializeSvg(n, markup, true);
            if (markup.size() < 400 * 1024) {
                b->url = "czo-svg:" + markup;
                int w = 0, h = 0;
                if (c.img.imageSize(b->url, w, h) && w > 0 && h > 0) {
                    b->imgW = (float)w;
                    b->imgH = (float)h;
                }
            }
        } else {
            if (b->attrW < 0 && b->attrH < 0) { b->attrW = 300; b->attrH = 150; }
        }
    }

    // Parser HTML zamienia nazwy na małe litery, a SVG rozróżnia wielkość (viewBox, linearGradient...).
    static const char* svgCase(const std::string& lowerName) {
        static const char* names[] = {
            "linearGradient", "radialGradient", "clipPath", "textPath", "foreignObject", "feGaussianBlur", "feOffset",
            "feBlend", "feColorMatrix", "feComposite", "feFlood", "feMerge", "feMergeNode", "animateTransform",
            "viewBox", "preserveAspectRatio", "gradientUnits", "gradientTransform", "patternUnits",
            "patternContentUnits", "patternTransform", "clipPathUnits", "maskUnits", "maskContentUnits", "markerWidth",
            "markerHeight", "markerUnits", "refX", "refY", "spreadMethod", "startOffset", "textLength", "lengthAdjust",
            "stdDeviation", "fillOpacity", "stopColor", "stopOpacity", "pathLength", "filterUnits", "primitiveUnits"};
        for (auto nm : names) {
            size_t i = 0;
            for (; nm[i] && lowerName[i]; ++i)
                if ((char)std::tolower((unsigned char)nm[i]) != lowerName[i]) break;
            if (!nm[i] && i == lowerName.size()) return nm;
        }
        return nullptr;
    }

    static void escXml(std::string& out, const std::string& s) {
        for (char ch : s) {
            if (ch == '&') out += "&amp;";
            else if (ch == '<') out += "&lt;";
            else if (ch == '"') out += "&quot;";
            else out += ch;
        }
    }

    static void serializeSvg(const Node* n, std::string& out, bool root) {
        if (out.size() > 400 * 1024) return;
        if (n->type == NodeType::Text) { escXml(out, n->text); return; }
        if (n->type != NodeType::Element) return;
        if (n->tag == "script" || n->tag == "foreignobject") return;
        const char* tn = svgCase(n->tag);
        std::string tag = tn ? tn : n->tag;
        out += '<';
        out += tag;
        bool hasNs = false, hasXlink = false, hasColor = false;
        for (auto& a : n->attrs) {
            if (a.first.compare(0, 2, "on") == 0) continue;   // bez obsługi zdarzeń
            const char* an = svgCase(a.first);
            out += ' ';
            out += an ? an : a.first;
            out += "=\"";
            escXml(out, a.second);
            out += '"';
            if (a.first == "xmlns") hasNs = true;
            if (a.first == "xmlns:xlink") hasXlink = true;
            if (a.first == "color") hasColor = true;
        }
        if (root) {
            if (!hasNs) out += " xmlns=\"http://www.w3.org/2000/svg\"";
            if (!hasXlink) out += " xmlns:xlink=\"http://www.w3.org/1999/xlink\"";
            if (!hasColor && n->style) {   // currentColor = kolor CSS elementu
                char col[32];
                const Color& c = n->style->color;
                snprintf(col, sizeof col, " color=\"#%02x%02x%02x\"", c.r, c.g, c.b);
                out += col;
            }
        }
        if (n->children.empty()) { out += "/>"; return; }
        out += '>';
        for (auto& ch : n->children) serializeSvg(ch.get(), out, false);
        out += "</";
        out += tag;
        out += '>';
    }

    void children(Node* n, Box* b, Counter& lc) {
        for (auto& ch : n->children) node(ch.get(), b, lc);
    }

    void node(Node* n, Box* parent, Counter& lc) {
        if (n->type == NodeType::Comment) return;
        if (n->type == NodeType::Text) {
            if (n->text.empty()) return;
            const ComputedStyle* st = n->style ? n->style.get() : parent->st;
            parent->kids.push_back(textBox(parent, st, n, n->text));
            return;
        }
        if (n->type == NodeType::Document) {
            children(n, parent, lc);
            return;
        }
        const std::string& tag = n->tag;
        const ComputedStyle* st = n->style.get();
        if (!st) {
            if (tagIn(tag, {"script", "style", "head", "title", "meta", "link", "template", "base"})) return;
            st = fallbackStyle(parent->st, tag);
        }
        if (st->display == Display::None) return;
        if (st->display == Display::TableColumn || st->display == Display::TableColumnGroup) return;
        if (st->display == Display::Contents) {
            children(n, parent, lc);
            return;
        }
        if (tag == "input") {
            const std::string* t = n->attr("type");
            if (t && (*t == "hidden" || *t == "HIDDEN" || *t == "Hidden")) return;
        }
        Box* b = c.newBox();
        b->node = n;
        b->st = st;
        b->parent = parent;
        Display d = st->display;
        bool abs = st->position == Position::Absolute || st->position == Position::Fixed;
        bool flt = !abs && st->floatMode != FloatMode::None;
        bool inl = d == Display::Inline || d == Display::InlineBlock || d == Display::InlineFlex || d == Display::InlineTable;

        if (tag == "img" || tagIn(tag, {"svg", "iframe", "video", "canvas", "object", "embed"})) setupReplaced(b, n);
        else if (tagIn(tag, {"input", "select", "textarea"})) setupControl(b, n);
        else if (tag == "br") b->inner = Inner::Br;
        else {
            if (tag == "button") {
                // Jak w przeglądarkach: treść <button> (tekst, ikony SVG, spany) układa się normalnie i bierze style CSS.
                std::string type = n->attrOr("type", "submit");
                for (char& ch : type) ch = (char)std::tolower((unsigned char)ch);
                b->ctl = type == "reset" ? ControlKind::Reset : type == "button" ? ControlKind::Button : ControlKind::Submit;
                b->authorButton = true;
                b->text = collapseWs(n->textContent());   // etykieta (dostępność, testy); rysują ją dzieci
            }
            switch (d) {
                case Display::Inline: b->inner = Inner::Inline; break;
                case Display::Flex: case Display::InlineFlex: b->inner = Inner::Flex; break;
                case Display::Grid: b->inner = Inner::Grid; break;
                case Display::Table: case Display::InlineTable: b->inner = Inner::Table; break;
                case Display::TableRowGroup: case Display::TableHeaderGroup: case Display::TableFooterGroup:
                    b->inner = Inner::RowGroup; break;
                case Display::TableRow: b->inner = Inner::Row; break;
                case Display::TableCell: b->inner = Inner::Cell; break;
                default: b->inner = Inner::Flow; break;
            }
        }
        b->inlineLevel = inl;
        if (b->inner == Inner::Br) b->inlineLevel = true;
        if (flt || abs) {
            b->inlineLevel = false;
            if (b->inner == Inner::Inline || b->inner == Inner::Row || b->inner == Inner::Cell || b->inner == Inner::RowGroup)
                b->inner = Inner::Flow;
            if (b->inner == Inner::Br) b->inner = Inner::Flow;
        }
        b->isFloat = flt;
        b->isAbs = abs;
        b->isFixed = st->position == Position::Fixed;
        b->positioned = st->position != Position::Static;
        bool atomic = b->inlineLevel && b->inner != Inner::Inline && b->inner != Inner::Br;
        if (flt || abs || atomic || b->inner == Inner::Table || b->inner == Inner::Cell || b->inner == Inner::Flex ||
            b->inner == Inner::Grid || st->overflowX != Overflow::Visible || st->overflowY != Overflow::Visible ||
            d == Display::TableCaption)
            b->bfcRoot = true;

        b->link = (tag == "a" && n->hasAttr("href")) ? n : parent->link;
        uint8_t own = (st->underline ? 1 : 0) | (st->lineThrough ? 2 : 0) | (st->overline ? 4 : 0);
        b->deco = ((atomic || flt || abs) ? 0 : parent->deco) | own;
        if (tag == "td" || tag == "th") {
            float cs = parseNumAttr(n, "colspan");
            float rs = parseNumAttr(n, "rowspan");
            b->colspan = cs >= 1 ? (int)fmin2(cs, 100) : 1;
            b->rowspan = rs >= 1 ? (int)fmin2(rs, 100) : 1;
        }
        if (b->inner == Inner::Inline) {
            if (c.collectRects || n->hasAttr("id") || (tag == "a" && n->hasAttr("name")) || st->marginLeft.value != 0 ||
                st->marginRight.value != 0 || st->verticalAlign == VerticalAlign::Sub ||
                st->verticalAlign == VerticalAlign::Super || st->paddingLeft.value != 0 || st->paddingRight.value != 0 || st->paddingTop.value != 0 ||
                st->paddingBottom.value != 0 || st->borderTop.width > 0 || st->borderBottom.width > 0 ||
                st->borderLeft.width > 0 || st->borderRight.width > 0 || !st->backgroundColor.transparent() ||
                !st->backgroundImage.empty())
                b->needsOpen = true;
        }

        // list marker counter
        if (d == Display::ListItem) {
            int ord = lc.next;
            if (const std::string* vs = n->attr("value")) ord = std::atoi(vs->c_str());
            lc.next = ord + lc.step;
            if (st->listStyle != ListStyle::None && b->inner == Inner::Flow) {
                std::string m = markerText(st->listStyle, ord);
                if (st->listInside) b->kids.push_back(textBox(b, st, nullptr, m + " "));
                else b->marker = m;
            }
        }

        if (b->inner == Inner::Replaced || b->inner == Inner::Control || b->inner == Inner::Br) {
            parent->kids.push_back(b);
            return;
        }

        Counter inner;
        if (tag == "ol") {
            bool rev = n->hasAttr("reversed");
            inner.step = rev ? -1 : 1;
            if (n->hasAttr("start")) inner.next = std::atoi(n->attr("start")->c_str());
            else if (rev) {
                int cnt = 0;
                for (auto& ch : n->children) if (ch->is("li")) ++cnt;
                inner.next = cnt;
            }
        }
        if (st->hasBefore && !allPrivateUse(st->beforeContent))
            b->kids.push_back(textBox(b, st, nullptr, st->beforeContent));
        children(n, b, inner);
        if (st->hasAfter && !allPrivateUse(st->afterContent))
            b->kids.push_back(textBox(b, st, nullptr, st->afterContent));
        normalize(b);
        parent->kids.push_back(b);
    }
};

}  // namespace

Box* buildBoxTree(Ctx& c, Document& doc) {
    Builder bld{c};
    c.defaultStyle.display = Display::Block;
    Box* icb = c.newBox();
    icb->anon = true;
    icb->inner = Inner::Flow;
    icb->st = &c.defaultStyle;
    icb->bfcRoot = true;
    Counter lc;
    Node* html = doc.html();
    if (html) bld.node(html, icb, lc);
    else bld.children(&doc, icb, lc);
    for (Box* k : icb->kids) {
        if (k->inlineLevel && k->inner != Inner::Text) {
            k->inlineLevel = false;
            if (k->inner == Inner::Inline) { k->inner = Inner::Flow; bld.normalizeFlow(k); }
        }
    }
    bld.normalizeFlow(icb);
    for (Box* k : icb->kids) k->bfcRoot = true;   // root element establishes a BFC
    return icb;
}

}  // namespace lay
}  // namespace gm
