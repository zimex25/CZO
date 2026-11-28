// CZO Engine — JS: wiązania DOM (opakowania węzłów, operacje na drzewie, serializacja HTML).
#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "gm/html.h"
#include "js_internal.h"

namespace gm {
namespace jsi {

// ================================================================ pomocnicze

static const char* const kVoid[] = {"area", "base", "br", "col", "embed", "hr", "img", "input", "link", "meta",
                                    "param", "source", "track", "wbr", "basefont", "bgsound", "frame", "keygen"};

bool isVoidTag(const std::string& tag) {
    for (auto v : kVoid) if (tag == v) return true;
    return false;
}

static bool isRawTextParent(const Node* n) {
    return n && n->isElement() &&
           (n->tag == "script" || n->tag == "style" || n->tag == "xmp" || n->tag == "iframe" || n->tag == "noembed" ||
            n->tag == "noframes" || n->tag == "plaintext");
}

static void escapeInto(const std::string& s, std::string& out, bool attr) {
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (c == '&') out += "&amp;";
        else if (c == '<' && !attr) out += "&lt;";
        else if (c == '>' && !attr) out += "&gt;";
        else if (c == '"' && attr) out += "&quot;";
        else if ((unsigned char)c == 0xC2 && i + 1 < s.size() && (unsigned char)s[i + 1] == 0xA0) { out += "&nbsp;"; i++; }
        else out.push_back(c);
    }
}

void serializeNode(const Node* n, std::string& out) {
    switch (n->type) {
        case NodeType::Text:
            if (isRawTextParent(n->parent)) out += n->text;
            else escapeInto(n->text, out, false);
            return;
        case NodeType::Comment:
            out += "<!--";
            out += n->text;
            out += "-->";
            return;
        case NodeType::Document:
            serializeChildren(n, out);
            return;
        case NodeType::Element:
            break;
    }
    if (n->tag == "#fragment") { serializeChildren(n, out); return; }
    out.push_back('<');
    out += n->tag;
    for (auto& a : n->attrs) {
        out.push_back(' ');
        out += a.first;
        out += "=\"";
        escapeInto(a.second, out, true);
        out.push_back('"');
    }
    out.push_back('>');
    if (isVoidTag(n->tag)) return;
    serializeChildren(n, out);
    out += "</";
    out += n->tag;
    out.push_back('>');
}

void serializeChildren(const Node* n, std::string& out) {
    for (auto& c : n->children) serializeNode(c.get(), out);
}

void collectOptions(Node* n, std::vector<Node*>& out) {
    for (auto& c : n->children) {
        if (c->is("option")) out.push_back(c.get());
        else if (c->is("optgroup")) collectOptions(c.get(), out);
    }
}

static std::string inputType(const Node* n) {
    std::string t = toLower(trim(n->attrOr("type", "text")));
    return t.empty() ? "text" : t;
}

static std::string optionValue(const Node* opt) {
    if (const std::string* v = opt->attr("value")) return *v;
    std::string raw = opt->textContent(), out;
    bool space = false;
    for (char c : raw) {
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f') { space = !out.empty(); continue; }
        if (space) { out.push_back(' '); space = false; }
        out.push_back(c);
    }
    return out;
}

int selectedIndex(Node* sel) {
    if (sel->form && sel->form->dirty) return sel->form->selected;
    std::vector<Node*> opts;
    collectOptions(sel, opts);
    for (size_t i = 0; i < opts.size(); i++)
        if (opts[i]->hasAttr("selected")) return (int)i;
    if (opts.empty() || sel->hasAttr("multiple")) return -1;
    return 0;
}

bool elementChecked(Node* el) {
    if (el->form && el->form->dirty) return el->form->checked;
    return el->hasAttr("checked");
}

std::string elementValue(Node* el) {
    if (el->tag == "input") {
        std::string t = inputType(el);
        if (t == "checkbox" || t == "radio") return el->attrOr("value", "on");
        if (el->form && el->form->dirty) return el->form->value;
        return el->attrOr("value");
    }
    if (el->tag == "textarea") {
        if (el->form && el->form->dirty) return el->form->value;
        return el->textContent();
    }
    if (el->tag == "select") {
        std::vector<Node*> opts;
        collectOptions(el, opts);
        int i = selectedIndex(el);
        return (i >= 0 && i < (int)opts.size()) ? optionValue(opts[i]) : "";
    }
    if (el->tag == "option") return optionValue(el);
    return el->attrOr("value");
}

FormState& formState(Node* el) {
    if (!el->form) {
        auto fs = std::make_unique<FormState>();
        fs->value = elementValue(el);
        if (el->tag == "input") {
            std::string t = inputType(el);
            if (t == "checkbox" || t == "radio") fs->value = el->attrOr("value");
        }
        fs->checked = el->hasAttr("checked");
        fs->selected = el->tag == "select" ? selectedIndex(el) : 0;
        el->form = std::move(fs);
    }
    return *el->form;
}

std::string toStdString(JSContext* ctx, JSValueConst v) {
    size_t len = 0;
    const char* s = JS_ToCStringLen(ctx, &len, v);
    if (!s) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return std::string();
    }
    std::string out(s, len);
    JS_FreeCString(ctx, s);
    return out;
}

JSValue newString(JSContext* ctx, const std::string& s) { return JS_NewStringLen(ctx, s.data(), s.size()); }

static JSValue throwDom(JSContext* ctx, const char* name, const char* msg) {
    JSValue g = JS_GetGlobalObject(ctx);
    JSValue ctor = JS_GetPropertyStr(ctx, g, "DOMException");
    JS_FreeValue(ctx, g);
    if (JS_IsFunction(ctx, ctor)) {
        JSValue args[2] = {JS_NewString(ctx, msg), JS_NewString(ctx, name)};
        JSValue ex = JS_CallConstructor(ctx, ctor, 2, args);
        JS_FreeValue(ctx, args[0]);
        JS_FreeValue(ctx, args[1]);
        JS_FreeValue(ctx, ctor);
        if (JS_IsException(ex)) return ex;
        return JS_Throw(ctx, ex);
    }
    JS_FreeValue(ctx, ctor);
    return JS_ThrowTypeError(ctx, "%s: %s", name, msg);
}

// ================================================================ opakowania

static void nodeFinalizer(JSRuntime* rt, JSValueConst val) {
    Engine* e = (Engine*)JS_GetRuntimeOpaque(rt);
    Wrap* w = (Wrap*)JS_GetOpaque(val, e->nodeClass);
    if (w) e->releaseWrap(w);
}

