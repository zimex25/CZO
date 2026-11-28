// CZO Engine — JS: własny, mały silnik selektorów dla querySelector/matches/closest.
// Niezależny od src/css (inne moduły mogą się zmieniać). Dopasowanie od prawej do lewej.
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <list>

#include "js_internal.h"

namespace gm {
namespace jsi {

namespace {

struct AttrSel {
    std::string name;
    char op = 0;   // 0 = istnieje, '=', '^', '$', '*', '~', '|'
    std::string value;
    bool icase = false;
};

enum class PT : uint8_t {
    FirstChild, LastChild, OnlyChild, NthChild, NthLastChild, FirstOfType, LastOfType, OnlyOfType, NthOfType,
    NthLastOfType, Not, Is, Has, HasChild, Checked, Disabled, Enabled, Empty, Root, Scope, Never, AnyLink, Required,
    Optional, Always
};

struct Pseudo {
    PT type;
    int a = 0, b = 0;
    std::shared_ptr<SelectorList> sub;
};

struct Compound {
    std::string tag;   // "" = dowolny
    std::vector<std::string> ids, classes;
    std::vector<AttrSel> attrs;
    std::vector<Pseudo> pseudos;
};

struct Complex {
    std::vector<Compound> parts;
    std::vector<char> combs;   // combs[i] łączy parts[i] i parts[i+1]
};

}  // namespace

struct SelectorList {
    std::vector<Complex> list;
};

namespace {

inline bool isWs(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
inline bool isIdentChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
           (unsigned char)c >= 0x80;
}
inline char lowerc(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }
std::string lower(std::string s) {
    for (auto& c : s) c = lowerc(c);
    return s;
}

class Parser {
public:
    explicit Parser(const std::string& s) : s_(s) {}

    bool parseList(SelectorList& out, bool nested) {
        for (;;) {
            skipWs();
            Complex cx;
            if (!parseComplex(cx)) return false;
            out.list.push_back(std::move(cx));
            skipWs();
            if (p_ >= s_.size()) return !nested;
            if (s_[p_] == ',') { p_++; continue; }
            if (nested && s_[p_] == ')') return true;
            return false;
        }
    }

private:
    const std::string& s_;
    size_t p_ = 0;

    void skipWs() { while (p_ < s_.size() && isWs(s_[p_])) p_++; }

    bool ident(std::string& out) {
        size_t st = p_;
        out.clear();
        while (p_ < s_.size()) {
            char c = s_[p_];
            if (c == '\\' && p_ + 1 < s_.size()) {
                // proste escapowanie: \: \. \/ oraz \XX (hex)
                p_++;
                if (std::isxdigit((unsigned char)s_[p_])) {
                    size_t q = p_;
                    while (q < s_.size() && q - p_ < 6 && std::isxdigit((unsigned char)s_[q])) q++;
                    unsigned long cp = std::strtoul(s_.substr(p_, q - p_).c_str(), nullptr, 16);
                    p_ = q;
                    if (p_ < s_.size() && isWs(s_[p_])) p_++;
                    if (cp < 0x80) out.push_back((char)cp);
                    else if (cp < 0x800) { out.push_back((char)(0xC0 | (cp >> 6))); out.push_back((char)(0x80 | (cp & 63))); }
                    else { out.push_back((char)(0xE0 | (cp >> 12))); out.push_back((char)(0x80 | ((cp >> 6) & 63))); out.push_back((char)(0x80 | (cp & 63))); }
                } else {
                    out.push_back(s_[p_++]);
                }
                continue;
            }
            if (!isIdentChar(c)) break;
            out.push_back(c);
            p_++;
        }
        return p_ > st;
    }

    bool parseComplex(Complex& cx) {
        Compound c;
        if (!parseCompound(c)) return false;
        cx.parts.push_back(std::move(c));
        for (;;) {
            size_t save = p_;
            bool ws = p_ < s_.size() && isWs(s_[p_]);
            skipWs();
            if (p_ >= s_.size() || s_[p_] == ',' || s_[p_] == ')') { p_ = save; skipWs(); return true; }
            char comb = ' ';
            if (s_[p_] == '>' || s_[p_] == '+' || s_[p_] == '~') { comb = s_[p_++]; skipWs(); }
            else if (!ws) return false;
            Compound n;
            if (!parseCompound(n)) return false;
            cx.combs.push_back(comb);
            cx.parts.push_back(std::move(n));
        }
    }

