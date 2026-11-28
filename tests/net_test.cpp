// Testy modułu net (Linux, g++). Uruchom z katalogu GMEngine.
// Opcjonalnie: zmienna GM_FILTER_LISTS="a.txt:b.txt" — prawdziwe listy do testu wydajności.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <sstream>
#include <string>

#include "gm/net.h"

using namespace gm;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                           \
    do {                                                                      \
        if (cond) {                                                           \
            ++g_pass;                                                         \
        } else {                                                              \
            ++g_fail;                                                         \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);       \
        }                                                                     \
    } while (0)
#define CHECK_EQ(a, b)                                                                                     \
    do {                                                                                                   \
        auto _va = (a);                                                                                    \
        auto _vb = (b);                                                                                    \
        if (_va == _vb) {                                                                                  \
            ++g_pass;                                                                                      \
        } else {                                                                                           \
            ++g_fail;                                                                                      \
            std::ostringstream _o;                                                                         \
            _o << _va << " != " << _vb;                                                                    \
            std::printf("FAIL %s:%d: %s == %s (%s)\n", __FILE__, __LINE__, #a, #b, _o.str().c_str());      \
        }                                                                                                  \
    } while (0)

static double nowMs() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

static long rssKb() {
    std::ifstream f("/proc/self/status");
    std::string line;
    while (std::getline(f, line))
        if (line.compare(0, 6, "VmRSS:") == 0) return std::atol(line.c_str() + 6);
    return 0;
}

static std::string readFile(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream o;
    o << f.rdbuf();
    return o.str();
}

// ---------------------------------------------------------------- HTTP
static void testResponse() {
    HttpResponse r;
    r.headers = {{"content-type", "Text/HTML; Charset=\"ISO-8859-2\""}};
    CHECK_EQ(r.mimeType(), std::string("text/html"));
    CHECK_EQ(r.charset(), std::string("iso-8859-2"));
    r.headers = {{"content-type", "application/json"}};
    CHECK_EQ(r.mimeType(), std::string("application/json"));
    CHECK_EQ(r.charset(), std::string(""));
#ifdef _WIN32
    CHECK(createWinHttpFetcher("x") != nullptr);  // WinHTTP na Windows
#else
    CHECK(createWinHttpFetcher("x") == nullptr);  // stub poza Windows
#endif
}

// ---------------------------------------------------------------- ciasteczka
static void testCookies() {
    CookieJar jar;
    jar.setFromHeader("https://www.wp.pl/news/a", "sid=1; Path=/; HttpOnly; Secure; SameSite=Lax", "www.wp.pl");
    jar.setFromHeader("https://www.wp.pl/news/a", "pref=dark; Domain=.wp.pl; Path=/; Max-Age=3600", "www.wp.pl");
    jar.setFromHeader("https://www.wp.pl/news/a", "deep=x; Path=/news", "www.wp.pl");
    CHECK_EQ(jar.size(), size_t(3));
    // Domain=pl / com.pl odrzucone, obca domena odrzucona
    jar.setFromHeader("https://www.wp.pl/", "bad=1; Domain=pl", "www.wp.pl");
    jar.setFromHeader("https://shop.example.com.pl/", "bad=2; Domain=com.pl", "shop.example.com.pl");
    jar.setFromHeader("https://www.wp.pl/", "bad=3; Domain=onet.pl", "www.wp.pl");
    CHECK_EQ(jar.size(), size_t(3));
    // Secure tylko z HTTPS
    jar.setFromHeader("http://www.wp.pl/", "s=1; Secure", "www.wp.pl");
    CHECK_EQ(jar.size(), size_t(3));
    // strona trzecia: tracker na wp.pl
    jar.setFromHeader("https://tracker.doubleclick.net/px", "id=42; Max-Age=999999", "www.wp.pl");
    CHECK_EQ(jar.size(), size_t(3));
    // pusta strona top-level = pierwsza strona
    jar.setFromHeader("https://sport.wp.pl/", "sp=1", "");
    CHECK_EQ(jar.size(), size_t(4));

    std::string h = jar.headerFor("https://www.wp.pl/news/a", "www.wp.pl");
    CHECK_EQ(h.substr(0, 7), std::string("deep=x;"));   // najdłuższa ścieżka pierwsza
    CHECK(h.find("sid=1") != std::string::npos);
    CHECK(h.find("pref=dark") != std::string::npos);
    CHECK(h.find("sp=1") == std::string::npos);          // host-only innego hosta
    CHECK_EQ(jar.headerFor("https://sport.wp.pl/", "sport.wp.pl"), std::string("pref=dark; sp=1"));
    CHECK_EQ(jar.headerFor("http://www.wp.pl/", "www.wp.pl"), std::string("pref=dark"));   // bez Secure
    CHECK_EQ(jar.headerFor("https://www.wp.pl/news/a", "www.onet.pl"), std::string(""));  // 3rd party
    CHECK_EQ(jar.headerFor("https://www.wp.pl/newsy", "www.wp.pl").find("deep"), std::string::npos);

    // wygasanie
    jar.setFromHeader("https://www.wp.pl/", "pref=x; Domain=wp.pl; Max-Age=0", "www.wp.pl");
    CHECK_EQ(jar.size(), size_t(3));
    jar.setFromHeader("https://www.wp.pl/", "old=1; Expires=Thu, 01 Jan 1970 00:00:01 GMT", "www.wp.pl");
    CHECK_EQ(jar.size(), size_t(3));
    jar.setFromHeader("https://www.wp.pl/", "fut=1; Expires=Wed, 21 Oct 2099 07:28:00 GMT", "www.wp.pl");
    CHECK_EQ(jar.size(), size_t(4));
    jar.setFromHeader("https://a.co.uk/", "u=1; Domain=co.uk", "a.co.uk");
    CHECK_EQ(jar.size(), size_t(4));
    jar.setFromHeader("https://www.bbc.co.uk/", "b=1; Domain=bbc.co.uk; Max-Age=100", "www.bbc.co.uk");
    CHECK_EQ(jar.size(), size_t(5));
    CHECK_EQ(jar.headerFor("https://news.bbc.co.uk/", "news.bbc.co.uk"), std::string("b=1"));

    // zapis/odczyt: tylko trwałe z białej listy
    const char* tmpDir = std::getenv("TEMP");
    if (!tmpDir) tmpDir = std::getenv("TMPDIR");
    std::string path = std::string(tmpDir ? tmpDir : "/tmp") + "/czo_test_cookies.txt";
    CHECK(jar.save(path, {"wp.pl"}));
    CookieJar j2;
    CHECK(j2.load(path));
    CHECK_EQ(j2.size(), size_t(1));  // fut=1 (sid/deep/sp sesyjne, b=1 nie na liście)
    CHECK_EQ(j2.headerFor("https://www.wp.pl/", "www.wp.pl"), std::string("fut=1"));

    // sweep / removeBase
    int removed = jar.sweep({"bbc.co.uk"}, {"wp.pl"});
    CHECK_EQ(removed, 0);
    removed = jar.sweep({}, {});
    CHECK_EQ(removed, 5);
    jar.setFromHeader("https://a.onet.pl/", "x=1", "a.onet.pl");
    jar.setFromHeader("https://b.onet.pl/", "y=1", "b.onet.pl");
    CHECK_EQ(jar.removeBase("www.onet.pl"), 2);
    jar.setFromHeader("https://a.onet.pl/", "x=1", "a.onet.pl");
    jar.clear();
    CHECK_EQ(jar.size(), size_t(0));
    // __Host- prefiks
    jar.setFromHeader("https://www.wp.pl/", "__Host-a=1; Secure; Path=/; Domain=wp.pl", "www.wp.pl");
    CHECK_EQ(jar.size(), size_t(0));
    jar.setFromHeader("https://www.wp.pl/", "__Host-a=1; Secure; Path=/", "www.wp.pl");
    CHECK_EQ(jar.size(), size_t(1));
}

// ---------------------------------------------------------------- AdFilter
static const char* kSampleList = R"(! Title: test
[Adblock Plus 2.0]
||doubleclick.net^
||ads.example.com^$third-party
||cdn.example.org/ads/*.js$script
/banner/*/img^
-ad-300x250.
|https://track.
.gif?utm_
@@||doubleclick.net/allowed/
||googlesyndication.com^$important
@@||googlesyndication.com^
||fonts.example.net^$font,domain=foo.pl|~bar.foo.pl
||redir.com^$redirect=noop.js
/popunder.$popup
||xhronly.com^$xhr
||imgonly.com^$image
||nostyle.com^$~stylesheet
0.0.0.0 hosts-blocked.com
127.0.0.1 another.hosts.com # komentarz
plain-domain.net
@@||whitelisted-site.pl^$document
##.ad-banner
##.adsbox
###top-ad
##div[id^="google_ads"]
wp.pl##.wp-reklama
wp.pl,onet.pl##.sponsored-box
wp.pl#@#.adsbox
example.com#?#.foo:has(.bar)
example.com##+js(nobab)
example.com#$#abort-on-property-read x
example.com##.x:style(display:none)
google.*##.g-ad
)";

