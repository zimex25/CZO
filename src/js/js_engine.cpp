// CZO Engine — JS: silnik (runtime QuickJS-ng na dokument), funkcje natywne Web API, timery, fetch, skrypty.
// Bezpieczeństwo: brak quickjs-libc (żadnego dostępu do plików/procesów), limit pamięci i czasu, brak sieci poza
// hostem (AdFilter/ciasteczka po stronie hosta), CORS dla odpowiedzi z innych źródeł.
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#endif
#include <cstdio>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <random>

#include "gm/html.h"
#include "gm/style.h"
#include "net/net_util.h"
#include "js_internal.h"

namespace gm {
namespace jsi {

void installNodeNatives(JSContext* ctx, JSValueConst proto);
bool registerNodeClass(Engine* e);

static const auto kStart = std::chrono::steady_clock::now();

int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - kStart).count();
}
double nowHiRes() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - kStart).count();
}

Engine* engineOf(JSContext* ctx) { return (Engine*)JS_GetContextOpaque(ctx); }

static const size_t kMaxDepth = 1024;   // ochrona stosu C++ (rekurencja po drzewie)

/// charset z Content-Type (własna wersja — moduł JS nie zależy od src/net).
static std::string charsetOf(const HttpResponse& r) {
    std::string ct = toLower(r.header("content-type"));
    size_t p = ct.find("charset=");
    if (p == std::string::npos) return std::string();
    std::string v = ct.substr(p + 8);
    size_t e = v.find_first_of("; ");
    if (e != std::string::npos) v = v.substr(0, e);
    if (!v.empty() && (v[0] == '"' || v[0] == '\'')) v = v.substr(1);
    if (!v.empty() && (v.back() == '"' || v.back() == '\'')) v.pop_back();
    return v;
}   // ochrona stosu C++ (rekurencja po drzewie)

// ================================================================ cykl życia

Engine::Engine(Document& d, JsHost& h, const JsOptions& o) : doc(d), host(h), opt(o) {
    for (auto& v : hooks) v = JS_UNDEFINED;
}

static int interruptHandler(JSContext*, void* opaque) {
    Engine* e = (Engine*)opaque;
    return e->timedOut() ? 1 : 0;
}

// Nieobsłużone odrzucenia zgłaszamy dopiero po opróżnieniu kolejki mikrozadań (jak przeglądarki).
static void rejectionTracker(JSContext* ctx, JSValueConst promise, JSValueConst reason, bool handled, void*) {
    Engine* e = engineOf(ctx);
    if (handled) {
        for (auto it = e->rejections.begin(); it != e->rejections.end(); ++it)
            if (JS_VALUE_GET_PTR(it->first) == JS_VALUE_GET_PTR(promise)) {
                JS_FreeValue(ctx, it->first);
                JS_FreeValue(ctx, it->second);
                e->rejections.erase(it);
                return;
            }
        return;
    }
    if (e->rejections.size() < 100)
        e->rejections.emplace_back(JS_DupValue(ctx, promise), JS_DupValue(ctx, reason));
}

void Engine::reportRejections() {
    std::vector<std::pair<JSValue, JSValue>> list;
    list.swap(rejections);
    for (auto& r : list) {
        std::string msg = "Uncaught (in promise) " + toStdString(ctx, r.second);
        if (JS_IsObject(r.second)) {
            JSValue st = JS_GetPropertyStr(ctx, r.second, "stack");
            if (JS_IsString(st)) msg += "\n" + toStdString(ctx, st);
            JS_FreeValue(ctx, st);
        }
        host.console(3, msg);
        JS_FreeValue(ctx, r.first);
        JS_FreeValue(ctx, r.second);
    }
}

void Engine::addImportMap(const std::string& json) {
    bool ok = false;
    Json j = Json::parse(json, &ok);
    if (!ok || j.type != Json::Object) return;
    auto addAll = [&](const Json& o) {
        if (o.type != Json::Object) return;
        for (auto& kv : o.obj) {
            if (kv.second.type != Json::String || kv.first.empty()) continue;
            std::string target = resolveUrl(baseUrl(), kv.second.str);
            if (target.empty()) continue;
            std::string key = kv.first;
            if (key[0] == '/' || key.rfind("./", 0) == 0 || key.rfind("../", 0) == 0) key = resolveUrl(baseUrl(), key);
            importMap.emplace_back(key, target);
        }
    };
    addAll(j["imports"]);
    const Json& scopes = j["scopes"];   // uproszczenie: zakresy traktujemy jak mapę globalną (po „imports”)
    if (scopes.type == Json::Object)
        for (auto& sc : scopes.obj) addAll(sc.second);
}

std::string Engine::mapSpecifier(const std::string& spec, const std::string& base) const {
    bool bare = !(spec.rfind("/", 0) == 0 || spec.rfind("./", 0) == 0 || spec.rfind("../", 0) == 0 ||
                  spec.find("://") != std::string::npos);
    std::string key = bare ? spec : resolveUrl(base, spec);
    const std::pair<std::string, std::string>* best = nullptr;
    for (auto& m : importMap) {
        if (m.first == key) return m.second;
        if (!m.first.empty() && m.first.back() == '/' && key.rfind(m.first, 0) == 0 &&
            (!best || m.first.size() > best->first.size()))
            best = &m;
    }
    if (best) return best->second + key.substr(best->first.size());
    return bare ? std::string() : key;
}

/// import.meta.url (webpack/Vite wyliczają z niego publicPath; bez niego np. GitHub nie startował)
static void setImportMetaUrl(JSContext* ctx, JSModuleDef* m, const char* url) {
    JSValue meta = JS_GetImportMeta(ctx, m);
    if (JS_IsObject(meta)) JS_SetPropertyStr(ctx, meta, "url", JS_NewString(ctx, url));
    JS_FreeValue(ctx, meta);
}

static char* moduleNormalize(JSContext* ctx, const char* base, const char* name, void*) {
    Engine* e = engineOf(ctx);
    std::string r = e ? e->mapSpecifier(name ? name : "", base ? base : e->baseUrl()) : std::string();
    if (r.empty()) r = resolveUrl(base ? base : "", name ? name : "");
    if (r.empty()) r = name ? name : "";
    char* out = (char*)js_malloc(ctx, r.size() + 1);
    if (!out) return nullptr;
    std::memcpy(out, r.c_str(), r.size() + 1);
    return out;
}

static JSModuleDef* moduleLoader(JSContext* ctx, const char* name, void*) {
    Engine* e = engineOf(ctx);
    Url u;
    if (!Url::parse(name, u) || !u.isHttp()) {
        JS_ThrowReferenceError(ctx, "could not load module '%s'", name);
        return nullptr;
    }
    HttpRequest req;
    req.url = name;
    req.type = ResourceType::Script;
    req.referrer = e->doc.url;
    HttpResponse resp = e->host.fetchBlocking(req);
    if (resp.status < 200 || resp.status >= 300) {
        JS_ThrowReferenceError(ctx, "could not load module '%s'", name);
        return nullptr;
    }
    std::string code = decodeToUtf8(resp.body, charsetOf(resp));
    JSValue fn = JS_Eval(ctx, code.c_str(), code.size(), name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(fn)) return nullptr;
    JSModuleDef* m = (JSModuleDef*)JS_VALUE_GET_PTR(fn);
    setImportMetaUrl(ctx, m, name);
    JS_FreeValue(ctx, fn);
    return m;
}

// Preludium kompilowane raz na proces do kodu bajtowego BEZ źródła (oszczędza ~0,5 MB na kartę i czas parsowania).
static std::mutex g_preludeMu;
static std::vector<uint8_t> g_preludeBc;