    bool parseNth(Pseudo& ps) {
        // an+b | odd | even
        skipWs();
        size_t end = s_.find(')', p_);
        if (end == std::string::npos) return false;
        std::string t;
        for (size_t i = p_; i < end; i++) if (!isWs(s_[i])) t.push_back(lowerc(s_[i]));
        p_ = end;
        if (t == "odd") { ps.a = 2; ps.b = 1; return true; }
        if (t == "even") { ps.a = 2; ps.b = 0; return true; }
        size_t n = t.find('n');
        if (n == std::string::npos) {
            char* e; long v = std::strtol(t.c_str(), &e, 10);
            if (*e || t.empty()) return false;
            ps.a = 0; ps.b = (int)v;
            return true;
        }
        std::string as = t.substr(0, n), bs = t.substr(n + 1);
        if (as.empty() || as == "+") ps.a = 1;
        else if (as == "-") ps.a = -1;
        else { char* e; ps.a = (int)std::strtol(as.c_str(), &e, 10); if (*e) return false; }
        if (bs.empty()) ps.b = 0;
        else { char* e; ps.b = (int)std::strtol(bs.c_str(), &e, 10); if (*e) return false; }
        return true;
    }

    bool parseCompound(Compound& c) {
        size_t st = p_;
        if (p_ < s_.size() && s_[p_] == '*') { p_++; }
        else if (p_ < s_.size() && (isIdentChar(s_[p_]) || s_[p_] == '\\')) {
            std::string t;
            ident(t);
            c.tag = lower(t);
            // przestrzeń nazw "svg|rect" — ignorujemy prefiks
            if (p_ < s_.size() && s_[p_] == '|' && (p_ + 1 >= s_.size() || s_[p_ + 1] != '=')) {
                p_++;
                if (p_ < s_.size() && s_[p_] == '*') { p_++; c.tag.clear(); }
                else { ident(t); c.tag = lower(t); }
            }
        }
        for (;;) {
            if (p_ >= s_.size()) break;
            char ch = s_[p_];
            if (ch == '#') {
                p_++;
                std::string id;
                if (!ident(id)) return false;
                c.ids.push_back(id);
            } else if (ch == '.') {
                p_++;
                std::string cl;
                if (!ident(cl)) return false;
                c.classes.push_back(cl);
            } else if (ch == '[') {
                p_++;
                skipWs();
                AttrSel a;
                if (!ident(a.name)) return false;
                a.name = lower(a.name);
                skipWs();
                if (p_ < s_.size() && s_[p_] != ']') {
                    char op = s_[p_];
                    if (op == '=') { a.op = '='; p_++; }
                    else if (std::strchr("^$*~|", op) && p_ + 1 < s_.size() && s_[p_ + 1] == '=') { a.op = op; p_ += 2; }
                    else return false;
                    skipWs();
                    if (p_ < s_.size() && (s_[p_] == '"' || s_[p_] == '\'')) {
                        char q = s_[p_++];
                        while (p_ < s_.size() && s_[p_] != q) {
                            if (s_[p_] == '\\' && p_ + 1 < s_.size()) p_++;
                            a.value.push_back(s_[p_++]);
                        }
                        if (p_ >= s_.size()) return false;
                        p_++;
                    } else if (!ident(a.value)) {
                        return false;
                    }
                    skipWs();
                    if (p_ < s_.size() && (s_[p_] == 'i' || s_[p_] == 'I')) { a.icase = true; p_++; skipWs(); }
                    else if (p_ < s_.size() && (s_[p_] == 's' || s_[p_] == 'S')) { p_++; skipWs(); }
                }
                if (p_ >= s_.size() || s_[p_] != ']') return false;
                p_++;
                c.attrs.push_back(std::move(a));
            } else if (ch == ':') {
                p_++;
                if (p_ < s_.size() && s_[p_] == ':') return false;   // pseudo-elementy nie pasują w querySelector
                std::string name;
                if (!ident(name)) return false;
                name = lower(name);
                Pseudo ps;
                bool fn = p_ < s_.size() && s_[p_] == '(';
                if (fn) {
                    p_++;
                    if (name == "nth-child" || name == "nth-last-child" || name == "nth-of-type" ||
                        name == "nth-last-of-type") {
                        // "an+b of S" nie jest obsługiwane
                        if (!parseNth(ps)) return false;
                        ps.type = name == "nth-child" ? PT::NthChild : name == "nth-last-child" ? PT::NthLastChild
                                  : name == "nth-of-type" ? PT::NthOfType : PT::NthLastOfType;
                    } else if (name == "not" || name == "is" || name == "where" || name == "matches" ||
                               name == "-webkit-any" || name == "-moz-any") {
                        ps.type = name == "not" ? PT::Not : PT::Is;
                        ps.sub = std::make_shared<SelectorList>();
                        Parser sub(s_);
                        sub.p_ = p_;
                        if (!sub.parseList(*ps.sub, true)) return false;
                        p_ = sub.p_;
                    } else if (name == "has") {
                        skipWs();
                        ps.type = PT::Has;
                        if (p_ < s_.size() && s_[p_] == '>') { ps.type = PT::HasChild; p_++; }
                        ps.sub = std::make_shared<SelectorList>();
                        Parser sub(s_);
                        sub.p_ = p_;
                        if (!sub.parseList(*ps.sub, true)) return false;
                        p_ = sub.p_;
                    } else if (name == "lang" || name == "dir" || name == "host" || name == "host-context") {
                        while (p_ < s_.size() && s_[p_] != ')') p_++;
                        ps.type = PT::Never;
                    } else {
                        return false;
                    }
                    skipWs();
                    if (p_ >= s_.size() || s_[p_] != ')') return false;
                    p_++;
                } else {
                    static const struct { const char* n; PT t; } tab[] = {
                        {"first-child", PT::FirstChild}, {"last-child", PT::LastChild}, {"only-child", PT::OnlyChild},
                        {"first-of-type", PT::FirstOfType}, {"last-of-type", PT::LastOfType},
                        {"only-of-type", PT::OnlyOfType}, {"checked", PT::Checked}, {"selected", PT::Checked},
                        {"disabled", PT::Disabled}, {"enabled", PT::Enabled}, {"empty", PT::Empty},
                        {"root", PT::Root}, {"scope", PT::Scope}, {"link", PT::AnyLink}, {"any-link", PT::AnyLink},
                        {"required", PT::Required}, {"optional", PT::Optional}, {"hover", PT::Never},
                        {"focus", PT::Never}, {"active", PT::Never}, {"visited", PT::Never},
                        {"focus-within", PT::Never}, {"focus-visible", PT::Never}, {"target", PT::Never},
                        {"defined", PT::Always}, {"read-write", PT::Never}, {"read-only", PT::Always},
                        {"placeholder-shown", PT::Never}, {"invalid", PT::Never}, {"valid", PT::Always},
                        {"indeterminate", PT::Never}, {"fullscreen", PT::Never}, {"modal", PT::Never},
                        {"autofill", PT::Never}, {"-webkit-autofill", PT::Never}, {"popover-open", PT::Never},
                        {"open", PT::Never}, {"playing", PT::Never}, {"paused", PT::Never}};
                    bool found = false;
                    for (auto& e : tab)
                        if (name == e.n) { ps.type = e.t; found = true; break; }
                    if (!found) return false;
                }
                c.pseudos.push_back(std::move(ps));
            } else {
                break;
            }
        }
        return p_ > st;
    }
};

bool attrMatch(const AttrSel& a, const Node* el) {
    const std::string* v = el->attr(a.name);
    if (!v) return false;
    if (a.op == 0) return true;
    std::string val = a.icase ? lower(*v) : *v;
    std::string want = a.icase ? lower(a.value) : a.value;
    switch (a.op) {
        case '=': return val == want;
        case '^': return !want.empty() && val.compare(0, want.size(), want) == 0;
        case '$': return !want.empty() && val.size() >= want.size() &&
                         val.compare(val.size() - want.size(), want.size(), want) == 0;
        case '*': return !want.empty() && val.find(want) != std::string::npos;
        case '|': return val == want || (val.size() > want.size() && val.compare(0, want.size(), want) == 0 &&
                                         val[want.size()] == '-');
        case '~': {
            if (want.empty()) return false;
            size_t i = 0, n = val.size();
            while (i < n) {
                while (i < n && isWs(val[i])) i++;
                size_t j = i;
                while (j < n && !isWs(val[j])) j++;
                if (j > i && val.compare(i, j - i, want) == 0 && j - i == want.size()) return true;
                i = j;
            }
            return false;
        }
    }
    return false;
}

bool nthMatch(int a, int b, int idx) {   // idx od 1
    if (a == 0) return idx == b;
    int d = idx - b;
    if (d % a != 0) return false;
    return d / a >= 0;
}

// pozycja elementu wśród rodzeństwa-elementów (od 1); ofType = tylko ten sam tag; fromEnd
int elemIndex(const Node* el, bool ofType, bool fromEnd, int* total) {
    const Node* p = el->parent;
    if (!p) { if (total) *total = 1; return 1; }
    int idx = 0, cnt = 0;
    for (auto& c : p->children) {
        if (!c->isElement() || c->tag == "#fragment") continue;
        if (ofType && c->tag != el->tag) continue;
        cnt++;
        if (c.get() == el) idx = cnt;
    }
    if (total) *total = cnt;
    return fromEnd ? cnt - idx + 1 : idx;
}

bool isDisabledEl(const Node* el) {
    static const char* ctrls[] = {"input", "button", "select", "textarea", "option", "optgroup", "fieldset"};
    bool ctrl = false;
    for (auto t : ctrls) if (el->tag == t) ctrl = true;
    if (!ctrl) return false;
    if (el->hasAttr("disabled")) return true;
    for (const Node* a = el->parent; a; a = a->parent)
        if (a->is("fieldset") && a->hasAttr("disabled")) return true;
    return false;
}

bool matchComplex(const Complex& cx, int i, Node* el, Node* scope);

bool matchCompound(const Compound& c, Node* el, Node* scope) {
    if (!el->isElement() || el->tag == "#fragment") return false;
    if (!c.tag.empty() && c.tag != el->tag) return false;
    for (auto& id : c.ids) {
        const std::string* v = el->attr("id");
        if (!v || *v != id) return false;
    }
    for (auto& cl : c.classes) if (!el->hasClass(cl)) return false;
    for (auto& a : c.attrs) if (!attrMatch(a, el)) return false;
    for (auto& ps : c.pseudos) {
        int total = 0;
        switch (ps.type) {
            case PT::FirstChild: if (elemIndex(el, false, false, nullptr) != 1) return false; break;
            case PT::LastChild: if (elemIndex(el, false, true, nullptr) != 1) return false; break;
            case PT::OnlyChild: elemIndex(el, false, false, &total); if (total != 1) return false; break;
            case PT::FirstOfType: if (elemIndex(el, true, false, nullptr) != 1) return false; break;
            case PT::LastOfType: if (elemIndex(el, true, true, nullptr) != 1) return false; break;
            case PT::OnlyOfType: elemIndex(el, true, false, &total); if (total != 1) return false; break;
            case PT::NthChild: if (!nthMatch(ps.a, ps.b, elemIndex(el, false, false, nullptr))) return false; break;
            case PT::NthLastChild: if (!nthMatch(ps.a, ps.b, elemIndex(el, false, true, nullptr))) return false; break;
            case PT::NthOfType: if (!nthMatch(ps.a, ps.b, elemIndex(el, true, false, nullptr))) return false; break;
            case PT::NthLastOfType: if (!nthMatch(ps.a, ps.b, elemIndex(el, true, true, nullptr))) return false; break;
            case PT::Not:
                for (auto& sc : ps.sub->list)
                    if (matchComplex(sc, (int)sc.parts.size() - 1, el, scope)) return false;
                break;
            case PT::Is: {
                bool any = false;
                for (auto& sc : ps.sub->list)
                    if (matchComplex(sc, (int)sc.parts.size() - 1, el, scope)) { any = true; break; }
                if (!any) return false;
                break;
            }
            case PT::Has:
            case PT::HasChild: {
                std::vector<Node*> found;
                if (ps.type == PT::HasChild) {
                    bool any = false;
                    for (auto& ch : el->children)
                        if (matchesSelector(*ps.sub, ch.get(), el)) { any = true; break; }
                    if (!any) return false;
                } else {
                    querySelectorAll(*ps.sub, el, found, true);
                    if (found.empty()) return false;
                }
                break;
            }
            case PT::Checked: {
                if (el->tag == "option") {
                    Node* sel = el->parent;
                    while (sel && !sel->is("select")) sel = sel->parent;
                    if (!sel) { if (!el->hasAttr("selected")) return false; break; }
                    std::vector<Node*> opts;
                    collectOptions(sel, opts);
                    int si = selectedIndex(sel);
                    if (si < 0 || si >= (int)opts.size() || opts[si] != el) return false;
                } else if (el->tag == "input") {
                    if (!elementChecked(el)) return false;
                } else return false;
                break;
            }
            case PT::Disabled: if (!isDisabledEl(el)) return false; break;
            case PT::Enabled: {
                static const char* ctrls[] = {"input", "button", "select", "textarea", "option", "optgroup", "fieldset"};
                bool ctrl = false;
                for (auto t : ctrls) if (el->tag == t) ctrl = true;
                if (!ctrl || isDisabledEl(el)) return false;
                break;
            }
            case PT::Empty:
                for (auto& ch : el->children)
                    if (ch->isElement() || (ch->isText() && !ch->text.empty())) return false;
                break;
            case PT::Root: if (!el->parent || el->parent->type != NodeType::Document) return false; break;
            case PT::Scope: if (scope ? el != scope : !(el->parent && el->parent->type == NodeType::Document)) return false; break;
            case PT::AnyLink: if (!((el->tag == "a" || el->tag == "area") && el->hasAttr("href"))) return false; break;
            case PT::Required: if (!el->hasAttr("required")) return false; break;
            case PT::Optional: if (el->hasAttr("required") || !(el->tag == "input" || el->tag == "select" || el->tag == "textarea")) return false; break;
            case PT::Never: return false;
            case PT::Always: break;
        }
    }
    return true;
}

Node* parentEl(Node* n) {
    Node* p = n->parent;
    return (p && p->isElement()) ? p : nullptr;
}
Node* prevEl(Node* n) {
    Node* p = n->parent;
    if (!p) return nullptr;
    Node* prev = nullptr;
    for (auto& c : p->children) {
        if (c.get() == n) return prev;
        if (c->isElement()) prev = c.get();
    }
    return nullptr;
}

bool matchComplex(const Complex& cx, int i, Node* el, Node* scope) {
    if (!matchCompound(cx.parts[i], el, scope)) return false;
    if (i == 0) return true;
    char comb = cx.combs[i - 1];
    switch (comb) {
        case '>': {
            Node* p = parentEl(el);
            return p && matchComplex(cx, i - 1, p, scope);
        }
        case ' ':
            for (Node* p = parentEl(el); p; p = parentEl(p))
                if (matchComplex(cx, i - 1, p, scope)) return true;
            return false;
        case '+': {
            Node* s = prevEl(el);
            return s && matchComplex(cx, i - 1, s, scope);
        }
        case '~':
            for (Node* s = prevEl(el); s; s = prevEl(s))
                if (matchComplex(cx, i - 1, s, scope)) return true;
            return false;
    }
    return false;
}

void walk(const SelectorList& sel, Node* n, Node* scope, std::vector<Node*>& out, bool firstOnly) {
    for (auto& c : n->children) {
        Node* ch = c.get();
        if (!ch->isElement()) continue;
        if (matchesSelector(sel, ch, scope)) {
            out.push_back(ch);
            if (firstOnly) return;
        }
        walk(sel, ch, scope, out, firstOnly);
        if (firstOnly && !out.empty()) return;
    }
}

}  // namespace

std::shared_ptr<SelectorList> parseSelector(const std::string& text) {
    thread_local std::unordered_map<std::string, std::shared_ptr<SelectorList>> cache;   // wątek strony
    thread_local std::list<std::string> order;
    auto it = cache.find(text);
    if (it != cache.end()) return it->second;
    auto sl = std::make_shared<SelectorList>();
    Parser p(text);
    if (!p.parseList(*sl, false) || sl->list.empty()) sl.reset();
    if (cache.size() >= 128) {
        cache.erase(order.front());
        order.pop_front();
    }
    cache.emplace(text, sl);
    order.push_back(text);
    return sl;
}

bool matchesSelector(const SelectorList& sel, Node* el, Node* scope) {
    for (auto& cx : sel.list)
        if (matchComplex(cx, (int)cx.parts.size() - 1, el, scope)) return true;
    return false;
}

void querySelectorAll(const SelectorList& sel, Node* root, std::vector<Node*>& out, bool firstOnly) {
    // :scope odnosi się do elementu, na którym wywołano querySelector (dla dokumentu — korzeń)
    Node* scope = root->isElement() && root->tag != "#fragment" ? root : nullptr;
    walk(sel, root, scope, out, firstOnly);
}

}  // namespace jsi
}  // namespace gm
