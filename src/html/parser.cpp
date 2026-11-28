// CZO Engine — parser HTML: tokenizer + uproszczony budowniczy drzewa HTML5.
//
// Najważniejsze cechy:
//  * jeden przebieg po wejściu, wyszukiwanie '<' przez memchr, encje dekodowane bezpośrednio do węzłów
//    (bez tymczasowych łańcuchów na znak);
//  * niejawne html/head/body, elementy "tylko do head" trafiają do head, dopóki nie zacznie się treść;
//  * automatyczne zamykanie p/li/dd/dt/option/td/tr/..., niejawny tbody/tr, foster-parenting w tabelach;
//  * końcowe tagi bez pary: zdejmowanie do pasującego elementu w zasięgu, inaczej ignorowane;
//  * limit głębokości stosu (512) — chroni przed przepełnieniem stosu na złośliwych stronach;
//  * <script>: element w drzewie (bez treści) + Document::scripts; <template> pomijany, <noscript> parsowany jak zwykły HTML;
//  * SVG/MathML: elementy zostają w drzewie (obsługa "/>" i wyjścia przez tagi HTML).
#include "gm/html.h"
#include "html_internal.h"

#include <cstdint>
#include <cstring>
#include <string_view>
#include <unordered_map>

namespace gm {

using namespace detail;

namespace {

// ---------------------------------------------------------------- tablica tagów

enum : uint32_t {
    F_VOID = 1u << 0,        // element pusty
    F_SPECIAL = 1u << 1,     // kategoria "special" z HTML5
    F_CLOSEP = 1u << 2,      // start tagu zamyka otwarty <p>
    F_HEADONLY = 1u << 3,    // trafia do <head>, jeśli body jeszcze się nie zaczęło
    F_RAW = 1u << 4,         // RAWTEXT (bez encji)
    F_RCDATA = 1u << 5,      // RCDATA (z encjami)
    F_SCOPE = 1u << 6,       // granica domyślnego zasięgu
    F_HEADING = 1u << 7,     // h1..h6
    F_BREAKOUT = 1u << 8,    // wychodzi z treści SVG/MathML
    F_TABLE = 1u << 9,       // element struktury tabeli (nie podlega foster-parenting)
    F_FORMAT = 1u << 10,     // element formatujący (a, b, i, ...)
    F_SKIPNL = 1u << 11,     // pomija pierwszy znak nowej linii (pre, listing, textarea)
    F_CONTROL = 1u << 12,    // kontrolka formularza (wiązana z formularzem)
};

#define GM_TAGS(X)                                                              \
    X(html, F_SPECIAL | F_SCOPE)                                                \
    X(head, F_SPECIAL | F_BREAKOUT)                                             \
    X(body, F_SPECIAL | F_BREAKOUT)                                             \
    X(title, F_SPECIAL | F_HEADONLY | F_RCDATA)                                 \
    X(base, F_SPECIAL | F_HEADONLY | F_VOID)                                    \
    X(meta, F_SPECIAL | F_HEADONLY | F_VOID | F_BREAKOUT)                       \
    X(link, F_SPECIAL | F_HEADONLY | F_VOID)                                    \
    X(style, F_SPECIAL | F_HEADONLY | F_RAW)                                    \
    X(script, F_SPECIAL | F_HEADONLY | F_RAW)                                   \
    X(noscript, F_SPECIAL)                                                      \
    X(template, F_SPECIAL | F_SCOPE)                                            \
    X(p, F_SPECIAL | F_CLOSEP | F_BREAKOUT)                                     \
    X(div, F_SPECIAL | F_CLOSEP | F_BREAKOUT)                                   \
    X(address, F_SPECIAL | F_CLOSEP)                                            \
    X(article, F_SPECIAL | F_CLOSEP)                                            \
    X(aside, F_SPECIAL | F_CLOSEP)                                              \
    X(blockquote, F_SPECIAL | F_CLOSEP | F_BREAKOUT)                            \
    X(center, F_SPECIAL | F_CLOSEP | F_BREAKOUT)                                \
    X(details, F_SPECIAL | F_CLOSEP)                                            \
    X(dialog, F_SPECIAL | F_CLOSEP)                                             \
    X(dir, F_SPECIAL | F_CLOSEP)                                                \
    X(dl, F_SPECIAL | F_CLOSEP | F_BREAKOUT)                                    \
    X(fieldset, F_SPECIAL | F_CLOSEP)                                           \
    X(figcaption, F_SPECIAL | F_CLOSEP)                                         \
    X(figure, F_SPECIAL | F_CLOSEP)                                             \
    X(footer, F_SPECIAL | F_CLOSEP)                                             \
    X(header, F_SPECIAL | F_CLOSEP)                                             \
    X(hgroup, F_SPECIAL | F_CLOSEP)                                             \
    X(main, F_SPECIAL | F_CLOSEP)                                               \
    X(menu, F_SPECIAL | F_CLOSEP | F_BREAKOUT)                                  \
    X(nav, F_SPECIAL | F_CLOSEP)                                                \
    X(ol, F_SPECIAL | F_CLOSEP | F_BREAKOUT)                                    \
    X(ul, F_SPECIAL | F_CLOSEP | F_BREAKOUT)                                    \
    X(section, F_SPECIAL | F_CLOSEP)                                            \
    X(summary, F_SPECIAL | F_CLOSEP)                                            \
    X(search, F_SPECIAL | F_CLOSEP)                                             \
    X(h1, F_SPECIAL | F_CLOSEP | F_HEADING | F_BREAKOUT)                        \
    X(h2, F_SPECIAL | F_CLOSEP | F_HEADING | F_BREAKOUT)                        \
    X(h3, F_SPECIAL | F_CLOSEP | F_HEADING | F_BREAKOUT)                        \
    X(h4, F_SPECIAL | F_CLOSEP | F_HEADING | F_BREAKOUT)                        \
    X(h5, F_SPECIAL | F_CLOSEP | F_HEADING | F_BREAKOUT)                        \
    X(h6, F_SPECIAL | F_CLOSEP | F_HEADING | F_BREAKOUT)                        \
    X(pre, F_SPECIAL | F_CLOSEP | F_SKIPNL | F_BREAKOUT)                        \
    X(listing, F_SPECIAL | F_CLOSEP | F_SKIPNL | F_BREAKOUT)                    \
    X(form, F_SPECIAL | F_CLOSEP)                                               \
    X(li, F_SPECIAL | F_CLOSEP | F_BREAKOUT)                                    \
    X(dd, F_SPECIAL | F_CLOSEP | F_BREAKOUT)                                    \
    X(dt, F_SPECIAL | F_CLOSEP | F_BREAKOUT)                                    \
    X(plaintext, F_SPECIAL | F_CLOSEP)                                          \
    X(xmp, F_SPECIAL | F_CLOSEP | F_RAW)                                        \
    X(hr, F_SPECIAL | F_CLOSEP | F_VOID | F_BREAKOUT)                           \
    X(table, F_SPECIAL | F_CLOSEP | F_SCOPE | F_BREAKOUT)                       \
    X(caption, F_SPECIAL | F_SCOPE | F_TABLE)                                   \
    X(colgroup, F_SPECIAL | F_TABLE)                                            \
    X(col, F_SPECIAL | F_VOID | F_TABLE)                                        \
    X(tbody, F_SPECIAL | F_TABLE)                                               \
    X(thead, F_SPECIAL | F_TABLE)                                               \
    X(tfoot, F_SPECIAL | F_TABLE)                                               \
    X(tr, F_SPECIAL | F_TABLE)                                                  \
    X(td, F_SPECIAL | F_SCOPE | F_TABLE)                                        \
    X(th, F_SPECIAL | F_SCOPE | F_TABLE)                                        \
    X(a, F_FORMAT)                                                              \
    X(b, F_FORMAT | F_BREAKOUT)                                                 \
    X(big, F_FORMAT | F_BREAKOUT)                                               \
    X(code, F_FORMAT | F_BREAKOUT)                                              \
    X(em, F_FORMAT | F_BREAKOUT)                                                \
    X(font, F_FORMAT)                                                           \
    X(i, F_FORMAT | F_BREAKOUT)                                                 \
    X(nobr, F_FORMAT | F_BREAKOUT)                                              \
    X(s, F_FORMAT | F_BREAKOUT)                                                 \
    X(small, F_FORMAT | F_BREAKOUT)                                             \
    X(strike, F_FORMAT | F_BREAKOUT)                                            \
    X(strong, F_FORMAT | F_BREAKOUT)                                            \
    X(tt, F_FORMAT | F_BREAKOUT)                                                \
    X(u, F_FORMAT | F_BREAKOUT)                                                 \
    X(span, F_BREAKOUT)                                                         \
    X(sub, F_BREAKOUT)                                                          \
    X(sup, F_BREAKOUT)                                                          \
    X(var, F_BREAKOUT)                                                          \
    X(ruby, F_BREAKOUT)                                                         \
    X(rb, 0)                                                                    \
    X(rp, 0)                                                                    \
    X(rt, 0)                                                                    \
    X(rtc, 0)                                                                   \
    X(area, F_SPECIAL | F_VOID)                                                 \
    X(br, F_SPECIAL | F_VOID | F_BREAKOUT)                                      \
    X(embed, F_SPECIAL | F_VOID | F_BREAKOUT)                                   \
    X(img, F_SPECIAL | F_VOID | F_BREAKOUT)                                     \
    X(image, F_VOID)                                                            \
    X(input, F_SPECIAL | F_VOID | F_CONTROL)                                    \
    X(keygen, F_SPECIAL | F_VOID)                                               \
    X(wbr, F_SPECIAL | F_VOID)                                                  \
    X(param, F_SPECIAL | F_VOID)                                                \
    X(source, F_SPECIAL | F_VOID)                                               \
    X(track, F_SPECIAL | F_VOID)                                                \
    X(basefont, F_SPECIAL | F_VOID)                                             \
    X(bgsound, F_SPECIAL | F_VOID)                                              \
    X(frame, F_SPECIAL | F_VOID)                                                \
    X(frameset, F_SPECIAL)                                                      \
    X(button, F_SPECIAL | F_CONTROL)                                            \
    X(select, F_SPECIAL | F_CONTROL)                                            \
    X(option, 0)                                                                \
    X(optgroup, 0)                                                              \
    X(textarea, F_SPECIAL | F_RCDATA | F_SKIPNL | F_CONTROL)                    \
    X(iframe, F_SPECIAL | F_RAW)                                                \
    X(noembed, F_SPECIAL | F_RAW)                                               \
    X(noframes, F_SPECIAL | F_RAW)                                              \
    X(applet, F_SPECIAL | F_SCOPE)                                              \
    X(marquee, F_SPECIAL | F_SCOPE)                                             \
    X(object, F_SPECIAL | F_SCOPE)                                              \
    X(svg, 0)                                                                   \
    X(math, 0)                                                                  \
    X(foreignobject, F_SCOPE)                                                   \
    X(desc, 0)                                                                  \
    X(label, 0)                                                                 \
    X(output, F_CONTROL)

enum TagId : int {
    T_UNKNOWN = 0,
#define GM_ENUM(n, f) T_##n,
    GM_TAGS(GM_ENUM)
#undef GM_ENUM
    T_COUNT
};

struct TagInfo {
    const char* name;
    uint32_t flags;
};

const TagInfo kTagInfo[T_COUNT] = {
    {"", 0},
#define GM_INFO(n, f) {#n, (f)},
    GM_TAGS(GM_INFO)
#undef GM_INFO
};

struct TagLookup {
    std::unordered_map<std::string_view, int> map;
    TagLookup() {
        map.reserve(T_COUNT * 2);
        for (int i = 1; i < T_COUNT; i++) map.emplace(kTagInfo[i].name, i);
    }
    int find(std::string_view name) const {
        auto it = map.find(name);
        return it == map.end() ? T_UNKNOWN : it->second;
    }
};

const TagLookup& tagLookup() {
    static const TagLookup lookup;
    return lookup;
}

const size_t kMaxDepth = 512;

// ---------------------------------------------------------------- parser

struct OpenElement {
    Node* node;
    int id;
    uint32_t flags;
    bool foreign;
};

class Parser {
public:
    Parser(const std::string& src, Document* doc)
        : s_(src.data()), end_(src.data() + src.size()), p_(src.data()), doc_(doc), lookup_(tagLookup()) {
        stack_.reserve(64);
    }