static void testAdFilterSample() {
    AdFilter f;
    f.addList(kSampleList);
    f.finalize();
    CHECK(f.ruleCount() > 15);
    CHECK(f.shouldBlock("https://ad.doubleclick.net/x.js", "www.wp.pl", ResourceType::Script));
    CHECK(f.shouldBlock("https://doubleclick.net/", "www.wp.pl", ResourceType::Image));
    CHECK(!f.shouldBlock("https://doubleclick.net.evil.pl/", "www.wp.pl", ResourceType::Image));
    CHECK(!f.shouldBlock("https://notdoubleclick.net/", "www.wp.pl", ResourceType::Image));
    CHECK(!f.shouldBlock("https://ad.doubleclick.net/allowed/x.js", "www.wp.pl", ResourceType::Script));
    // document nie jest blokowany przez zwykłe reguły
    CHECK(!f.shouldBlock("https://doubleclick.net/", "", ResourceType::Document));
    // third-party
    CHECK(f.shouldBlock("https://ads.example.com/a.png", "www.wp.pl", ResourceType::Image));
    CHECK(!f.shouldBlock("https://ads.example.com/a.png", "www.example.com", ResourceType::Image));
    // typy
    CHECK(f.shouldBlock("https://cdn.example.org/ads/x.js", "a.pl", ResourceType::Script));
    CHECK(!f.shouldBlock("https://cdn.example.org/ads/x.js", "a.pl", ResourceType::Image));
    CHECK(!f.shouldBlock("https://cdn.example.org/other/x.js", "a.pl", ResourceType::Script));
    CHECK(f.shouldBlock("https://imgonly.com/a", "a.pl", ResourceType::Image));
    CHECK(!f.shouldBlock("https://imgonly.com/a", "a.pl", ResourceType::Script));
    CHECK(!f.shouldBlock("https://xhronly.com/a", "a.pl", ResourceType::Script));
    CHECK(!f.shouldBlock("https://nostyle.com/a.css", "a.pl", ResourceType::Stylesheet));
    CHECK(f.shouldBlock("https://nostyle.com/a.js", "a.pl", ResourceType::Script));
    // wzorce
    CHECK(f.shouldBlock("https://x.pl/banner/123/img?x=1", "x.pl", ResourceType::Image));
    CHECK(f.shouldBlock("https://x.pl/banner/123/img", "x.pl", ResourceType::Image));   // ^ = koniec
    CHECK(!f.shouldBlock("https://x.pl/banner/123/imgx", "x.pl", ResourceType::Image));
    CHECK(f.shouldBlock("https://x.pl/static/top-ad-300x250.png", "x.pl", ResourceType::Image));
    CHECK(f.shouldBlock("https://track.foo.com/p", "x.pl", ResourceType::Other));
    CHECK(!f.shouldBlock("https://x.com/?u=https://track.foo.com/", "x.pl", ResourceType::Other));
    CHECK(f.shouldBlock("https://x.pl/pixel.gif?utm_source=1", "x.pl", ResourceType::Image));
    CHECK(f.shouldBlock("HTTPS://X.PL/PIXEL.GIF?UTM_source=1", "x.pl", ResourceType::Image));
    // important wygrywa z @@
    CHECK(f.shouldBlock("https://pagead2.googlesyndication.com/x.js", "a.pl", ResourceType::Script));
    // domain=
    CHECK(f.shouldBlock("https://fonts.example.net/a.woff2", "www.foo.pl", ResourceType::Font));
    CHECK(!f.shouldBlock("https://fonts.example.net/a.woff2", "bar.foo.pl", ResourceType::Font));
    CHECK(!f.shouldBlock("https://fonts.example.net/a.woff2", "baz.pl", ResourceType::Font));
    // nieobsługiwane opcje -> reguła pominięta
    CHECK(!f.shouldBlock("https://redir.com/a.js", "a.pl", ResourceType::Script));
    CHECK(!f.shouldBlock("https://x.pl/popunder.js", "a.pl", ResourceType::Script));
    // hosts / plain
    CHECK(f.shouldBlock("https://hosts-blocked.com/a", "a.pl", ResourceType::Script));
    CHECK(f.shouldBlock("https://sub.another.hosts.com/a", "a.pl", ResourceType::Script));
    CHECK(f.shouldBlock("https://plain-domain.net/a", "a.pl", ResourceType::Script));
    // strona na białej liście
    CHECK(!f.shouldBlock("https://ad.doubleclick.net/x.js", "www.whitelisted-site.pl", ResourceType::Script));

    std::string css = f.cosmeticCss("www.wp.pl");
    CHECK(css.find(".wp-reklama") != std::string::npos);
    CHECK(css.find(".sponsored-box") != std::string::npos);
    CHECK(css.find(".ad-banner") != std::string::npos);
    CHECK(css.find("#top-ad") != std::string::npos);
    CHECK(css.find(".adsbox") == std::string::npos);        // #@# wyjątek
    CHECK(css.find("google_ads") == std::string::npos);     // złożony ogólny pominięty
    CHECK(css.find("{display:none!important}") != std::string::npos);
    std::string css2 = f.cosmeticCss("example.com");
    CHECK(css2.find(".foo") == std::string::npos);
    CHECK(css2.find("style(") == std::string::npos);
    CHECK(css2.find(".adsbox") != std::string::npos);
    CHECK(f.cosmeticCss("www.google.pl").find(".g-ad") != std::string::npos);
    CHECK(f.cosmeticCss("www.google.com").find(".g-ad") != std::string::npos);
    CHECK(f.cosmeticCss("www.notgoogle.pl").find(".g-ad") == std::string::npos);
}