static void nodeMark(JSRuntime* rt, JSValueConst val, JS_MarkFunc* mark) {
    Engine* e = (Engine*)JS_GetRuntimeOpaque(rt);
    Wrap* w = (Wrap*)JS_GetOpaque(val, e->nodeClass);
    if (!w) return;
    if (JS_IsObject(w->groupRoot)) JS_MarkValue(rt, w->groupRoot, mark);
    for (auto& m : w->members) JS_MarkValue(rt, m, mark);
}

void Engine::releaseWrap(Wrap* w) {
    if (w->node && w->node->scriptData == w) w->node->scriptData = nullptr;
    JSValue root = w->groupRoot;
    std::vector<JSValue> members;
    members.swap(w->members);
    w->groupRoot = JS_UNDEFINED;
    wraps_.erase(w);
    delete w;
    if (JS_IsObject(root)) JS_FreeValueRT(rt, root);
    for (auto& m : members) JS_FreeValueRT(rt, m);
}

JSValue Engine::wrap(Node* n) {
    if (!n) return JS_NULL;
    if (n->scriptData) return JS_DupValue(ctx, ((Wrap*)n->scriptData)->self);
    const char* key;
    switch (n->type) {
        case NodeType::Text: key = "#text"; break;
        case NodeType::Comment: key = "#comment"; break;
        case NodeType::Document: key = "#document"; break;
        default: key = n->tag == "#fragment" ? "#fragment" : nullptr;
    }
    auto it = protos.find(key ? std::string(key) : n->tag);
    if (it == protos.end()) it = protos.find("*");
    JSValue proto = it != protos.end() ? it->second : JS_NULL;
    JSValue obj = JS_NewObjectProtoClass(ctx, proto, nodeClass);
    if (JS_IsException(obj)) return obj;
    Wrap* w = new Wrap;
    w->node = n;
    w->eng = this;
    w->self = obj;   // referencja tablicy (strong)
    JS_SetOpaque(obj, w);
    n->scriptData = w;
    wraps_.insert(w);
    return JS_DupValue(ctx, obj);
}

Node* Engine::unwrap(JSValueConst v) {
    Wrap* w = (Wrap*)JS_GetOpaque(v, nodeClass);
    return w ? w->node : nullptr;
}

Node* Engine::thisNode(JSValueConst v) {
    Node* n = unwrap(v);
    if (!n) JS_ThrowTypeError(ctx, "Illegal invocation");
    return n;
}

void Engine::strengthen(Node* n) {
    if (n->scriptData) {
        Wrap* w = (Wrap*)n->scriptData;
        if (!w->strong) {
            JS_DupValue(ctx, w->self);
            w->strong = true;
        }
    }
    for (auto& c : n->children) strengthen(c.get());
}

// ================================================================ drzewo

bool Engine::isConnected(const Node* n) const {
    while (n->parent) n = n->parent;
    return n == &doc;
}

Node* Engine::createNode(NodeType t, const std::string& s) {
    auto n = std::make_unique<Node>();
    n->type = t;
    if (t == NodeType::Element) n->tag = s;
    else n->text = s;
    Node* raw = n.get();
    graveyard_.emplace(raw, std::move(n));
    return raw;
}

void Engine::bury(std::unique_ptr<Node> n) {
    if (!n) return;
    Node* raw = n.get();
    raw->parent = nullptr;
    graveyard_.emplace(raw, std::move(n));
}

std::unique_ptr<Node> Engine::takeOut(Node* n) {
    if (n->parent && n->isElement() && (n->tag == "body" || n->tag == "head" || n->tag == "main") && ctx) {
        // diagnostics: who removes the page's main structure (anti-adblock walls etc.)
        JSValue err = JS_NewError(ctx);
        JSValue st = JS_GetPropertyStr(ctx, err, "stack");
        std::string s = JS_IsString(st) ? toStdString(ctx, st) : std::string();
        JS_FreeValue(ctx, st);
        JS_FreeValue(ctx, err);
        host.console(2, "CZO: skrypt usuwa <" + n->tag + "> ze strony\n" + s.substr(0, 800));
    }
    if (Node* p = n->parent) {
        for (auto it = p->children.begin(); it != p->children.end(); ++it) {
            if (it->get() == n) {
                std::unique_ptr<Node> u = std::move(*it);
                p->children.erase(it);
                u->parent = nullptr;
                return u;
            }
        }
        return nullptr;
    }
    auto it = graveyard_.find(n);
    if (it == graveyard_.end()) return nullptr;
    std::unique_ptr<Node> u = std::move(it->second);
    graveyard_.erase(it);
    return u;
}

static Node* siblingOf(Node* n, int dir) {
    Node* p = n->parent;
    if (!p) return nullptr;
    auto& ch = p->children;
    for (size_t i = 0; i < ch.size(); i++) {
        if (ch[i].get() == n) {
            if (dir < 0) return i > 0 ? ch[i - 1].get() : nullptr;
            return i + 1 < ch.size() ? ch[i + 1].get() : nullptr;
        }
    }
    return nullptr;
}

void Engine::removeNode(Node* n) {
    Node* p = n->parent;
    if (!p) return;
    if (moCount > 0) {
        std::vector<Node*> rem{n};
        recordChildList(p, {}, rem, siblingOf(n, -1), siblingOf(n, 1));
    }
    if (n == writeAnchor) writeAnchor = siblingOf(n, -1) ? siblingOf(n, -1) : nullptr;
    std::unique_ptr<Node> u = takeOut(n);
    strengthen(n);
    bury(std::move(u));
    dirty_ = true;
}