    void run();

private:
    // wejście
    const char* s_;
    const char* end_;
    const char* p_;

    Document* doc_;
    const TagLookup& lookup_;
    Node* html_ = nullptr;
    Node* head_ = nullptr;
    Node* body_ = nullptr;
    std::vector<OpenElement> stack_;
    bool bodyStarted_ = false;
    bool skipNewline_ = false;
    bool titleSet_ = false;
    bool baseSet_ = false;
    bool refreshSet_ = false;
    Node* formPtr_ = nullptr;
    int formCounter_ = 0;

    // bieżący tag
    std::string tagName_;
    std::vector<std::pair<std::string, std::string>> attrs_;
    bool selfClosing_ = false;

    // ---------------------------------------------------------------- pomocnicze
    static uint32_t flagsOf(int id) { return kTagInfo[id].flags; }

    Node* current() {
        if (!bodyStarted_) return head_ ? head_ : (html_ ? html_ : doc_);
        return stack_.empty() ? body_ : stack_.back().node;
    }
    int currentId() const { return stack_.empty() ? T_UNKNOWN : stack_.back().id; }
    bool inForeign() const {
        if (stack_.empty() || !stack_.back().foreign) return false;
        int id = stack_.back().id;
        return !(id == T_foreignobject || id == T_desc || id == T_title);
    }