static void testAdFilterPerf() {
    std::string text;
    const char* env = std::getenv("GM_FILTER_LISTS");
    std::string lists = env ? env : "";
    int files = 0;
    size_t p = 0;
    while (p < lists.size()) {
        size_t c = lists.find(':', p);
        std::string fn = lists.substr(p, c == std::string::npos ? std::string::npos : c - p);
        p = c == std::string::npos ? lists.size() : c + 1;
        std::string t = readFile(fn);
        if (!t.empty()) {
            text += t;
            text += '\n';
            ++files;
        }
    }
    if (!files) {
        // syntetyczne 120k reguł
        std::srand(12345);
        std::ostringstream o;
        auto word = [](int n) {
            std::string s;
            for (int i = 0; i < n; ++i) s += char('a' + std::rand() % 26);
            return s;
        };
        for (int i = 0; i < 120000; ++i) {
            int k = i % 10;
            if (k < 4) o << "||" << word(6 + i % 5) << "." << word(5) << ".com^\n";
            else if (k < 6) o << "/" << word(5) << "/" << word(6) << "-ad.js\n";
            else if (k < 7) o << "||" << word(7) << ".net^$third-party,script\n";
            else if (k < 9) o << "##." << word(8) << "\n";
            else o << word(6) << ".pl##.ad-" << word(5) << "\n";
        }
        text = o.str();
    }
    size_t lines = 0;
    for (char ch : text) lines += ch == '\n';
    long rss0 = rssKb();
    double t0 = nowMs();
    AdFilter f;
    f.addList(text);
    f.finalize();
    double t1 = nowMs();
    std::string().swap(text);
    long rss1 = rssKb();
    std::printf("PERF filter: %s, %zu lines, %zu rules, addList+finalize %.0f ms, RSS +%ld KB\n",
                files ? "real lists" : "synthetic", lines, f.ruleCount(), t1 - t0, rss1 - rss0);
    CHECK(t1 - t0 < 1500);
    CHECK(rss1 - rss0 < 25 * 1024);

    const char* urls[] = {
        "https://www.wp.pl/",
        "https://v.wpimg.pl/MjAyNC8wNi9hYmMuanBn/abc.jpeg",
        "https://securepubads.g.doubleclick.net/tag/js/gpt.js",
        "https://www.google-analytics.com/analytics.js",
        "https://www.googletagmanager.com/gtm.js?id=GTM-XXXX",
        "https://static.xx.fbcdn.net/rsrc.php/v3/y4/r/abc.js",
        "https://cdn.jsdelivr.net/npm/bootstrap@5.3.0/dist/css/bootstrap.min.css",
        "https://ads.pubmatic.com/AdServer/js/pwt/123/456/pwt.js",
        "https://www.onet.pl/_next/static/chunks/main-abc123.js",
        "https://i.pinimg.com/236x/aa/bb/cc/aabbcc.jpg",
        "https://example.com/assets/banner/728x90/ad.gif?utm_source=x",
        "https://fonts.gstatic.com/s/roboto/v30/KFOmCnqEu92Fr1Mu4mxK.woff2",
        "https://pagead2.googlesyndication.com/pagead/js/adsbygoogle.js",
        "https://connect.facebook.net/en_US/fbevents.js",
        "https://stats.g.doubleclick.net/r/collect?v=1&tid=UA-1",
        "https://gemius.pl/redot.gif?id=abc",
    };
    const int N = sizeof(urls) / sizeof(urls[0]);
    int blocked = 0;
    for (int i = 0; i < N; ++i) {
        bool b = f.shouldBlock(urls[i], "www.wp.pl", i == 0 ? ResourceType::Document : ResourceType::Script);
        blocked += b;
        if (files) std::printf("  %s %s\n", b ? "BLOCK" : "allow", urls[i]);
    }
    double t2 = nowMs();
    int cnt = 0;
    for (int i = 0; i < 10000; ++i)
        cnt += f.shouldBlock(urls[i % N], "www.wp.pl", (i % 3) ? ResourceType::Script : ResourceType::Image);
    double t3 = nowMs();
    std::printf("PERF shouldBlock: 10000 calls in %.1f ms (%.2f us/call), blocked %d\n", t3 - t2,
                (t3 - t2) * 1000.0 / 10000, cnt);
    CHECK((t3 - t2) * 1000.0 / 10000 < 50.0);
    if (files) {
        CHECK(f.shouldBlock("https://securepubads.g.doubleclick.net/tag/js/gpt.js", "www.wp.pl", ResourceType::Script));
        CHECK(f.shouldBlock("https://www.google-analytics.com/analytics.js", "www.wp.pl", ResourceType::Script));
        CHECK(!f.shouldBlock("https://www.wp.pl/", "", ResourceType::Document));
        CHECK(!f.shouldBlock("https://www.onet.pl/_next/static/chunks/main-abc123.js", "www.onet.pl",
                             ResourceType::Script));
    }
    double t4 = nowMs();
    std::string css = f.cosmeticCss("www.wp.pl");
    double t5 = nowMs();
    size_t rules = 0;
    for (size_t q = 0; (q = css.find("{display:none", q)) != std::string::npos; ++q) ++rules;
    std::printf("PERF cosmeticCss(www.wp.pl): %zu bytes, %zu rule blocks, %.2f ms\n", css.size(), rules, t5 - t4);
    CHECK(!css.empty());
}