bool Engine::insertNode(Node* parent, Node* child, Node* before, std::string& err) {
    if (parent->type == NodeType::Text || parent->type == NodeType::Comment) { err = "HierarchyRequestError"; return false; }
    if (child->type == NodeType::Document) { err = "HierarchyRequestError"; return false; }
    for (Node* a = parent; a; a = a->parent)
        if (a == child) { err = "HierarchyRequestError"; return false; }
    if (before && before->parent != parent) { err = "NotFoundError"; return false; }
    if (!depthOk(parent, child)) { err = "HierarchyRequestError"; return false; }
    if (child->isElement() && child->tag == "#fragment") {
        std::vector<Node*> kids;
        for (auto& c : child->children) kids.push_back(c.get());
        for (Node* k : kids)
            if (!insertNode(parent, k, before, err)) return false;
        return true;
    }
    if (before == child) before = siblingOf(child, 1);
    if (child->parent) {
        if (moCount > 0) {
            std::vector<Node*> rem{child};
            recordChildList(child->parent, {}, rem, siblingOf(child, -1), siblingOf(child, 1));
        }
        if (child == writeAnchor) writeAnchor = siblingOf(child, -1);
    }
    std::unique_ptr<Node> u = takeOut(child);
    if (!u) { err = "HierarchyRequestError"; return false; }
    auto& ch = parent->children;
    size_t idx = ch.size();
    if (before)
        for (size_t i = 0; i < ch.size(); i++)
            if (ch[i].get() == before) { idx = i; break; }
    u->parent = parent;
    ch.insert(ch.begin() + idx, std::move(u));
    strengthen(child);
    dirty_ = true;
    if (moCount > 0) {
        std::vector<Node*> add{child};
        recordChildList(parent, add, {}, idx > 0 ? ch[idx - 1].get() : nullptr,
                        idx + 1 < ch.size() ? ch[idx + 1].get() : nullptr);
    }
    if (isConnected(parent)) onConnected(child);
    return true;
}

static void collectConnected(Node* n, std::vector<Node*>& scripts, std::vector<Node*>& imgs) {
    if (n->isElement()) {
        if (n->tag == "script") scripts.push_back(n);
        else if (n->tag == "img" && n->hasAttr("src")) imgs.push_back(n);
        else if (n->tag == "link" && n->hasAttr("href")) {
            // <link rel=stylesheet|preload|modulepreload> dodany przez skrypt: strony (np. Next.js) czekają na
            // zdarzenie load, zanim pokażą treść. Arkusz pobiera i stosuje host przy następnym przeliczeniu stylów.
            std::string rel = toLower(n->attrOr("rel"));
            if (rel.find("stylesheet") != std::string::npos || rel.find("preload") != std::string::npos) imgs.push_back(n);
        }
    }
    for (auto& c : n->children) collectConnected(c.get(), scripts, imgs);
}

void Engine::onConnected(Node* subtree) {
    std::vector<Node*> scripts, imgs;
    collectConnected(subtree, scripts, imgs);
    for (Node* img : imgs) {
        JSValue w = wrap(img);   // opakowanie (hold) trzyma węzeł przy życiu do czasu zdarzenia
        queueTask([this, w]() { fireEvent(w, "load", "Event", "{}"); }, w);
    }
    for (Node* s : scripts) {
        if (startedScripts.count(s)) continue;
        if (!isConnected(s)) continue;
        executeScriptElement(s);
    }
}

void Engine::setAttr(Node* el, const std::string& name, const std::string& value) {
    const std::string* old = el->attr(name);
    if (moCount > 0) recordAttr(el, name, old);
    if (old && *old == value) return;
    el->setAttr(name, value);
    dirty_ = true;
    if (name == "src" && el->tag == "img") {
        JSValue w = wrap(el);
        queueTask([this, w]() { fireEvent(w, "load", "Event", "{}"); }, w);
    }
}

void Engine::removeAttr(Node* el, const std::string& name) {
    for (auto it = el->attrs.begin(); it != el->attrs.end(); ++it) {
        if (it->first == name) {
            if (moCount > 0) recordAttr(el, name, &it->second);
            el->attrs.erase(it);
            dirty_ = true;
            return;
        }
    }
}

void Engine::setText(Node* n, const std::string& text) {
    if (n->type == NodeType::Text || n->type == NodeType::Comment) {
        if (moCount > 0) recordText(n, n->text);
        n->text = text;
        dirty_ = true;
        return;
    }
    if (n->type == NodeType::Document) return;
    std::vector<Node*> removed;
    for (auto& c : n->children) removed.push_back(c.get());
    Node* added = nullptr;
    if (!text.empty()) added = createNode(NodeType::Text, text);
    if (moCount > 0 && (!removed.empty() || added)) {
        std::vector<Node*> add;
        if (added) add.push_back(added);
        recordChildList(n, add, removed, nullptr, nullptr);
    }
    for (Node* r : removed) {
        if (r == writeAnchor) writeAnchor = nullptr;
        auto u = takeOut(r);
        strengthen(r);
        bury(std::move(u));
    }
    if (added) {
        auto u = takeOut(added);
        u->parent = n;
        n->children.push_back(std::move(u));
    }
    dirty_ = true;
}

static void markScriptsStarted(Engine* e, Node* n) {
    if (n->is("script")) e->startedScripts.insert(n);
    for (auto& c : n->children) markScriptsStarted(e, c.get());
}

std::vector<std::unique_ptr<Node>> Engine::parseFragment(Node* context, const std::string& html,
                                                         std::vector<ScriptSource>* scripts) {
    std::string prefix = "<body>";
    const char* path[4] = {nullptr, nullptr, nullptr, nullptr};
    std::string ctag = context && context->isElement() ? context->tag : "";
    std::vector<std::unique_ptr<Node>> out;
    // Elementy z surowym tekstem: innerHTML to zwykły tekst, NIE HTML (np. script.innerHTML = "if(a<b)..." —
    // parsowanie jako HTML niszczyło kod skryptu i strony takie jak bbc.com przestawały działać).
    if (ctag == "script" || ctag == "style" || ctag == "textarea" || ctag == "title" || ctag == "xmp" ||
        ctag == "iframe" || ctag == "noembed" || ctag == "noframes" || ctag == "plaintext") {
        if (!html.empty()) {
            auto t = std::make_unique<Node>();
            t->type = NodeType::Text;
            t->text = html;
            out.push_back(std::move(t));
        }
        return out;
    }
    if (ctag == "tr") { prefix = "<body><table><tbody><tr>"; path[0] = "tr"; }
    else if (ctag == "tbody" || ctag == "thead" || ctag == "tfoot") { prefix = "<body><table><tbody>"; path[0] = "tbody"; }
    else if (ctag == "table") { prefix = "<body><table>"; path[0] = "table"; }
    else if (ctag == "select" || ctag == "optgroup") { prefix = "<body><select>"; path[0] = "select"; }
    std::unique_ptr<Document> d = parseHtml(prefix + html, doc.url);
    if (!d) return out;
    Node* container = d->body();
    if (container && path[0]) container = container->firstElement(path[0]);
    if (!container) return out;
    if (scripts) *scripts = d->scripts;
    for (auto& c : container->children) {
        c->parent = nullptr;
        markScriptsStarted(this, c.get());
        out.push_back(std::move(c));
    }
    container->children.clear();
    return out;
}

