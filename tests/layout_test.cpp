// GM Engine — testy layoutu (bez parsera HTML i CSS: drzewa budowane ręcznie).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include "gm/html.h"
#include "gm/layout.h"

using namespace gm;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                                 \
    do {                                                                            \
        if (cond) ++g_pass;                                                         \
        else { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)
#define NEAR(a, b) CHECK(std::fabs((double)(a) - (double)(b)) < 0.6)

// ------------------------------------------------------------------ fakes
struct FakeMeasurer : TextMeasurer {
    int calls = 0;
    float width(const FontDesc& f, const std::string& s) override {
        ++calls;
        size_t n = 0;
        for (char ch : s) if (((unsigned char)ch & 0xC0) != 0x80) ++n;
        return 0.5f * f.size * (float)n;
    }
    FontMetrics metrics(const FontDesc& f) override { return {0.8f * f.size, 0.2f * f.size, 0}; }
};

struct FakeImages : ImageProvider {
    std::map<std::string, std::pair<int, int>> known;
    bool imageSize(const std::string& url, int& w, int& h) override {
        auto it = known.find(url);
        if (it == known.end()) return false;
        w = it->second.first;
        h = it->second.second;
        return true;
    }
};

// ------------------------------------------------------------------ DOM helpers
using SP = std::shared_ptr<ComputedStyle>;

static SP S(Display d = Display::Block) {
    auto s = std::make_shared<ComputedStyle>();
    s->display = d;
    s->fontSize = 10;   // tests use 10px text: 5px per char, line height 10
    return s;
}
static SP inh(const SP& p, Display d) {   // inherited text props copied
    auto s = std::make_shared<ComputedStyle>();
    s->display = d;
    s->color = p->color;
    s->fontSize = p->fontSize;
    s->fontFamily = p->fontFamily;
    s->lineHeight = p->lineHeight;
    s->textAlign = p->textAlign;
    s->whiteSpace = p->whiteSpace;
    s->listStyle = p->listStyle;
    s->visible = p->visible;
    return s;
}
static Node* el(Node* parent, const char* tag, SP st, std::vector<std::pair<std::string, std::string>> attrs = {}) {
    auto n = std::make_unique<Node>();
    n->type = NodeType::Element;
    n->tag = tag;
    n->style = st;
    n->attrs = std::move(attrs);
    return parent->appendChild(std::move(n));
}
static Node* tx(Node* parent, const std::string& t) {
    auto n = std::make_unique<Node>();
    n->type = NodeType::Text;
    n->text = t;
    n->style = parent->style;
    return parent->appendChild(std::move(n));
}

struct TDoc {
    std::unique_ptr<Document> doc;
    Node* html;
    Node* body;
    SP bodyStyle;
    TDoc(float bodyMargin = 0, float fontSize = 10) {
        doc = std::make_unique<Document>();
        doc->url = "https://ex.com/dir/page.html";
        doc->baseUrl = doc->url;
        auto hs = S();
        hs->fontSize = fontSize;
        html = el(doc.get(), "html", hs);
        bodyStyle = S();
        bodyStyle->fontSize = fontSize;
        bodyStyle->marginTop = bodyStyle->marginBottom = bodyStyle->marginLeft = bodyStyle->marginRight = Length::px(bodyMargin);
        body = el(html, "body", bodyStyle);
    }
};

[[maybe_unused]] static void dump(const LayoutResult& r) {
    static const char* names[] = {"Rect", "Border", "Text", "Image", "Marker", "Push", "Pop"};
    for (auto& i : r.items)
        std::printf("  %-6s %7.1f %7.1f %7.1f %7.1f b=%.1f '%s'\n", names[(int)i.type], i.rect.x, i.rect.y, i.rect.w, i.rect.h,
                    i.baseline, i.text.c_str());
    for (auto& e : r.elementRects)
        std::printf("  <%s> %7.1f %7.1f %7.1f %7.1f\n", e.first->tag.c_str(), e.second.x, e.second.y, e.second.w, e.second.h);
    for (auto& l : r.links) std::printf("  link %s %.1f %.1f %.1f %.1f\n", l.href.c_str(), l.rect.x, l.rect.y, l.rect.w, l.rect.h);
    std::printf("  content %.1f x %.1f\n", r.contentWidth, r.contentHeight);
}

static FakeMeasurer g_tm;
static FakeImages g_img;

static int g_run = 0;
static LayoutResult run(TDoc& d, float vw = 800, float vh = 600, bool rects = true) {
    auto r = LayoutEngine::layout(*d.doc, vw, vh, g_tm, g_img, rects);
    ++g_run;
    if (const char* e = std::getenv("DUMP")) if (std::atoi(e) == g_run) dump(r);
    return r;
}
static const Rect* rectOf(const LayoutResult& r, const Node* n) {
    for (auto& p : r.elementRects) if (p.first == n) return &p.second;
    return nullptr;
}
static std::vector<const DLItem*> itemsOf(const LayoutResult& r, DLType t) {
    std::vector<const DLItem*> v;
    for (auto& i : r.items) if (i.type == t) v.push_back(&i);
    return v;
}

// ------------------------------------------------------------------ tests
// CSS Grid przez prawdziwy parser HTML/CSS: nazwane obszary (jak Wikipedia Vector 2022), fr, span, repeat(auto-fill).
static void testGrid() {
    auto layoutHtml = [](const std::string& html, float vw, std::unique_ptr<Document>& keep) {
        keep = parseHtml(html, "https://t.test/");
        std::vector<StyleSheetInput> sheets;
        for (auto& st : keep->styles) if (!st.isLink) sheets.push_back({st.content, "https://t.test/", st.media, false});
        StyleOptions so;
        so.viewportWidth = vw;
        so.viewportHeight = 600;
        StyleEngine::computeStyles(*keep, sheets, so);
        return LayoutEngine::layout(*keep, vw, 600, g_tm, g_img, true);
    };
    auto byId = [](Document& d, const char* id) -> Node* {
        std::vector<Node*> st{&d};
        while (!st.empty()) {
            Node* n = st.back(); st.pop_back();
            if (n->isElement() && n->attrOr("id") == id) return n;
            for (auto& c : n->children) st.push_back(c.get());
        }
        return nullptr;
    };
    std::unique_ptr<Document> doc;
    auto r = layoutHtml(
        "<style>body{margin:0}#g{display:grid;grid-template-areas:\"n n\" \"s c\" \"f f\";"
        "grid-template-columns:200px 1fr;column-gap:20px}#n{grid-area:n;height:30px}#s{grid-area:s;height:100px}"
        "#c{grid-area:c;height:300px}#f{grid-area:f;height:40px}</style>"
        "<div id=g><div id=n></div><div id=s></div><div id=c></div><div id=f></div></div>", 1000, doc);
    const Rect* n = rectOf(r, byId(*doc, "n"));
    const Rect* s = rectOf(r, byId(*doc, "s"));
    const Rect* c = rectOf(r, byId(*doc, "c"));
    const Rect* f = rectOf(r, byId(*doc, "f"));
    CHECK(n && s && c && f);
    if (!n || !s || !c || !f) return;
    NEAR(n->w, 1000);   // obszar na dwie kolumny
    NEAR(s->x, 0); NEAR(s->w, 200); NEAR(s->y, 30);
    NEAR(c->x, 220); NEAR(c->w, 780); NEAR(c->y, 30);
    NEAR(s->h, 100);    // jawna wysokość — bez rozciągania (wiersz ma 300 px z #c)
    NEAR(f->y, 330); NEAR(f->w, 1000);

    std::unique_ptr<Document> d2;
    auto r2 = layoutHtml(
        "<style>body{margin:0}#g{display:grid;grid-template-columns:repeat(auto-fill,minmax(200px,1fr));gap:10px}"
        "#g div{height:50px}#w{grid-column:span 2}</style>"
        "<div id=g><div id=a></div><div id=w></div><div id=b></div><div id=e></div></div>", 650, d2);
    const Rect* a = rectOf(r2, byId(*d2, "a"));
    const Rect* w = rectOf(r2, byId(*d2, "w"));
    const Rect* b = rectOf(r2, byId(*d2, "b"));
    const Rect* e = rectOf(r2, byId(*d2, "e"));
    CHECK(a && w && b && e);
    if (!a || !w || !b || !e) return;
    NEAR(a->w, 210);              // 3 kolumny: (650 - 2*10) / 3
    NEAR(w->x, 220); NEAR(w->w, 430);
    NEAR(b->y, 60); NEAR(b->x, 0);
    NEAR(e->x, 220);

    std::unique_ptr<Document> d3;
    auto r3 = layoutHtml(
        "<style>body{margin:0}#g{display:grid;grid-template-columns:1fr 2fr 1fr}#x{grid-column:-2/-1;grid-row:2}</style>"
        "<div id=g><div id=x>x</div><div id=y>y</div></div>", 800, d3);
    const Rect* x = rectOf(r3, byId(*d3, "x"));
    const Rect* y = rectOf(r3, byId(*d3, "y"));
    CHECK(x && y);
    if (!x || !y) return;
    NEAR(x->x, 600); NEAR(x->w, 200);
    NEAR(y->x, 0); NEAR(y->w, 200);
    CHECK(x->y > y->y);

    // Regresja: overflow tylko w pionie + element pozycjonowany w środku — przycięcie nie może ukryć treści
    std::unique_ptr<Document> d4;
    auto r4 = layoutHtml("<style>body{margin:0}#o{overflow-y:hidden;height:300px}#p{position:relative}</style>"
                         "<div id=o><div id=p>widoczny tekst</div></div>", 800, d4);
    bool clippedAway = false, textSeen = false;
    std::vector<Rect> stack;
    for (auto& it : r4.items) {
        if (it.type == DLType::PushClip) stack.push_back(it.rect);
        else if (it.type == DLType::PopClip) { if (!stack.empty()) stack.pop_back(); }
        else if (it.type == DLType::Text) {
            textSeen = true;
            for (auto& c : stack) if (it.rect.x + 1 < c.x || it.rect.x + 1 > c.x + c.w) clippedAway = true;
        }
    }
    CHECK(textSeen);
    CHECK(!clippedAway);
}

static void testBlocks() {
    TDoc d(8);
    auto ds = S();
    ds->height = Length::px(50);
    ds->marginTop = ds->marginBottom = Length::px(10);
    ds->backgroundColor = Color{255, 0, 0, 255};
    Node* a = el(d.body, "div", ds);
    Node* b = el(d.body, "div", ds);
    auto r = run(d);
    const Rect* ra = rectOf(r, a);
    const Rect* rb = rectOf(r, b);
    CHECK(ra && rb);
    if (!ra || !rb) return;
    NEAR(ra->y, 10);      // body margin 8 collapses with div margin 10
    NEAR(ra->x, 8);
    NEAR(ra->w, 784);
    NEAR(rb->y, 70);      // 10 + 50 + max(10,10)
    CHECK(itemsOf(r, DLType::Rect).size() == 2);
    NEAR(r.contentHeight, 130);   // html: 10 + 110 + collapsed bottom margin 10   // 70+50 + collapsed bottom margin (10) + body margin 8
    // padding + border + box-sizing
    TDoc d2;
    auto ps = S();
    ps->width = Length::px(100);
    ps->paddingLeft = ps->paddingRight = Length::px(10);
    ps->borderLeft = BorderSide{5, BorderStyle::Solid, Color{0, 0, 0, 255}};
    Node* p = el(d2.body, "div", ps);
    auto ps2 = std::make_shared<ComputedStyle>(*ps);
    ps2->boxSizing = BoxSizing::BorderBox;
    Node* p2 = el(d2.body, "div", ps2);
    auto pct = S();
    pct->width = Length::pct(50);
    pct->maxWidth = Length::px(300);
    Node* p3 = el(d2.body, "div", pct);
    auto r2 = run(d2);
    NEAR(rectOf(r2, p)->w, 125);
    NEAR(rectOf(r2, p2)->w, 100);
    NEAR(rectOf(r2, p3)->w, 300);
    CHECK(itemsOf(r2, DLType::Border).size() == 2);
}

static void testCentering() {
    TDoc d;
    auto s = S();
    s->width = Length::px(200);
    s->marginLeft = s->marginRight = Length::autoLen();
    Node* a = el(d.body, "div", s);
    auto r = run(d);
    NEAR(rectOf(r, a)->x, 300);
}

static void testWrapping() {
    for (int align = 0; align < 3; ++align) {
        TDoc d;
        auto s = S();
        s->width = Length::px(50);
        s->fontSize = 10;
        s->textAlign = align == 0 ? TextAlign::Left : align == 1 ? TextAlign::Center : TextAlign::Right;
        Node* p = el(d.body, "p", s);
        tx(p, "  aaaa\n bbbb   cccc ");
        auto r = run(d);
        auto t = itemsOf(r, DLType::Text);
        CHECK(t.size() == 2);
        if (t.size() != 2) continue;
        CHECK(t[0]->text == "aaaa bbbb");
        CHECK(t[1]->text == "cccc");
        NEAR(t[0]->rect.w, 45);
        NEAR(t[1]->rect.y - t[0]->rect.y, 10);   // line-height normal = 10
        NEAR(t[0]->baseline, 8);
        float off0 = align == 0 ? 0 : align == 1 ? 2.5f : 5;
        float off1 = align == 0 ? 0 : align == 1 ? 15 : 30;
        NEAR(t[0]->rect.x, off0);
        NEAR(t[1]->rect.x, off1);
        NEAR(rectOf(r, p)->h, 20);
    }
    // pre + long word breaking + text-transform + line-height
    TDoc d;
    auto pre = S();
    pre->whiteSpace = WhiteSpace::Pre;
    pre->lineHeight = 20;
    Node* p = el(d.body, "pre", pre);
    tx(p, "a  b\n\tc");
    auto nar = S();
    nar->width = Length::px(30);
    nar->textTransform = TextTransform::Uppercase;
    Node* q = el(d.body, "div", nar);
    tx(q, "abcdefghijkl");
    auto r = run(d);
    auto t = itemsOf(r, DLType::Text);
    CHECK(t.size() >= 4);
    if (t.size() >= 4) {
        CHECK(t[0]->text == "a  b");
        CHECK(t[1]->text == "        c");
        NEAR(t[1]->rect.y - t[0]->rect.y, 20);
        CHECK(t[2]->text == "ABCDEF");
        CHECK(t[3]->text == "GHIJKL");
    }
}

static void testLinks() {
    TDoc d;
    auto ps = S();
    ps->width = Length::px(60);
    Node* p = el(d.body, "p", ps);
    tx(p, "hello ");
    auto as = inh(ps, Display::Inline);
    as->underline = true;
    Node* a = el(p, "a", as, {{"href", "../x.html?q=1#f"}, {"target", "_blank"}});
    tx(a, "link text here");
    auto r = run(d);
    // "hello link" (10 chars=50) on line 1, "text here" on line 2
    CHECK(r.links.size() == 2);
    if (r.links.size() == 2) {
        CHECK(r.links[0].href == "https://ex.com/x.html?q=1#f");
        CHECK(r.links[0].target == "_blank");
        CHECK(r.links[0].element == a);
        NEAR(r.links[0].rect.x, 30);
        NEAR(r.links[0].rect.w, 20);
        NEAR(r.links[1].rect.x, 0);
        NEAR(r.links[1].rect.w, 45);
    }
    auto t = itemsOf(r, DLType::Text);
    bool ul = false;
    for (auto* i : t) if (i->text.find("link") != std::string::npos) ul = i->underline;
    CHECK(ul);
    const Rect* ar = rectOf(r, a);   // inline split over 2 lines -> union
    CHECK(ar && std::fabs(ar->h - 20) < 0.6 && std::fabs(ar->x) < 0.6);
}

static void testLists() {
    TDoc d;
    auto ol = S();
    ol->paddingLeft = Length::px(40);
    ol->listStyle = ListStyle::Decimal;
    Node* o = el(d.body, "ol", ol, {{"start", "5"}});
    for (int i = 0; i < 3; ++i) {
        Node* li = el(o, "li", inh(ol, Display::ListItem));
        tx(li, "item");
    }
    auto ul = S();
    ul->listStyle = ListStyle::Disc;
    Node* u = el(d.body, "ul", ul);
    Node* li = el(u, "li", inh(ul, Display::ListItem));
    tx(li, "x");
    auto lr = S();
    lr->listStyle = ListStyle::UpperRoman;
    Node* o2 = el(d.body, "ol", lr);
    el(o2, "li", inh(lr, Display::ListItem));
    el(o2, "li", inh(lr, Display::ListItem), {{"value", "9"}});
    auto r = run(d);
    auto m = itemsOf(r, DLType::ListMarker);
    CHECK(m.size() == 6);
    if (m.size() == 6) {
        CHECK(m[0]->text == "5.");
        CHECK(m[2]->text == "7.");
        CHECK(m[3]->text == "\xE2\x80\xA2");
        CHECK(m[4]->text == "I.");
        CHECK(m[5]->text == "IX.");
        NEAR(m[0]->baseline, 8);
        CHECK(m[0]->rect.right() <= 40);
        NEAR(m[1]->baseline, 18);
    }
}

static void testTable() {
    TDoc d;
    Node* t = el(d.body, "table", S(Display::Table));
    Node* tb = el(t, "tbody", S(Display::TableRowGroup));
    Node* cells[2][2];
    const char* txt[2][2] = {{"a", "bbbbbbbbbb"}, {"cccccc", "d"}};
    for (int r = 0; r < 2; ++r) {
        Node* tr = el(tb, "tr", S(Display::TableRow));
        for (int c = 0; c < 2; ++c) {
            auto cs = S(Display::TableCell);
            cs->paddingLeft = cs->paddingRight = cs->paddingTop = cs->paddingBottom = Length::px(1);
            cells[r][c] = el(tr, "td", cs);
            tx(cells[r][c], txt[r][c]);
        }
    }
    // a row directly in table + a cell with colspan in a missing row wrapper
    Node* tr2 = el(t, "tr", S(Display::TableRow));
    Node* wide = el(tr2, "td", S(Display::TableCell), {{"colspan", "2"}});
    tx(wide, "x");
    auto r = run(d);
    const Rect* c00 = rectOf(r, cells[0][0]);
    const Rect* c01 = rectOf(r, cells[0][1]);
    const Rect* c10 = rectOf(r, cells[1][0]);
    const Rect* c11 = rectOf(r, cells[1][1]);
    const Rect* w = rectOf(r, wide);
    const Rect* tr = rectOf(r, t);
    CHECK(c00 && c01 && c10 && c11 && w && tr);
    if (!(c00 && c01 && c10 && c11 && w && tr)) return;
    NEAR(c00->x, c10->x);
    NEAR(c01->x, c11->x);
    NEAR(c00->w, 32);   // "cccccc" = 30 + padding 2
    NEAR(c01->w, 52);   // 50 + 2
    NEAR(c00->x, 2);    // border-spacing
    NEAR(c01->x, 36);
    NEAR(tr->w, 90);    // 2 + 32 + 2 + 52 + 2
    NEAR(w->w, 86);     // colspan: 32 + 2 + 52
    NEAR(c10->y - c00->y, 14);   // 12 tall + 2 spacing
    // vertical-align middle in taller row
    TDoc d2;
    Node* t2 = el(d2.body, "table", S(Display::Table));
    Node* row = el(t2, "tr", S(Display::TableRow));
    auto tall = S(Display::TableCell);
    tall->height = Length::px(50);
    el(row, "td", tall);
    Node* mid = el(row, "td", S(Display::TableCell));
    tx(mid, "m");
    auto r2 = run(d2);
    auto tt = itemsOf(r2, DLType::Text);
    CHECK(tt.size() == 1);
    if (tt.size() == 1) NEAR(tt[0]->rect.y, 2 + 20);   // (50-10)/2 below row top
}

static void testFlex() {
    TDoc d;
    auto fs = S(Display::Flex);
    fs->width = Length::px(600);
    fs->columnGap = 10;
    Node* f = el(d.body, "div", fs);
    Node* it[3];
    for (int i = 0; i < 3; ++i) {
        auto s = S();
        s->width = Length::px(100);
        s->height = Length::px(20 + i * 10);
        if (i == 1) s->flexGrow = 1;
        it[i] = el(f, "div", s);
    }
    auto r = run(d);
    NEAR(rectOf(r, it[0])->x, 0);
    NEAR(rectOf(r, it[1])->x, 110);
    NEAR(rectOf(r, it[1])->w, 380);
    NEAR(rectOf(r, it[2])->x, 500);
    NEAR(rectOf(r, f)->h, 40);
    // justify center + align center
    TDoc d2;
    auto fs2 = S(Display::Flex);
    fs2->width = Length::px(600);
    fs2->height = Length::px(100);
    fs2->justifyContent = Justify::Center;
    fs2->alignItems = Align::Center;
    Node* f2 = el(d2.body, "div", fs2);
    Node* j[2];
    for (int i = 0; i < 2; ++i) {
        auto s = S();
        s->width = Length::px(100);
        s->height = Length::px(20);
        j[i] = el(f2, "div", s);
    }
    // space-between, column, wrap, stretch, order
    auto fs3 = S(Display::Flex);
    fs3->width = Length::px(300);
    fs3->flexWrap = true;
    fs3->justifyContent = Justify::SpaceBetween;
    Node* f3 = el(d2.body, "div", fs3);
    Node* w[4];
    for (int i = 0; i < 4; ++i) {
        auto s = S();
        s->width = Length::px(100);
        if (i != 2) s->height = Length::px(10 + 10 * i);
        if (i == 0) s->order = 5;
        w[i] = el(f3, "div", s);
    }
    auto r2 = run(d2);
    NEAR(rectOf(r2, j[0])->x, 200);
    NEAR(rectOf(r2, j[1])->x, 300);
    NEAR(rectOf(r2, j[0])->y, 40);
    // order: w1,w2,w3 on line 1 (300px), w0 on line 2
    float top3 = rectOf(r2, f3)->y;
    NEAR(rectOf(r2, w[1])->x, 0);
    NEAR(rectOf(r2, w[3])->x, 200);
    NEAR(rectOf(r2, w[0])->y - top3, 40);
    NEAR(rectOf(r2, w[2])->h, 40);   // stretched to line cross size
    NEAR(rectOf(r2, w[1])->h, 20);
    NEAR(rectOf(r2, f3)->h, 50);
    // column + text items: anonymous item for bare text, shrink
    TDoc d3;
    auto col = S(Display::Flex);
    col->flexDirection = FlexDirection::Column;
    col->alignItems = Align::Start;
    Node* f4 = el(d3.body, "div", col);
    tx(f4, "abc");
    Node* sp = el(f4, "span", inh(col, Display::Inline));
    tx(sp, "hello");
    auto r3 = run(d3);
    NEAR(rectOf(r3, sp)->y, 10);
    NEAR(rectOf(r3, sp)->w, 25);
    NEAR(rectOf(r3, f4)->h, 20);
}

static void testPositioning() {
    TDoc d;
    auto spacer = S();
    spacer->height = Length::px(100);
    el(d.body, "div", spacer);
    auto rel = S();
    rel->position = Position::Relative;
    rel->height = Length::px(200);
    rel->marginLeft = Length::px(50);
    Node* r0 = el(d.body, "div", rel);
    auto ab = S();
    ab->position = Position::Absolute;
    ab->top = Length::px(10);
    ab->left = Length::px(20);
    ab->width = Length::px(30);
    ab->height = Length::px(40);
    ab->backgroundColor = Color{0, 0, 255, 255};
    ab->zIndex = 5;
    Node* a = el(r0, "div", ab);
    auto ab2 = S();
    ab2->position = Position::Absolute;
    ab2->right = Length::px(0);
    ab2->bottom = Length::px(0);
    ab2->width = Length::px(10);
    ab2->height = Length::px(10);
    Node* a2 = el(r0, "div", ab2);
    auto rs = S();
    rs->position = Position::Relative;
    rs->top = Length::px(5);
    rs->left = Length::px(-5);
    rs->height = Length::px(10);
    Node* rr = el(d.body, "div", rs);
    auto r = run(d);
    const Rect* ra = rectOf(r, a);
    CHECK(ra && std::fabs(ra->x - 70) < 0.6 && std::fabs(ra->y - 110) < 0.6 && std::fabs(ra->w - 30) < 0.6);
    const Rect* ra2 = rectOf(r, a2);
    CHECK(ra2 && std::fabs(ra2->x - 790) < 0.6 && std::fabs(ra2->y - 290) < 0.6);
    const Rect* rrr = rectOf(r, rr);
    CHECK(rrr && std::fabs(rrr->x + 5) < 0.6 && std::fabs(rrr->y - 305) < 0.6);
    // paint order: z-index layer painted last
    CHECK(!r.items.empty() && r.items.back().color.b == 255 && r.items.back().type == DLType::Rect);
    // float left + text beside it
    TDoc d2;
    auto cont = S();
    cont->width = Length::px(100);
    Node* c = el(d2.body, "div", cont);
    auto fl = S();
    fl->floatMode = FloatMode::Left;
    fl->width = Length::px(40);
    fl->height = Length::px(25);
    Node* fn = el(c, "div", fl);
    tx(c, "aaaa bbbb cccc dddd eeee ffff gggg hhhh");
    auto clr = S();
    clr->clear = Clear::Both;
    Node* after = el(d2.body, "div", clr);
    auto r2 = run(d2);
    auto t = itemsOf(r2, DLType::Text);
    CHECK(t.size() == 4);
    if (t.size() == 4) {
        NEAR(t[0]->rect.x, 40);
        CHECK(t[0]->text == "aaaa bbbb");
        NEAR(t[2]->rect.x, 40);
        CHECK(t[3]->rect.x < 1 && std::fabs(t[3]->rect.y - 30) < 0.6);   // 4th line below float
    }
    NEAR(rectOf(r2, fn)->x, 0);
    CHECK(rectOf(r2, after)->y >= 25);
}

static void testFixedOverlay() {
    TDoc d;
    auto big = S();
    big->position = Position::Fixed;
    big->top = big->left = big->right = big->bottom = Length::px(0);
    big->backgroundColor = Color{0, 0, 0, 128};
    Node* overlay = el(d.body, "div", big);
    tx(overlay, "Akceptuj ciasteczka");
    auto small = S();
    small->position = Position::Fixed;
    small->top = Length::px(0);
    small->left = Length::px(0);
    small->width = Length::px(800);
    small->height = Length::px(50);
    small->backgroundColor = Color{10, 20, 30, 255};
    Node* hdr = el(d.body, "div", small);
    tx(hdr, "menu");
    auto r = run(d);
    int fixedRects = 0;
    bool overlayText = false, menuFixed = false;
    for (auto& i : r.items) {
        if (i.type == DLType::Rect && i.fixed) ++fixedRects;
        if (i.type == DLType::Text && i.text.find("Akceptuj") != std::string::npos) overlayText = true;
        if (i.type == DLType::Text && i.text == "menu") menuFixed = i.fixed;
    }
    CHECK(fixedRects == 1);
    CHECK(!overlayText);
    CHECK(menuFixed);
}

static void testForms() {
    TDoc d;
    Node* f = el(d.body, "form", S());
    auto inl = inh(d.bodyStyle, Display::InlineBlock);
    Node* in = el(f, "input", inl, {{"type", "text"}, {"placeholder", "Szukaj"}});
    el(f, "input", inl, {{"type", "hidden"}, {"value", "x"}});
    Node* sub = el(f, "input", inl, {{"type", "submit"}});
    Node* cb = el(f, "input", inl, {{"type", "checkbox"}});
    Node* sel = el(f, "select", inl);
    Node* o1 = el(sel, "option", S());
    tx(o1, "Jeden");
    Node* o2 = el(sel, "option", S(), {{"selected", ""}});
    tx(o2, "Dwa dwa dwa");
    Node* btn = el(f, "button", inl);
    tx(btn, " Kliknij ");
    Node* ta = el(f, "textarea", inl, {{"rows", "3"}, {"cols", "10"}});
    Node* filled = el(f, "input", inl, {{"value", "abc"}});
    filled->form = std::make_unique<FormState>();
    filled->form->dirty = true;
    filled->form->value = "zmienione";
    auto r = run(d);
    CHECK(r.controls.size() == 7);
    if (r.controls.size() != 7) return;
    CHECK(r.controls[0].kind == ControlKind::Text && r.controls[0].label == "Szukaj" && r.controls[0].element == in);
    NEAR(r.controls[0].rect.w, 20 * 5 + 4);
    CHECK(r.controls[1].kind == ControlKind::Submit && r.controls[1].label == "Wyślij" && r.controls[1].element == sub);
    CHECK(r.controls[2].kind == ControlKind::Checkbox && r.controls[2].element == cb);
    NEAR(r.controls[2].rect.w, 13);
    CHECK(r.controls[3].kind == ControlKind::Select && r.controls[3].label == "Dwa dwa dwa" && r.controls[3].options.size() == 2);
    NEAR(r.controls[3].rect.w, 55 + 24 + 4);
    CHECK(r.controls[4].kind == ControlKind::Submit && r.controls[4].label == "Kliknij");
    CHECK(!r.controls[4].drawn);   // <button>: wygląd z treści i CSS, kontrolka tylko do kliknięcia
    CHECK(r.controls[5].kind == ControlKind::TextArea && r.controls[5].element == ta);
    NEAR(r.controls[5].rect.h, 34);
    CHECK(r.controls[6].label == "zmienione");
    // all on one line (800 wide): same row top region
    CHECK(r.controls[1].rect.x > r.controls[0].rect.right() - 0.1f);
}

static void testClipAndImages() {
    TDoc d;
    auto ov = S();
    ov->height = Length::px(30);
    ov->overflowY = ov->overflowX = Overflow::Hidden;
    Node* o = el(d.body, "div", ov);
    for (int i = 0; i < 10; ++i) { Node* p = el(o, "p", S()); tx(p, "line"); }
    g_img.known["https://ex.com/img/a.png"] = {400, 200};
    Node* p = el(d.body, "p", S());
    auto is = inh(d.bodyStyle, Display::Inline);
    is->maxWidth = Length::pct(100);
    Node* img = el(p, "img", is, {{"src", "/img/a.png"}});
    Node* img2 = el(p, "img", is, {{"src", "b.png"}, {"width", "50"}, {"height", "20"}});
    Node* img3 = el(p, "img", is, {{"src", "c.png"}, {"alt", "x"}});
    auto bg = S();
    bg->height = Length::px(10);
    bg->backgroundImage = "https://ex.com/bg.png";
    el(d.body, "div", bg);
    auto r = run(d, 300, 600);
    CHECK(itemsOf(r, DLType::PushClip).size() == 2);
    CHECK(itemsOf(r, DLType::PopClip).size() == 2);
    // clip region precedes the 10 text items
    CHECK(r.items.size() > 0 && r.items[0].type == DLType::PushClip);
    NEAR(r.items[0].rect.h, 30);
    auto ims = itemsOf(r, DLType::Image);
    CHECK(ims.size() == 3);
    if (ims.size() == 3) {
        CHECK(ims[0]->url == "https://ex.com/img/a.png");
        NEAR(ims[0]->rect.w, 300);   // max-width: 100%
        NEAR(ims[0]->rect.h, 150);   // aspect ratio preserved
        CHECK(ims[1]->url == "https://ex.com/dir/b.png");
        NEAR(ims[1]->rect.w, 50);
        NEAR(ims[1]->rect.h, 20);
        CHECK(ims[2]->url == "https://ex.com/bg.png");
    }
    const Rect* r3 = rectOf(r, img3);
    CHECK(r3 && r3->w == 0 && r3->h == 0);
    (void)img;
    (void)img2;
}

static void testScriptsAnchorsCanvas() {
    TDoc d;
    d.bodyStyle->backgroundColor = Color{1, 2, 3, 255};
    auto none = S(Display::None);
    Node* sc = el(d.body, "script", none);
    Node* p = el(d.body, "p", S(), {{"id", "sekcja"}});
    tx(p, "a ");
    Node* an = el(p, "a", inh(d.bodyStyle, Display::Inline), {{"name", "kotwica"}});
    tx(an, "b");
    auto hid = S();
    hid->visible = false;
    hid->height = Length::px(30);
    Node* h = el(d.body, "div", hid);
    tx(h, "niewidoczny");
    Node* after = el(d.body, "div", S());
    tx(after, "po");
    auto bef = inh(d.bodyStyle, Display::Block);
    bef->hasBefore = true;
    bef->beforeContent = ">> ";
    bef->hasAfter = true;
    bef->afterContent = "\xEE\x80\x80";   // private-use icon glyph -> skipped
    bef->opacity = 0.5f;
    Node* gen = el(d.body, "div", bef);
    tx(gen, "x");
    auto r = run(d);
    CHECK(rectOf(r, sc) == nullptr);
    CHECK(r.canvasBackground == (Color{1, 2, 3, 255}));
    CHECK(itemsOf(r, DLType::Rect).empty());   // body bg propagated, not painted
    bool hasId = false, hasName = false;
    for (auto& a : r.anchors) {
        if (a.first == "sekcja") hasId = true;
        if (a.first == "kotwica") hasName = true;
    }
    CHECK(hasId && hasName);
    auto t = itemsOf(r, DLType::Text);
    bool hiddenPainted = false;
    for (auto* i : t) if (i->text == "niewidoczny") hiddenPainted = true;
    CHECK(!hiddenPainted);
    NEAR(rectOf(r, after)->y, 40);
    CHECK(!t.empty() && t.back()->text == ">> x" && std::fabs(t.back()->opacity - 0.5f) < 0.01f);
}

static void testRobustness() {
    TDoc d;
    float nan = std::numeric_limits<float>::quiet_NaN();
    auto s = S();
    s->width = Length::px(nan);
    s->height = Length::px(-50);
    s->marginLeft = Length::px(1e30f);
    s->paddingTop = Length::px(-5);
    s->fontSize = nan;
    s->lineHeight = 1e20f;
    Node* a = el(d.body, "div", s);
    tx(a, "weird");
    auto s2 = S(Display::TableRow);   // orphan row -> anonymous table
    Node* row = el(d.body, "tr", s2);
    Node* cell = el(row, "td", S(Display::TableCell), {{"colspan", "99999"}, {"rowspan", "-3"}});
    tx(cell, "c");
    auto big = S();
    big->width = Length::px(1e9f);
    big->height = Length::px(1e9f);
    el(d.body, "div", big);
    // deep nesting
    Node* cur = d.body;
    for (int i = 0; i < 600; ++i) cur = el(cur, i % 2 ? "span" : "div", S(i % 2 ? Display::Inline : Display::Block));
    tx(cur, "deep");
    auto inl = inh(d.bodyStyle, Display::Inline);
    Node* sp = el(d.body, "span", inl);
    el(sp, "div", S());   // block inside inline
    tx(sp, "t");
    auto r = LayoutEngine::layout(*d.doc, nan, -1, g_tm, g_img);
    CHECK(r.contentHeight <= 1e6f && r.contentHeight >= 0);
    CHECK(r.contentWidth <= 1e6f);
    bool finite = true;
    for (auto& i : r.items)
        if (!std::isfinite(i.rect.x) || !std::isfinite(i.rect.y) || !std::isfinite(i.rect.w) || !std::isfinite(i.rect.h)) finite = false;
    CHECK(finite);
    // empty document
    Document empty;
    auto r2 = LayoutEngine::layout(empty, 800, 600, g_tm, g_img);
    CHECK(r2.items.empty());
}

static void testPerformance() {
    TDoc d(8, 16);
    auto row = S(Display::Flex);
    auto card = S();
    card->paddingLeft = card->paddingRight = Length::px(8);
    card->flexGrow = 1;
    card->borderBottom = BorderSide{1, BorderStyle::Solid, Color{200, 200, 200, 255}};
    auto link = inh(d.bodyStyle, Display::Inline);
    link->underline = true;
    int nodes = 0, elems = 2;
    const char* words[] = {"Polska", "rząd", "ogłosił", "nowe", "przepisy", "dotyczące", "transportu", "publicznego",
                           "w", "dużych", "miastach", "oraz", "na", "wsi", "według", "ekspertów"};
    for (int i = 0; i < 400; ++i) {
        Node* r = el(d.body, "div", row);
        ++nodes;
        ++elems;
        for (int j = 0; j < 3; ++j) {
            Node* c = el(r, "div", card);
            Node* h = el(c, "h3", S());
            Node* a = el(h, "a", link, {{"href", "/art/" + std::to_string(i * 3 + j)}});
            std::string t;
            for (int k = 0; k < 8; ++k) { t += words[(i + j + k) % 16]; t += ' '; }
            tx(a, t);
            Node* p = el(c, "p", S());
            std::string body;
            for (int k = 0; k < 30; ++k) { body += words[(i * 7 + k * 3 + j) % 16]; body += ' '; }
            tx(p, body);
            nodes += 6;
            elems += 4;
        }
    }
    FakeMeasurer tm;
    auto t0 = std::chrono::steady_clock::now();
    auto r = LayoutEngine::layout(*d.doc, 1280, 800, tm, g_img);
    auto t1 = std::chrono::steady_clock::now();
    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    auto t2 = std::chrono::steady_clock::now();
    auto rr = LayoutEngine::layout(*d.doc, 1280, 800, tm, g_img, true);
    auto t3 = std::chrono::steady_clock::now();
    double ms2 = std::chrono::duration<double, std::milli>(t3 - t2).count();
    std::printf("perf: %d nodes, %zu items, %zu links, %d measure calls, %.2f ms (with rects: %.2f ms, %zu rects)\n", nodes,
                r.items.size(), r.links.size(), tm.calls / 2, ms, ms2, rr.elementRects.size());
    CHECK(ms < 250);   // próg ochronny (maszyny CI bywają wolne)
    CHECK(r.links.size() >= 1200);
    CHECK(rr.elementRects.size() == (size_t)elems);
}

int main() {
    testBlocks();
    testCentering();
    testWrapping();
    testLinks();
    testLists();
    testTable();
    testFlex();
    testPositioning();
    testFixedOverlay();
    testForms();
    testClipAndImages();
    testScriptsAnchorsCanvas();
    testRobustness();
    testGrid();
    testPerformance();
    std::printf("layout_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
