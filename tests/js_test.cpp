// Testy modułu JS (QuickJS-ng + wiązania DOM). Kompilacja (Linux):
//   gcc -std=gnu11 -O2 -w -D_GNU_SOURCE -Ithird_party/quickjs -c src/js/quickjs_unity.c -o qjs.o
//   g++ -std=c++17 -O1 -Iinclude -Ithird_party/quickjs src/html/*.cpp src/js/*.cpp tests/js_test.cpp qjs.o -o js_test
#include <chrono>
#include <cstdio>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "gm/html.h"
#include "gm/js.h"

using namespace gm;

static int g_pass = 0, g_fail = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (cond) g_pass++;                                                               \
        else { g_fail++; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); }    \
    } while (0)

#define CHECK_EQ(a, b)                                                                         \
    do {                                                                                       \
        std::string _a = (a), _b = (b);                                                        \
        if (_a == _b) g_pass++;                                                                \
        else { g_fail++; std::printf("FAIL %s:%d: %s\n   got:      [%s]\n   expected: [%s]\n", \
                                     __FILE__, __LINE__, #a, _a.c_str(), _b.c_str()); }        \
    } while (0)

// ---------------------------------------------------------------- FakeHost
struct FakeHost : JsHost {
    std::map<std::string, std::string> scripts;            // url -> kod
    std::vector<std::pair<uint64_t, HttpRequest>> pending;   // fetchAsync
    std::vector<int64_t> runs;
    std::vector<std::pair<std::string, bool>> navigations;
    std::vector<std::string> logs;
    std::string cookie;
    float scroll = 0;
    int alerts = 0;

    HttpResponse fetchBlocking(const HttpRequest& req) override {
        HttpResponse r;
        r.finalUrl = req.url;
        auto it = scripts.find(req.url);
        if (it == scripts.end()) { r.status = 404; return r; }
        r.status = 200;
        r.headers.emplace_back("content-type", "application/javascript");
        r.body = it->second;
        return r;
    }
    void fetchAsync(uint64_t id, const HttpRequest& req) override { pending.emplace_back(id, req); }
    void requestRun(int64_t d) override { runs.push_back(d); }
    std::string getDocumentCookie() override { return cookie; }
    void setDocumentCookie(const std::string& v) override {
        std::string nv = v.substr(0, v.find(';'));
        cookie = cookie.empty() ? nv : cookie + "; " + nv;
    }
    void navigate(const std::string& u, bool replace) override { navigations.emplace_back(u, replace); }
    void openWindow(const std::string&, bool) override {}
    float viewportWidth() override { return 1280; }
    float viewportHeight() override { return 800; }
    float scrollY() override { return scroll; }
    void scrollTo(float y) override { scroll = y; }
    bool elementRect(Node* el, float& x, float& y, float& w, float& h) override {
        x = 10; y = 100; w = 200; h = 50;
        return true;
    }
    void console(int level, const std::string& m) override {
        logs.push_back(m);
        if (level >= 2 && getenv("JS_TEST_VERBOSE")) std::printf("  [console %d] %s\n", level, m.c_str());
    }
    void alert(const std::string&) override { alerts++; }
    bool hasLog(const std::string& s) const {
        for (auto& l : logs) if (l.find(s) != std::string::npos) return true;
        return false;
    }
};

struct Page {
    std::unique_ptr<Document> doc;
    FakeHost host;
    std::unique_ptr<ScriptEngine> js;
    Page(const std::string& html, JsOptions opt = JsOptions(), const std::string& url = "https://example.pl/strona/index.html") {
        doc = parseHtml(html, url);
        js = ScriptEngine::create(*doc, host, opt);
    }
    ~Page() { js.reset(); }
    void run() { js->runScripts(); }
    // wykonuje skrypt ad-hoc (jako element wstawiony przez JS) i zwraca wynik przez textContent elementu #out
    std::string text(const char* id) {
        Node* n = doc->getElementById(id);
        return n ? n->textContent() : std::string("<brak #") + id + ">";
    }
    std::string attr(const char* id, const char* a) {
        Node* n = doc->getElementById(id);
        return n ? n->attrOr(a, "<brak>") : std::string("<brak #") + id + ">";
    }
    void pump(int ms = 0) {
        auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        do {
            int64_t d = js->runPending();
            if (d < 0 && std::chrono::steady_clock::now() >= end) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(d > 0 && d < 5 ? d : 2));
        } while (std::chrono::steady_clock::now() < end);
        js->runPending();
    }
};

static std::string serialize(const Node* n) {
    std::string s;
    if (n->type == NodeType::Text) return n->text;
    if (n->type == NodeType::Element) {
        s += "<" + n->tag;
        for (auto& a : n->attrs) s += " " + a.first + "=\"" + a.second + "\"";
        s += ">";
    }
    for (auto& c : n->children) s += serialize(c.get());
    if (n->type == NodeType::Element) s += "</" + n->tag + ">";
    return s;
}

// ---------------------------------------------------------------- testy

static void testBasics() {
    Page p(R"(<html><head><title>T</title></head><body>
<div id="a">stary</div><ul id="list"></ul><p id="out"></p>
<script>
document.getElementById('a').textContent = 'nowy';
var ul = document.getElementById('list');
for (var i = 0; i < 3; i++) { var li = document.createElement('li'); li.className = 'it i' + i; li.textContent = 'el ' + i; ul.appendChild(li); }
document.getElementById('out').textContent = [typeof window, window === self, document.title, navigator.language,
  navigator.platform, navigator.doNotTrack, typeof navigator.serviceWorker, 'serviceWorker' in navigator, document.readyState].join('|');
</script>
<script src="/ext.js"></script>
</body></html>)");
    p.host.scripts["https://example.pl/ext.js"] = "document.getElementById('a').setAttribute('data-x', 'z' + document.currentScript.src);";
    CHECK(p.js != nullptr);
    if (!p.js) return;
    p.run();
    CHECK_EQ(p.text("a"), "nowy");
    CHECK_EQ(p.text("list"), "el 0el 1el 2");
    CHECK_EQ(p.text("out"), "object|true|T|pl-PL|Win32|1|undefined|false|loading");
    CHECK_EQ(p.attr("a", "data-x"), "zhttps://example.pl/ext.js");
    CHECK(p.js->takeDirty());
    CHECK(!p.js->takeDirty());
}

static void testInnerHtmlClassStyle() {
    Page p(R"(<body><div id="box"></div><p id="out"></p><script>
var b = document.getElementById('box');
b.innerHTML = '<span class="x">a &amp; b</span><img src="i.png" alt="&quot;q&quot;"><br>tekst <b>gruby</b>';
var r1 = b.innerHTML;
b.classList.add('k1', 'k2'); b.classList.remove('k1'); b.classList.toggle('k3');
var tog = b.classList.toggle('k3');
b.style.backgroundColor = 'red'; b.style.setProperty('margin-top', '5px'); b.style.width = '10px';
b.style.width = '';
b.dataset.fooBar = 'baz';
var out = [r1, b.className, b.getAttribute('style'), b.style.backgroundColor, b.style.cssText, b.getAttribute('data-foo-bar'),
  b.dataset.fooBar, tog, b.children.length, b.childNodes.length, b.firstElementChild.tagName, b.querySelector('img').src,
  b.querySelector('img').alt, b.outerHTML.slice(0, 40)];
document.getElementById('out').textContent = out.join('|');
</script></body>)");
    p.run();
    CHECK_EQ(p.text("out"),
             "<span class=\"x\">a &amp; b</span><img src=\"i.png\" alt=\"&quot;q&quot;\"><br>tekst <b>gruby</b>|k2|"
             "background-color: red; margin-top: 5px;|red|background-color: red; margin-top: 5px;|baz|baz|false|4|5|SPAN|"
             "https://example.pl/strona/i.png|\"q\"|<div id=\"box\" class=\"k2\" style=\"backgrou");
}

static void testSelectors() {
    Page p(R"(<body><div id="root" class="a b">
  <ul class="menu"><li class="x first">1</li><li data-k="v-1">2</li><li class="x"><a href="/p?q=1" title="hello world">3</a></li><li>4</li></ul>
  <p class="x">para</p><span>s</span><input type="checkbox" checked id="cb"><input disabled id="dis">
</div><p id="out"></p><script>
function q(s) { try { return Array.from(document.querySelectorAll(s)).map(function (e) { return e.tagName.toLowerCase() + (e.className ? '.' + e.className.replace(/ /g, '.') : ''); }).join(','); } catch (e) { return 'ERR:' + e.name; } }
var r = [
  q('ul > li.x'), q('#root li:first-child'), q('li:last-child'), q('li:nth-child(2n)'), q('li:nth-child(odd)'),
  q('[data-k^=v]'), q('[data-k|=v]'), q('a[title~=world]'), q('a[href*="q=1"]'), q('a[href$="1"]'),
  q('ul + p'), q('ul ~ span'), q('li:not(.x)'), q('input:checked'), q('input:disabled'), q('div.a.b > p.x, span'),
  q('li:nth-child(-n+2)'), q('p::before'), q(':is(span, p.x)'), q('ul:has(> li.first)'),
  document.querySelector('li.x').matches('ul li'), document.querySelector('a').closest('ul').className,
  document.getElementsByTagName('li').length, document.getElementsByClassName('x').length
];
document.getElementById('out').textContent = r.join(' | ');
</script></body>)");
    p.run();
    CHECK_EQ(p.text("out"),
             "li.x.first,li.x | li.x.first | li | li,li | li.x.first,li.x | li | li | a | a | a | p.x | span | li,li | "
             "input | input | p.x,span | li.x.first,li | ERR:SyntaxError | p.x,span | ul.menu | true | menu | 4 | 3");
}

// Zdarzenia: fazy capture/target/bubble, once, stopPropagation, CustomEvent, preventDefault.
static void testEventOrder() {
    Page p(R"(<body><div id="outer"><a id="link" href="/inny">link</a></div><p id="out"></p><script>
var log = [];
var outer = document.getElementById('outer'), link = document.getElementById('link');
outer.addEventListener('click', function (e) { log.push('oc' + e.eventPhase); }, true);
outer.addEventListener('click', function (e) { log.push('ob' + e.eventPhase); });
link.addEventListener('click', function (e) { log.push('l' + e.eventPhase + (e.isTrusted ? 'T' : 'F') + e.clientX); e.preventDefault(); });
link.addEventListener('click', function () { log.push('once'); }, { once: true });
document.addEventListener('click', function () { log.push('d'); });
window.addEventListener('click', function () { log.push('w'); });
link.addEventListener('mousedown', function () { log.push('md'); });
link.addEventListener('focus', function () { log.push('f'); });
document.addEventListener('custom', function (e) { log.push('c' + e.detail); });
outer.dispatchEvent(new CustomEvent('custom', { detail: 42, bubbles: true }));
outer.addEventListener('stop', function (e) { e.stopPropagation(); log.push('s'); });
document.addEventListener('stop', function () { log.push('NIE'); });
outer.dispatchEvent(new Event('stop', { bubbles: true }));
document.addEventListener('keydown', function (e) { log.push('k' + e.key + e.keyCode); document.getElementById('out').textContent = log.join(','); });
</script></body>)");
    p.run();
    Node* link = p.doc->getElementById("link");
    CHECK(p.js->dispatchClick(link->children[0].get(), 15, 20));
    CHECK(p.js->dispatchClick(link, 7, 2));
    CHECK(!p.js->dispatchClick(p.doc->getElementById("out"), 0, 0));
    p.js->dispatchKey(p.doc->body(), "keydown", "Enter");
    CHECK_EQ(p.text("out"), "c42,s,md,f,oc1,l3T15,once,ob3,d,w,md,oc1,l2T7,ob3,d,w,d,w,kEnter13");
}

static void testInlineHandlersAndLinks() {
    Page p(R"(<body onload="document.getElementById('o2').textContent='bodyload'">
<button id="btn" onclick="document.getElementById('o1').textContent = 'klik:' + event.type + ':' + this.id; return false">b</button>
<a id="js" href="javascript:document.getElementById('o3').textContent='jsurl'">j</a>
<a id="norm" href="/dalej">n</a><p id="o1"></p><p id="o2"></p><p id="o3"></p></body>)");
    p.run();
    CHECK_EQ(p.text("o2"), "bodyload");
    CHECK(p.js->dispatchClick(p.doc->getElementById("btn"), 0, 0));
    CHECK_EQ(p.text("o1"), "klik:click:btn");
    CHECK(p.js->dispatchClick(p.doc->getElementById("js"), 0, 0));
    CHECK_EQ(p.text("o3"), "jsurl");
    CHECK(!p.js->dispatchClick(p.doc->getElementById("norm"), 0, 0));   // host nawiguje sam
    CHECK(p.host.navigations.empty());
}

static void testTimersPromises() {
    Page p(R"(<body><p id="out"></p><script>
var log = [];
setTimeout(function () { log.push('t20'); }, 20);
setTimeout(function (a, b) { log.push('t0' + a + b); }, 0, 'x', 'y');
var c = setTimeout(function () { log.push('CLEARED'); }, 5); clearTimeout(c);
var n = 0; var iv = setInterval(function () { log.push('iv' + (++n)); if (n === 3) clearInterval(iv); }, 5);
Promise.resolve().then(function () { log.push('micro1'); }).then(function () { log.push('micro2'); });
queueMicrotask(function () { log.push('qm'); });
log.push('sync');
requestAnimationFrame(function (ts) { log.push('raf' + (typeof ts)); });
setTimeout(function () { document.getElementById('out').textContent = log.join(','); }, 60);
(async function () { await null; log.push('async'); })();
</script></body>)");
    p.run();
    CHECK(!p.host.runs.empty());
    p.pump(150);
    std::string out = p.text("out");
    // kolejność: sync, mikrozadania, potem timery wg czasu
    CHECK(out.find("sync,micro1,qm,async,micro2") == 0 || out.find("sync,micro1,qm,micro2,async") == 0);
    CHECK(out.find("CLEARED") == std::string::npos);
    CHECK(out.find("iv3") != std::string::npos && out.find("iv4") == std::string::npos);
    CHECK(out.find("t0xy") < out.find("t20"));
    CHECK(out.find("rafnumber") != std::string::npos);
    CHECK(p.js->runPending() == -1);
}

static void testFetchXhr() {
    Page p(R"(<body><ul id="list"></ul><p id="x"></p><p id="err"></p><script>
fetch('/api/items?x=1', { headers: { 'X-Test': '1', 'Cookie': 'zle' } }).then(function (r) {
  document.getElementById('x').setAttribute('data-status', r.status + ' ' + r.ok + ' ' + r.headers.get('content-type'));
  return r.json();
}).then(function (items) {
  var ul = document.getElementById('list');
  items.forEach(function (it) { var li = document.createElement('li'); li.textContent = it.name; ul.appendChild(li); });
});
var xhr = new XMLHttpRequest();
xhr.open('POST', 'https://example.pl/save', false);
xhr.setRequestHeader('Content-Type', 'application/json');
var states = [];
xhr.onreadystatechange = function () { states.push(xhr.readyState); };
xhr.onload = function () { document.getElementById('x').textContent = states.join('') + ':' + xhr.status + ':' + xhr.responseText + ':' + xhr.getResponseHeader('X-A'); };
xhr.send(JSON.stringify({ a: 1 }));
fetch('https://obcy.example.com/data').then(function () { document.getElementById('err').textContent = 'ZLE'; }, function (e) { document.getElementById('err').textContent = 'cors:' + e.name; });
var ac = new AbortController();
fetch('/wolne', { signal: ac.signal }).catch(function (e) { document.getElementById('err').setAttribute('data-abort', e.name); });
ac.abort();
</script></body>)");
    p.run();
    CHECK(p.host.pending.size() == 4);
    if (p.host.pending.size() != 4) return;
    const HttpRequest& r0 = p.host.pending[0].second;
    CHECK_EQ(r0.url, "https://example.pl/api/items?x=1");
    bool hasX = false, hasCookie = false;
    for (auto& h : r0.headers) { if (h.first == "x-test") hasX = true; if (h.first == "cookie") hasCookie = true; }
    CHECK(hasX && !hasCookie);
    const HttpRequest& r1 = p.host.pending[1].second;
    CHECK_EQ(r1.method, "POST");
    CHECK_EQ(r1.body, "{\"a\":1}");
    HttpResponse resp;
    resp.status = 200;
    resp.finalUrl = r0.url;
    resp.headers = {{"content-type", "application/json"}};
    resp.body = "[{\"name\":\"Kraków\"},{\"name\":\"Gdańsk\"}]";
    p.js->onFetchComplete(p.host.pending[0].first, resp);
    CHECK_EQ(p.text("list"), "KrakówGdańsk");
    CHECK_EQ(p.attr("x", "data-status"), "200 true application/json");
    HttpResponse r2;
    r2.status = 201;
    r2.finalUrl = r1.url;
    r2.headers = {{"x-a", "b"}};
    r2.body = "zapisano";
    p.js->onFetchComplete(p.host.pending[1].first, r2);
    CHECK_EQ(p.text("x"), "234:201:zapisano:b");   // onreadystatechange ustawione po open()
    HttpResponse r3;   // obce źródło bez CORS
    r3.status = 200;
    r3.finalUrl = "https://obcy.example.com/data";
    r3.body = "tajne";
    p.js->onFetchComplete(p.host.pending[2].first, r3);
    CHECK_EQ(p.text("err"), "cors:TypeError");
    CHECK_EQ(p.attr("err", "data-abort"), "AbortError");
    p.js->onFetchComplete(p.host.pending[3].first, r3);   // po abort — ignorowane
    bool origin = false;
    for (auto& h : p.host.pending[2].second.headers) if (h.first == "origin" && h.second == "https://example.pl") origin = true;
    CHECK(origin);
}

static void testStorageLocationMisc() {
    Page p(R"(<body><p id="out"></p><p id="o2"></p><script>
localStorage.setItem('a', 1); localStorage.b = 'x'; sessionStorage.setItem('s', 'y');
var u = new URL('../x/y.html?q=1&r=%C5%BC#frag', location.href);
var sp = new URLSearchParams('a=1&b=2&a=3'); sp.append('c', 'ł ó');
var parts = [localStorage.getItem('a'), localStorage.length, localStorage.b, Object.keys(localStorage).join(), sessionStorage.getItem('s'),
  u.href, u.pathname, u.searchParams.get('r'), u.hash, u.origin, sp.getAll('a').join(), sp.toString(), location.hostname, location.pathname,
  btoa('ab'), atob('YWI='), new TextDecoder().decode(new TextEncoder().encode('zażółć')), typeof crypto.randomUUID(),
  crypto.randomUUID().length, matchMedia('(min-width: 1000px)').matches, matchMedia('(max-width: 600px)').matches,
  matchMedia('(prefers-color-scheme: dark)').matches, innerWidth, typeof Notification, Notification.permission,
  typeof indexedDB, typeof Worker, document.cookie];
try { new WebSocket('wss://x'); parts.push('ws-ok'); } catch (e) { parts.push('ws-' + e.name); }
document.cookie = 'k=v; path=/';
parts.push(document.cookie);
navigator.permissions.query({ name: 'notifications' }).then(function (s) { document.getElementById('o2').textContent = s.state + ':' + navigator.sendBeacon('/t', 'x'); });
document.getElementById('out').textContent = parts.join('|');
history.pushState({ a: 1 }, '', '/nowy?z=1');
document.getElementById('o2').setAttribute('data-loc', location.href + ' ' + history.length + ' ' + history.state.a);
location.hash = '#sekcja';
document.getElementById('o2').setAttribute('data-hash', location.href);
location.href = '/zupelnie/inna';
</script></body>)");
    p.run();
    CHECK_EQ(p.text("out"),
             "1|2|x|a,b|y|https://example.pl/x/y.html?q=1&r=%C5%BC#frag|/x/y.html|ż|#frag|https://example.pl|1,3|a=1&b=2&a=3&c=%C5%82+%C3%B3|"
             "example.pl|/strona/index.html|YWI=|ab|zażółć|string|36|true|false|false|1280|function|denied|undefined|undefined||"
             "ws-NotSupportedError|k=v");
    CHECK_EQ(p.text("o2"), "denied:true");
    CHECK_EQ(p.attr("o2", "data-loc"), "https://example.pl/nowy?z=1 2 1");
    CHECK_EQ(p.attr("o2", "data-hash"), "https://example.pl/nowy?z=1#sekcja");
    CHECK(p.host.navigations.size() == 1);
    if (!p.host.navigations.empty()) CHECK_EQ(p.host.navigations[0].first, "https://example.pl/zupelnie/inna");
}

static void testMutationObserverAndLoadOrder() {
    Page p(R"(<head><script>
var order = [];
document.addEventListener('readystatechange', function () { order.push('rs:' + document.readyState); });
document.addEventListener('DOMContentLoaded', function () { order.push('dcl'); });
window.addEventListener('DOMContentLoaded', function () { order.push('wdcl'); });
window.addEventListener('load', function () { order.push('load'); document.getElementById('order').textContent = order.join(','); });
window.onload = function () { order.push('onload'); };
</script><script defer src="/defer.js"></script></head><body><div id="t"></div><p id="order"></p><p id="mo"></p><script>
order.push('body');
var recs = [];
var mo = new MutationObserver(function (list) {
  list.forEach(function (r) { recs.push(r.type + ':' + (r.attributeName || '') + ':' + (r.oldValue || '') + ':' + r.addedNodes.length + ':' + r.removedNodes.length); });
  document.getElementById('mo').textContent = recs.join(',');
});
var t = document.getElementById('t');
t.setAttribute('title', 'a');
mo.observe(t, { childList: true, attributes: true, attributeOldValue: true, subtree: true, characterData: true });
t.setAttribute('title', 'b');
var s = document.createElement('span'); t.appendChild(s); s.textContent = 'x'; t.removeChild(s);
</script></body>)");
    p.host.scripts["https://example.pl/defer.js"] = "order.push('defer:' + document.readyState);";
    p.run();
    CHECK_EQ(p.text("order"), "body,defer:loading,rs:interactive,dcl,wdcl,rs:complete,onload,load");
    CHECK_EQ(p.text("mo"), "attributes:title:a:0:0,childList:::1:0,childList:::1:0,childList:::0:1");
}

static void testInterruptAndMemory() {
    JsOptions opt;
    opt.maxScriptMs = 200;
    Page p(R"(<body><p id="a"></p><p id="b"></p><script>
document.getElementById('a').textContent = 'przed';
for (;;) {}
</script><script>document.getElementById('b').textContent = 'po';</script></body>)", opt);
    auto t0 = std::chrono::steady_clock::now();
    p.run();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    CHECK(ms < 1500);
    CHECK_EQ(p.text("a"), "przed");
    CHECK_EQ(p.text("b"), "po");
    CHECK(p.host.hasLog("przerwany"));

    // zapętlony timer też przerwany, silnik dalej działa
    Page p2(R"(<body><p id="a"></p><script>
setTimeout(function () { while (true) {} }, 0);
setTimeout(function () { document.getElementById('a').textContent = 'dziala'; }, 10);
</script></body>)", opt);
    p2.run();
    p2.pump(400);
    CHECK_EQ(p2.text("a"), "dziala");

    JsOptions mopt;
    mopt.memoryLimitBytes = 8u * 1024 * 1024;
    Page p3(R"(<body><p id="a"></p><script>
(function () { var big = []; for (;;) big.push(new Array(100000).fill(1.5)); })();
</script><script>(function () { var a = []; for (;;) a.push('x'.repeat(1000) + a.length); })();</script>
<script>document.getElementById('a').setAttribute('data-ok', 'tak');</script></body>)", mopt);
    p3.run();
    CHECK(p3.host.hasLog("limit pamięci"));
    p3.js->collectDetached();
    CHECK_EQ(p3.attr("a", "data-ok"), "tak");
}

static void testDetachedReinsert() {
    Page p(R"(<body><div id="c"></div><p id="out"></p><script>
var c = document.getElementById('c');
for (var i = 0; i < 50; i++) { var d = document.createElement('div'); d.innerHTML = '<b>x</b>'; d._data = { i: i }; c.appendChild(d); }
var keep = c.firstChild; c.removeChild(keep);
var held = document.createElement('div'); var child = document.createElement('span'); child.marker = 'm'; held.appendChild(child); child = null;
var gone = document.createElement('p'); gone.appendChild(document.createElement('q')); gone = null;
c.innerHTML = '';
document.addEventListener('keydown', function () {
  c.appendChild(keep); c.appendChild(held);
  document.getElementById('out').textContent = keep._data.i + ':' + keep.innerHTML + ':' + held.firstChild.marker + ':' + c.children.length;
  var s = document.createElement('script'); s.textContent = 'document.getElementById("out").setAttribute("data-s", "inline-ok")';
  document.body.appendChild(s);
  var e = document.createElement('script'); e.src = '/dyn.js'; e.onload = function () { document.getElementById('out').setAttribute('data-l', 'loaded'); };
  document.head.appendChild(e);
});
</script></body>)");
    p.host.scripts["https://example.pl/dyn.js"] = "document.getElementById('out').setAttribute('data-d', 'dyn');";
    p.run();
    size_t m1 = p.js->memoryUsage();
    p.js->collectDetached();
    p.js->collectDetached();
    size_t m2 = p.js->memoryUsage();
    CHECK(m2 < m1);
    p.js->dispatchKey(nullptr, "keydown", "x");
    CHECK_EQ(p.text("out"), "0:<b>x</b>:m:2");
    CHECK_EQ(p.attr("out", "data-s"), "inline-ok");
    p.pump(0);
    CHECK_EQ(p.attr("out", "data-d"), "dyn");
    CHECK_EQ(p.attr("out", "data-l"), "loaded");
    p.js->collectDetached();
}

static void testFormsAndMisc() {
    Page p(R"(<body><form id="f" action="/szukaj" method="get"><input name="q" value="a"><input type="checkbox" name="c" id="c">
<select name="s" id="s"><option value="1">jeden</option><option value="2" selected>dwa</option></select><textarea name="t">tt</textarea>
<input type="radio" name="r" value="x" id="rx" checked><input type="radio" name="r" value="y" id="ry"></form><p id="out"></p><script>
var f = document.getElementById('f');
f.q.value = 'zmiana'; document.getElementById('c').checked = true; document.getElementById('s').value = '1';
document.getElementById('ry').checked = true;
var fd = new FormData(f);
var parts = [f.elements.length, f.q.value, document.getElementById('s').selectedIndex, document.getElementById('rx').checked,
  Array.from(fd.entries()).map(function (e) { return e[0] + '=' + e[1]; }).join('&'), f.action, f.method,
  document.querySelectorAll('input:checked').length, new DOMParser().parseFromString('<p class="z">hi</p>', 'text/html').querySelector('.z').textContent,
  document.getElementById('out').getBoundingClientRect().top, document.getElementById('out').offsetWidth,
  getComputedStyle(document.getElementById('out')).display + '', structuredClone({ a: [1] }).a[0],
  document.createDocumentFragment().nodeType, Node.ELEMENT_NODE, document instanceof Document, f instanceof HTMLFormElement,
  document.body instanceof HTMLElement, document.createTextNode('x') instanceof Text];
document.getElementById('out').textContent = parts.join('|');
f.addEventListener('submit', function (e) { e.preventDefault(); document.getElementById('out').setAttribute('data-sub', 'zatrzymany'); });
</script></body>)");
    p.run();
    CHECK_EQ(p.text("out"), "6|zmiana|0|false|q=zmiana&c=on&s=1&t=tt&r=y|https://example.pl/szukaj|get|2|hi|100|200||1|11|1|true|true|true|true");
    CHECK(p.js->dispatchSubmit(p.doc->getElementById("f")));
    CHECK_EQ(p.attr("out", "data-sub"), "zatrzymany");
    // wartości widzi też buildFormSubmission (stan FormState)
    FormSubmission sub = buildFormSubmission(p.doc->getElementById("f"), nullptr, p.doc->baseUrl);
    CHECK_EQ(sub.url, "https://example.pl/szukaj?q=zmiana&c=on&s=1&t=tt&r=y");
}

static void testModulesAndWrite() {
    Page p(R"(<body><p id="out"></p><script type="module">
import { hello } from './lib.js';
document.getElementById('out').textContent = hello('mod');
</script><script>document.write('<i id="w">napisane</i>');</script><span id="after"></span></body>)");
    p.host.scripts["https://example.pl/strona/lib.js"] = "import { x } from '/deep/x.js'; export function hello(n) { return 'hej ' + n + x; }";
    p.host.scripts["https://example.pl/deep/x.js"] = "export const x = '!';";
    p.run();
    CHECK_EQ(p.text("out"), "hej mod!");
    CHECK_EQ(p.text("w"), "napisane");
    Node* w = p.doc->getElementById("w");
    CHECK(w && w->parent == p.doc->body());
}

static void testDomMisc() {
    Page p(R"(<body><div id="a"><p>1</p><p>2</p></div><table><tbody id="tb"></tbody></table><a id="l" href="x.html?a=1#h">l</a>
<input type="checkbox" id="cb"><p id="out"></p><p id="o2"></p><script>
var a = document.getElementById('a'), r = [];
function rec(n) { return rec(n + 1) + 1; }
try { rec(0); r.push('noerr'); } catch (e) { r.push(e instanceof RangeError ? 'stack' : 'other:' + e); }
var deep = document.createElement('div'), cur = deep, err = '';
try { for (var i = 0; i < 5000; i++) { var d = document.createElement('div'); cur.appendChild(d); cur = d; } } catch (e) { err = e.name; }
r.push(err);
var c = a.cloneNode(true); c.id = 'kopia'; a.after(c);
a.insertAdjacentHTML('beforeend', '<p>3</p>'); a.insertAdjacentHTML('afterbegin', '<p>0</p>');
document.getElementById('tb').innerHTML = '<tr><td>k1</td><td>k2</td></tr>';
r.push(a.textContent, document.getElementById('kopia').children.length, document.querySelectorAll('#tb td').length);
a.lastChild.outerHTML = '<span>S</span>';
r.push(a.innerHTML);
var t = document.createElement('template'); t.innerHTML = '<b>x</b><i>y</i>';
var frag = t.content.cloneNode(true); a.appendChild(frag); r.push(a.lastChild.tagName, t.content.childNodes.length);
var w = document.createTreeWalker(a, NodeFilter.SHOW_ELEMENT), names = [];
while (w.nextNode()) names.push(w.currentNode.tagName);
r.push(names.join(''));
var l = document.getElementById('l');
r.push(l.href, l.pathname, l.search, l.hash, l.host);
var cb = document.getElementById('cb'); var changes = 0; cb.addEventListener('change', function () { changes++; });
cb.click(); r.push(cb.checked, changes);
r.push(document.contains(a), a.compareDocumentPosition(c) & 4, c.compareDocumentPosition(a) & 2);
a.remove(); r.push(document.getElementById('a'), a.isConnected, a.parentNode);
var txt = document.createTextNode('abc'); r.push(txt.length, txt.nodeName, txt.splitText(1).data, txt.data);
r.push(JSON.stringify(document.body.getBoundingClientRect()), document.documentElement.clientWidth);
document.getElementById('out').textContent = r.join('|');
l.click();
</script></body>)");
    p.run();
    CHECK_EQ(p.text("out"),
             "stack|HierarchyRequestError|0123|2|2|<p>0</p><p>1</p><p>2</p><span>S</span>|I|2|PPPSPANBI|"
             "https://example.pl/strona/x.html?a=1#h|/strona/x.html|?a=1|#h|example.pl|true|1|true|4|2||false||3|#text|bc|a|"
             "{\"x\":10,\"y\":100,\"width\":200,\"height\":50,\"top\":100,\"left\":10,\"right\":210,\"bottom\":150}|1280");
    CHECK(p.host.navigations.size() == 1);
    if (!p.host.navigations.empty()) CHECK_EQ(p.host.navigations[0].first, "https://example.pl/strona/x.html?a=1#h");
    p.js->collectDetached();
}

// Mini-framework: wirtualne drzewo, render z kluczami, aktualizacje w rAF/timerach.
static void testFrameworkSmoke() {
    Page p(R"(<body><div id="app"></div><p id="out"></p><script>
function h(tag, props) { return { tag: tag, props: props || {}, kids: Array.prototype.slice.call(arguments, 2) }; }
function create(v) {
  if (typeof v === 'string') return document.createTextNode(v);
  var el = document.createElement(v.tag);
  for (var k in v.props) { if (k === 'key') el.__key = v.props[k]; else if (k.slice(0, 2) === 'on') el.addEventListener(k.slice(2), v.props[k]); else el.setAttribute(k, v.props[k]); }
  v.kids.forEach(function (c) { el.appendChild(create(c)); });
  return el;
}
function patchList(parent, items) {
  var byKey = {}; Array.prototype.forEach.call(parent.children, function (c) { byKey[c.__key] = c; });
  var ref = parent.firstChild;
  items.forEach(function (it) {
    var el = byKey[it.id];
    if (!el) { el = create(h('li', { key: it.id, 'class': 'item' }, it.text)); el.created = (window.created = (window.created || 0) + 1); }
    else { delete byKey[it.id]; if (el.textContent !== it.text) el.firstChild.nodeValue = it.text; }
    if (el !== ref) parent.insertBefore(el, ref); else ref = ref.nextSibling;
  });
  for (var k in byKey) parent.removeChild(byKey[k]);
}
var state = { items: [] };
for (var i = 0; i < 300; i++) state.items.push({ id: i, text: 'pozycja ' + i });
var ul = document.createElement('ul'); document.getElementById('app').appendChild(ul);
function render() { patchList(ul, state.items); }
render();
var frames = 0;
function tick() {
  frames++;
  state.items.reverse(); state.items.splice(0, 10); state.items.push({ id: 1000 + frames, text: 'nowa ' + frames });
  state.items[5] = { id: state.items[5].id, text: 'zmieniona ' + frames };
  render();
  if (frames < 5) requestAnimationFrame(tick);
  else setTimeout(function () {
    var lis = ul.querySelectorAll('li.item');
    document.getElementById('out').textContent = [lis.length, window.created, lis[0].textContent, lis[5].textContent, ul.children.length].join('|');
  }, 0);
}
requestAnimationFrame(tick);
</script></body>)");
    p.run();
    p.pump(300);
    // 300 - 5*10 + 5 = 255 elementów, 300 + 5 utworzonych
    std::string out = p.text("out");
    CHECK(out.find("255|305|") == 0);
    CHECK(out.find("zmieniona 5") != std::string::npos);
    std::printf("  framework: %s\n", out.c_str());
    size_t mem = p.js->memoryUsage();
    p.js->collectDetached();
    size_t mem2 = p.js->memoryUsage();
    std::printf("  RAM JS po teście frameworka: %.1f KB (po collectDetached: %.1f KB)\n", mem / 1024.0, mem2 / 1024.0);
}

static void testEmptyContextMemory() {
    Page p("<body></body>");
    p.run();
    p.js->collectDetached();
    std::printf("  RAM pustego kontekstu: %.1f KB\n", p.js->memoryUsage() / 1024.0);
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 5; i++) {
        Page q("<body></body>");
        q.run();
    }
    auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  czas utworzenia kontekstu + runScripts: %.1f ms\n", ms / 5);
}