void Engine::replaceChildrenWithHtml(Node* el, const std::string& html) {
    std::vector<std::unique_ptr<Node>> nodes = parseFragment(el, html);
    std::vector<Node*> removed, added;
    for (auto& c : el->children) removed.push_back(c.get());
    for (auto& c : nodes) added.push_back(c.get());
    if (moCount > 0 && (!removed.empty() || !added.empty())) recordChildList(el, added, removed, nullptr, nullptr);
    for (Node* r : removed) {
        if (r == writeAnchor) writeAnchor = nullptr;
        auto u = takeOut(r);
        strengthen(r);
        bury(std::move(u));
    }
    for (auto& c : nodes) {
        c->parent = el;
        el->children.push_back(std::move(c));
    }
    dirty_ = true;
    if (isConnected(el))
        for (Node* a : added) onConnected(a);
}

std::unique_ptr<Node> Engine::cloneTree(const Node* n, bool deep) {
    auto c = std::make_unique<Node>();
    c->type = n->type == NodeType::Document ? NodeType::Element : n->type;
    c->tag = n->type == NodeType::Document ? "#fragment" : n->tag;
    c->text = n->text;
    c->attrs = n->attrs;
    if (n->form) c->form = std::make_unique<FormState>(*n->form);
    if (deep)
        for (auto& ch : n->children) c->appendChild(cloneTree(ch.get(), true));
    return c;
}

// ================================================================ rejestr mutacji

static JSValue nodesArray(Engine* e, const std::vector<Node*>& v) {
    JSValue arr = JS_NewArray(e->ctx);
    for (size_t i = 0; i < v.size(); i++) JS_SetPropertyUint32(e->ctx, arr, (uint32_t)i, e->wrap(v[i]));
    return arr;
}

void Engine::recordChildList(Node* target, const std::vector<Node*>& added, const std::vector<Node*>& removed,
                             Node* prev, Node* next) {
    JSValue a[8] = {JS_NewString(ctx, "childList"), wrap(target), JS_NULL, JS_NULL,
                    nodesArray(this, added), nodesArray(this, removed), wrap(prev), wrap(next)};
    JS_FreeValue(ctx, callHook(H_MUT, 8, a));
}

void Engine::recordAttr(Node* target, const std::string& name, const std::string* oldValue) {
    JSValue a[8] = {JS_NewString(ctx, "attributes"), wrap(target), newString(ctx, name),
                    oldValue ? newString(ctx, *oldValue) : JS_NULL, JS_NULL, JS_NULL, JS_NULL, JS_NULL};
    JS_FreeValue(ctx, callHook(H_MUT, 8, a));
}

void Engine::recordText(Node* target, const std::string& oldValue) {
    JSValue a[8] = {JS_NewString(ctx, "characterData"), wrap(target), JS_NULL, newString(ctx, oldValue),
                    JS_NULL, JS_NULL, JS_NULL, JS_NULL};
    JS_FreeValue(ctx, callHook(H_MUT, 8, a));
}

// ================================================================ natywne właściwości węzłów

enum NodeProp {
    P_nodeType, P_nodeName, P_nodeValue, P_textContent, P_parentNode, P_parentElement, P_firstChild, P_lastChild,
    P_previousSibling, P_nextSibling, P_childNodes, P_isConnected, P_ownerDocument, P_tagName, P_localName,
    P_innerHTML, P_outerHTML, P_children, P_childElementCount, P_firstElementChild, P_lastElementChild,
    P_nextElementSibling, P_previousElementSibling, P_value, P_checked, P_selectedIndex, P_attributes, P_data,
    P_length, P_defaultValue, P_defaultChecked, P_COUNT
};
static const char* const kPropNames[P_COUNT] = {
    "nodeType", "nodeName", "nodeValue", "textContent", "parentNode", "parentElement", "firstChild", "lastChild",
    "previousSibling", "nextSibling", "childNodes", "isConnected", "ownerDocument", "tagName", "localName",
    "innerHTML", "outerHTML", "children", "childElementCount", "firstElementChild", "lastElementChild",
    "nextElementSibling", "previousElementSibling", "value", "checked", "selectedIndex", "attributes", "data",
    "length", "defaultValue", "defaultChecked"};
static const bool kPropWritable[P_COUNT] = {
    false, false, true, true, false, false, false, false, false, false, false, false, false, false, false,
    true, true, false, false, false, false, false, false, true, true, true, false, true, false, true, true};

static bool isFragment(const Node* n) { return n->isElement() && n->tag == "#fragment"; }
static bool isRealElement(const Node* n) { return n->isElement() && n->tag != "#fragment"; }

static std::string upperTag(const std::string& t) {
    std::string s = t;
    for (auto& c : s) if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    return s;
}

static JSValue listArray(Engine* e, const std::vector<Node*>& v) {
    JSValue arr = nodesArray(e, v);
    auto it = e->protos.find("#nodelist");
    if (it != e->protos.end()) JS_SetPrototype(e->ctx, arr, it->second);
    return arr;
}

static Node* elemSibling(Node* n, int dir) {
    Node* p = n->parent;
    if (!p) return nullptr;
    auto& ch = p->children;
    size_t i = 0;
    for (; i < ch.size(); i++) if (ch[i].get() == n) break;
    if (dir > 0) {
        for (size_t j = i + 1; j < ch.size(); j++) if (isRealElement(ch[j].get())) return ch[j].get();
    } else {
        for (size_t j = i; j-- > 0;) if (isRealElement(ch[j].get())) return ch[j].get();
    }
    return nullptr;
}

static bool isFormValueEl(const Node* n) {
    return n->is("input") || n->is("textarea") || n->is("select") || n->is("option") || n->is("button") ||
           n->is("li") || n->is("data") || n->is("output") || n->is("param") || n->is("progress") || n->is("meter");
}