// ---------------------------------------------------------------- ThreatList
static void testThreat() {
    ThreatList t;
    t.addList(
        "# CERT Polska\n"
        "zly-bank.pl\n"
        "0.0.0.0 phish.example.com\n"
        "127.0.0.1 malware.net # komentarz\n"
        "||scam-shop.com^\n"
        "||evil.org/path/x.exe\n"
        "! uwaga\n"
        "http://urlhaus.bad/\n"
        "https://urlhaus.bad2/payload.bin\n"
        "PUNYCODE.XN--P1AI\n");
    CHECK_EQ(t.size(), size_t(6));
    CHECK(t.isDangerous("zly-bank.pl"));
    CHECK(t.isDangerous("www.zly-bank.pl"));
    CHECK(t.isDangerous("https://login.zly-bank.pl/x"));
    CHECK(t.isDangerous("phish.example.com"));
    CHECK(!t.isDangerous("example.com"));
    CHECK(t.isDangerous("a.b.malware.net"));
    CHECK(t.isDangerous("scam-shop.com"));
    CHECK(!t.isDangerous("evil.org"));
    CHECK(t.isDangerous("urlhaus.bad"));
    CHECK(!t.isDangerous("urlhaus.bad2"));
    CHECK(t.isDangerous("punycode.xn--p1ai"));
    CHECK(!t.isDangerous("dobry-bank.pl"));
}