static JSValue loadPrelude(JSContext* ctx) {
    {
        std::lock_guard<std::mutex> lock(g_preludeMu);
        if (g_preludeBc.empty()) {
            JSValue f = JS_Eval(ctx, kPrelude, std::strlen(kPrelude), "czo:prelude",
                                JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY | JS_EVAL_FLAG_STRICT);
            if (JS_IsException(f)) return f;
            size_t len = 0;
            uint8_t* buf = JS_WriteObject(ctx, &len, f, JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_STRIP_SOURCE);
            JS_FreeValue(ctx, f);
            if (!buf) return JS_EXCEPTION;
            g_preludeBc.assign(buf, buf + len);
            js_free(ctx, buf);
        }
    }
    JSValue f = JS_ReadObject(ctx, g_preludeBc.data(), g_preludeBc.size(), JS_READ_OBJ_BYTECODE);
    if (JS_IsException(f)) return f;
    return JS_EvalFunction(ctx, f);   // zwalnia f, zwraca funkcję (function (G) {...})
}

bool Engine::init() {
    rt = JS_NewRuntime();
    if (!rt) return false;
    JS_SetRuntimeOpaque(rt, this);
    JS_SetMemoryLimit(rt, opt.memoryLimitBytes);
    // Limit stosu JS zawsze mniejszy niż prawdziwy stos wątku (z zapasem na kod natywny), inaczej głęboka
    // rekurencja w skrypcie strony zamiast wyjątku JS kończyłaby się awarią całej przeglądarki.
    size_t maxStack = 4u * 1024 * 1024;
#ifdef _WIN32
    ULONG_PTR lo = 0, hi = 0;
    GetCurrentThreadStackLimits(&lo, &hi);
    if (hi > lo) {
        size_t real = (size_t)(hi - lo);
        size_t safe = real > 1024 * 1024 ? real - 768 * 1024 : real / 2;
        if (safe < maxStack) maxStack = safe;
    }
#endif
    JS_SetMaxStackSize(rt, maxStack);
    JS_SetGCThreshold(rt, 2 * 1024 * 1024);
    JS_SetInterruptHandler(rt, interruptHandler, this);
    JS_SetHostPromiseRejectionTracker(rt, rejectionTracker, nullptr);
    JS_SetModuleLoaderFunc(rt, moduleNormalize, moduleLoader, nullptr);
    if (!registerNodeClass(this)) return false;
    ctx = JS_NewContext(rt);
    if (!ctx) return false;
    JS_SetContextOpaque(ctx, this);
    JS_AddIntrinsicDOMException(ctx);

    JSValue G = JS_NewObject(ctx);
    installNatives(G);
    beginTask();
    JSValue fn = loadPrelude(ctx);
    bool ok = false;
    if (JS_IsException(fn)) {
        reportException();
    } else {
        JSValue res = JS_Call(ctx, fn, JS_UNDEFINED, 1, &G);
        if (JS_IsException(res)) {
            reportException();
        } else {
            static const char* names[H_COUNT] = {"fire", "mut", "ready", "click"};
            ok = true;
            for (int i = 0; i < H_COUNT; i++) {
                hooks[i] = JS_GetPropertyStr(ctx, res, names[i]);
                if (!JS_IsFunction(ctx, hooks[i])) ok = false;
            }
        }
        JS_FreeValue(ctx, res);
    }
    JS_FreeValue(ctx, fn);
    JS_FreeValue(ctx, G);
    endTask();
    return ok;
}

Engine::~Engine() {
    destroying_ = true;
    if (ctx) {
        for (auto& t : timers) {
            JS_FreeValue(ctx, t.second.fn);
            for (auto& a : t.second.args) JS_FreeValue(ctx, a);
        }
        timers.clear();
        for (auto& r : rafs) JS_FreeValue(ctx, r.fn);
        rafs.clear();
        for (auto& f : fetches) JS_FreeValue(ctx, f.second.cb);
        fetches.clear();
        for (auto& t : tasks) JS_FreeValue(ctx, t.hold);
        tasks.clear();
        for (auto& r : rejections) { JS_FreeValue(ctx, r.first); JS_FreeValue(ctx, r.second); }
        rejections.clear();
        for (auto& h : hooks) { JS_FreeValue(ctx, h); h = JS_UNDEFINED; }
        for (auto& p : protos) JS_FreeValue(ctx, p.second);
        protos.clear();
        std::vector<JSValue> held;
        for (Wrap* w : wraps_)
            if (w->strong) { w->strong = false; held.push_back(w->self); }
        for (auto& v : held) JS_FreeValue(ctx, v);
        JS_FreeContext(ctx);
        ctx = nullptr;
    }
    if (rt) {
        JS_RunGC(rt);
        JS_FreeRuntime(rt);
        rt = nullptr;
    }
    for (Wrap* w : wraps_) {
        if (w->node && w->node->scriptData == w) w->node->scriptData = nullptr;
        delete w;
    }
    wraps_.clear();
    graveyard_.clear();
    extraDocs.clear();
}

// ================================================================ wykonywanie

bool Engine::timedOut() const { return depth_ > 0 && nowMs() > deadline_; }

void Engine::beginTask() {
    if (depth_++ == 0) {
        deadline_ = nowMs() + opt.maxScriptMs;
        JS_UpdateStackTop(rt);
    }
}

void Engine::endTask() {
    if (depth_ == 1) drainMicrotasks();
    depth_--;
}

void Engine::drainMicrotasks() {
    deadline_ = nowMs() + opt.maxScriptMs;
    int guard = 0;
    for (;;) {
        JSContext* c = nullptr;
        int r = JS_ExecutePendingJob(rt, &c);
        if (r == 0) break;
        if (r < 0) reportException();
        if ((++guard & 255) == 0 && nowMs() > deadline_) {
            host.console(2, "CZO: zbyt dużo mikrozadań — przerwano kolejkę");
            if (JS_IsJobPending(rt)) scheduleRun(0);
            break;
        }
    }
    if (!rejections.empty()) reportRejections();
}

void Engine::reportException() {
    JSValue ex = JS_GetException(ctx);
    std::string msg;
    msg = toStdString(ctx, ex);
    if (JS_IsUncatchableError(ex) && msg.find("out of memory") == std::string::npos) {
        msg = "CZO: skrypt przerwany (przekroczony limit czasu " + std::to_string(opt.maxScriptMs) + " ms)";
        if (JS_IsObject(ex)) {
            JSValue st = JS_GetPropertyStr(ctx, ex, "stack");
            if (JS_IsString(st)) msg += "\n" + toStdString(ctx, st).substr(0, 600);
            JS_FreeValue(ctx, st);
        }
    } else if (msg.empty() || msg == "null" || msg.find("out of memory") != std::string::npos) {
        msg = "CZO: skrypt przerwany — przekroczony limit pamięci JS (" + std::to_string(opt.memoryLimitBytes >> 20) + " MB)";
    } else {
        if (JS_IsObject(ex)) {
            JSValue st = JS_GetPropertyStr(ctx, ex, "stack");
            if (JS_IsString(st)) msg += "\n" + toStdString(ctx, st);
            JS_FreeValue(ctx, st);
        }
    }
    JS_FreeValue(ctx, ex);
    // po wyjątku "out of memory" dalsze alokacje mogą się nie udać — host.console nie dotyka JS
    host.console(3, msg);
}

JSValue Engine::callHook(int hook, int argc, JSValue* argv) {
    JSValue r = JS_UNDEFINED;
    if (JS_IsFunction(ctx, hooks[hook])) {
        beginTask();
        r = JS_Call(ctx, hooks[hook], JS_UNDEFINED, argc, argv);
        if (JS_IsException(r)) {
            reportException();
            r = JS_UNDEFINED;
        }
        endTask();
    }
    for (int i = 0; i < argc; i++) JS_FreeValue(ctx, argv[i]);
    return r;
}

void Engine::callFunction(JSValueConst fn, JSValueConst thisVal, int argc, JSValueConst* argv) {
    beginTask();
    JSValue r = JS_Call(ctx, fn, thisVal, argc, argv);
    if (JS_IsException(r)) reportException();
    JS_FreeValue(ctx, r);
    endTask();
}