    void ensureHtml() {
        if (html_) return;
        auto n = std::make_unique<Node>();
        n->tag = "html";
        html_ = doc_->appendChild(std::move(n));
        stack_.clear();
        stack_.push_back({html_, T_html, flagsOf(T_html), false});
    }
    void ensureHead() {
        ensureHtml();
        if (head_) return;
        auto n = std::make_unique<Node>();
        n->tag = "head";
        head_ = html_->appendChild(std::move(n));
    }
    void startBody() {
        if (bodyStarted_) return;
        ensureHead();
        bodyStarted_ = true;
        if (!body_) {
            auto n = std::make_unique<Node>();
            n->tag = "body";
            body_ = html_->appendChild(std::move(n));
        }
        stack_.resize(1);
        stack_.push_back({body_, T_body, flagsOf(T_body), false});
    }

    void popTo(size_t index) {  // zdejmuje element o indeksie index i wszystko powyżej
        if (index < 2) index = 2;  // html i body zostają zawsze
        if (index < stack_.size()) stack_.resize(index);
    }

    // Szuka elementu o danym id w zasięgu. kind: 0 domyślny, 1 przycisk, 2 lista, 3 tabela. Zwraca indeks lub -1.
    int inScope(int id, int kind) const {
        for (size_t i = stack_.size(); i-- > 0;) {
            const OpenElement& e = stack_[i];
            if (e.id == id && !e.foreign) return (int)i;
            if (kind == 3) {
                if (e.id == T_html || e.id == T_table || e.id == T_template) return -1;
            } else {
                if ((e.flags & F_SCOPE) || e.id == T_svg || e.id == T_math) return -1;
                if (kind == 1 && e.id == T_button) return -1;
                if (kind == 2 && (e.id == T_ol || e.id == T_ul)) return -1;
            }
        }
        return -1;
    }

    void closeP() {
        int i = inScope(T_p, 1);
        if (i >= 0) popTo((size_t)i);
    }

    // ---------------------------------------------------------------- wstawianie

    bool isTableContext() const {
        int id = currentId();
        return id == T_table || id == T_tbody || id == T_thead || id == T_tfoot || id == T_tr;
    }

    /// Wstawia węzeł w bieżącym miejscu (z foster-parenting dla treści wewnątrz tabeli).
    Node* insertNode(std::unique_ptr<Node> n, bool foster) {
        if (foster && isTableContext()) {
            // znajdź ostatni otwarty <table> i wstaw przed nim
            for (size_t i = stack_.size(); i-- > 0;) {
                if (stack_[i].id == T_table) {
                    Node* table = stack_[i].node;
                    Node* parent = table->parent;
                    if (!parent) break;
                    n->parent = parent;
                    for (size_t k = 0; k < parent->children.size(); k++) {
                        if (parent->children[k].get() == table) {
                            parent->children.insert(parent->children.begin() + k, std::move(n));
                            return parent->children[k].get();
                        }
                    }
                    break;
                }
            }
        }
        return current()->appendChild(std::move(n));
    }

    Node* createElement(int id, bool takeAttrs) {
        auto n = std::make_unique<Node>();
        if (id != T_UNKNOWN) n->tag = kTagInfo[id].name;
        else n->tag = tagName_;
        if (takeAttrs) {
            n->attrs = std::move(attrs_);
            attrs_.clear();
        }
        bool foster = !(flagsOf(id) & F_TABLE) && id != T_form && id != T_style && id != T_template;
        if (id == T_input) {
            const std::string* t = n->attr("type");
            if (t && iequals(*t, "hidden")) foster = false;
        }
        Node* node = insertNode(std::move(n), foster);
        if ((flagsOf(id) & F_CONTROL) && formPtr_ && !node->hasAttr("form")) associateWithForm(node);
        return node;
    }

    void associateWithForm(Node* control) {
        for (Node* a = control->parent; a; a = a->parent)
            if (a->is("form")) return;  // przodek już jest formularzem
        std::string id = formPtr_->attrOr("id");
        if (id.empty()) {
            id = "__gm_form_" + std::to_string(++formCounter_);
            formPtr_->setAttr("id", id);
        }
        control->setAttr("form", id);
    }

    void push(Node* n, int id, bool foreign) {
        if (stack_.size() >= kMaxDepth) return;  // zbyt głęboko: treść trafi do rodzica
        stack_.push_back({n, id, flagsOf(id), foreign});
    }

