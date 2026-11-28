// CZO Engine — moduł JavaScript: wspólne deklaracje (tylko dla src/js).
#pragma once
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "gm/dom.h"
#include "gm/js.h"

extern "C" {
#include "quickjs.h"
}

namespace gm {
namespace jsi {

class Engine;

/// Obiekt-opakowanie węzła (opaque klasy "Node"). Node::scriptData wskazuje na Wrap.
struct Wrap {
    Node* node = nullptr;
    Engine* eng = nullptr;
    JSValue self = JS_UNDEFINED;     // wskaźnik na obiekt JS (licznik trzymamy tylko gdy strong)
    bool strong = true;              // silna referencja z tablicy silnika (węzeł w drzewie / niedawno zmieniony)
    JSValue groupRoot = JS_UNDEFINED;   // grupa odłączonego poddrzewa: członek -> korzeń
    std::vector<JSValue> members;       // korzeń grupy -> członkowie
};

// ---------------------------------------------------------------- selektory (js_selector.cpp)
struct SelectorList;
/// Parsuje selektor (z pamięcią podręczną). nullptr = błąd składni.
std::shared_ptr<SelectorList> parseSelector(const std::string& text);
bool matchesSelector(const SelectorList& sel, Node* el, Node* scope);
void querySelectorAll(const SelectorList& sel, Node* root, std::vector<Node*>& out, bool firstOnly);

// ---------------------------------------------------------------- pomocnicze DOM (js_dom.cpp)
bool isVoidTag(const std::string& tag);
void serializeChildren(const Node* n, std::string& out);
void serializeNode(const Node* n, std::string& out);
std::string elementValue(Node* el);
bool elementChecked(Node* el);
int selectedIndex(Node* el);
void collectOptions(Node* sel, std::vector<Node*>& out);
FormState& formState(Node* el);

extern const char* const kPrelude;

int64_t nowMs();
double nowHiRes();

enum class Kind : uint8_t { Element, Text, Comment, Document, Fragment };

/// Silnik (implementacja ScriptEngine).
class Engine : public ScriptEngine {
public:
    Engine(Document& doc, JsHost& host, const JsOptions& opt);
    ~Engine() override;
    bool init();

    // ScriptEngine
    void runScripts() override;
    int64_t runPending() override;
    void onFetchComplete(uint64_t requestId, const HttpResponse& resp) override;
    bool dispatchClick(Node* target, float x, float y) override;
    bool dispatchKey(Node* target, const std::string& type, const std::string& key) override;
    void dispatchInput(Node* control) override;
    bool dispatchSubmit(Node* form) override;
    void dispatchScroll() override;
    void dispatchResize() override;
    bool takeDirty() override { bool d = dirty_; dirty_ = false; return d; }
    void collectDetached() override;
    size_t memoryUsage() override;

    // --- dla wiązań
    Document& doc;
    JsHost& host;
    JsOptions opt;
    JSRuntime* rt = nullptr;
    JSContext* ctx = nullptr;
    JSClassID nodeClass = 0;

    JSValue wrap(Node* n);                 // nowa referencja (JS_NULL dla nullptr)
    Node* unwrap(JSValueConst v);          // nullptr gdy to nie węzeł
    Node* thisNode(JSValueConst v);        // jak unwrap, ale rzuca TypeError (zwraca nullptr; wyjątek w ctx)
    void releaseWrap(Wrap* w);             // z finalizatora

    // drzewo
    Node* createNode(NodeType t, const std::string& tagOrText);
    bool insertNode(Node* parent, Node* child, Node* before, std::string& err);   // false + err
    std::unique_ptr<Node> takeOut(Node* n);   // odłącza od rodzica albo z cmentarza (bez zapisu w cmentarzu)
    void removeNode(Node* n);                 // odłącza od rodzica do cmentarza
    void bury(std::unique_ptr<Node> n);
    void setAttr(Node* el, const std::string& name, const std::string& value);
    void removeAttr(Node* el, const std::string& name);
    void setText(Node* n, const std::string& text);   // Text/Comment: dane; Element: textContent
    void replaceChildrenWithHtml(Node* el, const std::string& html);
    std::vector<std::unique_ptr<Node>> parseFragment(Node* context, const std::string& html,
                                                     std::vector<ScriptSource>* scripts = nullptr);
    std::unique_ptr<Node> cloneTree(const Node* n, bool deep);
    bool isConnected(const Node* n) const;
    void markDirty() { dirty_ = true; }
    void strengthen(Node* subtree);           // silne referencje do opakowań w poddrzewie
    void onConnected(Node* subtree);          // wstawione do dokumentu: skrypty, obrazy