// ---------------------------------------------------------------- RSS / Atom
static void testFeeds() {
    const char* gnews = R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<rss version="2.0" xmlns:media="http://search.yahoo.com/mrss/"><channel><generator>NFE/5.0</generator>
<title>Najważniejsze artykuły - Wiadomości Google</title>
<item><title>Sejm uchwalił ustawę o &quot;czymś&quot; - Rzeczpospolita</title>
<link>https://news.google.com/rss/articles/CBMiAAA?oc=5</link>
<guid isPermaLink="false">CBMiAAA</guid>
<pubDate>Wed, 21 Oct 2026 14:05:00 GMT</pubDate>
<description>&lt;a href="https://news.google.com/rss/articles/CBMiAAA?oc=5" target="_blank"&gt;Sejm uchwalił ustawę o "czymś"&lt;/a&gt;&amp;nbsp;&amp;nbsp;&lt;font color="#6f6f6f"&gt;Rzeczpospolita&lt;/font&gt;</description>
<source url="https://www.rp.pl">Rzeczpospolita</source></item>
<item><title><![CDATA[Pogoda: śnieg w Tatrach - TVN Meteo]]></title><link>https://news.google.com/x2</link>
<pubDate>Tue, 20 Oct 2026 08:00:00 +0200</pubDate></item>
</channel></rss>)";
    auto items = parseFeed(gnews, "Google News");
    CHECK_EQ(items.size(), size_t(2));
    if (items.size() == 2) {
        CHECK_EQ(items[0].title, std::string("Sejm uchwalił ustawę o \"czymś\""));
        CHECK_EQ(items[0].source, std::string("Rzeczpospolita"));
        CHECK_EQ(items[0].link, std::string("https://news.google.com/rss/articles/CBMiAAA?oc=5"));
        CHECK_EQ(items[0].published, int64_t(1792591500));  // 2026-10-21 14:05 UTC
        CHECK_EQ(items[0].description, std::string(""));
        CHECK_EQ(items[1].title, std::string("Pogoda: śnieg w Tatrach"));
        CHECK_EQ(items[1].source, std::string("TVN Meteo"));
        CHECK_EQ(items[1].published, int64_t(1792476000));  // 06:00 UTC
    }
    const char* polsat = R"(<?xml version="1.0" encoding="utf-8"?>