static JSValue nodeGet(JSContext* ctx, JSValueConst thisv, int, JSValueConst*, int magic) {
    Engine* e = engineOf(ctx);
    Node* n = e->thisNode(thisv);
    if (!n) return JS_EXCEPTION;
    switch (magic) {
        case P_nodeType:
            switch (n->type) {
                case NodeType::Text: return JS_NewInt32(ctx, 3);
                case NodeType::Comment: return JS_NewInt32(ctx, 8);
                case NodeType::Document: return JS_NewInt32(ctx, 9);
                default: return JS_NewInt32(ctx, isFragment(n) ? 11 : 1);
            }
        case P_nodeName:
            switch (n->type) {
                case NodeType::Text: return JS_NewString(ctx, "#text");
                case NodeType::Comment: return JS_NewString(ctx, "#comment");
                case NodeType::Document: return JS_NewString(ctx, "#document");
                default: return isFragment(n) ? JS_NewString(ctx, "#document-fragment") : newString(ctx, upperTag(n->tag));
            }
        case P_tagName:
            return isRealElement(n) ? newString(ctx, upperTag(n->tag)) : JS_UNDEFINED;
        case P_localName:
            return isRealElement(n) ? newString(ctx, n->tag) : JS_NULL;
        case P_nodeValue:
        case P_data:
            if (n->type == NodeType::Text || n->type == NodeType::Comment) return newString(ctx, n->text);
            return magic == P_data ? JS_UNDEFINED : JS_NULL;
        case P_length:
            if (n->type == NodeType::Text || n->type == NodeType::Comment) {
                // długość w jednostkach UTF-16
                int64_t len = 0;
                for (unsigned char c : n->text) {
                    if ((c & 0xC0) != 0x80) len += (c >= 0xF0) ? 2 : 1;
                }
                return JS_NewInt64(ctx, len);
            }
            if (n->is("select")) {
                std::vector<Node*> opts;
                collectOptions(n, opts);
                return JS_NewInt32(ctx, (int)opts.size());
            }
            if (n->is("form")) {
                std::vector<Node*> v;
                auto sel = parseSelector("input,select,textarea,button,fieldset,output,object");
                querySelectorAll(*sel, n, v, false);
                return JS_NewInt32(ctx, (int)v.size());
            }
            return JS_UNDEFINED;
        case P_textContent:
            if (n->type == NodeType::Document) return JS_NULL;
            return newString(ctx, n->type == NodeType::Comment ? n->text : n->textContent());
        case P_parentNode:
            return e->wrap(n->parent);
        case P_parentElement:
            return e->wrap(n->parent && isRealElement(n->parent) ? n->parent : nullptr);
        case P_firstChild:
            return e->wrap(n->children.empty() ? nullptr : n->children.front().get());
        case P_lastChild:
            return e->wrap(n->children.empty() ? nullptr : n->children.back().get());
        case P_previousSibling:
            return e->wrap(siblingOf(n, -1));
        case P_nextSibling:
            return e->wrap(siblingOf(n, 1));
        case P_childNodes: {
            std::vector<Node*> v;
            for (auto& c : n->children) v.push_back(c.get());
            return listArray(e, v);
        }
        case P_children: {
            std::vector<Node*> v;
            for (auto& c : n->children) if (isRealElement(c.get())) v.push_back(c.get());
            return listArray(e, v);
        }
        case P_childElementCount: {
            int k = 0;
            for (auto& c : n->children) if (isRealElement(c.get())) k++;
            return JS_NewInt32(ctx, k);
        }
        case P_firstElementChild:
            for (auto& c : n->children) if (isRealElement(c.get())) return e->wrap(c.get());
            return JS_NULL;
        case P_lastElementChild:
            for (size_t i = n->children.size(); i-- > 0;)
                if (isRealElement(n->children[i].get())) return e->wrap(n->children[i].get());
            return JS_NULL;
        case P_nextElementSibling:
            return e->wrap(elemSibling(n, 1));
        case P_previousElementSibling:
            return e->wrap(elemSibling(n, -1));
        case P_isConnected:
            return JS_NewBool(ctx, e->isConnected(n));
        case P_ownerDocument:
            return n->type == NodeType::Document ? JS_NULL : e->wrap(&e->doc);
        case P_innerHTML: {
            std::string s;
            if (n->is("template") || n->type == NodeType::Element || n->type == NodeType::Document) serializeChildren(n, s);
            return newString(ctx, s);
        }
        case P_outerHTML: {
            std::string s;
            serializeNode(n, s);
            return newString(ctx, s);
        }
        case P_value:
            if (!isRealElement(n) || !isFormValueEl(n)) return JS_UNDEFINED;
            return newString(ctx, elementValue(n));
        case P_defaultValue:
            if (n->is("textarea")) return newString(ctx, n->textContent());
            return isRealElement(n) ? newString(ctx, n->attrOr("value")) : JS_UNDEFINED;
        case P_checked:
            if (!n->is("input")) return JS_UNDEFINED;
            return JS_NewBool(ctx, elementChecked(n));
        case P_defaultChecked:
            return JS_NewBool(ctx, n->hasAttr("checked"));
        case P_selectedIndex:
            if (!n->is("select")) return JS_UNDEFINED;
            return JS_NewInt32(ctx, selectedIndex(n));
        case P_attributes: {
            if (!n->isElement()) return JS_NULL;
            JSValue arr = JS_NewArray(ctx);
            uint32_t i = 0;
            for (auto& a : n->attrs) {
                JSValue o = JS_NewObject(ctx);
                JS_SetPropertyStr(ctx, o, "name", newString(ctx, a.first));
                JS_SetPropertyStr(ctx, o, "localName", newString(ctx, a.first));
                JS_SetPropertyStr(ctx, o, "value", newString(ctx, a.second));
                JS_SetPropertyStr(ctx, o, "nodeValue", newString(ctx, a.second));
                JS_SetPropertyStr(ctx, o, "specified", JS_TRUE);
                JS_SetPropertyUint32(ctx, arr, i++, o);
            }
            auto it = e->protos.find("#nodelist");
            if (it != e->protos.end()) JS_SetPrototype(ctx, arr, it->second);
            return arr;
        }
    }
    return JS_UNDEFINED;
}