bool Engine::evalScript(const std::string& code, const std::string& url, bool module) {
    beginTask();
    bool ok = true;
    JSValue r;
    if (module) {
        r = JS_Eval(ctx, code.c_str(), code.size(), url.c_str(), JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
        if (!JS_IsException(r)) {
            setImportMetaUrl(ctx, (JSModuleDef*)JS_VALUE_GET_PTR(r), url.c_str());
            r = JS_EvalFunction(ctx, r);
        }
    } else {
        r = JS_Eval(ctx, code.c_str(), code.size(), url.c_str(), JS_EVAL_TYPE_GLOBAL);
    }
    if (JS_IsException(r)) {
        reportException();
        ok = false;
    } else if (module && JS_IsObject(r)) {
        // moduł zwraca obietnicę — po mikrozadaniach sprawdzamy odrzucenie
        drainMicrotasks();
        if (JS_PromiseState(ctx, r) == JS_PROMISE_REJECTED) {
            JSValue reason = JS_PromiseResult(ctx, r);
            JS_Throw(ctx, reason);
            reportException();
            ok = false;
        }
    }
    JS_FreeValue(ctx, r);
    endTask();
    return ok;
}

void Engine::queueTask(std::function<void()> fn, JSValue hold) {
    tasks.push_back(Task{std::move(fn), hold});
    scheduleRun(0);
}

void Engine::scheduleRun(int64_t delay) {
    if (!inRunPending_ && !destroying_) host.requestRun(delay < 0 ? 0 : delay);
}

bool Engine::fireEvent(JSValueConst target, const char* type, const char* ctor, const std::string& initJson) {
    JSValue init = JS_ParseJSON(ctx, initJson.c_str(), initJson.size(), "<init>");
    if (JS_IsException(init)) { JS_FreeValue(ctx, JS_GetException(ctx)); init = JS_NewObject(ctx); }
    JSValue a[4] = {JS_DupValue(ctx, target), JS_NewString(ctx, type), JS_NewString(ctx, ctor), init};
    JSValue r = callHook(H_FIRE, 4, a);
    bool prevented = JS_ToBool(ctx, r) > 0;
    JS_FreeValue(ctx, r);
    return prevented;
}

bool Engine::fireEvent(Node* target, const char* type, const char* ctor, const std::string& initJson) {
    JSValue t = target ? wrap(target) : JS_GetGlobalObject(ctx);
    bool p = fireEvent(t, type, ctor, initJson);
    JS_FreeValue(ctx, t);
    return p;
}

// ================================================================ skrypty

static std::string fetchScript(Engine* e, const std::string& absUrl, bool& ok, bool& blocked) {
    ok = false;
    blocked = false;
    Url u;
    if (!Url::parse(absUrl, u) || !u.isHttp()) {
        e->host.console(3, "CZO: niedozwolony adres skryptu: " + absUrl);
        return std::string();
    }
    HttpRequest req;
    req.url = absUrl;
    req.type = ResourceType::Script;
    req.referrer = e->doc.url;
    HttpResponse resp = e->host.fetchBlocking(req);
    if (resp.status == 0 && resp.error == "zablokowane") blocked = true;
    if (resp.status < 200 || resp.status >= 300) {
        e->host.console(2, "CZO: nie pobrano skryptu " + absUrl + " (" +
                               (resp.error.empty() ? std::to_string(resp.status) : resp.error) + ")");
        return std::string();
    }
    ok = true;
    return decodeToUtf8(resp.body, charsetOf(resp));
}

static bool isJsType(const std::string& typeIn, bool& module) {
    std::string type = toLower(trim(typeIn));
    module = type == "module";
    ScriptSource s;
    s.type = type;
    return s.isJavaScript();
}

/// Ad-Shield-like anti-adblock wall: an obfuscated inline arrow IIFE that decodes a string and runs it through
/// `new (window.Function)` asynchronously; when its loader is blocked it deletes <body>. Signature is specific:
/// starts with "((", builds the call via "new(0," and contains "(async()=>{" in a large, mostly-literal blob.
static bool isAntiAdblockWall(const std::string& code) {
    if (code.size() < 3000 || code.size() > 200000) return false;
    size_t s = code.find_first_not_of(" \t\r\n");
    if (s == std::string::npos || code.compare(s, 2, "((") != 0) return false;
    return code.find("new(0,") != std::string::npos && code.find("(async()=>{") != std::string::npos &&
           code.find("})({") != std::string::npos;
}

void Engine::runOneScript(Node* el, const std::string& src, const std::string& inlineCode, bool module) {
    if (src.empty() && isAntiAdblockWall(inlineCode)) {
        host.console(2, "CZO: pominieto skrypt blokady anty-adblock (Ad-Shield)");
        return;
    }
    Node* prevScript = currentScript;
    Node* prevAnchor = writeAnchor;
    currentScript = module ? nullptr : el;
    writeAnchor = el;
    bool ok = true, blocked = false;
    if (!src.empty()) {
        std::string abs = resolveUrl(baseUrl(), src);
        std::string code = fetchScript(this, abs, ok, blocked);
        if (ok) evalScript(code, abs, module);
    } else {
        evalScript(inlineCode, doc.url, module);
    }
    currentScript = prevScript;
    writeAnchor = prevAnchor;
    // Script blocked by the ad filter: no load/error event at all - otherwise anti-adblock code (e.g. Ad-Shield)
    // in onerror wipes the page and redirects to its own site.
    if (!src.empty() && !blocked && el && (el->scriptData || el->hasAttr("onload") || el->hasAttr("onerror")))
        fireEvent(el, ok ? "load" : "error", "Event", "{}");
}

void Engine::runScripts() {
    parsing = true;
    for (auto& s : doc.scripts)
        if (s.element) startedScripts.insert(s.element);
    std::vector<size_t> later;
    for (auto& s : doc.scripts)
        if (s.type == "importmap" && s.src.empty()) addImportMap(s.code);
    for (size_t i = 0; i < doc.scripts.size(); i++) {
        const ScriptSource& s = doc.scripts[i];
        if (!s.isJavaScript()) continue;
        if (s.isModule() || (s.defer && !s.src.empty())) { later.push_back(i); continue; }
        runOneScript(s.element, s.src, s.code, false);
    }
    for (size_t i : later) {
        const ScriptSource& s = doc.scripts[i];
        runOneScript(s.element, s.src, s.code, s.isModule());
    }
    parsing = false;
    writeAnchor = nullptr;
    // <link rel=stylesheet|preload> z HTML: zdarzenie load (wzorce media="print" onload="this.media='all'" oraz
    // rel=preload onload="this.rel='stylesheet'" — bez tego CSS wielu stron nigdy się nie włączał)
    {
        std::vector<Node*> st{&doc}, links;
        while (!st.empty()) {
            Node* n = st.back();
            st.pop_back();
            if (n->isElement() && n->tag == "link" && n->hasAttr("href")) {
                std::string rel = toLower(n->attrOr("rel"));
                if ((rel.find("stylesheet") != std::string::npos || rel.find("preload") != std::string::npos) &&
                    (n->hasAttr("onload") || n->scriptData))
                    links.push_back(n);
            }
            for (auto& c : n->children) st.push_back(c.get());
        }
        for (Node* l : links) {
            JSValue w = wrap(l);
            queueTask([this, w]() { fireEvent(w, "load", "Event", "{}"); }, w);
        }
    }
    JSValue a1[1] = {JS_NewString(ctx, "interactive")};
    JS_FreeValue(ctx, callHook(H_READY, 1, a1));
    JSValue a2[1] = {JS_NewString(ctx, "complete")};
    JS_FreeValue(ctx, callHook(H_READY, 1, a2));
    int64_t next = runPending();
    if (next >= 0) host.requestRun(next);
}

void Engine::executeScriptElement(Node* el) {
    startedScripts.insert(el);
    bool module = false;
    if (toLower(trim(el->attrOr("type"))) == "importmap") { addImportMap(el->textContent()); return; }
    if (!isJsType(el->attrOr("type"), module)) return;
    if (const std::string* src = el->attr("src")) {
        if (trim(*src).empty()) return;
        std::string s = trim(*src);
        JSValue hold = wrap(el);
        queueTask([this, el, s, module]() { runOneScript(el, s, std::string(), module); }, hold);
    } else {
        std::string code = el->textContent();
        if (!trim(code).empty()) runOneScript(el, std::string(), code, module);
    }
}

void Engine::documentWrite(const std::string& html) {
    if (!parsing || !writeAnchor || !writeAnchor->parent) {
        host.console(2, "CZO: document.write po załadowaniu strony zignorowane");
        return;
    }
    Node* parent = writeAnchor->parent;
    std::vector<ScriptSource> scripts;
    auto nodes = parseFragment(parent, html, &scripts);
    std::string err;
    for (auto& c : nodes) {
        Node* raw = c.get();
        Node* before = nullptr;
        for (size_t i = 0; i < parent->children.size(); i++)
            if (parent->children[i].get() == writeAnchor) {
                before = i + 1 < parent->children.size() ? parent->children[i + 1].get() : nullptr;
                break;
            }
        bury(std::move(c));
        if (insertNode(parent, raw, before, err)) writeAnchor = raw;
    }
    for (auto& s : scripts) {
        if (!s.isJavaScript() || !s.element || !isConnected(s.element)) continue;
        runOneScript(s.element, s.src, s.code, s.isModule());
    }
}

// ================================================================ pętla zdarzeń

void Engine::runTimers() {
    int64_t now = nowMs();
    int budget = 1000;
    while (budget-- > 0) {
        Timer* best = nullptr;
        for (auto& kv : timers) {
            Timer& t = kv.second;
            if (t.due > now) continue;
            if (!best || t.due < best->due || (t.due == best->due && t.seq < best->seq)) best = &t;
        }
        if (!best) break;
        int id = best->id;
        JSValue fn = JS_DupValue(ctx, best->fn);
        std::vector<JSValue> args;
        for (auto& a : best->args) args.push_back(JS_DupValue(ctx, a));
        if (best->interval < 0) {
            JS_FreeValue(ctx, best->fn);
            for (auto& a : best->args) JS_FreeValue(ctx, a);
            timers.erase(id);
        } else {
            best->due = now + best->interval;
            best->seq = ++timerSeq;
        }
        callFunction(fn, JS_UNDEFINED, (int)args.size(), args.data());
        JS_FreeValue(ctx, fn);
        for (auto& a : args) JS_FreeValue(ctx, a);
    }
}

void Engine::runRafs() {
    if (rafs.empty()) return;
    int64_t now = nowMs();
    if (now - lastRaf < 16) return;
    lastRaf = now;
    std::vector<Raf> list;
    list.swap(rafs);
    JSValue ts = JS_NewFloat64(ctx, nowHiRes());
    for (auto& r : list) {
        callFunction(r.fn, JS_UNDEFINED, 1, &ts);
        JS_FreeValue(ctx, r.fn);
    }
}

int64_t Engine::runPending() {
    bool outer = !inRunPending_;
    inRunPending_ = true;
    beginTask();
    endTask();   // opróżnia mikrozadania
    size_t n = tasks.size();
    for (size_t i = 0; i < n && !tasks.empty(); i++) {
        Task t = std::move(tasks.front());
        tasks.pop_front();
        t.fn();
        JS_FreeValue(ctx, t.hold);
    }
    runTimers();
    runRafs();
    if (outer) inRunPending_ = false;
    if (!tasks.empty() || JS_IsJobPending(rt)) return 0;
    int64_t next = -1;
    int64_t now = nowMs();
    for (auto& kv : timers) {
        int64_t d = kv.second.due - now;
        if (d < 0) d = 0;
        if (next < 0 || d < next) next = d;
    }
    if (!rafs.empty()) {
        int64_t d = 16 - (now - lastRaf);
        if (d < 0) d = 0;
        if (next < 0 || d < next) next = d;
    }
    return next;
}

// ================================================================ fetch

void Engine::onFetchComplete(uint64_t requestId, const HttpResponse& resp) {
    auto it = fetches.find(requestId);
    if (it == fetches.end()) return;
    PendingFetch pf = it->second;
    fetches.erase(it);
    std::string error = resp.status == 0 ? (resp.error.empty() ? "network error" : resp.error) : "";
    if (error.empty() && pf.cross) {
        std::string acao = trim(resp.header("access-control-allow-origin"));
        if (acao != "*" && acao != pf.origin) error = "CORS";
    }
    if (!error.empty()) host.console(2, "CZO: fetch nieudany (" + error + "): " + resp.finalUrl);
    JSValue args[5];
    args[0] = JS_NewInt32(ctx, error.empty() ? resp.status : 0);
    args[1] = newString(ctx, resp.finalUrl);
    JSValue hdrs = JS_NewArray(ctx);
    uint32_t k = 0;
    if (error.empty())
        for (auto& h : resp.headers) {
            if (h.first == "set-cookie" || h.first == "set-cookie2") continue;
            JSValue pair = JS_NewArray(ctx);
            JS_SetPropertyUint32(ctx, pair, 0, newString(ctx, h.first));
            JS_SetPropertyUint32(ctx, pair, 1, newString(ctx, h.second));
            JS_SetPropertyUint32(ctx, hdrs, k++, pair);
        }
    args[2] = hdrs;
    args[3] = error.empty() ? JS_NewArrayBufferCopy(ctx, (const uint8_t*)resp.body.data(), resp.body.size())
                            : JS_NULL;
    args[4] = error.empty() ? JS_NULL : newString(ctx, error);
    callFunction(pf.cb, JS_UNDEFINED, 5, args);
    for (auto& a : args) JS_FreeValue(ctx, a);
    JS_FreeValue(ctx, pf.cb);
}

// ================================================================ zdarzenia użytkownika

static std::string jsonStr(const std::string& s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { out.push_back('\\'); out.push_back((char)c); }
        else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); out += b; }
        else out.push_back((char)c);
    }
    return out + "\"";
}

