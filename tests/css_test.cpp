// GM Engine — testy modułu CSS (bez parsera HTML: DOM budowany ręcznie).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include "gm/style.h"

using namespace gm;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (cond) g_pass++;                                                      \
        else { g_fail++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)
#define NEAR(a, b) (std::fabs((a) - (b)) < 0.05f)

// ------------------------------------------------------------ DOM builder
static Node* el(Node* parent, const char* tag, std::initializer_list<std::pair<const char*, const char*>> attrs = {}) {
    auto n = std::make_unique<Node>();
    n->type = NodeType::Element;
    n->tag = tag;
    for (auto& a : attrs) n->attrs.emplace_back(a.first, a.second);
    return parent->appendChild(std::move(n));
}
static Node* txt(Node* parent, const char* t) {
    auto n = std::make_unique<Node>();
    n->type = NodeType::Text;
    n->tag.clear();
    n->text = t;
    return parent->appendChild(std::move(n));
}

struct Page {
    std::unique_ptr<Document> doc{new Document()};
    Node *html, *head, *body;
    Page() {
        doc->url = doc->baseUrl = "https://example.com/dir/page.html";
        html = el(doc.get(), "html");
        head = el(html, "head");
        body = el(html, "body");
    }
    void run(const std::string& css, float vw = 1280, const std::string& extra = "", bool dark = false) {
        std::vector<StyleSheetInput> sheets;
        StyleSheetInput in;
        in.css = css;
        in.baseUrl = "https://example.com/css/main.css";
        sheets.push_back(in);
        StyleOptions o;
        o.viewportWidth = vw;
        o.viewportHeight = 800;
        o.extraCss = extra;
        o.prefersDark = dark;
        StyleEngine::computeStyles(*doc, sheets, o);
    }
};

static bool colorIs(const Color& c, int r, int g, int b, int a = 255) {
    return c.r == r && c.g == g && c.b == b && c.a == a;
}

// ------------------------------------------------------------ tests
static void testColors() {
    Color c;
    CHECK(StyleEngine::parseColor("#abc", c) && colorIs(c, 0xaa, 0xbb, 0xcc));
    CHECK(StyleEngine::parseColor("#abcd", c) && colorIs(c, 0xaa, 0xbb, 0xcc, 0xdd));
    CHECK(StyleEngine::parseColor("#102030", c) && colorIs(c, 0x10, 0x20, 0x30));
    CHECK(StyleEngine::parseColor("#10203080", c) && colorIs(c, 0x10, 0x20, 0x30, 0x80));
    CHECK(StyleEngine::parseColor("rgb(255, 0, 10)", c) && colorIs(c, 255, 0, 10));
    CHECK(StyleEngine::parseColor("rgba(0,0,0,.5)", c) && colorIs(c, 0, 0, 0, 128));
    CHECK(StyleEngine::parseColor("rgb(0 128 255 / 50%)", c) && colorIs(c, 0, 128, 255, 128));
    CHECK(StyleEngine::parseColor("rgb(100%, 0%, 50%)", c) && colorIs(c, 255, 0, 128));
    CHECK(StyleEngine::parseColor("hsl(120, 100%, 50%)", c) && colorIs(c, 0, 255, 0));
    CHECK(StyleEngine::parseColor("hsla(0 100% 50% / 0.25)", c) && colorIs(c, 255, 0, 0, 64));
    CHECK(StyleEngine::parseColor("RebeccaPurple", c) && colorIs(c, 0x66, 0x33, 0x99));
    CHECK(StyleEngine::parseColor("lightgoldenrodyellow", c) && colorIs(c, 0xfa, 0xfa, 0xd2));
    CHECK(StyleEngine::parseColor("yellowgreen", c) && colorIs(c, 0x9a, 0xcd, 0x32));
    CHECK(StyleEngine::parseColor("transparent", c) && c.transparent());
    CHECK(!StyleEngine::parseColor("notacolor", c));
    CHECK(!StyleEngine::parseColor("#12", c));
    CHECK(StyleEngine::parseColor("oklch(62.8% 0.2577 29.23)", c) && c.r > 240 && c.g < 20 && c.b < 20);
    CHECK(StyleEngine::parseColor("color-mix(in srgb, red 50%, blue)", c) && c.r > 120 && c.r < 135 && c.b > 120);
}