static JSValue nodeSet(JSContext* ctx, JSValueConst thisv, int argc, JSValueConst* argv, int magic) {
    Engine* e = engineOf(ctx);
    Node* n = e->thisNode(thisv);
    if (!n) return JS_EXCEPTION;
    JSValueConst v = argc > 0 ? argv[0] : JS_UNDEFINED;
    switch (magic) {
        case P_nodeValue:
        case P_data:
            if (n->type == NodeType::Text || n->type == NodeType::Comment)
                e->setText(n, JS_IsNull(v) ? std::string() : toStdString(ctx, v));
            return JS_UNDEFINED;
        case P_textContent:
            e->setText(n, JS_IsNull(v) || JS_IsUndefined(v) ? std::string() : toStdString(ctx, v));
            return JS_UNDEFINED;
        case P_innerHTML:
            if (n->type != NodeType::Element) return JS_UNDEFINED;
            e->replaceChildrenWithHtml(n, JS_IsNull(v) ? std::string() : toStdString(ctx, v));
            return JS_UNDEFINED;
        case P_outerHTML: {
            if (!isRealElement(n)) return JS_UNDEFINED;
            Node* p = n->parent;
            if (!p) return JS_UNDEFINED;
            if (p->type == NodeType::Document) return throwDom(ctx, "NoModificationAllowedError", "outerHTML");
            auto nodes = e->parseFragment(p, toStdString(ctx, v));
            std::string err;
            for (auto& c : nodes) {
                Node* raw = c.get();
                e->bury(std::move(c));
                e->insertNode(p, raw, n, err);
            }
            e->removeNode(n);
            return JS_UNDEFINED;
        }
        case P_value: {
            if (!isRealElement(n)) return JS_UNDEFINED;
            if (!isFormValueEl(n)) {
                JS_DefinePropertyValueStr(ctx, thisv, "value", JS_DupValue(ctx, v), JS_PROP_C_W_E);
                return JS_UNDEFINED;
            }
            std::string s = JS_IsNull(v) ? std::string() : toStdString(ctx, v);
            if (n->is("input") || n->is("textarea")) {
                std::string t = n->is("input") ? inputType(n) : "";
                if (t == "checkbox" || t == "radio") { e->setAttr(n, "value", s); return JS_UNDEFINED; }
                FormState& fs = formState(n);
                fs.value = s;
                fs.dirty = true;
            } else if (n->is("select")) {
                std::vector<Node*> opts;
                collectOptions(n, opts);
                FormState& fs = formState(n);
                fs.selected = -1;
                for (size_t i = 0; i < opts.size(); i++)
                    if (optionValue(opts[i]) == s) { fs.selected = (int)i; break; }
                fs.dirty = true;
            } else {
                e->setAttr(n, "value", s);
            }
            e->markDirty();
            return JS_UNDEFINED;
        }
        case P_defaultValue:
            if (n->is("textarea")) e->setText(n, toStdString(ctx, v));
            else if (isRealElement(n)) e->setAttr(n, "value", toStdString(ctx, v));
            return JS_UNDEFINED;
        case P_checked: {
            if (!n->is("input")) {
                JS_DefinePropertyValueStr(ctx, thisv, "checked", JS_DupValue(ctx, v), JS_PROP_C_W_E);
                return JS_UNDEFINED;
            }
            bool b = JS_ToBool(ctx, v) > 0;
            FormState& fs = formState(n);
            fs.checked = b;
            fs.dirty = true;
            if (b && inputType(n) == "radio") {
                std::string name = n->attrOr("name");
                Node* scope = findForm(n, &e->doc);
                if (!scope) { scope = n; while (scope->parent) scope = scope->parent; }
                if (!name.empty()) {
                    std::vector<Node*> radios;
                    auto sel = parseSelector("input");
                    querySelectorAll(*sel, scope, radios, false);
                    for (Node* r : radios) {
                        if (r == n || inputType(r) != "radio" || r->attrOr("name") != name) continue;
                        FormState& o = formState(r);
                        o.checked = false;
                        o.dirty = true;
                    }
                }
            }
            e->markDirty();
            return JS_UNDEFINED;
        }
        case P_defaultChecked:
            if (JS_ToBool(ctx, v) > 0) e->setAttr(n, "checked", "");
            else e->removeAttr(n, "checked");
            return JS_UNDEFINED;
        case P_selectedIndex: {
            if (!n->is("select")) return JS_UNDEFINED;
            int32_t i = -1;
            JS_ToInt32(ctx, &i, v);
            FormState& fs = formState(n);
            fs.selected = i;
            fs.dirty = true;
            e->markDirty();
            return JS_UNDEFINED;
        }
    }
    return JS_UNDEFINED;
}

// ================================================================ natywne metody węzłów

enum NodeMethod {
    M_appendChild, M_insertBefore, M_removeChild, M_replaceChild, M_cloneNode, M_contains, M_hasChildNodes,
    M_compareDocumentPosition, M_getRootNode, M_getAttribute, M_setAttribute, M_removeAttribute, M_hasAttribute,
    M_getAttributeNames, M_hasAttributes, M_querySelector, M_querySelectorAll, M_matches, M_closest,
    M_getElementsByTagName, M_getElementsByClassName, M_getElementById, M_insertAdjacentHTML, M_rect, M_options,
    M_normalize, M_isEqualNode, M_COUNT
};
static const char* const kMethodNames[M_COUNT] = {
    "appendChild", "insertBefore", "removeChild", "replaceChild", "cloneNode", "contains", "hasChildNodes",
    "compareDocumentPosition", "getRootNode", "getAttribute", "setAttribute", "removeAttribute", "hasAttribute",
    "getAttributeNames", "hasAttributes", "querySelector", "querySelectorAll", "matches", "closest",
    "getElementsByTagName", "getElementsByClassName", "getElementById", "insertAdjacentHTML", "__rect", "__options",
    "normalize", "isEqualNode"};
static const int kMethodArgs[M_COUNT] = {1, 2, 1, 2, 1, 1, 0, 1, 0, 1, 2, 1, 1, 0, 0, 1, 1, 1, 1, 1, 1, 1, 2, 0, 0, 0, 1};

static std::string attrName(JSContext* ctx, JSValueConst v) { return toLower(toStdString(ctx, v)); }

static void allElements(Node* n, std::vector<Node*>& out, const std::string& tag) {
    for (auto& c : n->children) {
        if (isRealElement(c.get()) && (tag == "*" || c->tag == tag)) out.push_back(c.get());
        allElements(c.get(), out, tag);
    }
}

static Node* findById(Node* n, const std::string& id) {
    for (auto& c : n->children) {
        if (c->isElement()) {
            const std::string* v = c->attr("id");
            if (v && *v == id) return c.get();
        }
        if (Node* f = findById(c.get(), id)) return f;
    }
    return nullptr;
}

static bool equalNodes(const Node* a, const Node* b) {
    if (a->type != b->type || a->tag != b->tag || a->text != b->text || a->attrs.size() != b->attrs.size() ||
        a->children.size() != b->children.size())
        return false;
    for (auto& at : a->attrs) {
        const std::string* v = b->attr(at.first);
        if (!v || *v != at.second) return false;
    }
    for (size_t i = 0; i < a->children.size(); i++)
        if (!equalNodes(a->children[i].get(), b->children[i].get())) return false;
    return true;
}