<rss version="2.0" xmlns:media="http://search.yahoo.com/mrss/"><channel><title>Polsat News</title>
<item><title>Wypadek na A2</title><link>https://www.polsatnews.pl/wiadomosc/1/</link>
<description><![CDATA[<p><img src="https://ipla.pluscdn.pl/a.jpg" />Na autostradzie A2 &amp; S8 doszło do&nbsp;wypadku.</p><script>x()</script>]]></description>
<pubDate>Wed, 21 Oct 2026 16:30:00 +0200</pubDate>
<enclosure url="https://ipla.pluscdn.pl/big.jpg" type="image/jpeg" length="1"/></item>
<item><title>Inny</title><link>https://www.polsatnews.pl/wiadomosc/2/</link><media:content url="https://x/m.png" medium="image"/></item>
</channel></rss>)";
    items = parseFeed(polsat, "Polsat News");
    CHECK_EQ(items.size(), size_t(2));
    if (items.size() == 2) {
        CHECK_EQ(items[0].title, std::string("Wypadek na A2"));
        CHECK_EQ(items[0].source, std::string("Polsat News"));
        CHECK_EQ(items[0].description, std::string("Na autostradzie A2 & S8 doszło do wypadku."));
        CHECK_EQ(items[0].imageUrl, std::string("https://ipla.pluscdn.pl/a.jpg"));
        CHECK_EQ(items[0].published, int64_t(1792593000));
        CHECK_EQ(items[1].imageUrl, std::string("https://x/m.png"));
    }
    const char* atom = R"(<?xml version="1.0"?><feed xmlns="http://www.w3.org/2005/Atom"><title>Blog</title>
