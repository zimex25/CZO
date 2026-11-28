// CZO Engine — CSS: parser selektorów i dopasowywanie (od prawej do lewej).
#include "css_internal.h"

namespace gm {
namespace css {

// ------------------------------------------------------------ parsing
namespace {

struct SelParser {
    sv s;
    size_t p = 0;
    bool ok = true;

    void skipWs() { while (p < s.size() && comment()) {} }
    bool comment() {
        if (p + 1 < s.size() && s[p] == '/' && s[p + 1] == '*') {
            size_t e = s.find("*/", p + 2);
            p = e == sv::npos ? s.size() : e + 2;
            return true;
        }
        if (isWs(s[p])) { p++; return true; }
        return false;
    }
    bool ident(std::string& out) {
        size_t np = readIdent(s, p, out);
        if (np == p) return false;
        p = np;
        return true;
    }
};

bool parseNth(sv arg, int& a, int& b) {
    std::string t = lowerStr(trimv(arg));
    std::string x;
    for (char c : t) if (!isWs(c)) x += c;
    if (x == "odd") { a = 2; b = 1; return true; }
    if (x == "even") { a = 2; b = 0; return true; }
    size_t n = x.find('n');
    if (n == std::string::npos) {
        float v;
        size_t l = parseNumber(x, v);
        if (l == 0 || l != x.size()) return false;
        a = 0; b = int(v);
        return true;
    }
    std::string as = x.substr(0, n), bs = x.substr(n + 1);
    if (as.empty() || as == "+") a = 1;
    else if (as == "-") a = -1;
    else {
        float v;
        if (parseNumber(as, v) != as.size()) return false;
        a = int(v);
    }
    if (bs.empty()) b = 0;
    else {
        float v;
        if (bs[0] != '+' && bs[0] != '-') return false;
        if (parseNumber(bs, v) != bs.size()) return false;
        b = int(v);
    }
    return true;
}

uint32_t maxSpec(const std::vector<ComplexSel>& v) {
    uint32_t m = 0;
    for (auto& c : v) if (c.spec > m) m = c.spec;
    return m;
}

bool parseCompoundSeq(SelParser& ps, ComplexSel& out, bool nested);

bool parsePseudo(SelParser& ps, Compound& cmp, ComplexSel& cs, uint32_t& spec, bool nested) {
    // ps.p wskazuje za ':'
    bool element = false;
    if (ps.p < ps.s.size() && ps.s[ps.p] == ':') { element = true; ps.p++; }
    std::string nm;
    if (!ps.ident(nm)) return false;
    nm = lowerStr(nm);
    bool fn = ps.p < ps.s.size() && ps.s[ps.p] == '(';
    sv arg;
    if (fn) {
        size_t cl = findClose(ps.s, ps.p);
        if (cl >= ps.s.size()) return false;
        arg = ps.s.substr(ps.p + 1, cl - ps.p - 1);
        ps.p = cl + 1;
    }
    if (element || nm == "before" || nm == "after" || nm == "first-line" || nm == "first-letter") {
        if (nested) return false;
        if (!fn && nm == "before") cs.pe = PseudoEl::Before;
        else if (!fn && nm == "after") cs.pe = PseudoEl::After;
        else cs.pe = PseudoEl::Other;
        spec += 1;
        return true;
    }
    SimpleSel ss;
    ss.kind = SimpleSel::Pseudo;
    if (!fn) {
        spec += 1 << 10;
        if (nm == "link" || nm == "any-link") ss.pc = PC::Link;
        else if (nm == "root") ss.pc = PC::Root;
        else if (nm == "empty") ss.pc = PC::Empty;
        else if (nm == "first-child") ss.pc = PC::FirstChild;
        else if (nm == "last-child") ss.pc = PC::LastChild;
        else if (nm == "only-child") ss.pc = PC::OnlyChild;
        else if (nm == "first-of-type") ss.pc = PC::FirstOfType;
        else if (nm == "last-of-type") ss.pc = PC::LastOfType;
        else if (nm == "only-of-type") ss.pc = PC::OnlyOfType;
        else if (nm == "checked") ss.pc = PC::Checked;
        else if (nm == "disabled") ss.pc = PC::Disabled;
        else if (nm == "enabled") ss.pc = PC::Enabled;
        else if (nm == "required") ss.pc = PC::Required;
        else if (nm == "optional") ss.pc = PC::Optional;
        else if (nm == "read-only") ss.pc = PC::ReadOnly;
        else if (nm == "read-write") ss.pc = PC::ReadWrite;
        else if (nm == "default") ss.pc = PC::Default;
        else if (nm == "placeholder-shown") ss.pc = PC::PlaceholderShown;
        else if (nm == "open") ss.pc = PC::Open;
        else if (nm == "scope") ss.pc = PC::Root;
        else if (nm == "defined") ss.pc = PC::Always;
        else if (nm == "hover" || nm == "focus" || nm == "active" || nm == "visited" || nm == "focus-within" ||
                 nm == "focus-visible" || nm == "target" || nm == "indeterminate" || nm == "invalid" ||
                 nm == "valid" || nm == "in-range" || nm == "out-of-range" || nm == "checked-visible" ||
                 nm == "playing" || nm == "paused" || nm == "fullscreen" || nm == "modal" || nm == "popover-open" ||
                 nm == "autofill" || nm == "user-invalid" || nm == "user-valid" || nm == "target-within" ||
                 nm == "local-link" || nm == "current" || nm == "past" || nm == "future" || nm == "host")
            ss.pc = PC::Never;
        else return false;   // nieznana pseudo-klasa / -webkit-* => reguła odrzucona
        cmp.simples.push_back(std::move(ss));
        return true;
    }
    if (nm == "nth-child" || nm == "nth-last-child" || nm == "nth-of-type" || nm == "nth-last-of-type") {
        sv a = arg;
        // "an+b of S"
        size_t ofp = sv::npos;
        for (size_t i = 0; i + 3 < a.size(); i++)
            if (isWs(a[i]) && ieq(a.substr(i + 1, 2), "of") && isWs(a[i + 3])) { ofp = i; break; }
        uint32_t extra = 0;
        if (ofp != sv::npos) {
            if (!parseSelectorList(a.substr(ofp + 4), ss.args, false)) return false;
            extra = maxSpec(ss.args);
            a = a.substr(0, ofp);
        }
        if (!parseNth(a, ss.a, ss.b)) return false;
        ss.pc = nm == "nth-child" ? PC::NthChild : nm == "nth-last-child" ? PC::NthLastChild
              : nm == "nth-of-type" ? PC::NthOfType : PC::NthLastOfType;
        spec += (1 << 10) + extra;
        cmp.simples.push_back(std::move(ss));
        return true;
    }
    if (nm == "not" || nm == "is" || nm == "matches" || nm == "any" || nm == "-webkit-any" || nm == "where") {
        bool forgiving = nm != "not";
        if (!parseSelectorList(arg, ss.args, forgiving)) {
            if (nm != "not") { ss.pc = PC::Never; cmp.simples.push_back(std::move(ss)); return true; }
            return false;
        }
        for (auto& a : ss.args) if (a.pe != PseudoEl::None) return false;
        ss.pc = nm == "not" ? PC::Not : nm == "where" ? PC::Where : PC::Is;
        if (ss.pc != PC::Where) spec += maxSpec(ss.args);
        cmp.simples.push_back(std::move(ss));
        return true;
    }
    if (nm == "has" || nm == "host" || nm == "host-context" || nm == "state" || nm == "dir") {
        spec += 1 << 10;
        ss.pc = PC::Never;
        cmp.simples.push_back(std::move(ss));
        return true;
    }
    if (nm == "lang") {
        ss.pc = PC::Lang;
        std::string v(trimv(arg));
        if (!v.empty() && (v[0] == '"' || v[0] == '\'')) { std::string t; readString(v, 0, t); v = t; }
        ss.value = lowerStr(v);
        spec += 1 << 10;
        cmp.simples.push_back(std::move(ss));
        return true;
    }
    return false;
}

bool parseAttrSel(SelParser& ps, SimpleSel& ss) {
    // ps.p wskazuje za '['
    size_t cl = findClose(ps.s, ps.p - 1);
    if (cl >= ps.s.size()) return false;
    sv in = ps.s.substr(ps.p, cl - ps.p);
    ps.p = cl + 1;
    SelParser q{in};
    q.skipWs();
    std::string nm;
    if (q.p < in.size() && in[q.p] == '*' ) { q.p++; if (q.p < in.size() && in[q.p] == '|') q.p++; }
    else if (q.p < in.size() && in[q.p] == '|') q.p++;
    if (!q.ident(nm)) return false;
    // namespace prefix ns|attr
    if (q.p < in.size() && in[q.p] == '|' && !(q.p + 1 < in.size() && in[q.p + 1] == '=')) {
        q.p++;
        nm.clear();
        if (!q.ident(nm)) return false;
    }
    ss.kind = SimpleSel::Attr;
    ss.name = lowerStr(nm);
    q.skipWs();
    if (q.p >= in.size()) { ss.op = SimpleSel::Exists; return true; }
    char c = in[q.p];
    if (c == '=') { ss.op = SimpleSel::Eq; q.p++; }
    else if (q.p + 1 < in.size() && in[q.p + 1] == '=') {
        switch (c) {
            case '~': ss.op = SimpleSel::Includes; break;
            case '|': ss.op = SimpleSel::Dash; break;
            case '^': ss.op = SimpleSel::Prefix; break;
            case '$': ss.op = SimpleSel::Suffix; break;
            case '*': ss.op = SimpleSel::Substr; break;
            default: return false;
        }
        q.p += 2;
    } else return false;
    q.skipWs();
    if (q.p >= in.size()) return false;
    if (in[q.p] == '"' || in[q.p] == '\'') q.p = readString(in, q.p, ss.value);
    else {
        std::string v;
        // identyfikator lub liczba
        size_t st = q.p;
        while (q.p < in.size() && !isWs(in[q.p])) {
            if (in[q.p] == '\\') { std::string t; size_t np = readIdent(in, q.p, t); if (np == q.p) break; v += t; q.p = np; }
            else v += in[q.p++];
        }
        if (q.p == st) return false;
        ss.value = v;
    }
    q.skipWs();
    if (q.p < in.size()) {
        char f = lowerc(in[q.p]);
        if (f == 'i') ss.ci = true;
        else if (f != 's') return false;
        q.p++;
        q.skipWs();
        if (q.p < in.size()) return false;
    }
    if (ss.ci) ss.value = lowerStr(ss.value);
    // [a~=""], [a^=""] itd. nigdy nie pasują
    if (ss.value.empty() && (ss.op == SimpleSel::Includes || ss.op == SimpleSel::Prefix ||
                             ss.op == SimpleSel::Suffix || ss.op == SimpleSel::Substr)) {
        ss.kind = SimpleSel::Pseudo;
        ss.pc = PC::Never;
    }
    return true;
}

bool parseCompoundSeq(SelParser& ps, ComplexSel& out, bool nested) {
    std::vector<Compound> parts;
    uint32_t spec = 0;
    Comb pending = Comb::None;
    ps.skipWs();
    // relatywne selektory (np. "> a" w :is) — nieobsługiwane
    while (true) {
        Compound cmp;
        bool any = false;
        if (ps.p < ps.s.size() && (ps.s[ps.p] == '*' || ps.s[ps.p] == '|')) {
            if (ps.s[ps.p] == '*') ps.p++;
            if (ps.p < ps.s.size() && ps.s[ps.p] == '|') {   // ns|tag
                ps.p++;
                std::string t;
                if (ps.p < ps.s.size() && ps.s[ps.p] == '*') ps.p++;
                else if (ps.ident(t)) { cmp.tag = lowerStr(t); spec += 1; }
                else return false;
            }
            any = true;
        } else {
            std::string t;
            if (ps.ident(t)) {
                any = true;
                if (ps.p < ps.s.size() && ps.s[ps.p] == '|' && !(ps.p + 1 < ps.s.size() && ps.s[ps.p + 1] == '=')) {
                    ps.p++;
                    t.clear();
                    if (ps.p < ps.s.size() && ps.s[ps.p] == '*') ps.p++;
                    else if (!ps.ident(t)) return false;
                }
                if (!t.empty()) { cmp.tag = lowerStr(t); spec += 1; }
            }
        }
        while (ps.p < ps.s.size()) {
            char c = ps.s[ps.p];
            if (c == '#') {
                ps.p++;
                std::string v;
                // id może zaczynać się od cyfry przy escape'ach; dopuszczamy znaki nazw
                size_t st = ps.p;
                while (ps.p < ps.s.size() && (isNameChar(ps.s[ps.p]) || ps.s[ps.p] == '\\')) {
                    if (ps.s[ps.p] == '\\') { size_t np = readIdent(ps.s, ps.p, v); if (np == ps.p) return false; ps.p = np; }
                    else v += ps.s[ps.p++];
                }
                if (ps.p == st) return false;
                SimpleSel ss; ss.kind = SimpleSel::Id; ss.name = v;
                cmp.simples.push_back(std::move(ss));
                spec += 1 << 20;
                any = true;
            } else if (c == '.') {
                ps.p++;
                std::string v;
                if (!ps.ident(v)) return false;
                SimpleSel ss; ss.kind = SimpleSel::Class; ss.name = v;
                cmp.simples.push_back(std::move(ss));
                spec += 1 << 10;
                any = true;
            } else if (c == '[') {
                ps.p++;
                SimpleSel ss;
                if (!parseAttrSel(ps, ss)) return false;
                cmp.simples.push_back(std::move(ss));
                spec += 1 << 10;
                any = true;
            } else if (c == ':') {
                if (out.pe != PseudoEl::None) {
                    // pseudo-klasy po pseudo-elemencie (::before:hover) — reguła bezużyteczna
                    ps.p++;
                    if (!parsePseudo(ps, cmp, out, spec, nested)) return false;
                    out.pe = PseudoEl::Other;
                    any = true;
                    continue;
                }
                ps.p++;
                if (!parsePseudo(ps, cmp, out, spec, nested)) return false;
                any = true;
            } else break;
        }
        if (!any) return false;
        if (out.pe != PseudoEl::None && !cmp.simples.empty() && pending == Comb::None) {}
        cmp.comb = Comb::None;
        if (!parts.empty()) parts.back().comb = pending;
        parts.push_back(std::move(cmp));
        // kombinator
        size_t before = ps.p;
        ps.skipWs();
        bool hadWs = ps.p > before;
        if (ps.p >= ps.s.size() || ps.s[ps.p] == ',') break;
        char c = ps.s[ps.p];
        if (c == '>') { pending = Comb::Child; ps.p++; ps.skipWs(); }
        else if (c == '+') { pending = Comb::Adjacent; ps.p++; ps.skipWs(); }
        else if (c == '~') { pending = Comb::Sibling; ps.p++; ps.skipWs(); }
        else if (hadWs) pending = Comb::Descendant;
        else return false;
        if (out.pe != PseudoEl::None) return false;   // pseudo-element musi być na końcu
        if (ps.p >= ps.s.size()) return false;
    }
    // odwróć: parts[0] = podmiot. comb w parts[i] = relacja do parts[i+1] (lewego).
    std::vector<Compound> rev;
    rev.reserve(parts.size());
    for (size_t i = parts.size(); i-- > 0;) {
        Compound c = std::move(parts[i]);
        c.comb = i > 0 ? parts[i - 1].comb : Comb::None;
        rev.push_back(std::move(c));
    }
    out.parts = std::move(rev);
    out.spec = spec;
    // skróty przodków (dla filtra Blooma): człony po lewej od kombinatora potomka/dziecka
    // (po kombinatorze rodzeństwa dalsze człony nadal są przodkami podmiotu, ale sam człon-rodzeństwo nie).
    out.nAnc = 0;
    for (size_t i = 1; i < out.parts.size() && out.nAnc < 4; i++) {
        Comb rel = out.parts[i - 1].comb;
        if (rel == Comb::Adjacent || rel == Comb::Sibling) continue;
        const Compound& c = out.parts[i];
        auto push = [&](uint32_t h) {
            if (out.nAnc >= 4) return;
            for (uint8_t k = 0; k < out.nAnc; k++) if (out.anc[k] == h) return;
            out.anc[out.nAnc++] = h;
        };
        for (auto& ss : c.simples) if (ss.kind == SimpleSel::Id) push(idHash(ss.name));
        for (size_t k = c.simples.size(); k-- > 0;)
            if (c.simples[k].kind == SimpleSel::Class) push(classHash(c.simples[k].name));
        if (!c.tag.empty()) push(tagHash(c.tag));
    }
    return true;
}

}  // namespace

bool parseSelectorList(sv s, std::vector<ComplexSel>& out, bool forgiving) {
    // podział po przecinkach na najwyższym poziomie
    size_t i = 0, start = 0;
    bool anyBad = false;
    auto handle = [&](sv part) {
        part = trimv(part);
        if (part.empty()) { anyBad = true; return; }
        SelParser ps{part};
        ComplexSel cs;
        if (parseCompoundSeq(ps, cs, true) && ps.p >= part.size()) {
            out.push_back(std::move(cs));
        } else anyBad = true;
    };
    while (i < s.size()) {
        char c = s[i];
        if (c == '(' || c == '[') { i = findClose(s, i) + 1; continue; }
        if (c == '"' || c == '\'') { std::string t; i = readString(s, i, t); continue; }
        if (c == '\\') { i += 2; continue; }
        if (c == ',') { handle(s.substr(start, i - start)); start = i + 1; }
        i++;
    }
    handle(s.substr(start < s.size() ? start : s.size()));
    if (anyBad && !forgiving) { out.clear(); return false; }
    return !out.empty();
}

// Wersja dla reguł najwyższego poziomu: pseudo-elementy dozwolone.
// (parseCompoundSeq z nested=true odrzuca pseudo-elementy — dlatego publiczny parser
//  reguł korzysta z poniższej funkcji.)
bool parseTopSelectorList(sv s, std::vector<ComplexSel>& out);

namespace {
bool parseOneTop(sv part, ComplexSel& cs) {
    SelParser ps{trimv(part)};
    if (ps.s.empty()) return false;
    return parseCompoundSeq(ps, cs, false) && ps.p >= ps.s.size();
}
}  // namespace

bool parseTopSelectorList(sv s, std::vector<ComplexSel>& out) {
    size_t i = 0, start = 0;
    std::vector<ComplexSel> tmp;
    bool bad = false;
    auto handle = [&](sv part) {
        ComplexSel cs;
        if (parseOneTop(part, cs)) tmp.push_back(std::move(cs));
        else bad = true;
    };
    while (i < s.size()) {
        char c = s[i];
        if (c == '(' || c == '[') { i = findClose(s, i) + 1; continue; }
        if (c == '"' || c == '\'') { std::string t; i = readString(s, i, t); continue; }
        if (c == '\\') { i += 2; continue; }
        if (c == ',') { handle(s.substr(start, i - start)); start = i + 1; }
        i++;
    }
    handle(s.substr(start < s.size() ? start : s.size()));
    if (bad) return false;   // CSS: jeden zły selektor unieważnia całą regułę
    out = std::move(tmp);
    return true;
}

// ------------------------------------------------------------ matching

const SiblingInfo& MatchCtx::info(const Node* e) {
    auto it = sib.find(e);
    if (it != sib.end()) return it->second;
    const Node* p = e->parent;
    if (p) {
        uint32_t idx = 0;
        uint32_t cnt = 0;
        for (auto& c : p->children) if (c->isElement()) cnt++;
        for (size_t i = 0; i < p->children.size(); i++) {
            const Node* c = p->children[i].get();
            if (!c->isElement()) continue;
            SiblingInfo si;
            si.pos = (uint32_t)i;
            si.elemIndex = idx++;
            si.elemCount = cnt;
            sib.emplace(c, si);
        }
        auto f = sib.find(e);
        if (f != sib.end()) return f->second;
    }
    SiblingInfo si;
    si.elemCount = 1;
    return sib.emplace(e, si).first->second;
}

static const Node* prevElement(const Node* e, MatchCtx& mc) {
    const Node* p = e->parent;
    if (!p) return nullptr;
    const SiblingInfo& si = mc.info(e);
    for (size_t i = si.pos; i-- > 0;) {
        const Node* c = p->children[i].get();
        if (c->isElement()) return c;
    }
    return nullptr;
}

static bool nthMatch(int a, int b, int idx1) {
    if (a == 0) return idx1 == b;
    int d = idx1 - b;
    if (d % a != 0) return false;
    return d / a >= 0;
}

static bool isFormControl(const Node* e) {
    return e->tag == "input" || e->tag == "button" || e->tag == "select" || e->tag == "textarea" ||
           e->tag == "option" || e->tag == "optgroup" || e->tag == "fieldset";
}

static bool attrMatch(const SimpleSel& ss, const Node* e) {
    const std::string* v = e->attr(ss.name);
    if (!v) return false;
    if (ss.op == SimpleSel::Exists) return true;
    std::string lowered;
    const std::string* av = v;
    if (ss.ci) { lowered = lowerStr(*v); av = &lowered; }
    const std::string& a = *av;
    const std::string& x = ss.value;
    switch (ss.op) {
        case SimpleSel::Eq: return a == x;
        case SimpleSel::Prefix: return a.size() >= x.size() && a.compare(0, x.size(), x) == 0;
        case SimpleSel::Suffix: return a.size() >= x.size() && a.compare(a.size() - x.size(), x.size(), x) == 0;
        case SimpleSel::Substr: return a.find(x) != std::string::npos;
        case SimpleSel::Dash: return a == x || (a.size() > x.size() && a.compare(0, x.size(), x) == 0 && a[x.size()] == '-');
        case SimpleSel::Includes: {
            size_t i = 0, n = a.size();
            while (i < n) {
                while (i < n && isWs(a[i])) i++;
                size_t j = i;
                while (j < n && !isWs(a[j])) j++;
                if (j - i == x.size() && a.compare(i, j - i, x) == 0) return true;
                i = j;
            }
            return false;
        }
        default: return true;
    }
}

static bool matchCompound(const Compound& c, const Node* e, MatchCtx& mc);

static bool matchAnyArg(const std::vector<ComplexSel>& args, const Node* e, MatchCtx& mc) {
    for (auto& a : args) if (matchComplex(a, e, mc)) return true;
    return false;
}

static bool matchPseudo(const SimpleSel& ss, const Node* e, MatchCtx& mc) {
    switch (ss.pc) {
        case PC::Never: return false;
        case PC::Always: return true;
        case PC::Link: return (e->tag == "a" || e->tag == "area") && e->hasAttr("href");
        case PC::Root: return e->parent && e->parent->type == NodeType::Document;
        case PC::Empty:
            for (auto& c : e->children)
                if (c->isElement() || (c->isText() && !c->text.empty())) return false;
            return true;
        case PC::FirstChild: return mc.info(e).elemIndex == 0;
        case PC::LastChild: { auto& si = mc.info(e); return si.elemIndex + 1 == si.elemCount; }
        case PC::OnlyChild: return mc.info(e).elemCount == 1;
        case PC::FirstOfType: case PC::LastOfType: case PC::OnlyOfType:
        case PC::NthChild: case PC::NthLastChild: case PC::NthOfType: case PC::NthLastOfType: {
            const Node* p = e->parent;
            if (!p) return ss.pc == PC::FirstOfType || ss.pc == PC::LastOfType || ss.pc == PC::OnlyOfType ||
                            nthMatch(ss.a, ss.b, 1);
            const SiblingInfo& si = mc.info(e);
            if (ss.pc == PC::NthChild && ss.args.empty()) return nthMatch(ss.a, ss.b, (int)si.elemIndex + 1);
            if (ss.pc == PC::NthLastChild && ss.args.empty())
                return nthMatch(ss.a, ss.b, (int)(si.elemCount - si.elemIndex));
            bool ofType = ss.pc == PC::FirstOfType || ss.pc == PC::LastOfType || ss.pc == PC::OnlyOfType ||
                          ss.pc == PC::NthOfType || ss.pc == PC::NthLastOfType;
            int before = 0, after = 0;
            bool seen = false;
            for (auto& cp : p->children) {
                const Node* c = cp.get();
                if (!c->isElement()) continue;
                if (c == e) { seen = true; continue; }
                bool counts = ofType ? c->tag == e->tag : matchAnyArg(ss.args, c, mc);
                if (!counts) continue;
                if (seen) after++; else before++;
            }
            if (!ofType && !matchAnyArg(ss.args, e, mc)) return false;
            switch (ss.pc) {
                case PC::FirstOfType: return before == 0;
                case PC::LastOfType: return after == 0;
                case PC::OnlyOfType: return before == 0 && after == 0;
                case PC::NthChild: case PC::NthOfType: return nthMatch(ss.a, ss.b, before + 1);
                default: return nthMatch(ss.a, ss.b, after + 1);
            }
        }
        case PC::Not: return !matchAnyArg(ss.args, e, mc);
        case PC::Is: case PC::Where: return matchAnyArg(ss.args, e, mc);
        case PC::Checked:
            if (e->form) return e->form->checked;
            return e->hasAttr("checked") || (e->tag == "option" && e->hasAttr("selected"));
        case PC::Default: return e->hasAttr("checked") || (e->tag == "option" && e->hasAttr("selected"));
        case PC::Disabled: return isFormControl(e) && e->hasAttr("disabled");
        case PC::Enabled: return isFormControl(e) && !e->hasAttr("disabled");
        case PC::Required: return isFormControl(e) && e->hasAttr("required");
        case PC::Optional: return isFormControl(e) && !e->hasAttr("required");
        case PC::ReadOnly: return !((e->tag == "input" || e->tag == "textarea") && !e->hasAttr("readonly") && !e->hasAttr("disabled"));
        case PC::ReadWrite: return (e->tag == "input" || e->tag == "textarea") && !e->hasAttr("readonly") && !e->hasAttr("disabled");
        case PC::Open: return e->hasAttr("open");
        case PC::PlaceholderShown:
            return (e->tag == "input" || e->tag == "textarea") && e->hasAttr("placeholder") &&
                   (e->form ? e->form->value.empty() : e->attrOr("value").empty());
        case PC::Lang: {
            for (const Node* n = e; n && n->isElement(); n = n->parent) {
                const std::string* l = n->attr("lang");
                if (!l) continue;
                std::string v = lowerStr(*l);
                return v == ss.value || (v.size() > ss.value.size() && v.compare(0, ss.value.size(), ss.value) == 0 &&
                                         v[ss.value.size()] == '-');
            }
            return false;
        }
    }
    return false;
}

static bool matchCompound(const Compound& c, const Node* e, MatchCtx& mc) {
    if (!c.tag.empty() && c.tag != e->tag) return false;
    for (auto& ss : c.simples) {
        switch (ss.kind) {
            case SimpleSel::Id: {
                const std::string* v = e->attr("id");
                if (!v || *v != ss.name) return false;
                break;
            }
            case SimpleSel::Class:
                if (!e->hasClass(ss.name)) return false;
                break;
            case SimpleSel::Attr:
                if (!attrMatch(ss, e)) return false;
                break;
            case SimpleSel::Pseudo:
                if (!matchPseudo(ss, e, mc)) return false;
                break;
        }
    }
    return true;
}

static bool matchFrom(const ComplexSel& sel, size_t idx, const Node* e, MatchCtx& mc) {
    if (!matchCompound(sel.parts[idx], e, mc)) return false;
    if (idx + 1 >= sel.parts.size()) return true;
    Comb rel = sel.parts[idx].comb;
    switch (rel) {
        case Comb::Child: {
            const Node* p = e->parent;
            return p && p->isElement() && matchFrom(sel, idx + 1, p, mc);
        }
        case Comb::Descendant: {
            for (const Node* p = e->parent; p && p->isElement(); p = p->parent)
                if (matchFrom(sel, idx + 1, p, mc)) return true;
            return false;
        }
        case Comb::Adjacent: {
            const Node* s = prevElement(e, mc);
            return s && matchFrom(sel, idx + 1, s, mc);
        }
        case Comb::Sibling: {
            for (const Node* s = prevElement(e, mc); s; s = prevElement(s, mc))
                if (matchFrom(sel, idx + 1, s, mc)) return true;
            return false;
        }
        default: return true;
    }
}

bool matchComplex(const ComplexSel& sel, const Node* e, MatchCtx& mc) {
    if (sel.parts.empty() || !e->isElement()) return false;
    return matchFrom(sel, 0, e, mc);
}

}  // namespace css
}  // namespace gm