static JSValue nodeMethod(JSContext* ctx, JSValueConst thisv, int argc, JSValueConst* argv, int magic) {
    Engine* e = engineOf(ctx);
    Node* n = e->thisNode(thisv);
    if (!n) return JS_EXCEPTION;
    auto arg = [&](int i) -> JSValueConst { return i < argc ? argv[i] : JS_UNDEFINED; };
    std::string err;
    switch (magic) {
        case M_appendChild:
        case M_insertBefore: {
            Node* c = e->unwrap(arg(0));
            if (!c) return JS_ThrowTypeError(ctx, "parameter 1 is not of type 'Node'");
            Node* before = nullptr;
            if (magic == M_insertBefore && !JS_IsNull(arg(1)) && !JS_IsUndefined(arg(1))) {
                before = e->unwrap(arg(1));
                if (!before) return JS_ThrowTypeError(ctx, "parameter 2 is not of type 'Node'");
            }
            if (!e->insertNode(n, c, before, err)) return throwDom(ctx, err.c_str(), "insert");
            return JS_DupValue(ctx, arg(0));
        }
        case M_removeChild: {
            Node* c = e->unwrap(arg(0));
            if (!c || c->parent != n) return throwDom(ctx, "NotFoundError", "The node to be removed is not a child of this node.");
            e->removeNode(c);
            return JS_DupValue(ctx, arg(0));
        }
        case M_replaceChild: {
            Node* nw = e->unwrap(arg(0));
            Node* old = e->unwrap(arg(1));
            if (!nw || !old || old->parent != n) return throwDom(ctx, "NotFoundError", "replaceChild");
            if (nw == old) return JS_DupValue(ctx, arg(1));
            if (!e->insertNode(n, nw, old, err)) return throwDom(ctx, err.c_str(), "replaceChild");
            e->removeNode(old);
            return JS_DupValue(ctx, arg(1));
        }
        case M_cloneNode: {
            bool deep = JS_ToBool(ctx, arg(0)) > 0;
            auto c = e->cloneTree(n, deep);
            Node* raw = c.get();
            e->bury(std::move(c));
            return e->wrap(raw);
        }
        case M_contains: {
            Node* o = e->unwrap(arg(0));
            for (; o; o = o->parent) if (o == n) return JS_TRUE;
            return JS_FALSE;
        }
        case M_hasChildNodes:
            return JS_NewBool(ctx, !n->children.empty());
        case M_compareDocumentPosition: {
            Node* o = e->unwrap(arg(0));
            if (!o) return JS_ThrowTypeError(ctx, "not a Node");
            if (o == n) return JS_NewInt32(ctx, 0);
            std::vector<Node*> a, b;
            for (Node* x = n; x; x = x->parent) a.push_back(x);
            for (Node* x = o; x; x = x->parent) b.push_back(x);
            if (a.back() != b.back()) return JS_NewInt32(ctx, 1 | 32 | (n < o ? 4 : 2));
            for (Node* x : b) if (x == n) return JS_NewInt32(ctx, 16 | 4);   // o jest potomkiem
            for (Node* x : a) if (x == o) return JS_NewInt32(ctx, 8 | 2);    // o jest przodkiem
            size_t i = a.size() - 1, j = b.size() - 1;
            while (a[i - 1] == b[j - 1]) { i--; j--; }
            Node* common = a[i];
            Node* ca = a[i - 1];
            Node* cb = b[j - 1];
            for (auto& c : common->children) {
                if (c.get() == ca) return JS_NewInt32(ctx, 4);
                if (c.get() == cb) return JS_NewInt32(ctx, 2);
            }
            return JS_NewInt32(ctx, 0);
        }
        case M_getRootNode: {
            Node* r = n;
            while (r->parent) r = r->parent;
            return e->wrap(r);
        }
        case M_getAttribute: {
            if (!n->isElement()) return JS_NULL;
            const std::string* v = n->attr(attrName(ctx, arg(0)));
            return v ? newString(ctx, *v) : JS_NULL;
        }
        case M_setAttribute: {
            if (!n->isElement()) return JS_UNDEFINED;
            std::string name = attrName(ctx, arg(0));
            if (name.empty() || name.find_first_of(" \t\n\"'<>/=") != std::string::npos)
                return throwDom(ctx, "InvalidCharacterError", "Invalid attribute name");
            e->setAttr(n, name, toStdString(ctx, arg(1)));
            return JS_UNDEFINED;
        }
        case M_removeAttribute:
            if (n->isElement()) e->removeAttr(n, attrName(ctx, arg(0)));
            return JS_UNDEFINED;
        case M_hasAttribute:
            return JS_NewBool(ctx, n->isElement() && n->hasAttr(attrName(ctx, arg(0))));
        case M_hasAttributes:
            return JS_NewBool(ctx, !n->attrs.empty());
        case M_getAttributeNames: {
            JSValue arr = JS_NewArray(ctx);
            uint32_t i = 0;
            for (auto& a : n->attrs) JS_SetPropertyUint32(ctx, arr, i++, newString(ctx, a.first));
            return arr;
        }
        case M_querySelector:
        case M_querySelectorAll:
        case M_matches:
        case M_closest: {
            std::string text = toStdString(ctx, arg(0));
            auto sel = parseSelector(text);
            if (!sel) return throwDom(ctx, "SyntaxError", ("'" + text + "' is not a valid selector").c_str());
            if (magic == M_matches) return JS_NewBool(ctx, isRealElement(n) && matchesSelector(*sel, n, n));
            if (magic == M_closest) {
                for (Node* x = n; x; x = x->parent)
                    if (isRealElement(x) && matchesSelector(*sel, x, n)) return e->wrap(x);
                return JS_NULL;
            }
            std::vector<Node*> out;
            querySelectorAll(*sel, n, out, magic == M_querySelector);
            if (magic == M_querySelector) return e->wrap(out.empty() ? nullptr : out[0]);
            return listArray(e, out);
        }
        case M_getElementsByTagName: {
            std::vector<Node*> out;
            allElements(n, out, toLower(toStdString(ctx, arg(0))));
            return listArray(e, out);
        }
        case M_getElementsByClassName: {
            std::string s = toStdString(ctx, arg(0));
            std::vector<std::string> cls;
            size_t i = 0;
            while (i < s.size()) {
                while (i < s.size() && std::strchr(" \t\n\r\f", s[i])) i++;
                size_t j = i;
                while (j < s.size() && !std::strchr(" \t\n\r\f", s[j])) j++;
                if (j > i) cls.push_back(s.substr(i, j - i));
                i = j;
            }
            std::vector<Node*> all, out;
            if (!cls.empty()) allElements(n, all, "*");
            for (Node* x : all) {
                bool ok = true;
                for (auto& c : cls) if (!x->hasClass(c)) { ok = false; break; }
                if (ok) out.push_back(x);
            }
            return listArray(e, out);
        }
        case M_getElementById:
            return e->wrap(findById(n, toStdString(ctx, arg(0))));
        case M_insertAdjacentHTML: {
            std::string pos = toLower(toStdString(ctx, arg(0)));
            std::string html = toStdString(ctx, arg(1));
            Node* parent;
            Node* before;
            if (pos == "beforebegin") { parent = n->parent; before = n; }
            else if (pos == "afterbegin") { parent = n; before = n->children.empty() ? nullptr : n->children[0].get(); }
            else if (pos == "beforeend") { parent = n; before = nullptr; }
            else if (pos == "afterend") { parent = n->parent; before = siblingOf(n, 1); }
            else return throwDom(ctx, "SyntaxError", "insertAdjacentHTML: invalid position");
            if (!parent || parent->type == NodeType::Document)
                return throwDom(ctx, "NoModificationAllowedError", "insertAdjacentHTML");
            auto nodes = e->parseFragment(parent, html);
            for (auto& c : nodes) {
                Node* raw = c.get();
                e->bury(std::move(c));
                e->insertNode(parent, raw, before, err);
            }
            return JS_UNDEFINED;
        }
        case M_rect: {
            float x = 0, y = 0, w = 0, h = 0;
            if (!isRealElement(n) || !e->isConnected(n) || !e->host.elementRect(n, x, y, w, h)) return JS_NULL;
            JSValue arr = JS_NewArray(ctx);
            JS_SetPropertyUint32(ctx, arr, 0, JS_NewFloat64(ctx, x));
            JS_SetPropertyUint32(ctx, arr, 1, JS_NewFloat64(ctx, y));
            JS_SetPropertyUint32(ctx, arr, 2, JS_NewFloat64(ctx, w));
            JS_SetPropertyUint32(ctx, arr, 3, JS_NewFloat64(ctx, h));
            return arr;
        }
        case M_options: {
            std::vector<Node*> opts;
            collectOptions(n, opts);
            return listArray(e, opts);
        }
        case M_normalize:
            return JS_UNDEFINED;
        case M_isEqualNode: {
            Node* o = e->unwrap(arg(0));
            return JS_NewBool(ctx, o && equalNodes(n, o));
        }
    }
    return JS_UNDEFINED;
}