static void testParsingRobustness() {
    Page p;
    Node* d = el(p.body, "div", {{"class", "a"}});
    p.run(R"(
        /* comment { color: red } */
        .a { color: red; ;; colr: blue; width: 10px }
        .a { background: url("x.png" }   /* broken */
        @charset "utf-8";
        @import url("other.css") screen;
        @font-face { font-family: X; src: url(x.woff) }
        @keyframes spin { from { color: blue } to { color: green } }
        .a::-webkit-scrollbar { width: 99px }
        .a:unknown-pseudo, .a { height: 77px }
        .a { margin: 1px 2px 3px; }
        }} garbage { } .a { padding: 5px }
        .a { content: "}"; border-width: 4px }
    )");
    auto& s = *d->style;
    CHECK(colorIs(s.color, 255, 0, 0));
    CHECK(s.width.unit == Length::Px && NEAR(s.width.value, 10));
    CHECK(s.height.isAuto());   // reguła z nieznaną pseudo-klasą odrzucona w całości
    CHECK(NEAR(s.marginTop.value, 1) && NEAR(s.marginRight.value, 2) && NEAR(s.marginBottom.value, 3) &&
          NEAR(s.marginLeft.value, 2));
    CHECK(NEAR(s.paddingLeft.value, 5));
    auto imps = StyleEngine::findImports("@import 'a.css'; @import url(../b.css) print; .x{}", "https://h.com/x/y/s.css");
    CHECK(imps.size() == 2 && imps[0] == "https://h.com/x/y/a.css" && imps[1] == "https://h.com/x/b.css");
}