bool Engine::dispatchClick(Node* target, float x, float y) {
    if (!target) return false;
    userGesture = true;
    JSValue a[3] = {wrap(target), JS_NewFloat64(ctx, x), JS_NewFloat64(ctx, y)};
    JSValue r = callHook(H_CLICK, 3, a);
    bool prevented = JS_ToBool(ctx, r) > 0;
    JS_FreeValue(ctx, r);
    userGesture = false;
    return prevented;
}

bool Engine::dispatchKey(Node* target, const std::string& type, const std::string& key) {
    std::string init = "{\"bubbles\":true,\"cancelable\":true,\"key\":" + jsonStr(key) + "}";
    userGesture = true;
    bool p = fireEvent(target ? target : doc.body() ? doc.body() : (Node*)&doc, type.c_str(), "KeyboardEvent", init);
    userGesture = false;
    return p;
}

void Engine::dispatchInput(Node* control) {
    if (!control) return;
    fireEvent(control, "input", "InputEvent", "{\"bubbles\":true,\"composed\":true}");
    std::string t = toLower(control->attrOr("type"));
    if (control->is("select") || t == "checkbox" || t == "radio" || t == "file" || t == "range" || t == "color") {
        fireEvent(control, "change", "Event", "{\"bubbles\":true}");
    } else {
        JSValue a[4] = {wrap(control), JS_NewString(ctx, "__pendingChange"), JS_NewString(ctx, "Event"), JS_NewObject(ctx)};
        JS_FreeValue(ctx, callHook(H_FIRE, 4, a));
    }
}

bool Engine::dispatchSubmit(Node* form) {
    if (!form) return false;
    return fireEvent(form, "submit", "SubmitEvent", "{\"bubbles\":true,\"cancelable\":true}");
}