    void appendText(const char* a, const char* b, bool decode) {
        if (a >= b) return;
        if (skipNewline_) {
            skipNewline_ = false;
            if (*a == '\n') {
                a++;
                if (a >= b) return;
            }
        }
        if (!bodyStarted_) {
            const char* q = a;
            while (q < b && isAsciiWs(*q)) q++;
            if (q == b) return;  // białe znaki przed <body> pomijamy
            startBody();
        }
        Node* parent = current();
        bool foster = false;
        if (isTableContext()) {
            const char* q = a;
            while (q < b && isAsciiWs(*q)) q++;
            foster = q < b;
        }
        Node* target = nullptr;
        if (!foster) {
            if (!parent->children.empty() && parent->children.back()->type == NodeType::Text)
                target = parent->children.back().get();
        }
        if (!target) {
            auto t = std::make_unique<Node>();
            t->type = NodeType::Text;
            if (foster) {
                target = insertNode(std::move(t), true);
                // połącz z poprzednim tekstem przed tabelą, jeśli jest
                Node* par = target->parent;
                size_t k = 0;
                while (k < par->children.size() && par->children[k].get() != target) k++;
                if (k > 0 && par->children[k - 1]->type == NodeType::Text) {
                    Node* prev = par->children[k - 1].get();
                    par->children.erase(par->children.begin() + k);
                    target = prev;
                }
            } else {
                target = parent->appendChild(std::move(t));
            }
        }
        if (decode && std::memchr(a, '&', b - a))
            decodeEntitiesInto(target->text, a, b, false);
        else
            target->text.append(a, b - a);
    }

    void appendComment(const char* a, const char* b) {
        auto c = std::make_unique<Node>();
        c->type = NodeType::Comment;
        c->text.assign(a, b - a);
        Node* parent = bodyStarted_ ? current() : (head_ ? head_ : (html_ ? html_ : doc_));
        parent->appendChild(std::move(c));
    }

    // ---------------------------------------------------------------- tokenizer

    /// Szuka "</name" (bez wielkości liter) zakończonego białym znakiem, '/' lub '>'. Zwraca początek '<' lub end_.
    const char* findEndTag(const char* from, std::string_view name) {
        const char* q = from;
        size_t n = name.size();
        while (q < end_) {
            const char* lt = (const char*)std::memchr(q, '<', end_ - q);
            if (!lt) return end_;
            if (lt + 2 + n <= end_ && lt[1] == '/') {
                bool match = true;
                for (size_t i = 0; i < n; i++)
                    if (lowerAscii(lt[2 + i]) != name[i]) { match = false; break; }
                if (match) {
                    const char* after = lt + 2 + n;
                    if (after >= end_ || isAsciiWs(*after) || *after == '/' || *after == '>') return lt;
                }
            }
            q = lt + 1;
        }
        return end_;
    }

    /// Pomija od pozycji '<' końcowego tagu do za '>'.
    const char* skipTag(const char* lt) {
        if (lt >= end_) return end_;
        const char* gt = (const char*)std::memchr(lt, '>', end_ - lt);
        return gt ? gt + 1 : end_;
    }

    /// Czyta tekst RAWTEXT/RCDATA do końcowego tagu; ustawia [a,b) i przesuwa p_.
    void readRawText(std::string_view name, const char*& a, const char*& b) {
        a = p_;
        b = findEndTag(p_, name);
        p_ = skipTag(b);
    }

    /// Pomija zawartość <template> z uwzględnieniem zagnieżdżeń.
    void skipTemplate() {
        int depth = 1;
        const char* q = p_;
        while (q < end_) {
            const char* lt = (const char*)std::memchr(q, '<', end_ - q);
            if (!lt) { q = end_; break; }
            if (lt + 9 <= end_ && istartsWith(std::string_view(lt + 1, 8), "template")) {
                depth++;
            } else if (lt + 10 <= end_ && lt[1] == '/' && istartsWith(std::string_view(lt + 2, 8), "template")) {
                if (--depth == 0) { q = skipTag(lt); p_ = q; return; }
            }
            q = lt + 1;
        }
        p_ = end_;
    }

    /// Parsuje tag startowy od p_ (wskazuje '<'). Zwraca false, gdy tag ucięty (EOF).
    bool readStartTag() {
        const char* q = p_ + 1;
        tagName_.clear();
        while (q < end_ && !isAsciiWs(*q) && *q != '/' && *q != '>') tagName_.push_back(lowerAscii(*q++));
        attrs_.clear();
        selfClosing_ = false;
        while (true) {
            while (q < end_ && (isAsciiWs(*q) || *q == '/')) {
                if (*q == '/' && q + 1 < end_ && q[1] == '>') selfClosing_ = true;
                q++;
            }
            if (q >= end_) { p_ = end_; return false; }
            if (*q == '>') { q++; break; }
            // nazwa atrybutu
            const char* ns = q;
            q++;  // pierwszy znak może być nawet '='
            while (q < end_ && !isAsciiWs(*q) && *q != '/' && *q != '>' && *q != '=') q++;
            const char* ne = q;
            while (q < end_ && isAsciiWs(*q)) q++;
            const char* vs = nullptr;
            const char* ve = nullptr;
            if (q < end_ && *q == '=') {
                q++;
                while (q < end_ && isAsciiWs(*q)) q++;
                if (q < end_ && (*q == '"' || *q == '\'')) {
                    char quote = *q++;
                    vs = q;
                    const char* e = (const char*)std::memchr(q, quote, end_ - q);
                    if (!e) { p_ = end_; return false; }
                    ve = e;
                    q = e + 1;
                } else {
                    vs = q;
                    while (q < end_ && !isAsciiWs(*q) && *q != '>') q++;
                    ve = q;
                }
            }
            // duplikaty: pierwszy wygrywa
            size_t nlen = ne - ns;
            bool dup = false;
            for (auto& at : attrs_) {
                if (at.first.size() == nlen) {
                    size_t k = 0;
                    while (k < nlen && at.first[k] == lowerAscii(ns[k])) k++;
                    if (k == nlen) { dup = true; break; }
                }
            }
            if (dup) continue;
            attrs_.emplace_back();
            auto& at = attrs_.back();
            at.first.resize(nlen);
            for (size_t k = 0; k < nlen; k++) at.first[k] = lowerAscii(ns[k]);
            if (vs) {
                if (std::memchr(vs, '&', ve - vs)) {
                    at.second.reserve(ve - vs);
                    decodeEntitiesInto(at.second, vs, ve, true);
                } else {
                    at.second.assign(vs, ve - vs);
                }
            }
        }
        p_ = q;
        return true;
    }