/// Instaluje natywne właściwości i metody na prototypie Node (wołane z preludium).
void installNodeNatives(JSContext* ctx, JSValueConst proto) {
    for (int i = 0; i < P_COUNT; i++) {
        JSAtom atom = JS_NewAtom(ctx, kPropNames[i]);
        JSValue g = JS_NewCFunctionMagic(ctx, nodeGet, kPropNames[i], 0, JS_CFUNC_generic_magic, i);
        JSValue s = kPropWritable[i] ? JS_NewCFunctionMagic(ctx, nodeSet, kPropNames[i], 1, JS_CFUNC_generic_magic, i)
                                     : JS_UNDEFINED;
        JS_DefinePropertyGetSet(ctx, proto, atom, g, s, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
        JS_FreeAtom(ctx, atom);
    }
    for (int i = 0; i < M_COUNT; i++) {
        JS_DefinePropertyValueStr(ctx, proto, kMethodNames[i],
                                  JS_NewCFunctionMagic(ctx, nodeMethod, kMethodNames[i], kMethodArgs[i],
                                                       JS_CFUNC_generic_magic, i),
                                  JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE);
    }
}

// Nazwany dostęp do kontrolek formularza: form.q, form[0] (jak w przeglądarkach).
static int nodeGetOwnProperty(JSContext* ctx, JSPropertyDescriptor* desc, JSValueConst obj, JSAtom prop) {
    Engine* e = engineOf(ctx);
    Wrap* w = (Wrap*)JS_GetOpaque(obj, e->nodeClass);
    if (!w || !w->node || !w->node->is("form")) return 0;
    const char* cs = JS_AtomToCString(ctx, prop);
    if (!cs) { JS_FreeValue(ctx, JS_GetException(ctx)); return 0; }
    std::string name(cs);
    JS_FreeCString(ctx, cs);
    if (name.empty()) return 0;
    auto sel = parseSelector("input,select,textarea,button,fieldset,output,object");
    std::vector<Node*> ctrls;
    querySelectorAll(*sel, w->node, ctrls, false);
    Node* found = nullptr;
    bool numeric = name.find_first_not_of("0123456789") == std::string::npos;
    if (numeric) {
        size_t i = std::strtoul(name.c_str(), nullptr, 10);
        if (i < ctrls.size()) found = ctrls[i];
    } else {
        for (Node* c : ctrls) {
            const std::string* n = c->attr("name");
            const std::string* id = c->attr("id");
            if ((n && *n == name) || (id && *id == name)) { found = c; break; }
        }
    }
    if (!found) return 0;
    if (desc) {
        desc->flags = JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE | JS_PROP_WRITABLE;
        desc->value = e->wrap(found);
        desc->getter = JS_UNDEFINED;
        desc->setter = JS_UNDEFINED;
    }
    return 1;
}

bool registerNodeClass(Engine* e) {
    static const JSClassExoticMethods exotic = [] {   // inicjalizacja bezpieczna wątkowo (C++11)
        JSClassExoticMethods m;
        std::memset(&m, 0, sizeof(m));
        m.get_own_property = nodeGetOwnProperty;
        return m;
    }();
    JSClassDef def;
    std::memset(&def, 0, sizeof(def));
    def.class_name = "Node";
    def.finalizer = nodeFinalizer;
    def.gc_mark = nodeMark;
    def.exotic = const_cast<JSClassExoticMethods*>(&exotic);
    JS_NewClassID(e->rt, &e->nodeClass);
    return JS_NewClass(e->rt, e->nodeClass, &def) == 0;
}

}  // namespace jsi
}  // namespace gm