static void testSecurity() {
    Page p(R"(<body><p id="out"></p><script>
var r = [typeof require, typeof process, typeof std, typeof os, typeof __gm, typeof G, typeof scriptArgs,
  typeof navigator.getBattery, typeof navigator.clipboard, typeof Worker, typeof SharedWorker, typeof navigator.serviceWorker];
navigator.geolocation.getCurrentPosition(function () { r.push('ZLE'); }, function (e) { r.push('geo' + e.code); document.getElementById('out').textContent = r.join(','); });
try { new Notification('x'); } catch (e) { r.push('nt'); }
location.href = 'gm://settings';
location.href = 'file:///C:/Windows/win.ini';
var x = document.createElement('script'); x.src = 'file:///etc/passwd'; document.body.appendChild(x);
fetch('file:///etc/passwd').catch(function () { r.push('ff'); });
</script></body>)");
    p.run();
    p.pump(20);
    CHECK_EQ(p.text("out"), "undefined,undefined,undefined,undefined,undefined,undefined,undefined,undefined,undefined,undefined,undefined,undefined,nt,ff,geo1");
    CHECK(p.host.navigations.empty());
}

int main() {
    testBasics();
    testInnerHtmlClassStyle();
    testSelectors();
    testEventOrder();
    testInlineHandlersAndLinks();
    testTimersPromises();
    testFetchXhr();
    testStorageLocationMisc();
    testMutationObserverAndLoadOrder();
    testInterruptAndMemory();
    testDetachedReinsert();
    testFormsAndMisc();
    testModulesAndWrite();
    testDomMisc();
    testFrameworkSmoke();
    testEmptyContextMemory();
    testSecurity();
    std::printf("js_test: %d OK, %d FAIL\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
