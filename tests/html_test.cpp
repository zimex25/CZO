// Testy modułu html (URL, kodowania, encje, parser, formularze). Kompilacja:
// g++ -std=c++17 -O2 -Iinclude src/html/*.cpp tests/html_test.cpp -o html_test
#include "gm/html.h"

#include <chrono>
#include <cstdio>
#include <string>

using namespace gm;

static int g_pass = 0, g_fail = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (cond) g_pass++;                                                      \
        else { g_fail++; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)

#define CHECK_EQ(a, b)                                                                         \
    do {                                                                                       \
        std::string _a = (a), _b = (b);                                                        \
        if (_a == _b) g_pass++;                                                                \
        else { g_fail++; std::printf("FAIL %s:%d: %s\n   got:      [%s]\n   expected: [%s]\n", \
                                     __FILE__, __LINE__, #a, _a.c_str(), _b.c_str()); }        \
    } while (0)

// Serializacja drzewa do porównań: <tag a="v">...</tag>, tekst dosłownie.
static void dump(const Node* n, std::string& out) {
    if (n->type == NodeType::Text) { out += n->text; return; }
    if (n->type == NodeType::Comment) { out += "<!--" + n->text + "-->"; return; }
    if (n->type == NodeType::Element) {
        out += "<" + n->tag;
        for (auto& a : n->attrs) out += " " + a.first + "=\"" + a.second + "\"";
        out += ">";
    }
    for (auto& c : n->children) dump(c.get(), out);
    if (n->type == NodeType::Element) out += "</" + n->tag + ">";
}
static std::string dumpNode(const Node* n) { std::string s; dump(n, s); return s; }

static void testUrls() {
    const std::string base = "http://a/b/c/d;p?q";
    // RFC 3986 5.4.1
    CHECK_EQ(resolveUrl(base, "g:h"), "g:h");
    CHECK_EQ(resolveUrl(base, "g"), "http://a/b/c/g");
    CHECK_EQ(resolveUrl(base, "./g"), "http://a/b/c/g");
    CHECK_EQ(resolveUrl(base, "g/"), "http://a/b/c/g/");
    CHECK_EQ(resolveUrl(base, "/g"), "http://a/g");
    CHECK_EQ(resolveUrl(base, "//g"), "http://g/");
    CHECK_EQ(resolveUrl(base, "?y"), "http://a/b/c/d;p?y");
    CHECK_EQ(resolveUrl(base, "g?y"), "http://a/b/c/g?y");
    CHECK_EQ(resolveUrl(base, "#s"), "http://a/b/c/d;p?q#s");
    CHECK_EQ(resolveUrl(base, "g#s"), "http://a/b/c/g#s");
    CHECK_EQ(resolveUrl(base, "g?y#s"), "http://a/b/c/g?y#s");
    CHECK_EQ(resolveUrl(base, ";x"), "http://a/b/c/;x");
    CHECK_EQ(resolveUrl(base, ""), "http://a/b/c/d;p?q");
    CHECK_EQ(resolveUrl(base, "."), "http://a/b/c/");
    CHECK_EQ(resolveUrl(base, "./"), "http://a/b/c/");
    CHECK_EQ(resolveUrl(base, ".."), "http://a/b/");
    CHECK_EQ(resolveUrl(base, "../"), "http://a/b/");
    CHECK_EQ(resolveUrl(base, "../g"), "http://a/b/g");
    CHECK_EQ(resolveUrl(base, "../.."), "http://a/");
    CHECK_EQ(resolveUrl(base, "../../g"), "http://a/g");
    CHECK_EQ(resolveUrl(base, "../../../g"), "http://a/g");
    CHECK_EQ(resolveUrl(base, "/./g"), "http://a/g");
    CHECK_EQ(resolveUrl(base, "/../g"), "http://a/g");
    CHECK_EQ(resolveUrl(base, "g."), "http://a/b/c/g.");
    CHECK_EQ(resolveUrl(base, "./g/."), "http://a/b/c/g/");
    CHECK_EQ(resolveUrl(base, "g/../h"), "http://a/b/c/h");

    const std::string b2 = "https://www.Example.PL:443/dir/page.html?x=1#top";
    CHECK_EQ(resolveUrl(b2, "img/a.png"), "https://www.example.pl/dir/img/a.png");
    CHECK_EQ(resolveUrl(b2, "//cdn.example.com/x.js"), "https://cdn.example.com/x.js");
    CHECK_EQ(resolveUrl(b2, "http://Other.COM:8080/a b"), "http://other.com:8080/a%20b");
    CHECK_EQ(resolveUrl(b2, "  /spaces  "), "https://www.example.pl/spaces");
    CHECK_EQ(resolveUrl(b2, "javascript:void(0)"), "");
    CHECK_EQ(resolveUrl(b2, "JavaScript:alert(1)"), "");
    CHECK_EQ(resolveUrl(b2, "mailto:jan@kowalski.pl"), "mailto:jan@kowalski.pl");
    CHECK_EQ(resolveUrl(b2, "data:text/plain,abc"), "data:text/plain,abc");
    CHECK_EQ(resolveUrl(b2, "about:blank"), "about:blank");
    CHECK_EQ(resolveUrl(b2, "gm://start"), "gm://start/");
    CHECK_EQ(resolveUrl("gm://settings/", "../start"), "gm://settings/start");
    CHECK_EQ(resolveUrl(b2, "?q=ż"), "https://www.example.pl/dir/page.html?q=%C5%BC");
    CHECK_EQ(resolveUrl(b2, "\\a\\b"), "https://www.example.pl/a/b");
    CHECK_EQ(resolveUrl("about:blank", "x"), "");
    CHECK_EQ(resolveUrl("https://a.pl", "x"), "https://a.pl/x");

    Url u;
    CHECK(Url::parse("HTTPS://User:pw@Host.PL:8443/p/a?q=1#f", u));
    CHECK_EQ(u.scheme, "https");
    CHECK_EQ(u.host, "host.pl");
    CHECK(u.port == 8443);
    CHECK_EQ(u.path, "/p/a");
    CHECK_EQ(u.query, "q=1");
    CHECK_EQ(u.fragment, "f");
    CHECK_EQ(u.origin(), "https://host.pl:8443");
    CHECK_EQ(u.toString(false), "https://host.pl:8443/p/a?q=1");
    CHECK(Url::parse("http://x.pl:80/", u) && u.port == -1);
    CHECK(!Url::parse("/relative", u));
    CHECK(!Url::parse("http://", u));
    CHECK(Url::parse("http://[::1]:8080/", u) && u.host == "[::1]" && u.port == 8080);
    CHECK(Url::parse("file:///C:/Users/x.html", u) && u.path == "/C:/Users/x.html");

    CHECK_EQ(urlEncode("zażółć gęślą&=?"), "za%C5%BC%C3%B3%C5%82%C4%87+g%C4%99%C5%9Bl%C4%85%26%3D%3F");
    CHECK_EQ(urlEncode("a b", false), "a%20b");
    CHECK_EQ(urlDecode("za%C5%BC+x%2"), "zaż x%2");

    CHECK_EQ(baseDomain("www.sport.wp.pl"), "wp.pl");
    CHECK_EQ(baseDomain("a.b.com.pl"), "b.com.pl");
    CHECK_EQ(baseDomain("com.pl"), "com.pl");
    CHECK_EQ(baseDomain("bbc.co.uk"), "bbc.co.uk");
    CHECK_EQ(baseDomain("news.bbc.co.uk"), "bbc.co.uk");
    CHECK_EQ(baseDomain("user.github.io"), "user.github.io");
    CHECK_EQ(baseDomain("x.user.github.io"), "user.github.io");
    CHECK_EQ(baseDomain("um.waw.pl"), "um.waw.pl");
    CHECK_EQ(baseDomain("www.bip.krakow.pl"), "bip.krakow.pl");
    CHECK_EQ(baseDomain("192.168.1.1"), "192.168.1.1");
    CHECK_EQ(baseDomain("localhost"), "localhost");
    CHECK_EQ(baseDomain("WWW.Google.COM."), "google.com");
}

static void testEntities() {
    CHECK_EQ(decodeEntities("&oacute;&#380;&#x105;"), "óżą");
    CHECK_EQ(decodeEntities("a&nbsp;b"), "a\xC2\xA0" "b");
    CHECK_EQ(decodeEntities("&ndash;&mdash;&hellip;&laquo;&raquo;&bdquo;&rdquo;&euro;&copy;&trade;"),
             "–—…«»„”€©™");
    CHECK_EQ(decodeEntities("&Lstrok;&lstrok;&Sacute;&zacute;&Zdot;&nacute;&eogon;&aogon;&cacute;"), "ŁłŚźŻńęąć");
    CHECK_EQ(decodeEntities("&amp &lt;&gt;&quot;&apos;"), "& <>\"'");
    CHECK_EQ(decodeEntities("&copy2024 &notin; &notit;"), "©2024 ∉ ¬it;");
    CHECK_EQ(decodeEntities("&unknown; & &#; &#xZZ; AT&T"), "&unknown; & &#; &#xZZ; AT&T");
    CHECK_EQ(decodeEntities("&#150;&#0;&#x110000;"), "–\xEF\xBF\xBD\xEF\xBF\xBD");
    CHECK_EQ(decodeEntities("&frac12;&sup2;&deg;&plusmn;&times;&divide;&middot;&bull;"), "½²°±×÷·•");
    CHECK_EQ(escapeHtml("<a href=\"x\">&'"), "&lt;a href=&quot;x&quot;&gt;&amp;&#39;");
    CHECK_EQ(toLower("ABC def"), "abc def");
    CHECK_EQ(trim("  \t x y \n"), "x y");
}

static void testEncodings() {
    // "Zażółć gęślą jaźń" w windows-1250
    std::string w1250 = "Za\xBF\xF3\xB3\xE6 g\xEA\x9C\x6C\xB9 ja\x9F\xF1";
    std::string det;
    CHECK_EQ(decodeToUtf8(w1250, "windows-1250", &det), "Zażółć gęślą jaźń");
    CHECK_EQ(det, "windows-1250");
    CHECK_EQ(decodeToUtf8(w1250, "text/html; charset=cp1250"), "Zażółć gęślą jaźń");
    // bez nagłówka — heurystyka (niepoprawny UTF-8 -> windows-1250)
    CHECK_EQ(decodeToUtf8(w1250, "", &det), "Zażółć gęślą jaźń");
    CHECK_EQ(det, "windows-1250");
    // ISO-8859-2: ś=0xB6, ą=0xB1, ź=0xBC
    std::string iso2 = "\xB6\xB1\xBC\xA3";
    CHECK_EQ(decodeToUtf8(iso2, "latin2"), "śąźŁ");
    // meta charset sniffing
    std::string page = "<html><head><meta charset=\"iso-8859-2\"></head><body>\xB6</body></html>";
    CHECK_EQ(decodeToUtf8(page, "", &det), "<html><head><meta charset=\"iso-8859-2\"></head><body>ś</body></html>");
    CHECK_EQ(det, "iso-8859-2");
    std::string page2 = "<meta http-equiv=\"Content-Type\" content=\"text/html; charset=windows-1250\">\x9C";
    decodeToUtf8(page2, "", &det);
    CHECK_EQ(det, "windows-1250");
    // windows-1252 / iso-8859-1
    CHECK_EQ(decodeToUtf8("caf\xE9 \x80", "iso-8859-1"), "café €");
    // BOM
    CHECK_EQ(decodeToUtf8("\xEF\xBB\xBFzaż", ""), "zaż");
    std::string u16le("\xFF\xFE" "a\0\x7C\x01", 6);
    CHECK_EQ(decodeToUtf8(u16le, "", &det), "aż");
    CHECK_EQ(det, "utf-16le");
    std::string u16be("\xFE\xFF\0a\x01\x7C\xD8\x3D\xDE\x00", 10);
    CHECK_EQ(decodeToUtf8(u16be, ""), "aż\xF0\x9F\x98\x80");
    // poprawny UTF-8
    CHECK_EQ(decodeToUtf8("zażółć", "", &det), "zażółć");
    CHECK_EQ(det, "utf-8");
}

static void testParserMessy() {
    const char* html =
        "<!DOCTYPE html>\n<title>Test &amp; strona</title>\n"
        "<meta charset=utf-8><link rel=stylesheet href=/a.css media=screen>"
        "<link rel=\"alternate stylesheet\" href=/b.css><style media=print>p{color:red}</style>"
        "<base href=\"/sub/\">"
        "<!-- komentarz -->"
        "<p class=intro id=first>Akapit 1<p>Akapit 2<div>blok</div>"
        "<ul><li>jeden<li>dwa<li>trzy</ul>"
        "<table><tr><td>a<td>b<tr><td>c</table>"
        "<script>var s = \"</div>\"; if (a < b) {}</script>"
        "<noscript><b>Brak JS</b></noscript>"
        "<a href=link.html title='x > y'>Link</a>"
        "<input type=checkbox checked disabled>"
        "<select><option>A<option selected>B</select>"
        "<textarea>\n&lt;tekst&gt;</div></textarea>"
        "<template><p>ukryte</p></template>"
        "<dl><dt>T<dd>D<dt>T2</dl>"
        "</span></bogus>Koniec";
    auto doc = parseHtml(html, "https://example.pl/dir/index.html");
    CHECK_EQ(doc->title, "Test & strona");
    CHECK_EQ(doc->baseUrl, "https://example.pl/sub/");
    CHECK_EQ(doc->charset, "utf-8");
    CHECK(doc->styles.size() == 2);
    if (doc->styles.size() == 2) {
        CHECK(doc->styles[0].isLink);
        CHECK_EQ(doc->styles[0].content, "/a.css");
        CHECK_EQ(doc->styles[0].media, "screen");
        CHECK(!doc->styles[1].isLink);
        CHECK_EQ(doc->styles[1].content, "p{color:red}");
        CHECK_EQ(doc->styles[1].media, "print");
    }
    CHECK(doc->html() && doc->head() && doc->body());
    Node* head = doc->head();
    CHECK(head->firstElement("title") != nullptr);
    CHECK(head->firstElement("link") != nullptr);
    CHECK(head->firstElement("base") != nullptr);
    Node* body = doc->body();
    std::string b = dumpNode(body);
    CHECK(b.find("<p class=\"intro\" id=\"first\">Akapit 1</p><p>Akapit 2</p><div>blok</div>") != std::string::npos);
    CHECK(b.find("<ul><li>jeden</li><li>dwa</li><li>trzy</li></ul>") != std::string::npos);
    CHECK(b.find("<table><tbody><tr><td>a</td><td>b</td></tr><tr><td>c</td></tr></tbody></table>") !=
          std::string::npos);
    // treść <script> jest węzłem tekstowym elementu (textContent, np. JSON __NEXT_DATA__), ale nie trafia do layoutu
    Node* scr = doc->firstElement("script");
    CHECK(scr != nullptr && scr->textContent().find("var s") != std::string::npos);
    CHECK(b.find("<noscript><b>Brak JS</b></noscript>") != std::string::npos);
    CHECK(b.find("<a href=\"link.html\" title=\"x > y\">Link</a>") != std::string::npos);
    CHECK(b.find("<input type=\"checkbox\" checked=\"\" disabled=\"\"></input>") != std::string::npos);
    CHECK(b.find("<select><option>A</option><option selected=\"\">B</option></select>") != std::string::npos);
    CHECK(b.find("<textarea>&lt;tekst&gt;</div></textarea>") == std::string::npos);  // dump bez escapowania
    CHECK(b.find("<textarea><tekst></div></textarea>") != std::string::npos);
    CHECK(b.find("ukryte") == std::string::npos);
    CHECK(b.find("<dl><dt>T</dt><dd>D</dd><dt>T2</dt></dl>") != std::string::npos);
    CHECK(b.find("Koniec</body>") != std::string::npos);
    CHECK(doc->getElementById("first") != nullptr);
    CHECK(dumpNode(doc.get()).find("<!-- komentarz -->") != std::string::npos);

    // brak head/body, tylko tekst
    auto d2 = parseHtml("Witaj <b>świecie", "https://x.pl/");
    CHECK_EQ(dumpNode(d2.get()), "<html><head></head><body>Witaj <b>świecie</b></body></html>");

    // p zamykany przez blok, nagłówki, zagnieżdżone formatowanie
    auto d3 = parseHtml("<p>a<h1>b</h1><p>c<table><tr><td>d</td></tr></table>e", "https://x.pl/");
    CHECK_EQ(dumpNode(d3->body()),
             "<body><p>a</p><h1>b</h1><p>c</p><table><tbody><tr><td>d</td></tr></tbody></table>e</body>");

    // tekst w tabeli -> foster parenting
    auto d4 = parseHtml("<table>zle<tr><td>ok</td></tr></table>", "https://x.pl/");
    CHECK_EQ(dumpNode(d4->body()), "<body>zle<table><tbody><tr><td>ok</td></tr></tbody></table></body>");

    // meta refresh
    auto d5 = parseHtml("<meta http-equiv=refresh content=\"0; URL='/nowa'\">", "https://x.pl/a/b");
    CHECK_EQ(d5->metaRefresh, "https://x.pl/nowa");
    auto d6 = parseHtml("<meta http-equiv=refresh content=\"30; url=/pozniej\">", "https://x.pl/");
    CHECK_EQ(d6->metaRefresh, "");

    // głębokość — nie wywala się
    std::string deep;
    for (int i = 0; i < 100000; i++) deep += "<div>";
    deep += "x";
    auto d7 = parseHtml(deep, "https://x.pl/");
    CHECK(d7->body() != nullptr);
    int depth = 0;
    for (Node* n = d7->body(); n && !n->children.empty(); n = n->children.back().get()) depth++;
    CHECK(depth <= 520);

    // SVG
    auto d8 = parseHtml("<p>x<svg><circle r=1 /><path d='M0'/></svg>y</p>", "https://x.pl/");
    CHECK_EQ(dumpNode(d8->body()),
             "<body><p>x<svg><circle r=\"1\"></circle><path d=\"M0\"></path></svg>y</p></body>");

    // atrybuty: wielkie litery, encje, duplikaty, bez wartości
    auto d9 = parseHtml("<A HREF=\"?a=1&amp;b=2&copy=3\" Class=X class=Y hidden>t</A>", "https://x.pl/");
    Node* a = d9->body()->firstElement("a");
    CHECK(a != nullptr);
    if (a) {
        CHECK_EQ(a->attrOr("href"), "?a=1&b=2&copy=3");
        CHECK_EQ(a->attrOr("class"), "X");
        CHECK(a->hasAttr("hidden"));
    }

    // CRLF, pre z pierwszą nową linią, entity w tekście
    auto d10 = parseHtml("<pre>\r\nlinia1\r\nlinia2</pre>&lt;&#x142;", "https://x.pl/");
    CHECK_EQ(dumpNode(d10->body()), "<body><pre>linia1\nlinia2</pre><ł</body>");

    // formatowanie nie przecieka przez zamknięte bloki
    auto d11 = parseHtml("<div><b>x</div>y", "https://x.pl/");
    CHECK_EQ(dumpNode(d11->body()), "<body><div><b>x</b></div>y</body>");

    // option/optgroup
    auto d12 = parseHtml("<select><optgroup label=g><option>1<option>2<optgroup label=h><option>3</select>",
                         "https://x.pl/");
    CHECK_EQ(dumpNode(d12->body()),
             "<body><select><optgroup label=\"g\"><option>1</option><option>2</option></optgroup>"
             "<optgroup label=\"h\"><option>3</option></optgroup></select></body>");

    // ruby
    auto d13 = parseHtml("<ruby>漢<rp>(<rt>kan<rp>)</ruby>", "https://x.pl/");
    CHECK_EQ(dumpNode(d13->body()), "<body><ruby>漢<rp>(</rp><rt>kan</rt><rp>)</rp></ruby></body>");

    // nieterminowany komentarz i tag na końcu
    auto d14 = parseHtml("<p>a<!-- bez końca", "https://x.pl/");
    CHECK(d14->body() != nullptr);
    auto d15 = parseHtml("<p>a<div class=\"x", "https://x.pl/");
    CHECK(d15->body() != nullptr);
    auto d16 = parseHtml("a < b <3 </ c>", "https://x.pl/");
    CHECK(d16->body()->textContent().find("a < b <3") == 0);
}

static void testForms() {
    const char* html =
        "<form action=\"/szukaj\" method=get>"
        "<input name=q value=\"zażółć gęślą\">"
        "<input type=checkbox name=c1 value=tak checked>"
        "<input type=checkbox name=c2 value=nie>"
        "<input type=radio name=r value=1><input type=radio name=r value=2 checked>"
        "<select name=s><option value=a>A<option selected>Bé</select>"
        "<input name=dis value=x disabled>"
        "<input type=hidden name=h value=ukryte>"
        "<textarea name=t>line1\nline2</textarea>"
        "<input type=submit name=go value=Szukaj id=btn1>"
        "<input type=submit name=other value=Inne>"
        "</form>"
        "<input name=outside form=f2 value=zew>"
        "<form id=f2 method=POST action=\"post.php#frag\" enctype=multipart/form-data>"
        "<input name=login value=jan><input type=password name=pw value=\"a&b\">"
        "<input type=image name=img id=imgbtn>"
        "</form>"
        "<form id=f3><input name=a value=1></form>";
    auto doc = parseHtml(html, "https://example.pl/strona/index.php?stare=1#x");
    Node* btn = doc->getElementById("btn1");
    CHECK(btn != nullptr);
    if (!btn) return;
    Node* form = findForm(btn, doc.get());
    CHECK(form != nullptr && form->is("form"));
    FormSubmission s = buildFormSubmission(nullptr, btn, doc->baseUrl);
    CHECK_EQ(s.method, "GET");
    CHECK_EQ(s.url,
             "https://example.pl/szukaj?q=za%C5%BC%C3%B3%C5%82%C4%87+g%C4%99%C5%9Bl%C4%85&c1=tak&r=2&s=B%C3%A9"
             "&h=ukryte&t=line1%0D%0Aline2&go=Szukaj");
    CHECK(s.body.empty());

    // edycja przez użytkownika (FormState)
    Node* q = doc->body()->firstElement("input");
    q->form = std::make_unique<FormState>();
    q->form->value = "nowe";
    q->form->dirty = true;
    Node* sel = doc->body()->firstElement("select");
    sel->form = std::make_unique<FormState>();
    sel->form->selected = 0;
    sel->form->dirty = true;
    s = buildFormSubmission(form, nullptr, doc->baseUrl);
    CHECK_EQ(s.url, "https://example.pl/szukaj?q=nowe&c1=tak&r=2&s=a&h=ukryte&t=line1%0D%0Aline2");

    // POST + form= + image submitter
    Node* img = doc->getElementById("imgbtn");
    Node* f2 = findForm(img, doc.get());
    CHECK(f2 && f2->attrOr("id") == "f2");
    Node* outside = nullptr;
    for (auto& c : doc->body()->children)
        if (c->is("input")) outside = c.get();
    CHECK(outside && findForm(outside, doc.get()) == f2);
    s = buildFormSubmission(f2, img, doc->baseUrl);
    CHECK_EQ(s.method, "POST");
    CHECK_EQ(s.url, "https://example.pl/strona/post.php");
    CHECK_EQ(s.body, "outside=zew&login=jan&pw=a%26b&img.x=0&img.y=0");
    CHECK_EQ(s.contentType, "application/x-www-form-urlencoded");

    // pusta akcja = adres dokumentu bez query
    Node* f3 = doc->getElementById("f3");
    s = buildFormSubmission(f3, nullptr, doc->baseUrl);
    CHECK_EQ(s.url, "https://example.pl/strona/index.php?a=1");

    // form wewnątrz tabeli (częsty błąd na starych stronach)
    auto d2 = parseHtml("<table><form action=/x><tr><td><input name=k value=v><input type=submit id=s>"
                        "</td></tr></form></table>",
                        "https://x.pl/");
    Node* sb = d2->getElementById("s");
    CHECK(sb && findForm(sb, d2.get()) != nullptr);
    if (sb) CHECK_EQ(buildFormSubmission(nullptr, sb, d2->baseUrl).url, "https://x.pl/x?k=v");
}

static void testSpeed() {
    std::string html = "<!DOCTYPE html><html><head><title>Duża strona</title>"
                       "<style>body{margin:0}</style></head><body>";
    int i = 0;
    while (html.size() < 3 * 1024 * 1024) {
        html += "<div class=\"item item-" + std::to_string(i) + "\" id=\"it" + std::to_string(i) +
                "\" data-x='1'><h2><a href=\"/artykul/" + std::to_string(i) +
                "?a=1&amp;b=2\">Nagłówek artykułu numer " + std::to_string(i) +
                " &ndash; zażółć gęślą jaźń</a></h2><p>Lorem ipsum dolor sit amet, consectetur adipiscing elit "
                "&amp; sed do eiusmod <b>tempor</b> incididunt ut <i>labore</i> et dolore magna aliqua.<br>"
                "Ut enim ad minim veniam<img src=\"/img/" + std::to_string(i) +
                ".jpg\" alt=\"obraz\"></p><ul><li>jeden<li>dwa<li>trzy</ul>"
                "<script>var x = '</div>'; for (var i=0;i<10;i++){}</script><!-- komentarz --></div>\n";
        i++;
    }
    html += "</body></html>";
    // rozgrzewka i pomiar
    const int runs = 5;
    size_t nodes = 0;
    double best = 1e9, freeMs = 0;
    for (int r = 0; r < runs; r++) {
        auto t0 = std::chrono::steady_clock::now();
        auto doc = parseHtml(html, "https://example.pl/");
        auto t1 = std::chrono::steady_clock::now();
        nodes = doc->body()->children.size();
        doc.reset();
        auto t2 = std::chrono::steady_clock::now();
        double sec = std::chrono::duration<double>(t1 - t0).count();
        if (sec < best) best = sec;
        freeMs = std::chrono::duration<double>(t2 - t1).count() * 1000;
    }
    double mbps = html.size() / (1024.0 * 1024.0) / best;
    std::printf("Speed: %.2f MB parsed in %.1f ms -> %.1f MB/s (%zu top-level nodes; DOM free %.1f ms)\n",
                html.size() / (1024.0 * 1024.0), best * 1000, mbps, nodes, freeMs);
    CHECK(mbps > 10);   // próg ochronny przed dużą regresją (maszyny CI bywają wolne)

    auto t2 = std::chrono::steady_clock::now();
    std::string dec = decodeToUtf8(html, "");
    auto t3 = std::chrono::steady_clock::now();
    std::printf("Decode (utf-8 validate): %.1f ms\n", std::chrono::duration<double>(t3 - t2).count() * 1000);
    CHECK(dec.size() == html.size());
}

int main() {
    testUrls();
    testEntities();
    testEncodings();
    testParserMessy();
    testForms();
    testSpeed();
    std::printf("%s: %d passed, %d failed\n", g_fail ? "FAIL" : "PASS", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