void Engine::dispatchScroll() { fireEvent(&doc, "scroll", "Event", "{\"bubbles\":true}"); }
void Engine::dispatchResize() { fireEvent((Node*)nullptr, "resize", "UIEvent", "{}"); }

// ================================================================ pamięć

static bool subtreeHasWrapper(const Node* n) {
    if (n->scriptData) return true;
    for (auto& c : n->children) if (subtreeHasWrapper(c.get())) return true;
    return false;
}

static void collectWraps(Node* n, std::vector<Wrap*>& out) {
    if (n->scriptData) out.push_back((Wrap*)n->scriptData);
    for (auto& c : n->children) collectWraps(c.get(), out);
}

void Engine::scrubBeforeFree(Node* n) {
    startedScripts.erase(n);
    if (currentScript == n) currentScript = nullptr;
    if (writeAnchor == n) writeAnchor = nullptr;
    for (auto& s : doc.scripts) if (s.element == n) s.element = nullptr;
    for (auto& c : n->children) scrubBeforeFree(c.get());
}

void Engine::groupSubtree(Node* root) {
    std::vector<Wrap*> ws;
    collectWraps(root, ws);
    if (ws.empty()) return;
    JSValue rv = wrap(root);
    Wrap* rw = (Wrap*)root->scriptData;
    JS_FreeValue(ctx, rv);
    for (Wrap* w : ws) {
        if (w == rw) continue;
        w->groupRoot = JS_DupValue(ctx, rw->self);
        rw->members.push_back(JS_DupValue(ctx, w->self));
    }
    std::vector<JSValue> rel;
    if (rw->strong) { rw->strong = false; rel.push_back(rw->self); }
    for (Wrap* w : ws)
        if (w != rw && w->strong) { w->strong = false; rel.push_back(w->self); }
    for (auto& v : rel) JS_FreeValue(ctx, v);
}