<entry><title type="html">Nowa wersja &amp;lt;3</title><link rel="alternate" href="https://blog.pl/1"/>
<link rel="enclosure" type="image/png" href="https://blog.pl/1.png"/>
<id>tag:blog.pl,1</id><updated>2026-10-20T10:00:00+02:00</updated>
<summary type="html">&lt;b&gt;Zmiany&lt;/b&gt; w &amp;#8222;GM&amp;#8221; &#x1F600;</summary></entry></feed>)";
    items = parseFeed(atom, "Blog");
    CHECK_EQ(items.size(), size_t(1));
    if (items.size() == 1) {
        CHECK_EQ(items[0].title, std::string("Nowa wersja <3"));
        CHECK_EQ(items[0].link, std::string("https://blog.pl/1"));
        CHECK_EQ(items[0].imageUrl, std::string("https://blog.pl/1.png"));
        CHECK_EQ(items[0].published, int64_t(1792483200));
        CHECK_EQ(items[0].description, std::string("Zmiany w \xE2\x80\x9EGM\xE2\x80\x9D \xF0\x9F\x98\x80"));
        CHECK_EQ(items[0].source, std::string("Blog"));
    }
    CHECK(parseFeed("not xml at all", "x").empty());
    CHECK(parseFeed("", "x").empty());
}

// ---------------------------------------------------------------- JSON
static void testJson() {
    const char* meteo = R"({"latitude":52.23,"longitude":21.01,"current_units":{"temperature_2m":"°C"},
 "current":{"time":"2026-10-22T12:00","temperature_2m":12.3,"weather_code":3,"wind_speed_10m":14.0},
 "daily":{"time":["2026-10-22","2026-10-23","2026-10-24"],"temperature_2m_max":[14.1,-2.5e0,9],
 "temperature_2m_min":[5.2,1.0,-0.4],"weather_code":[3,61,80]}})";
    bool ok = false;
    Json j = Json::parse(meteo, &ok);
    CHECK(ok);
    CHECK(std::fabs(j["current"]["temperature_2m"].num - 12.3) < 1e-9);
    CHECK_EQ(int(j["current"]["weather_code"].num), 3);
    CHECK(std::fabs(j["current"]["wind_speed_10m"].num - 14.0) < 1e-9);
    CHECK_EQ(j["daily"]["time"].arr.size(), size_t(3));
    CHECK_EQ(j["daily"]["time"][1].str, std::string("2026-10-23"));
    CHECK(std::fabs(j["daily"]["temperature_2m_max"][1].num + 2.5) < 1e-9);
    CHECK(std::fabs(j["daily"]["temperature_2m_min"][2].num + 0.4) < 1e-9);
    CHECK_EQ(int(j["daily"]["weather_code"][2].num), 80);
    CHECK_EQ(j["current_units"]["temperature_2m"].str, std::string("°C"));
    CHECK(j["missing"]["deeper"][5].type == Json::Null);
    CHECK(j["daily"]["time"][99].type == Json::Null);

    // podpowiedzi Google (client=firefox)
    Json s = Json::parse(R"(["gm",["gm browser","gmail","gm łódź 😀"]])", &ok);
    CHECK(ok);
    CHECK_EQ(s[1][2].str, std::string("gm łódź \xF0\x9F\x98\x80"));
    Json e = Json::parse(R"({"a":true,"b":false,"c":null,"d":"x\"y\\z\n","e":[],"f":{}, "g":1e3})", &ok);
    CHECK(ok);
    CHECK(e["a"].type == Json::Bool && e["a"].b);
    CHECK(e["b"].type == Json::Bool && !e["b"].b);
    CHECK(e["c"].type == Json::Null);
    CHECK_EQ(e["d"].str, std::string("x\"y\\z\n"));
    CHECK(e["e"].type == Json::Array && e["f"].type == Json::Object);
    CHECK(std::fabs(e["g"].num - 1000) < 1e-9);
    Json::parse("{\"a\":}", &ok);
    CHECK(!ok);
    Json::parse("[1,2", &ok);
    CHECK(!ok);
    Json::parse("01x", &ok);
    CHECK(!ok);
}

int main() {
    testResponse();
    testCookies();
    testAdFilterSample();
    testAdFilterPerf();
    testThreat();
    testFeeds();
    testJson();
    std::printf("%s: %d passed, %d failed\n", g_fail ? "FAIL" : "PASS", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