    // obserwatory mutacji
    int moCount = 0;
    void recordChildList(Node* target, const std::vector<Node*>& added, const std::vector<Node*>& removed,
                         Node* prev, Node* next);
    void recordAttr(Node* target, const std::string& name, const std::string* oldValue);
    void recordText(Node* target, const std::string& oldValue);

    // wykonywanie
    JSValue callHook(int hook, int argc, JSValue* argv);     // zwraca wynik (do zwolnienia)
    void callFunction(JSValueConst fn, JSValueConst thisVal, int argc, JSValueConst* argv);
    bool evalScript(const std::string& code, const std::string& url, bool module);
    void reportException();
    void drainMicrotasks();
    void beginTask();
    void endTask();
    bool timedOut() const;
    struct Task { std::function<void()> fn; JSValue hold; };   // hold: wartość JS trzymana do wykonania
    void queueTask(std::function<void()> fn, JSValue hold = JS_UNDEFINED);
    void scheduleRun(int64_t delay);
    void executeScriptElement(Node* el);       // skrypt wstawiony przez JS
    void documentWrite(const std::string& html);
    std::string baseUrl() const { return doc.baseUrl.empty() ? doc.url : doc.baseUrl; }
    bool fireEvent(JSValueConst target, const char* type, const char* ctor, const std::string& initJson);
    bool fireEvent(Node* target, const char* type, const char* ctor, const std::string& initJson);   // nullptr = window
    void runOneScript(Node* el, const std::string& src, const std::string& inlineCode, bool module);
    void scrubBeforeFree(Node* n);
    void groupSubtree(Node* root);
    static size_t treeDepth(const Node* n);
    static size_t subtreeHeight(const Node* n);
    bool depthOk(Node* parent, Node* child);

    // timery
    struct Timer {
        int id;
        int64_t due;
        int64_t interval;   // -1 = jednorazowy
        uint64_t seq;
        JSValue fn;
        std::vector<JSValue> args;
    };
    std::map<int, Timer> timers;
    int nextTimerId = 1;
    uint64_t timerSeq = 0;
    struct Raf { int id; JSValue fn; };
    std::vector<Raf> rafs;
    int64_t lastRaf = 0;

    // fetch
    struct PendingFetch { JSValue cb; bool cross; std::string origin; };
    std::unordered_map<uint64_t, PendingFetch> fetches;
    uint64_t nextFetchId = 1;

    std::vector<std::pair<JSValue, JSValue>> rejections;   // (obietnica, powód) — nieobsłużone
    void reportRejections();
    std::unordered_set<Node*> startedScripts;
    std::vector<std::unique_ptr<Document>> extraDocs;   // DOMParser / createHTMLDocument
    std::deque<Task> tasks;
    Node* currentScript = nullptr;
    Node* writeAnchor = nullptr;     // document.write: wstawianie za tym węzłem
    bool parsing = false;
    /// Import maps (<script type="importmap">): specyfikator lub prefiks (kończy się "/") -> adres absolutny
    std::vector<std::pair<std::string, std::string>> importMap;
    void addImportMap(const std::string& json);
    std::string mapSpecifier(const std::string& spec, const std::string& base) const;
    bool userGesture = false;
    std::unordered_map<std::string, JSValue> protos;   // tag / "#text" ... -> prototyp

    // haki z preludium
    enum Hook { H_FIRE, H_MUT, H_READY, H_CLICK, H_COUNT };
    JSValue hooks[H_COUNT];

private:
    friend struct Natives;
    bool dirty_ = false;
    int depth_ = 0;
    int64_t deadline_ = 0;
    bool inRunPending_ = false;
    bool destroying_ = false;
    std::unordered_map<Node*, std::unique_ptr<Node>> graveyard_;
    std::unordered_set<Wrap*> wraps_;
    void freeSubtreeRefs(Node* n);
    void installNatives(JSValue G);
    void runTimers();
    void runRafs();
};

Engine* engineOf(JSContext* ctx);
std::string toStdString(JSContext* ctx, JSValueConst v);
JSValue newString(JSContext* ctx, const std::string& s);

}  // namespace jsi
}  // namespace gm