void Engine::collectDetached() {
    if (depth_ > 0) return;
    // 1) wszystkie opakowania silne, stare grupy rozwiązane
    for (Wrap* w : wraps_)
        if (!w->strong) { JS_DupValue(ctx, w->self); w->strong = true; }
    std::vector<JSValue> old;
    for (Wrap* w : wraps_) {
        if (JS_IsObject(w->groupRoot)) old.push_back(w->groupRoot);
        w->groupRoot = JS_UNDEFINED;
        for (auto& m : w->members) old.push_back(m);
        w->members.clear();
    }
    for (auto& v : old) JS_FreeValue(ctx, v);
    // 2) poddrzewa bez opakowań — od razu; reszta w grupy (osiągalne tylko przez JS)
    for (auto it = graveyard_.begin(); it != graveyard_.end();) {
        if (!subtreeHasWrapper(it->first)) {
            scrubBeforeFree(it->first);
            it = graveyard_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto& kv : graveyard_) groupSubtree(kv.first);
    for (auto& d : extraDocs) groupSubtree(d.get());
    // 3) GC QuickJS (zbiera cykle; finalizatory zerują Node::scriptData)
    JS_RunGC(rt);
    // 4) zwolnij poddrzewa, do których JS nie ma już dostępu
    for (auto it = graveyard_.begin(); it != graveyard_.end();) {
        if (!subtreeHasWrapper(it->first)) {
            scrubBeforeFree(it->first);
            it = graveyard_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = extraDocs.begin(); it != extraDocs.end();) {
        if (!subtreeHasWrapper(it->get())) {
            scrubBeforeFree(it->get());
            it = extraDocs.erase(it);
        } else {
            ++it;
        }
    }
}

size_t Engine::memoryUsage() {
    JSMemoryUsage mu;
    JS_ComputeMemoryUsage(rt, &mu);
    return (size_t)mu.malloc_size;
}

size_t Engine::treeDepth(const Node* n) {
    size_t d = 0;
    for (; n->parent; n = n->parent) d++;
    return d;
}

size_t Engine::subtreeHeight(const Node* n) {
    size_t h = 0;
    for (auto& c : n->children) {
        size_t ch = subtreeHeight(c.get()) + 1;
        if (ch > h) h = ch;
    }
    return h;
}

bool Engine::depthOk(Node* parent, Node* child) {
    return treeDepth(parent) + subtreeHeight(child) + 1 < kMaxDepth;
}

// ================================================================ funkcje natywne (obiekt G w preludium)

// Kryptograficznie bezpieczne bajty (crypto.getRandomValues / randomUUID): systemowy CSPRNG.
static bool secureRandom(uint8_t* p, size_t len) {
#ifdef _WIN32
    return len == 0 || BCryptGenRandom(nullptr, p, (ULONG)len, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#else
    FILE* f = std::fopen("/dev/urandom", "rb");
    if (!f) return false;
    bool ok = std::fread(p, 1, len, f) == len;
    std::fclose(f);
    return ok;
#endif
}

enum GFn {
    G_now, G_setTimer, G_clearTimer, G_raf, G_cancelRaf, G_console, G_alert, G_confirm, G_navigate, G_open,
    G_viewport, G_scrollTo, G_getCookie, G_setCookie, G_fetch, G_abortFetch, G_resolve, G_parseUrl, G_utf8Encode,
    G_utf8Decode, G_fillRandom, G_setMO, G_createElement, G_createText, G_createComment, G_createFragment,
    G_parseDocument, G_doc, G_formSubmit, G_computed, G_write, G_currentScript, G_setProto, G_installNode,
    G_gesture, G_setTitle, G_getTitle, G_docUrl, G_baseUrl, G_userAgent, G_language, G_microtask, G_setStyleText, G_digest, G_imgInfo, G_COUNT
};
static const char* const kGNames[G_COUNT] = {
    "now", "setTimer", "clearTimer", "raf", "cancelRaf", "console", "alert", "confirm", "navigate", "open",
    "viewport", "scrollTo", "getCookie", "setCookie", "fetch", "abortFetch", "resolve", "parseUrl", "utf8Encode",
    "utf8Decode", "fillRandom", "setMO", "createElement", "createText", "createComment", "createFragment",
    "parseDocument", "doc", "formSubmit", "computed", "write", "currentScript", "setProto", "installNode",
    "gesture", "setTitle", "getTitle", "docUrl", "baseUrl", "userAgent", "language", "microtask", "setStyleText", "digest", "imgInfo"};

// Mikrozadanie wprost w kolejce QuickJS — bez Promise.then (polyfille podmieniaja Promise i jego constructor/species,
// co przy then() dawalo nieskonczona petle mikrozadan, np. onet.pl / Next.js + core-js).
static JSValue microtaskJob(JSContext* ctx, int argc, JSValueConst* argv) {
    if (argc < 1 || !JS_IsFunction(ctx, argv[0])) return JS_UNDEFINED;
    return JS_Call(ctx, argv[0], JS_UNDEFINED, 0, nullptr);
}

static const char* displayName(Display d) {
    static const char* n[] = {"none", "block", "inline", "inline-block", "list-item", "flex", "inline-flex", "grid",
                              "table", "inline-table", "table-row-group", "table-header-group",
                              "table-footer-group", "table-row", "table-cell", "table-caption", "table-column",
                              "table-column-group", "contents"};
    size_t i = (size_t)d;
    return i < sizeof(n) / sizeof(n[0]) ? n[i] : "block";
}

static std::string colorStr(const Color& c) {
    char b[64];
    if (c.a == 255) std::snprintf(b, sizeof b, "rgb(%d, %d, %d)", c.r, c.g, c.b);
    else std::snprintf(b, sizeof b, "rgba(%d, %d, %d, %g)", c.r, c.g, c.b, std::round(c.a / 255.0 * 100) / 100);
    return b;
}

static std::string pxStr(float v) {
    char b[32];
    std::snprintf(b, sizeof b, "%gpx", (double)v);
    return b;
}

static bool computedProp(Engine* e, Node* n, const std::string& p, std::string& out) {
    const ComputedStyle* cs = n->style.get();
    if (p == "width" || p == "height") {
        float x, y, w, h;
        if (n->isElement() && e->isConnected(n) && e->host.elementRect(n, x, y, w, h)) {
            out = pxStr(p == "width" ? w : h);
            return true;
        }
        if (!cs) return false;
        const Length& L = p == "width" ? cs->width : cs->height;
        out = L.unit == Length::Px ? pxStr(L.value) : "auto";
        return true;
    }
    if (!cs) return false;
    if (p == "display") out = displayName(cs->display);
    else if (p == "visibility") out = cs->visible ? "visible" : "hidden";
    else if (p == "position") {
        static const char* n2[] = {"static", "relative", "absolute", "fixed", "sticky"};
        out = n2[(int)cs->position];
    } else if (p == "opacity") { char b[32]; std::snprintf(b, sizeof b, "%g", (double)cs->opacity); out = b; }
    else if (p == "color") out = colorStr(cs->color);
    else if (p == "background-color") out = colorStr(cs->backgroundColor);
    else if (p == "font-size") out = pxStr(cs->fontSize);
    else if (p == "font-weight") out = std::to_string(cs->fontWeight);
    else if (p == "font-style") out = cs->italic ? "italic" : "normal";
    else if (p == "font-family") out = cs->fontFamily;
    else if (p == "z-index") out = cs->position == Position::Static ? "auto" : std::to_string(cs->zIndex);
    else if (p == "line-height") out = cs->lineHeight < 0 ? "normal" : pxStr(cs->lineHeight);
    else if (p == "overflow" || p == "overflow-x" || p == "overflow-y") {
        static const char* n3[] = {"visible", "hidden", "scroll", "auto"};
        out = n3[(int)(p == "overflow-y" ? cs->overflowY : cs->overflowX)];
    } else if (p == "float") {
        static const char* n4[] = {"none", "left", "right"};
        out = n4[(int)cs->floatMode];
    } else if (p == "box-sizing") out = cs->boxSizing == BoxSizing::BorderBox ? "border-box" : "content-box";
    else if (p == "margin-top") out = pxStr(cs->marginTop.resolve(0));
    else if (p == "margin-bottom") out = pxStr(cs->marginBottom.resolve(0));
    else if (p == "margin-left") out = pxStr(cs->marginLeft.resolve(0));
    else if (p == "margin-right") out = pxStr(cs->marginRight.resolve(0));
    else if (p == "padding-top") out = pxStr(cs->paddingTop.resolve(0));
    else if (p == "padding-bottom") out = pxStr(cs->paddingBottom.resolve(0));
    else if (p == "padding-left") out = pxStr(cs->paddingLeft.resolve(0));
    else if (p == "padding-right") out = pxStr(cs->paddingRight.resolve(0));
    else if (p == "text-align") {
        static const char* n5[] = {"left", "right", "center", "justify"};
        out = n5[(int)cs->textAlign];
    } else return false;
    return true;
}

static bool getBytes(JSContext* ctx, JSValueConst v, const uint8_t*& data, size_t& len, JSValue& keep) {
    keep = JS_UNDEFINED;
    size_t sz = 0;
    if (uint8_t* p = JS_GetArrayBuffer(ctx, &sz, v)) { data = p; len = sz; return true; }
    JS_FreeValue(ctx, JS_GetException(ctx));
    size_t off = 0, blen = 0, bpe = 0;
    JSValue buf = JS_GetTypedArrayBuffer(ctx, v, &off, &blen, &bpe);
    if (JS_IsException(buf)) { JS_FreeValue(ctx, JS_GetException(ctx)); return false; }
    uint8_t* p = JS_GetArrayBuffer(ctx, &sz, buf);
    if (!p) { JS_FreeValue(ctx, buf); JS_FreeValue(ctx, JS_GetException(ctx)); return false; }
    data = p + off;
    len = blen;
    keep = buf;
    return true;
}

static JSValue gNative(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int magic) {
    Engine* e = engineOf(ctx);
    auto arg = [&](int i) -> JSValueConst { return i < argc ? argv[i] : JS_UNDEFINED; };
    auto str = [&](int i) { return toStdString(ctx, arg(i)); };
    switch (magic) {
        case G_now:
            return JS_NewFloat64(ctx, nowHiRes());
        case G_setTimer: {
            if (!JS_IsFunction(ctx, arg(0))) return JS_NewInt32(ctx, 0);
            double d = 0;
            JS_ToFloat64(ctx, &d, arg(1));
            if (!(d >= 4)) d = 4;
            if (d > 2147483647.0) d = 2147483647.0;
            bool repeat = JS_ToBool(ctx, arg(2)) > 0;
            if (e->timers.size() >= 10000) return JS_ThrowRangeError(ctx, "too many timers");
            Engine::Timer t;
            t.id = e->nextTimerId++;
            if (e->nextTimerId > 0x7fffff00) e->nextTimerId = 1;
            t.due = nowMs() + (int64_t)d;
            t.interval = repeat ? (int64_t)d : -1;
            t.seq = ++e->timerSeq;
            t.fn = JS_DupValue(ctx, arg(0));
            int64_t n = 0;
            if (JS_IsArray(arg(3)) && JS_GetLength(ctx, arg(3), &n) == 0)
                for (int64_t i = 0; i < n && i < 16; i++) t.args.push_back(JS_GetPropertyUint32(ctx, arg(3), (uint32_t)i));
            int id = t.id;
            e->timers.emplace(id, std::move(t));
            e->scheduleRun((int64_t)d);
            return JS_NewInt32(ctx, id);
        }
        case G_clearTimer: {
            int32_t id = 0;
            JS_ToInt32(ctx, &id, arg(0));
            auto it = e->timers.find(id);
            if (it != e->timers.end()) {
                JSValue fn = it->second.fn;
                std::vector<JSValue> args = std::move(it->second.args);
                e->timers.erase(it);
                JS_FreeValue(ctx, fn);
                for (auto& a : args) JS_FreeValue(ctx, a);
            }
            return JS_UNDEFINED;
        }
        case G_raf: {
            if (!JS_IsFunction(ctx, arg(0))) return JS_NewInt32(ctx, 0);
            int id = e->nextTimerId++;
            e->rafs.push_back(Engine::Raf{id, JS_DupValue(ctx, arg(0))});
            int64_t d = 16 - (nowMs() - e->lastRaf);
            e->scheduleRun(d < 0 ? 0 : d);
            return JS_NewInt32(ctx, id);
        }
        case G_cancelRaf: {
            int32_t id = 0;
            JS_ToInt32(ctx, &id, arg(0));
            for (auto it = e->rafs.begin(); it != e->rafs.end(); ++it)
                if (it->id == id) {
                    JSValue fn = it->fn;
                    e->rafs.erase(it);
                    JS_FreeValue(ctx, fn);
                    break;
                }
            return JS_UNDEFINED;
        }
        case G_console: {
            int32_t lvl = 0;
            JS_ToInt32(ctx, &lvl, arg(0));
            e->host.console(lvl, str(1));
            return JS_UNDEFINED;
        }
        case G_alert:
            e->host.alert(str(0));
            return JS_UNDEFINED;
        case G_confirm:
            return JS_NewBool(ctx, e->host.confirm(str(0)));
        case G_navigate: {
            std::string url = str(0);
            bool replace = JS_ToBool(ctx, arg(1)) > 0;
            bool internal = JS_ToBool(ctx, arg(2)) > 0;
            if (internal) { e->host.navigate(url, replace); return JS_UNDEFINED; }
            std::string abs = resolveUrl(e->baseUrl(), url);
            Url u;
            if (abs.empty() || !Url::parse(abs, u) ||
                !(u.isHttp() || u.scheme == "mailto" || u.scheme == "tel")) {
                e->host.console(2, "CZO: zablokowano nawigację do " + url);
                return JS_UNDEFINED;
            }
            // Redirect protection: without a user click a script may not move the tab to a DIFFERENT site
            // (malvertising "you won" pages, anti-adblock scripts sending the user to their own domain).
            if (!e->userGesture && !e->parsing) {
                Url cur;
                if (Url::parse(e->doc.url, cur) && cur.isHttp() &&
                    netutil::baseDomain(cur.host) != netutil::baseDomain(u.host)) {
                    e->host.console(2, "CZO: zablokowano przekierowanie skryptu bez klikniecia na " + abs);
                    return JS_UNDEFINED;
                }
            }
            e->host.navigate(abs, replace);
            return JS_UNDEFINED;
        }
        case G_open: {
            std::string abs = resolveUrl(e->baseUrl(), str(0));
            Url u;
            if (abs.empty() || !Url::parse(abs, u) || !u.isHttp()) return JS_FALSE;
            e->host.openWindow(abs, e->userGesture);
            return JS_NewBool(ctx, e->userGesture);
        }
        case G_viewport: {
            JSValue a = JS_NewArray(ctx);
            JS_SetPropertyUint32(ctx, a, 0, JS_NewFloat64(ctx, e->host.viewportWidth()));
            JS_SetPropertyUint32(ctx, a, 1, JS_NewFloat64(ctx, e->host.viewportHeight()));
            JS_SetPropertyUint32(ctx, a, 2, JS_NewFloat64(ctx, e->host.scrollY()));
            return a;
        }
        case G_scrollTo: {
            double y = 0;
            JS_ToFloat64(ctx, &y, arg(0));
            if (std::isfinite(y)) e->host.scrollTo((float)(y < 0 ? 0 : y));
            return JS_UNDEFINED;
        }
        case G_getCookie:
            return newString(ctx, e->host.getDocumentCookie());
        case G_setCookie:
            e->host.setDocumentCookie(str(0));
            return JS_UNDEFINED;
        case G_fetch: {
            std::string method = toLower(str(0));
            for (auto& c : method) c = (char)std::toupper((unsigned char)c);
            if (method.empty()) method = "GET";
            std::string abs = resolveUrl(e->baseUrl(), str(1));
            Url u, pageU;
            if (abs.empty() || !Url::parse(abs, u) || !u.isHttp()) return JS_NewInt32(ctx, -1);
            if (method == "CONNECT" || method == "TRACE" || method == "TRACK") return JS_NewInt32(ctx, -1);
            Url::parse(e->doc.url, pageU);
            std::string origin = pageU.origin();
            bool cross = u.origin() != origin;
            HttpRequest req;
            req.method = method;
            req.url = abs;
            req.type = ResourceType::Other;
            req.referrer = e->doc.url;
            int64_t n = 0;
            if (JS_IsArray(arg(2)) && JS_GetLength(ctx, arg(2), &n) == 0) {
                for (int64_t i = 0; i < n && i < 100; i++) {
                    JSValue pair = JS_GetPropertyUint32(ctx, arg(2), (uint32_t)i);
                    JSValue k = JS_GetPropertyUint32(ctx, pair, 0), v = JS_GetPropertyUint32(ctx, pair, 1);
                    std::string ks = toLower(toStdString(ctx, k)), vs = toStdString(ctx, v);
                    JS_FreeValue(ctx, k);
                    JS_FreeValue(ctx, v);
                    JS_FreeValue(ctx, pair);
                    static const char* forbidden[] = {"cookie", "cookie2", "host", "origin", "referer", "connection",
                                                      "content-length", "keep-alive", "te", "trailer", "upgrade",
                                                      "transfer-encoding", "via", "expect", "date", "dnt",
                                                      "accept-encoding", "user-agent"};
                    bool bad = ks.empty() || ks.compare(0, 6, "proxy-") == 0 || ks.compare(0, 4, "sec-") == 0 ||
                               ks.find_first_of("\r\n:") != std::string::npos || vs.find_first_of("\r\n") != std::string::npos;
                    for (auto f : forbidden) if (ks == f) bad = true;
                    if (!bad) req.headers.emplace_back(ks, vs);
                }
            }
            if (cross || (method != "GET" && method != "HEAD")) req.headers.emplace_back("origin", origin);
            JSValueConst body = arg(3);
            if (!JS_IsUndefined(body) && !JS_IsNull(body) && method != "GET" && method != "HEAD") {
                if (JS_IsString(body)) {
                    req.body = toStdString(ctx, body);
                } else {
                    const uint8_t* data = nullptr;
                    size_t len = 0;
                    JSValue keep;
                    if (getBytes(ctx, body, data, len, keep)) req.body.assign((const char*)data, len);
                    JS_FreeValue(ctx, keep);
                }
            }
            if (!JS_IsFunction(ctx, arg(4))) return JS_NewInt32(ctx, -1);
            uint64_t id = e->nextFetchId++;
            e->fetches[id] = Engine::PendingFetch{JS_DupValue(ctx, arg(4)), cross, origin};
            e->host.fetchAsync(id, req);
            return JS_NewInt64(ctx, (int64_t)id);
        }
        case G_abortFetch: {
            int64_t id = 0;
            JS_ToInt64(ctx, &id, arg(0));
            auto it = e->fetches.find((uint64_t)id);
            if (it != e->fetches.end()) {
                JSValue cb = it->second.cb;
                e->fetches.erase(it);
                JS_FreeValue(ctx, cb);
            }
            return JS_UNDEFINED;
        }
        case G_resolve: {
            std::string base = JS_IsUndefined(arg(1)) ? e->baseUrl() : str(1);
            return newString(ctx, resolveUrl(base, str(0)));
        }
        case G_parseUrl: {
            Url u;
            if (!Url::parse(str(0), u)) return JS_NULL;
            JSValue a = JS_NewArray(ctx);
            JS_SetPropertyUint32(ctx, a, 0, newString(ctx, u.scheme));
            JS_SetPropertyUint32(ctx, a, 1, newString(ctx, u.host));
            JS_SetPropertyUint32(ctx, a, 2, JS_NewInt32(ctx, u.port));
            JS_SetPropertyUint32(ctx, a, 3, newString(ctx, u.path));
            JS_SetPropertyUint32(ctx, a, 4, newString(ctx, u.query));
            JS_SetPropertyUint32(ctx, a, 5, newString(ctx, u.fragment));
            JS_SetPropertyUint32(ctx, a, 6, newString(ctx, u.toString(true)));
            JS_SetPropertyUint32(ctx, a, 7, newString(ctx, u.origin()));
            return a;
        }
        case G_utf8Encode: {
            size_t len = 0;
            const char* s = JS_ToCStringLen(ctx, &len, arg(0));
            if (!s) return JS_EXCEPTION;
            JSValue r = JS_NewUint8ArrayCopy(ctx, (const uint8_t*)s, len);
            JS_FreeCString(ctx, s);
            return r;
        }
        case G_utf8Decode: {
            const uint8_t* data = nullptr;
            size_t len = 0;
            JSValue keep;
            if (!getBytes(ctx, arg(0), data, len, keep)) return JS_NewString(ctx, "");
            std::string bytes((const char*)data, len);
            JS_FreeValue(ctx, keep);
            std::string label = JS_IsUndefined(arg(1)) ? "utf-8" : toLower(str(1));
            if (label.empty()) label = "utf-8";
            // BOM UTF-8 usuwany jak w TextDecoder
            if (label == "utf-8" && bytes.size() >= 3 && (unsigned char)bytes[0] == 0xEF &&
                (unsigned char)bytes[1] == 0xBB && (unsigned char)bytes[2] == 0xBF)
                bytes.erase(0, 3);
            return newString(ctx, decodeToUtf8(bytes, label));
        }
        case G_fillRandom: {
            const uint8_t* data = nullptr;
            size_t len = 0;
            JSValue keep;
            if (!getBytes(ctx, arg(0), data, len, keep)) return JS_ThrowTypeError(ctx, "not a typed array");
            if (len > 65536) {
                JS_FreeValue(ctx, keep);
                JSValue g = JS_GetGlobalObject(ctx);
                JS_FreeValue(ctx, g);
                return JS_ThrowRangeError(ctx, "QuotaExceededError: getRandomValues limit 65536 bytes");
            }
            if (!secureRandom((uint8_t*)data, len)) {
                JS_FreeValue(ctx, keep);
                return JS_ThrowInternalError(ctx, "crypto: brak bezpiecznego generatora liczb losowych");
            }
            JS_FreeValue(ctx, keep);
            return JS_DupValue(ctx, arg(0));
        }
        case G_setMO: {
            int32_t n = 0;
            JS_ToInt32(ctx, &n, arg(0));
            e->moCount = n < 0 ? 0 : n;
            return JS_UNDEFINED;
        }
        case G_createElement: {
            std::string tag = toLower(str(0));
            if (tag.empty() || tag.find_first_of(" \t\n\r\f<>/\"'=") != std::string::npos)
                return JS_ThrowTypeError(ctx, "InvalidCharacterError: invalid tag name");
            return e->wrap(e->createNode(NodeType::Element, tag));
        }
        case G_createText:
            return e->wrap(e->createNode(NodeType::Text, str(0)));
        case G_createComment:
            return e->wrap(e->createNode(NodeType::Comment, str(0)));
        case G_createFragment:
            return e->wrap(e->createNode(NodeType::Element, "#fragment"));
        case G_parseDocument: {
            std::unique_ptr<Document> d = parseHtml(str(0), e->doc.url);
            if (!d) return JS_NULL;
            for (auto& s : d->scripts) if (s.element) e->startedScripts.insert(s.element);
            Document* raw = d.get();
            e->extraDocs.push_back(std::move(d));
            return e->wrap(raw);
        }
        case G_doc:
            return e->wrap(&e->doc);
        case G_formSubmit: {
            Node* f = e->unwrap(arg(0));
            if (!f) return JS_UNDEFINED;
            FormSubmission sub = buildFormSubmission(f, e->unwrap(arg(1)), e->baseUrl());
            Url u;
            if (!Url::parse(sub.url, u) || !u.isHttp()) return JS_UNDEFINED;
            if (sub.method == "POST")
                e->host.console(2, "CZO: form.submit() metodą POST z JS nie jest obsługiwane — otwieram adres akcji");
            e->host.navigate(sub.url, false);
            return JS_UNDEFINED;
        }
        case G_computed: {
            Node* n = e->unwrap(arg(0));
            if (!n) return JS_UNDEFINED;
            std::string out;
            if (!computedProp(e, n, str(1), out)) return JS_UNDEFINED;
            return newString(ctx, out);
        }
        case G_write:
            e->documentWrite(str(0));
            return JS_UNDEFINED;
        case G_currentScript:
            return e->wrap(e->currentScript);
        case G_setProto:
            if (JS_IsObject(arg(1))) {
                std::string key = str(0);
                auto it = e->protos.find(key);
                if (it != e->protos.end()) JS_FreeValue(ctx, it->second);
                e->protos[key] = JS_DupValue(ctx, arg(1));
            }
            return JS_UNDEFINED;
        case G_installNode:
            installNodeNatives(ctx, arg(0));
            return JS_UNDEFINED;
        case G_gesture:
            return JS_NewBool(ctx, e->userGesture);
        case G_setTitle:
            e->doc.title = trim(str(0));
            e->markDirty();
            return JS_UNDEFINED;
        case G_getTitle:
            return newString(ctx, e->doc.title);
        case G_docUrl:
            return newString(ctx, e->doc.url);
        case G_baseUrl:
            return newString(ctx, e->baseUrl());
        case G_userAgent:
            return newString(ctx, e->opt.userAgent.empty()
                                      ? "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/142.0.0.0 Safari/537.36"
                                      : e->opt.userAgent);
        case G_language:
            return newString(ctx, e->opt.language.empty() ? "pl-PL" : e->opt.language);
        case G_imgInfo: {   // [stan, szer, wys] dla img.complete / naturalWidth / naturalHeight
            int w = 0, h = 0;
            int st = e->host.imageInfo(resolveUrl(e->baseUrl(), str(0)), w, h);
            JSValue a = JS_NewArray(ctx);
            JS_SetPropertyUint32(ctx, a, 0, JS_NewInt32(ctx, st));
            JS_SetPropertyUint32(ctx, a, 1, JS_NewInt32(ctx, w));
            JS_SetPropertyUint32(ctx, a, 2, JS_NewInt32(ctx, h));
            return a;
        }
        case G_digest: {   // crypto.subtle.digest: BCrypt (Windows); null = nieobsługiwany algorytm
#ifdef _WIN32
            std::string alg = str(0);
            const wchar_t* id = alg == "SHA-1" ? BCRYPT_SHA1_ALGORITHM : alg == "SHA-256" ? BCRYPT_SHA256_ALGORITHM
                              : alg == "SHA-384" ? BCRYPT_SHA384_ALGORITHM : alg == "SHA-512" ? BCRYPT_SHA512_ALGORITHM : nullptr;
            if (!id) return JS_NULL;
            const uint8_t* data = nullptr;
            size_t len = 0;
            JSValue keep;
            if (!getBytes(ctx, arg(1), data, len, keep)) return JS_ThrowTypeError(ctx, "not a typed array");
            BCRYPT_ALG_HANDLE h = nullptr;
            uint8_t out[64];
            ULONG outLen = alg == "SHA-1" ? 20 : alg == "SHA-256" ? 32 : alg == "SHA-384" ? 48 : 64;
            bool ok = BCryptOpenAlgorithmProvider(&h, id, nullptr, 0) == 0 &&
                      BCryptHash(h, nullptr, 0, (PUCHAR)data, (ULONG)len, out, outLen) == 0;
            if (h) BCryptCloseAlgorithmProvider(h, 0);
            JS_FreeValue(ctx, keep);
            if (!ok) return JS_NULL;
            return JS_NewArrayBufferCopy(ctx, out, outLen);
#else
            return JS_NULL;
#endif
        }
        case G_setStyleText: {   // CSSOM: treść <style> po insertRule/deleteRule (bez rekordów MutationObserver)
            Node* n = e->unwrap(arg(0));
            if (!n || !n->isElement() || n->tag != "style") return JS_UNDEFINED;
            std::vector<Node*> old;
            for (auto& ch : n->children) old.push_back(ch.get());
            for (Node* o : old) {
                auto u = e->takeOut(o);
                e->strengthen(o);
                e->bury(std::move(u));
            }
            std::string css = str(1);
            if (!css.empty()) {
                auto t = std::make_unique<Node>();
                t->type = NodeType::Text;
                t->text = std::move(css);
                n->appendChild(std::move(t));
            }
            e->markDirty();
            return JS_UNDEFINED;
        }
        case G_microtask:
            if (argc < 1 || !JS_IsFunction(ctx, argv[0])) return JS_ThrowTypeError(ctx, "callback is not a function");
            if (JS_EnqueueJob(ctx, microtaskJob, 1, argv) < 0) return JS_EXCEPTION;
            return JS_UNDEFINED;
    }
    return JS_UNDEFINED;
}

void Engine::installNatives(JSValue G) {
    for (int i = 0; i < G_COUNT; i++)
        JS_SetPropertyStr(ctx, G, kGNames[i], JS_NewCFunctionMagic(ctx, gNative, kGNames[i], 2, JS_CFUNC_generic_magic, i));
}

}  // namespace jsi

std::unique_ptr<ScriptEngine> ScriptEngine::create(Document& doc, JsHost& host, const JsOptions& opt) {
    auto e = std::make_unique<jsi::Engine>(doc, host, opt);
    if (!e->init()) return nullptr;
    return e;
}

}  // namespace gm