    // ---------------------------------------------------------------- obsługa dokumentu

    void handleHeadOnly(int id, Node* el);
    void startTag();
    void endTag(std::string_view name);
    void handleTableStart(int id);
    void finish();
};

void Parser::run() {
    while (p_ < end_) {
        const char* lt = (const char*)std::memchr(p_, '<', end_ - p_);
        if (!lt) {
            appendText(p_, end_, true);
            p_ = end_;
            break;
        }
        if (lt > p_) appendText(p_, lt, true);
        skipNewline_ = false;
        p_ = lt;
        if (p_ + 1 >= end_) {
            appendText(p_, end_, false);
            p_ = end_;
            break;
        }
        char c = p_[1];
        if (isAsciiAlpha(c)) {
            if (!readStartTag()) break;
            startTag();
        } else if (c == '/') {
            if (p_ + 2 < end_ && isAsciiAlpha(p_[2])) {
                const char* ns = p_ + 2;
                const char* q = ns;
                while (q < end_ && !isAsciiWs(*q) && *q != '/' && *q != '>') q++;
                tagName_.assign(ns, q - ns);
                for (auto& ch : tagName_) ch = lowerAscii(ch);
                // atrybuty w końcowym tagu ignorujemy (cudzysłowy mogą zawierać '>')
                while (q < end_ && *q != '>') {
                    if (*q == '"' || *q == '\'') {
                        const char* e = (const char*)std::memchr(q + 1, *q, end_ - q - 1);
                        q = e ? e + 1 : end_;
                    } else {
                        q++;
                    }
                }
                if (q >= end_) { p_ = end_; break; }
                p_ = q + 1;
                endTag(tagName_);
            } else if (p_ + 2 < end_ && p_[2] == '>') {
                p_ += 3;  // "</>" — ignorowane
            } else {
                const char* gt = (const char*)std::memchr(p_, '>', end_ - p_);
                const char* e = gt ? gt : end_;
                appendComment(p_ + 2, e);
                p_ = gt ? gt + 1 : end_;
            }
        } else if (c == '!') {
            if (p_ + 4 <= end_ && p_[2] == '-' && p_[3] == '-') {
                const char* cs = p_ + 4;
                if (cs < end_ && *cs == '>') { appendComment(cs, cs); p_ = cs + 1; continue; }
                if (cs + 1 < end_ && cs[0] == '-' && cs[1] == '>') { appendComment(cs, cs); p_ = cs + 2; continue; }
                const char* q = cs;
                const char* ce = end_;
                while (q < end_) {
                    const char* dash = (const char*)std::memchr(q, '-', end_ - q);
                    if (!dash) break;
                    if (dash + 2 < end_ && dash[1] == '-' && dash[2] == '>') { ce = dash; break; }
                    if (dash + 3 < end_ && dash[1] == '-' && dash[2] == '!' && dash[3] == '>') { ce = dash; break; }
                    q = dash + 1;
                }
                appendComment(cs, ce);
                if (ce >= end_) p_ = end_;
                else p_ = (const char*)std::memchr(ce, '>', end_ - ce) + 1;
            } else if (p_ + 9 <= end_ && std::memcmp(p_ + 2, "[CDATA[", 7) == 0) {
                const char* cs = p_ + 9;
                const char* q = cs;
                const char* ce = end_;
                while (q + 2 < end_) {
                    const char* br = (const char*)std::memchr(q, ']', end_ - q);
                    if (!br || br + 2 >= end_) break;
                    if (br[1] == ']' && br[2] == '>') { ce = br; break; }
                    q = br + 1;
                }
                if (inForeign()) {
                    appendText(cs, ce, false);
                } else {
                    appendComment(cs, ce);
                }
                p_ = ce >= end_ ? end_ : ce + 3;
            } else {
                // <!DOCTYPE ...> i inne deklaracje
                const char* gt = (const char*)std::memchr(p_, '>', end_ - p_);
                p_ = gt ? gt + 1 : end_;
            }
        } else if (c == '?') {
            const char* gt = (const char*)std::memchr(p_, '>', end_ - p_);
            p_ = gt ? gt + 1 : end_;
        } else {
            appendText(p_, p_ + 1, false);
            p_++;
        }
    }
    finish();
}

void Parser::handleHeadOnly(int id, Node* el) {
    switch (id) {
        case T_base:
            if (!baseSet_) {
                const std::string* href = el->attr("href");
                if (href) {
                    std::string r = resolveUrl(doc_->url, trim(*href));
                    if (!r.empty()) {
                        doc_->baseUrl = r;
                        baseSet_ = true;
                    }
                }
            }
            break;
        case T_meta: {
            const std::string* cs = el->attr("charset");
            if (cs && doc_->charset.empty()) {
                std::string c = canonicalCharset(*cs);
                doc_->charset = c.empty() ? toLower(trim(*cs)) : c;
            }
            const std::string* he = el->attr("http-equiv");
            if (!he) break;
            const std::string* content = el->attr("content");
            if (!content) break;
            if (iequals(trim(*he), "content-type") && doc_->charset.empty()) {
                std::string_view ct(*content);
                size_t pos = 0;
                while (pos + 7 <= ct.size() && !iequals(ct.substr(pos, 7), "charset")) pos++;
                if (pos + 7 <= ct.size()) {
                    size_t k = pos + 7;
                    while (k < ct.size() && (isAsciiWs(ct[k]) || ct[k] == '=' || ct[k] == '"' || ct[k] == '\'')) k++;
                    size_t e = k;
                    while (e < ct.size() && !isAsciiWs(ct[e]) && ct[e] != ';' && ct[e] != '"' && ct[e] != '\'') e++;
                    std::string c = canonicalCharset(ct.substr(k, e - k));
                    if (!c.empty()) doc_->charset = c;
                }
            } else if (iequals(trim(*he), "refresh") && !refreshSet_) {
                // "5; url=http://..." / "0;URL='x'" / "3, x"
                const std::string& v = *content;
                size_t i = 0, n = v.size();
                while (i < n && isAsciiWs(v[i])) i++;
                size_t ds = i;
                double delay = 0;
                while (i < n && isAsciiDigit(v[i])) delay = delay * 10 + (v[i++] - '0');
                bool hasDigits = i > ds;
                while (i < n && (isAsciiDigit(v[i]) || v[i] == '.')) i++;
                if (!hasDigits && !(i < n && v[i] == '.')) break;
                while (i < n && isAsciiWs(v[i])) i++;
                if (i < n && (v[i] == ';' || v[i] == ',')) i++;
                while (i < n && isAsciiWs(v[i])) i++;
                if (i + 3 <= n && iequals(std::string_view(v).substr(i, 3), "url")) {
                    size_t k = i + 3;
                    while (k < n && isAsciiWs(v[k])) k++;
                    if (k < n && v[k] == '=') {
                        i = k + 1;
                        while (i < n && isAsciiWs(v[i])) i++;
                    }
                }
                std::string url;
                if (i < n && (v[i] == '"' || v[i] == '\'')) {
                    char q = v[i++];
                    size_t e = v.find(q, i);
                    url = v.substr(i, e == std::string::npos ? std::string::npos : e - i);
                } else {
                    url = trim(v.substr(i));
                }
                if (delay <= 5 && !url.empty()) {
                    doc_->metaRefresh = url;  // rozwiązywany względem baseUrl w finish()
                    refreshSet_ = true;
                }
            }
            break;
        }
        case T_link: {
            const std::string* rel = el->attr("rel");
            const std::string* href = el->attr("href");
            if (!rel || !href || el->hasAttr("disabled")) break;
            bool sheet = false, alternate = false;
            const std::string& r = *rel;
            size_t i = 0;
            while (i < r.size()) {
                while (i < r.size() && isAsciiWs(r[i])) i++;
                size_t j = i;
                while (j < r.size() && !isAsciiWs(r[j])) j++;
                std::string_view tok(r.data() + i, j - i);
                if (iequals(tok, "stylesheet")) sheet = true;
                else if (iequals(tok, "alternate")) alternate = true;
                i = j;
            }
            std::string h = trim(*href);
            if (sheet && !alternate && !h.empty()) {
                StyleSource src;
                src.isLink = true;
                src.content = std::move(h);
                src.media = trim(el->attrOr("media"));
                doc_->styles.push_back(std::move(src));
            }
            break;
        }
        default:
            break;
    }
}

void Parser::handleTableStart(int id) {
    if (inScope(T_table, 3) < 0) return;  // poza tabelą — ignoruj
    auto clearTo = [&](std::initializer_list<int> ids) {
        while (stack_.size() > 2) {
            int cur = currentId();
            for (int x : ids)
                if (cur == x) return;
            stack_.pop_back();
        }
    };
    auto implied = [&](int tid) {
        Node* n = createElement(tid, false);
        push(n, tid, false);
    };
    switch (id) {
        case T_td:
        case T_th: {
            int i = inScope(T_td, 3);
            int j = inScope(T_th, 3);
            int k = i > j ? i : j;
            if (k >= 0) popTo((size_t)k);
            clearTo({T_tr, T_tbody, T_thead, T_tfoot, T_table, T_html, T_template});
            if (currentId() == T_table) implied(T_tbody);
            if (currentId() == T_tbody || currentId() == T_thead || currentId() == T_tfoot) implied(T_tr);
            break;
        }
        case T_tr: {
            int i = inScope(T_tr, 3);
            if (i >= 0) popTo((size_t)i);
            clearTo({T_tbody, T_thead, T_tfoot, T_table, T_html, T_template});
            if (currentId() == T_table) implied(T_tbody);
            break;
        }
        case T_col:
            if (currentId() != T_colgroup) {
                clearTo({T_table, T_html, T_template});
                implied(T_colgroup);
            }
            break;
        default:  // tbody thead tfoot caption colgroup
            clearTo({T_table, T_html, T_template});
            break;
    }
    Node* el = createElement(id, true);
    if (!(flagsOf(id) & F_VOID)) push(el, id, false);
}

void Parser::startTag() {
    int id = lookup_.find(tagName_);
    if (id == T_image) {
        id = T_img;
    }
    uint32_t flags = flagsOf(id);

    // ---- treść obca (SVG/MathML)
    if (inForeign()) {
        bool breakout = (flags & F_BREAKOUT) != 0;
        if (id == T_font) {
            for (auto& a : attrs_)
                if (a.first == "color" || a.first == "face" || a.first == "size") breakout = true;
        }
        if (!breakout) {
            if (id == T_script || id == T_style) {
                if (selfClosing_) return;
                const char *a, *b;
                readRawText(kTagInfo[id].name, a, b);
                if (id == T_style) {
                    StyleSource src;
                    src.content.assign(a, b - a);
                    doc_->styles.push_back(std::move(src));
                }
                return;
            }
            Node* el = createElement(id, true);
            if (!selfClosing_) push(el, id, true);
            return;
        }
        while (stack_.size() > 2 && stack_.back().foreign) stack_.pop_back();
    }

    // ---- elementy specjalne dokumentu
    switch (id) {
        case T_html:
            ensureHtml();
            for (auto& a : attrs_)
                if (!html_->hasAttr(a.first)) html_->attrs.push_back(std::move(a));
            return;
        case T_head:
            ensureHead();
            return;
        case T_body:
        case T_frameset:
            if (!body_) {
                ensureHead();
                auto n = std::make_unique<Node>();
                n->tag = "body";
                n->attrs = std::move(attrs_);
                attrs_.clear();
                body_ = html_->appendChild(std::move(n));
            } else {
                for (auto& a : attrs_)
                    if (!body_->hasAttr(a.first)) body_->attrs.push_back(std::move(a));
            }
            startBody();
            return;
        case T_frame:
            return;
        case T_template:
            if (!selfClosing_) skipTemplate();
            return;
        default:
            break;
    }

    // ---- elementy z <head>
    if (flags & F_HEADONLY) {
        if (!bodyStarted_) ensureHead();
        if (id == T_script) {
            // Element <script> trafia do drzewa (bez dzieci, display:none), a treść do Document::scripts.
            // Wykonuje je tylko moduł JS, gdy JavaScript jest włączony w ustawieniach.
            ScriptSource s;
            for (auto& at : attrs_) {
                if (at.first == "src") s.src = trim(at.second);
                else if (at.first == "type") s.type = toLower(trim(at.second));
                else if (at.first == "async") s.async = true;
                else if (at.first == "defer") s.defer = true;
            }
            Node* el = createElement(id, true);
            const char *a, *b;
            if (selfClosing_) { a = b = nullptr; }
            else readRawText("script", a, b);
            if (a && b > a) {
                s.code.assign(a, b - a);
                // Treść także jako węzeł tekstowy: skrypty stron czytają dane z <script type="application/json">
                // (np. __NEXT_DATA__ w Next.js, JSON-LD) przez textContent — bez tego strony z JS nie startowały.
                auto t = std::make_unique<Node>();
                t->type = NodeType::Text;
                t->text = s.code;
                el->appendChild(std::move(t));
            }
            s.element = el;
            doc_->scripts.push_back(std::move(s));
            return;
        }
        if (id == T_style) {
            const char *a, *b;
            std::string media;
            for (auto& at : attrs_)
                if (at.first == "media") media = trim(at.second);
            const std::string* type = nullptr;
            for (auto& at : attrs_)
                if (at.first == "type") type = &at.second;
            bool css = !type || type->empty() || iequals(trim(*type), "text/css");
            Node* styleEl = createElement(id, true);
            readRawText("style", a, b);
            if (a && b > a) {   // treść także w DOM (textContent, CSSOM, zbieranie arkuszy po zmianach JS)
                auto t = std::make_unique<Node>();
                t->type = NodeType::Text;
                t->text.assign(a, b - a);
                styleEl->appendChild(std::move(t));
            }
            if (css) {
                StyleSource src;
                src.content.assign(a, b - a);
                src.media = std::move(media);
                doc_->styles.push_back(std::move(src));
            }
            return;
        }
        if (id == T_title) {
            Node* el = createElement(id, true);
            const char *a, *b;
            readRawText("title", a, b);
            if (a < b) {
                auto t = std::make_unique<Node>();
                t->type = NodeType::Text;
                decodeEntitiesInto(t->text, a, b, false);
                el->appendChild(std::move(t));
            }
            if (!titleSet_) {
                titleSet_ = true;
                std::string raw = el->textContent();
                std::string out;
                out.reserve(raw.size());
                bool space = false;
                for (char c : raw) {
                    if (isAsciiWs(c)) { space = !out.empty(); continue; }
                    if (space) { out.push_back(' '); space = false; }
                    out.push_back(c);
                }
                doc_->title = std::move(out);
            }
            return;
        }
        Node* el = createElement(id, true);  // base, meta, link (puste)
        handleHeadOnly(id, el);
        return;
    }

    // ---- treść body
    startBody();

    if (id == T_frame) return;

    // tabele
    if (id == T_td || id == T_th || id == T_tr || id == T_tbody || id == T_thead || id == T_tfoot ||
        id == T_caption || id == T_colgroup || id == T_col) {
        handleTableStart(id);
        return;
    }

    // automatyczne zamykanie
    if (flags & F_CLOSEP) {
        if (id == T_table && isTableContext()) {
            int t = inScope(T_table, 3);
            if (t >= 0) popTo((size_t)t);
        } else {
            closeP();
        }
    }
    switch (id) {
        case T_h1: case T_h2: case T_h3: case T_h4: case T_h5: case T_h6:
            if (flagsOf(currentId()) & F_HEADING) stack_.pop_back();
            break;
        case T_li:
        case T_dd:
        case T_dt:
            for (size_t i = stack_.size(); i-- > 2;) {
                int cur = stack_[i].id;
                bool match = (id == T_li) ? cur == T_li : (cur == T_dd || cur == T_dt);
                if (match) { popTo(i); break; }
                uint32_t f = stack_[i].flags;
                if ((f & F_SPECIAL) && cur != T_address && cur != T_div && cur != T_p) break;
            }
            break;
        case T_option:
            if (currentId() == T_option) stack_.pop_back();
            break;
        case T_optgroup:
            if (currentId() == T_option) stack_.pop_back();
            if (currentId() == T_optgroup) stack_.pop_back();
            break;
        case T_select: {
            int i = inScope(T_select, 0);
            if (i >= 0) { popTo((size_t)i); return; }  // <select> w <select> zamyka
            break;
        }
        case T_input:
        case T_textarea: {
            int i = inScope(T_select, 0);
            if (i >= 0) popTo((size_t)i);
            break;
        }
        case T_rb: case T_rtc:
            if (inScope(T_ruby, 0) >= 0)
                while (stack_.size() > 2 && (currentId() == T_rb || currentId() == T_rt || currentId() == T_rp ||
                                             currentId() == T_rtc))
                    stack_.pop_back();
            break;
        case T_rt: case T_rp:
            if (inScope(T_ruby, 0) >= 0)
                while (stack_.size() > 2 && (currentId() == T_rb || currentId() == T_rt || currentId() == T_rp))
                    stack_.pop_back();
            break;
        case T_a: {
            int i = inScope(T_a, 0);
            if (i >= 0) popTo((size_t)i);
            break;
        }
        case T_button: {
            int i = inScope(T_button, 0);
            if (i >= 0) popTo((size_t)i);
            break;
        }
        case T_nobr: {
            int i = inScope(T_nobr, 0);
            if (i >= 0) popTo((size_t)i);
            break;
        }
        case T_form:
            if (formPtr_ && inScope(T_form, 0) >= 0) return;  // zagnieżdżony formularz — ignoruj
            break;
        default:
            break;
    }

    if (id == T_form && isTableContext()) {
        // <form> bezpośrednio w tabeli: pusty element, kontrolki wiązane przez atrybut form=
        Node* el = createElement(id, true);
        formPtr_ = el;
        return;
    }

    Node* el = createElement(id, true);
    if (id == T_form) formPtr_ = el;

    if (flags & F_VOID) return;

    if (flags & (F_RAW | F_RCDATA)) {
        const char *a, *b;
        readRawText(kTagInfo[id].name, a, b);
        if (id == T_textarea) {
            if (a < b && *a == '\n') a++;
            if (a < b) {
                auto t = std::make_unique<Node>();
                t->type = NodeType::Text;
                decodeEntitiesInto(t->text, a, b, false);
                el->appendChild(std::move(t));
            }
        } else if (id == T_xmp) {
            if (a < b) {
                auto t = std::make_unique<Node>();
                t->type = NodeType::Text;
                t->text.assign(a, b - a);
                el->appendChild(std::move(t));
            }
        }
        // iframe/noembed/noframes: treść ignorowana
        return;
    }

    if (id == T_plaintext) {
        auto t = std::make_unique<Node>();
        t->type = NodeType::Text;
        t->text.assign(p_, end_ - p_);
        el->appendChild(std::move(t));
        p_ = end_;
        return;
    }

    bool foreign = (id == T_svg || id == T_math);
    if (foreign && selfClosing_) return;
    push(el, id, foreign);
    if (flags & F_SKIPNL) skipNewline_ = true;
}

void Parser::endTag(std::string_view name) {
    int id = lookup_.find(name);

    // treść obca: szukaj pasującego elementu, dopóki jesteśmy w SVG/MathML
    if (!stack_.empty() && stack_.back().foreign) {
        for (size_t i = stack_.size(); i-- > 2;) {
            if (!stack_[i].foreign) break;
            if (stack_[i].node->tag == name) { popTo(i); return; }
        }
        if (inForeign()) {
            if (id == T_UNKNOWN || !(flagsOf(id) & F_BREAKOUT)) return;
        }
    }

    if (!bodyStarted_) {
        if (id == T_head || id == T_html || id == T_body || id == T_title || id == T_style) return;
        if (id != T_br && id != T_p) return;  // inne końcowe tagi przed body ignorujemy
        startBody();
    }

    switch (id) {
        case T_html:
        case T_body:
        case T_head:
        case T_template:
        case T_frameset:
            return;
        case T_br: {
            attrs_.clear();
            createElement(T_br, false);
            return;
        }
        case T_p: {
            int i = inScope(T_p, 1);
            if (i >= 0) popTo((size_t)i);
            return;
        }
        case T_li: {
            int i = inScope(T_li, 2);
            if (i >= 0) popTo((size_t)i);
            return;
        }
        case T_h1: case T_h2: case T_h3: case T_h4: case T_h5: case T_h6: {
            for (size_t i = stack_.size(); i-- > 2;) {
                const OpenElement& e = stack_[i];
                if ((e.flags & F_HEADING) && !e.foreign) { popTo(i); return; }
                if (e.flags & F_SCOPE) return;
            }
            return;
        }
        case T_form: {
            formPtr_ = nullptr;
            int i = inScope(T_form, 0);
            if (i >= 0) popTo((size_t)i);
            return;
        }
        case T_td: case T_th: case T_tr: case T_tbody: case T_thead: case T_tfoot: case T_table: case T_caption:
        case T_colgroup: {
            int i = inScope(id, 3);
            if (i >= 0) popTo((size_t)i);
            return;
        }
        case T_select: {
            int i = inScope(T_select, 0);
            if (i >= 0) popTo((size_t)i);
            return;
        }
        case T_option:
        case T_optgroup:
            if (currentId() == T_option && id == T_optgroup) stack_.pop_back();
            if (currentId() == id) stack_.pop_back();
            return;
        default:
            break;
    }

    uint32_t flags = flagsOf(id);
    if (id != T_UNKNOWN && (flags & F_SPECIAL)) {
        int i = inScope(id, 0);
        if (i >= 0) popTo((size_t)i);
        return;
    }
    if (flags & F_FORMAT) {
        // elementy formatujące: zamknij nawet przez bloki (zastępuje algorytm adopcji)
        int i = inScope(id, 0);
        if (i >= 0) popTo((size_t)i);
        return;
    }
    // inne: zdejmij do pasującego, ale nie przez elementy "special"
    for (size_t i = stack_.size(); i-- > 2;) {
        const OpenElement& e = stack_[i];
        if (e.node->tag == name && !e.foreign) { popTo(i); return; }
        if (e.flags & F_SPECIAL) return;
    }
}

void Parser::finish() {
    ensureHead();
    if (!body_) {
        auto n = std::make_unique<Node>();
        n->tag = "body";
        body_ = html_->appendChild(std::move(n));
    }
    if (!doc_->metaRefresh.empty()) {
        std::string r = resolveUrl(doc_->baseUrl, doc_->metaRefresh);
        doc_->metaRefresh = r;
    }
}

}  // namespace

std::unique_ptr<Document> parseHtml(const std::string& utf8, const std::string& documentUrl) {
    auto doc = std::make_unique<Document>();
    doc->url = documentUrl;
    doc->baseUrl = documentUrl;
    const std::string* src = &utf8;
    std::string normalized;
    if (std::memchr(utf8.data(), '\r', utf8.size())) {
        // normalizacja końców linii: CRLF i CR -> LF
        normalized.reserve(utf8.size());
        const char* p = utf8.data();
        const char* e = p + utf8.size();
        while (p < e) {
            const char* cr = (const char*)std::memchr(p, '\r', e - p);
            if (!cr) { normalized.append(p, e - p); break; }
            normalized.append(p, cr - p);
            normalized.push_back('\n');
            p = cr + 1;
            if (p < e && *p == '\n') p++;
        }
        src = &normalized;
    }
    Parser parser(*src, doc.get());
    parser.run();
    return doc;
}

}  // namespace gm