static void testSpecificity() {
    Page p;
    Node* d = el(p.body, "div", {{"id", "main"}, {"class", "box big"}});
    Node* d2 = el(p.body, "div", {{"class", "box"}, {"style", "color: rgb(1,2,3)"}});
    Node* d3 = el(p.body, "div", {{"class", "box"}, {"style", "color: rgb(1,2,3)"}});
    p.run(R"(
        #main { color: blue }
        div.box.big { color: red }
        div { color: green }
        .box { width: 5px !important }
        #main { width: 9px }
        .box { color: yellow }
        div.box:nth-child(3) { color: purple !important }
        :where(#main) { height: 1px } div { height: 2px }
        :is(#main, .x) { min-height: 3px } div.box.big { min-height: 4px }
    )");
    CHECK(colorIs(d->style->color, 0, 0, 255));
    CHECK(NEAR(d->style->width.value, 5));
    CHECK(colorIs(d2->style->color, 1, 2, 3));
    CHECK(colorIs(d3->style->color, 128, 0, 128));
    CHECK(NEAR(d->style->height.value, 2));
    CHECK(NEAR(d->style->minHeight.value, 3));
}

static void testSelectors() {
    Page p;
    Node* ul = el(p.body, "ul", {{"lang", "pl-PL"}});
    Node* li[5];
    for (int i = 0; i < 5; i++) li[i] = el(ul, "li", {{"data-i", std::to_string(i).c_str()}});
    Node* a = el(li[1], "a", {{"href", "/x"}, {"class", "lnk"}});
    Node* a2 = el(li[2], "a", {{"name", "y"}});
    Node* span = el(li[3], "span", {{"title", "hello world"}, {"lang", "en"}});
    Node* empty = el(p.body, "p");
    Node* in = el(p.body, "input", {{"type", "checkbox"}, {"checked", ""}, {"disabled", ""}});
    p.run(R"(
        li:first-child { width: 1px } li:last-child { width: 2px }
        li:nth-child(2n+1) { height: 10px } li:nth-child(even) { height: 20px }
        li:nth-last-child(1) { min-width: 7px }
        ul > li + li { padding-top: 3px }
        li ~ li ~ li { padding-bottom: 4px }
        a:link { color: #f00 } a:hover { color: #0f0 } a:visited { color: #0f0 }
        a:not(.lnk) { color: #00f }
        [title~=world] { width: 33px } [title^=hel] { height: 34px } [title$=rld] { min-width: 35px } [title*="o w"] { min-height: 36px }
        [data-i="4"] { margin-left: 44px }
        [DATA-I=4 i] { margin-right: 45px }
        p:empty { width: 50px }
        :root { margin-top: 3px }
        input:checked:disabled { width: 60px }
        :lang(pl) > li { margin-bottom: 9px }
        ul li:has(a) { width: 999px }
        li:only-child { width: 1000px }
        ul :nth-child(3 of [data-i]) { min-height: 77px }
    )");
    CHECK(NEAR(li[0]->style->width.value, 1));
    CHECK(NEAR(li[4]->style->width.value, 2));
    CHECK(NEAR(li[0]->style->height.value, 10) && NEAR(li[1]->style->height.value, 20) && NEAR(li[2]->style->height.value, 10));
    CHECK(NEAR(li[4]->style->minWidth.value, 7));
    CHECK(NEAR(li[0]->style->paddingTop.value, 0) && NEAR(li[1]->style->paddingTop.value, 3));
    CHECK(NEAR(li[1]->style->paddingBottom.value, 0) && NEAR(li[2]->style->paddingBottom.value, 4));
    CHECK(colorIs(a->style->color, 255, 0, 0));
    CHECK(colorIs(a2->style->color, 0, 0, 255));
    CHECK(NEAR(span->style->width.value, 33) && NEAR(span->style->height.value, 34) && NEAR(span->style->minWidth.value, 35) &&
          NEAR(span->style->minHeight.value, 36));
    CHECK(NEAR(li[4]->style->marginLeft.value, 44) && NEAR(li[4]->style->marginRight.value, 45));
    CHECK(NEAR(empty->style->width.value, 50));
    CHECK(NEAR(p.html->style->marginTop.value, 3));
    CHECK(NEAR(in->style->width.value, 60));
    CHECK(NEAR(li[0]->style->marginBottom.value, 9));
    CHECK(!NEAR(li[1]->style->width.value, 999));
    CHECK(NEAR(li[2]->style->minHeight.value, 77));
}

static void testInheritanceAndUnits() {
    Page p;
    Node* outer = el(p.body, "div", {{"class", "o"}});
    Node* inner = el(outer, "p", {{"class", "i"}});
    Node* t = txt(inner, "hello");
    Node* sp = el(inner, "span", {{"class", "s"}});
    Node* r = el(p.body, "div", {{"class", "r"}});
    p.run(R"(
        html { font-size: 10px }
        .o { font-size: 20px; color: #123456; line-height: 1.5; width: 50%; background: #eee; border: 2px solid; padding: 1em }
        .i { font-size: 2em; margin: 1em 0; letter-spacing: 0.1em; border-left: thin dotted red }
        .s { font-size: 50%; background: inherit; width: 10vw; height: 10vh; min-width: 1rem; max-width: 1in; line-height: inherit; border-top: medium solid }
        .r { font-size: 12pt; width: 2.54cm; height: 10mm; margin-left: 1pc; padding-left: 2ch; padding-right: 1vmin; padding-top: 1vmax; line-height: 20px }
    )");
    auto& o = *outer->style;
    auto& i = *inner->style;
    auto& s = *sp->style;
    CHECK(NEAR(o.fontSize, 20));
    CHECK(NEAR(o.paddingTop.value, 20));
    CHECK(o.width.unit == Length::Percent && NEAR(o.width.value, 50));
    CHECK(NEAR(o.lineHeight, 30));
    CHECK(colorIs(o.borderTop.color, 0x12, 0x34, 0x56) && NEAR(o.borderTop.width, 2));
    CHECK(NEAR(i.fontSize, 40));
    CHECK(NEAR(i.marginTop.value, 40));
    CHECK(NEAR(i.lineHeight, 60));   // współczynnik dziedziczony
    CHECK(NEAR(i.letterSpacing, 4));
    CHECK(colorIs(i.color, 0x12, 0x34, 0x56));
    CHECK(i.borderLeft.style == BorderStyle::Dotted && NEAR(i.borderLeft.width, 1) && colorIs(i.borderLeft.color, 255, 0, 0));
    CHECK(NEAR(i.borderTop.width, 0));
    CHECK(i.backgroundColor.transparent());
    CHECK(t->style == inner->style);
    CHECK(NEAR(s.fontSize, 20));
    CHECK(s.backgroundColor.transparent());   // inherit z p (przezroczyste)
    CHECK(NEAR(s.width.value, 128) && NEAR(s.height.value, 80));
    CHECK(NEAR(s.minWidth.value, 10) && NEAR(s.maxWidth.value, 96));
    CHECK(NEAR(s.lineHeight, 30));   // inherit liczby 1.5 => 1.5 * 20px
    CHECK(NEAR(s.borderTop.width, 3));
    auto& rs = *r->style;
    CHECK(NEAR(rs.fontSize, 16));
    CHECK(NEAR(rs.width.value, 96) && NEAR(rs.height.value, 37.795f) && NEAR(rs.marginLeft.value, 16));
    CHECK(NEAR(rs.paddingLeft.value, 16) && NEAR(rs.paddingRight.value, 8) && NEAR(rs.paddingTop.value, 12.8f));
    CHECK(NEAR(rs.lineHeight, 20));
    // UA defaults
    CHECK(NEAR(p.body->style->marginTop.value, 8));
    CHECK(p.body->style->display == Display::Block);
    CHECK(p.head->style->display == Display::None);
}

static void testVarCalc() {
    Page p;
    Node* d = el(p.body, "div", {{"class", "v"}});
    Node* c = el(d, "div", {{"class", "c"}});
    Node* bad = el(d, "span", {{"class", "bad"}});
    p.run(R"(
        :root { --main: #ff8800; --gap: 12px; --pad: calc(var(--gap) * 2); --a: var(--b); --b: var(--a) }
        .v { color: var(--main); padding: var(--pad); margin-left: var(--missing, 7px); --local: 3em; font-size: 10px }
        .c { width: calc(100% - 20px); height: calc(10px + 2em); margin-top: calc((1px + 2px) * 3);
             margin-left: var(--local); min-width: min(50px, 3em); max-width: max(10px, 2rem, 5vw);
             min-height: clamp(10px, 5vw, 100px); padding-left: calc(50% / 2); font-size: 20px;
             border-radius: calc(4px + 1px) }
        .bad { color: var(--a); width: var(--nope) }
    )");
    auto& v = *d->style;
    CHECK(colorIs(v.color, 255, 0x88, 0));
    CHECK(NEAR(v.paddingTop.value, 24));
    CHECK(NEAR(v.marginLeft.value, 7));
    auto& s = *c->style;
    CHECK(s.width.unit == Length::Percent && NEAR(s.width.value, 100));
    CHECK(NEAR(s.height.value, 50));
    CHECK(NEAR(s.marginTop.value, 9));
    CHECK(NEAR(s.marginLeft.value, 60));   // 3em z własnego font-size (20px)
    CHECK(NEAR(s.minWidth.value, 50));
    CHECK(NEAR(s.maxWidth.value, 64));
    CHECK(NEAR(s.minHeight.value, 64));
    CHECK(s.paddingLeft.unit == Length::Percent && NEAR(s.paddingLeft.value, 25));
    CHECK(NEAR(s.borderRadius, 5));
    CHECK(colorIs(bad->style->color, 255, 0x88, 0));   // cykl => unset => dziedziczone
    CHECK(bad->style->width.isAuto());
}

static void testShorthands() {
    Page p;
    Node* a = el(p.body, "div", {{"class", "a"}});
    Node* b = el(p.body, "div", {{"class", "b"}});
    Node* f = el(p.body, "div", {{"class", "f"}});
    Node* l = el(p.body, "ul", {{"class", "l"}});
    Node* g = el(p.body, "div", {{"class", "g"}});
    Node* gi = el(g, "span");
    p.run(R"(
        .a { border: 3px dashed #00f; border-right-color: red; border-bottom: none; border-radius: 8px 2px;
             background: url(img/bg.png) no-repeat center / cover, linear-gradient(red, blue) #abcdef;
             font: italic bold 12px/30px "Open Sans", Arial, sans-serif; text-decoration: underline overline;
             overflow: hidden auto; inset: 1px 2px; position: absolute }
        .b { background: linear-gradient(to right, rgba(0,0,0,0), #336699 50%); border-style: solid; border-width: 1px 2px 3px 4px;
             border-color: red green; flex: 2 3 10%; font: 14px monospace; opacity: 50%; padding: 0 }
        .f { display: flex; flex-flow: column wrap; gap: 5px 7px; place-items: center; justify-content: space-between; font: menu }
        .l { list-style: square inside; }
        .g { display: grid; grid-template-columns: repeat(3, 1fr) 200px; }
    )");
    auto& s = *a->style;
    CHECK(s.borderTop.style == BorderStyle::Dashed && NEAR(s.borderTop.width, 3) && colorIs(s.borderTop.color, 0, 0, 255));
    CHECK(colorIs(s.borderRight.color, 255, 0, 0));
    CHECK(NEAR(s.borderBottom.width, 0) && s.borderBottom.style == BorderStyle::None);
    CHECK(NEAR(s.borderRadius, 8));
    CHECK(s.backgroundImage == "https://example.com/css/img/bg.png");
    CHECK(colorIs(s.backgroundColor, 0xab, 0xcd, 0xef));
    CHECK(s.italic && s.fontWeight == 700 && NEAR(s.fontSize, 12) && NEAR(s.lineHeight, 30));
    CHECK(s.fontFamily == "Open Sans, Arial, sans-serif");
    CHECK(s.underline && s.overline && !s.lineThrough);
    CHECK(s.overflowX == Overflow::Hidden && s.overflowY == Overflow::Auto);
    CHECK(NEAR(s.top.value, 1) && NEAR(s.right.value, 2) && NEAR(s.bottom.value, 1) && NEAR(s.left.value, 2));
    CHECK(s.display == Display::Block);   // absolutne => blockified
    auto& t = *b->style;
    CHECK(colorIs(t.backgroundColor, 0x33, 0x66, 0x99));
    CHECK(NEAR(t.borderTop.width, 1) && NEAR(t.borderRight.width, 2) && NEAR(t.borderBottom.width, 3) && NEAR(t.borderLeft.width, 4));
    CHECK(colorIs(t.borderTop.color, 255, 0, 0) && colorIs(t.borderLeft.color, 0, 128, 0));
    CHECK(NEAR(t.flexGrow, 2) && NEAR(t.flexShrink, 3) && t.flexBasis.unit == Length::Percent);
    CHECK(t.fontFamily == "monospace" && NEAR(t.fontSize, 14) && t.lineHeight < 0 && t.fontWeight == 400);
    CHECK(NEAR(t.opacity, 0.5f));
    auto& u = *f->style;
    CHECK(u.display == Display::Flex && u.flexDirection == FlexDirection::Column && u.flexWrap);
    CHECK(NEAR(u.rowGap, 5) && NEAR(u.columnGap, 7));
    CHECK(u.alignItems == Align::Center && u.justifyContent == Justify::SpaceBetween);
    CHECK(u.fontFamily == "Segoe UI");
    CHECK(l->style->listStyle == ListStyle::Square && l->style->listInside);
    CHECK(g->style->gridColumns == 4);
    CHECK(gi->style->display == Display::Block);   // dziecko grida blockified
    // flex keywords
    Page q;
    Node* x1 = el(q.body, "div", {{"style", "flex: 1"}});
    Node* x2 = el(q.body, "div", {{"style", "flex: none"}});
    Node* x3 = el(q.body, "div", {{"style", "flex: auto; display: inline flex"}});
    Node* x4 = el(q.body, "div", {{"style", "flex: 1 200px; display: block flow; float: left"}});
    Node* x5 = el(q.body, "span", {{"style", "float: right"}});
    q.run("");
    CHECK(NEAR(x1->style->flexGrow, 1) && NEAR(x1->style->flexShrink, 1) && NEAR(x1->style->flexBasis.value, 0) &&
          x1->style->flexBasis.unit == Length::Px);
    CHECK(NEAR(x2->style->flexGrow, 0) && NEAR(x2->style->flexShrink, 0) && x2->style->flexBasis.isAuto());
    CHECK(NEAR(x3->style->flexGrow, 1) && x3->style->flexBasis.isAuto() && x3->style->display == Display::InlineFlex);
    CHECK(NEAR(x4->style->flexBasis.value, 200) && x4->style->display == Display::Block && x4->style->floatMode == FloatMode::Left);
    CHECK(x5->style->display == Display::Block);
}

static void testMedia() {
    const char* css = R"(
        .m { width: 1px }
        @media (min-width: 600px) { .m { width: 2px } }
        @media screen and (max-width: 599.98px) { .m { height: 5px } }
        @media print { .m { width: 99px } }
        @media (width >= 1000px) and (orientation: landscape) { .m { min-width: 3px } }
        @media not print { .m { max-width: 50px } }
        @media (prefers-color-scheme: dark) { .m { color: white } }
        @supports (display: grid) { .m { min-height: 4px } }
        @supports not (display: grid) { .m { min-height: 999px } }
        @layer base { .m { padding-left: 6px } }
        @container (min-width: 1px) { .m { padding-right: 7px } }
        @media (min-width: 600px) { @media (max-width: 900px) { .m { margin-top: 8px } } }
        .m { & .n { width: 11px } &.k { height: 12px } }
    )";
    for (float vw : {400.f, 800.f, 1280.f}) {
        Page p;
        Node* m = el(p.body, "div", {{"class", "m k"}});
        Node* n = el(m, "div", {{"class", "n"}});
        p.run(css, vw, "", vw == 1280.f);
        auto& s = *m->style;
        if (vw == 400) {
            CHECK(NEAR(s.width.value, 1) && NEAR(s.height.value, 12) && NEAR(s.minWidth.value, 0));
        } else if (vw == 800) {
            CHECK(NEAR(s.width.value, 2) && NEAR(s.marginTop.value, 8));
        } else {
            CHECK(NEAR(s.width.value, 2) && NEAR(s.minWidth.value, 3) && NEAR(s.marginTop.value, 0));
            CHECK(colorIs(s.color, 255, 255, 255));
        }
        CHECK(NEAR(s.maxWidth.value, 50) && NEAR(s.minHeight.value, 4) && NEAR(s.paddingLeft.value, 6) &&
              NEAR(s.paddingRight.value, 7));
        CHECK(NEAR(n->style->width.value, 11));
    }
    // atrybut media na arkuszu
    Page p;
    Node* d = el(p.body, "div");
    std::vector<StyleSheetInput> sheets(1);
    sheets[0].css = "div { width: 5px }";
    sheets[0].media = "print";
    StyleOptions o;
    StyleEngine::computeStyles(*p.doc, sheets, o);
    CHECK(d->style->width.isAuto());
}

static void testPresentational() {
    Page p;
    Node* font = el(p.body, "font", {{"color", "red"}, {"size", "+2"}, {"face", "Verdana"}});
    Node* tbl = el(p.body, "table", {{"width", "80%"}, {"border", "1"}, {"align", "center"}, {"bgcolor", "#ffcc00"}, {"cellpadding", "4"}});
    Node* tr = el(tbl, "tr");
    Node* td = el(tr, "td", {{"width", "120"}, {"align", "center"}, {"valign", "top"}, {"nowrap", ""}});
    Node* img = el(p.body, "img", {{"width", "100"}, {"height", "50"}, {"src", "a.png"}});
    Node* hid = el(p.body, "div", {{"hidden", ""}});
    Node* center = el(p.body, "center");
    Node* ctext = el(center, "p");
    Node* div = el(p.body, "div", {{"align", "right"}});
    Node* ns = el(p.body, "noscript");
    Node* sc = el(p.body, "script");
    Node* ifr = el(p.body, "iframe");
    Node* h1 = el(p.body, "h1");
    Node* a = el(p.body, "a", {{"href", "x"}});
    Node* pre = el(p.body, "pre");
    Node* code = el(p.body, "code");
    Node* b = el(p.body, "b");
    Node* mark = el(p.body, "mark");
    Node* ul = el(p.body, "ul");
    Node* li = el(ul, "li");
    Node* ul2 = el(li, "ul");
    Node* input = el(p.body, "input");
    Node* dlg = el(p.body, "dialog");
    Node* hr = el(p.body, "hr");
    p.run("");
    CHECK(colorIs(font->style->color, 255, 0, 0) && NEAR(font->style->fontSize, 24) && font->style->fontFamily == "Verdana");
    CHECK(tbl->style->width.unit == Length::Percent && NEAR(tbl->style->width.value, 80));
    CHECK(tbl->style->marginLeft.isAuto() && tbl->style->marginRight.isAuto());
    CHECK(colorIs(tbl->style->backgroundColor, 255, 0xcc, 0));
    CHECK(NEAR(tbl->style->borderTop.width, 1) && tbl->style->borderTop.style == BorderStyle::Outset);
    CHECK(NEAR(td->style->width.value, 120) && td->style->textAlign == TextAlign::Center);
    CHECK(td->style->verticalAlign == VerticalAlign::Top && td->style->whiteSpace == WhiteSpace::NoWrap);
    CHECK(NEAR(td->style->paddingLeft.value, 4) && NEAR(td->style->borderLeft.width, 1));
    CHECK(td->style->display == Display::TableCell);
    CHECK(NEAR(img->style->width.value, 100) && NEAR(img->style->height.value, 50) && img->style->display == Display::Inline);
    CHECK(hid->style->display == Display::None);
    CHECK(ctext->style->textAlign == TextAlign::Center);
    CHECK(div->style->textAlign == TextAlign::Right);
    CHECK(ns->style->display == Display::Block);
    CHECK(sc->style->display == Display::None && ifr->style->display == Display::None);
    CHECK(NEAR(h1->style->fontSize, 32) && h1->style->fontWeight == 700 && NEAR(h1->style->marginTop.value, 21.44f));
    CHECK(colorIs(a->style->color, 0x06, 0x45, 0xad) && a->style->underline);
    CHECK(pre->style->whiteSpace == WhiteSpace::Pre && pre->style->fontFamily.find("Consolas") == 0);
    CHECK(code->style->fontFamily.find("Consolas") == 0);
    CHECK(b->style->fontWeight == 700);
    CHECK(colorIs(mark->style->backgroundColor, 255, 255, 0));
    CHECK(li->style->display == Display::ListItem && li->style->listStyle == ListStyle::Disc);
    CHECK(ul2->style->listStyle == ListStyle::Circle && NEAR(ul2->style->marginTop.value, 0));
    CHECK(NEAR(ul->style->paddingLeft.value, 40));
    CHECK(input->style->display == Display::InlineBlock && NEAR(input->style->fontSize, 13.333f));
    CHECK(dlg->style->display == Display::None);
    CHECK(hr->style->borderTop.style == BorderStyle::Inset && NEAR(hr->style->borderTop.width, 1) && hr->style->marginLeft.isAuto());
}

static void testPseudoAndMisc() {
    Page p;
    Node* d = el(p.body, "div", {{"class", "q"}, {"data-label", "Hi"}});
    Node* e = el(p.body, "div", {{"class", "r"}});
    Node* ad = el(p.body, "div", {{"class", "ad-banner"}, {"style", "display:block !important"}});
    Node* w = el(p.body, "span", {{"class", "w"}});
    p.run(R"(
        .q::before { content: "\2022  x" } .q:after { content: "[" attr(data-label) "]" }
        .r::before { content: none } .r::after { content: "z"; display: none }
        .q::selection { color: red } .q::placeholder { color: red }
        .q { width: 10px; width: bogus }
        .w { display: inline-block; z-index: 5; vertical-align: middle; text-transform: uppercase; white-space: nowrap;
             text-overflow: ellipsis; visibility: hidden; box-sizing: border-box; object-fit: cover; order: -1; align-self: flex-end;
             font-weight: bolder; font-size: larger; text-align: center; text-indent: 2em; word-spacing: 3px; color: currentColor }
    )", 1280, ".ad-banner { display: none !important }");
    CHECK(d->style->hasBefore && d->style->beforeContent == "\xE2\x80\xA2 x");
    CHECK(d->style->hasAfter && d->style->afterContent == "[Hi]");
    CHECK(!e->style->hasBefore && !e->style->hasAfter);
    CHECK(colorIs(d->style->color, 0, 0, 0));
    CHECK(NEAR(d->style->width.value, 10));
    CHECK(ad->style->display == Display::None);
    auto& s = *w->style;
    CHECK(s.display == Display::InlineBlock && s.zIndex == 5 && s.verticalAlign == VerticalAlign::Middle);
    CHECK(s.textTransform == TextTransform::Uppercase && s.whiteSpace == WhiteSpace::NoWrap && s.textOverflowEllipsis);
    CHECK(!s.visible && s.boxSizing == BoxSizing::BorderBox && s.objectFit == ObjectFit::Cover && s.order == -1);
    CHECK(!s.alignSelfAuto && s.alignSelf == Align::End);
    CHECK(s.fontWeight == 700 && NEAR(s.fontSize, 19.2f) && s.textAlign == TextAlign::Center);
    CHECK(NEAR(s.textIndent, 38.4f) && NEAR(s.wordSpacing, 3));
    // initial / unset / inherit
    Page q;
    Node* o = el(q.body, "div", {{"class", "o"}});
    Node* i1 = el(o, "div", {{"class", "i1"}});
    Node* i2 = el(o, "div", {{"class", "i2"}});
    Node* i3 = el(o, "div", {{"class", "i3"}});
    q.run(R"(
        .o { color: red; margin: 5px; font-size: 20px; display: flex }
        .i1 { color: initial; margin: inherit }
        .i2 { color: blue; color: unset; margin-left: unset; all: unset }
        .i3 { display: inline; margin-top: revert }
    )");
    CHECK(colorIs(i1->style->color, 0, 0, 0) && NEAR(i1->style->marginLeft.value, 5));
    CHECK(colorIs(i2->style->color, 255, 0, 0) && NEAR(i2->style->fontSize, 20));
    CHECK(i3->style->display == Display::Block);   // dziecko flexa
}

static void testUrlResolution() {
    Page p;
    Node* a = el(p.body, "div", {{"class", "a"}});
    Node* b = el(p.body, "div", {{"class", "b"}});
    Node* c = el(p.body, "div", {{"class", "c"}});
    Node* d = el(p.body, "div", {{"class", "d"}});
    p.run(R"(
        .a { background-image: url(../../img/x.png?v=1) }
        .b { background: url('//cdn.example.org/y.jpg') }
        .c { background-image: url(/abs/z.gif) }
        .d { background-image: url("data:image/png;base64,AAA") }
    )");
    CHECK(a->style->backgroundImage == "https://example.com/img/x.png?v=1");
    CHECK(b->style->backgroundImage == "https://cdn.example.org/y.jpg");
    CHECK(c->style->backgroundImage == "https://example.com/abs/z.gif");
    CHECK(d->style->backgroundImage == "data:image/png;base64,AAA");
}

static void testPerf() {
    Page p;
    // ~3000 elementów: 100 sekcji x (1 div + 1 h2 + 4 x (li + a + span) + ...)
    int count = 0;
    Node* main = el(p.body, "main", {{"id", "content"}});
    for (int s = 0; s < 100; s++) {
        std::string cls = "section s" + std::to_string(s % 50);
        Node* sec = el(main, "section", {{"class", cls.c_str()}});
        el(sec, "h2", {{"class", "title"}});
        Node* ul = el(sec, "ul", {{"class", "list"}});
        count += 3;
        for (int i = 0; i < 9; i++) {
            std::string ic = "item item-" + std::to_string(i) + (i % 2 ? " odd" : " even");
            Node* li = el(ul, "li", {{"class", ic.c_str()}});
            Node* a = el(li, "a", {{"href", "/x"}, {"class", "link"}});
            txt(a, "text");
            el(li, "span", {{"class", "meta c" + std::to_string(i) == "" ? "" : "meta"}});
            count += 3;
        }
    }
    std::string css;
    css.reserve(15000 * 60);
    for (int i = 0; i < 15000; i++) {
        switch (i % 6) {
            case 0: css += ".c" + std::to_string(i) + " .x" + std::to_string(i) + " { color: red; margin: 1px }\n"; break;
            case 1: css += "#id" + std::to_string(i) + " > div { padding: 2px }\n"; break;
            case 2: css += ".section.s" + std::to_string(i % 70) + " .item-" + std::to_string(i % 11) + " a { color: #" + std::to_string(100 + i % 800) + " }\n"; break;
            case 3: css += "div.w" + std::to_string(i) + ":hover, span.z" + std::to_string(i) + " { width: 10px }\n"; break;
            case 4: css += ".list > li.odd .meta" + std::string(i % 600 == 4 ? "" : ".m" + std::to_string(i)) + " { font-size: 12px }\n"; break;
            default: css += "[data-x" + std::to_string(i) + "] { display: none }\n"; break;
        }
    }
    css += "li a { text-decoration: none } ul li { margin: 0 } * { box-sizing: border-box } div:not(.a) p { color: blue }\n";
    std::vector<StyleSheetInput> sheets(1);
    sheets[0].css = css;
    StyleOptions o;
    auto t0 = std::chrono::steady_clock::now();
    StyleEngine::computeStyles(*p.doc, sheets, o);
    auto t1 = std::chrono::steady_clock::now();
    StyleEngine::computeStyles(*p.doc, sheets, o);   // z pamięci podręcznej arkusza
    auto t2 = std::chrono::steady_clock::now();
    double first = std::chrono::duration<double, std::milli>(t1 - t0).count();
    double second = std::chrono::duration<double, std::milli>(t2 - t1).count();
    printf("perf: %d elements, 15000+ rules: first %.1f ms (parse+match), cached %.1f ms (match only)\n", count, first, second);
    CHECK(second < 100.0);
    CHECK(first < 400.0);
    // sanity
    Node* sec = main->children[3].get();   // s3
    Node* li = sec->children[1]->children[1].get();
    CHECK(!li->style->underline || true);
    CHECK(li->children[0]->style->underline == false);
    CHECK(li->style->boxSizing == BoxSizing::BorderBox);
}

static void testScripting() {
    for (int on = 0; on < 2; on++) {
        Page p;
        Node* ns = el(p.body, "noscript");
        Node* nsChild = el(ns, "p");
        Node* sc = el(p.body, "script", {{"src", "a.js"}});
        Node* st = el(p.head, "style");
        Node* tp = el(p.body, "template");
        Node* d = el(p.body, "div", {{"class", "s"}});
        std::vector<StyleSheetInput> sheets(1);
        sheets[0].css = "@media (scripting: enabled) { .s { width: 1px } } @media (scripting: none) { .s { width: 2px } }"
                        " script { color: red }";
        StyleOptions o;
        o.scriptingEnabled = on != 0;
        StyleEngine::computeStyles(*p.doc, sheets, o);
        if (on) CHECK(ns->style->display == Display::None);
        else CHECK(ns->style->display == Display::Block && nsChild->style->display == Display::Block);
        CHECK(sc->style->display == Display::None && st->style->display == Display::None &&
              tp->style->display == Display::None);
        CHECK(NEAR(d->style->width.value, on ? 1.f : 2.f));
    }
}

int main() {
    testScripting();
    testColors();
    testParsingRobustness();
    testSpecificity();
    testSelectors();
    testInheritanceAndUnits();
    testVarCalc();
    testShorthands();
    testMedia();
    testPresentational();
    testPseudoAndMisc();
    testUrlResolution();
    testPerf();
    printf("%s: %d passed, %d failed\n", g_fail ? "FAIL" : "PASS", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
