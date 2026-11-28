// CZO — strona w karcie: DOM, opcjonalny JavaScript, style i układ na „wątku strony” (kolejka szeregowa).
//
// Zasada: WSZYSTKO, co dotyka DOM (parser, JS, computeStyles, layout, stan formularzy), dzieje się na Strand strony.
// Wątek UI dostaje niezmienne PageFrame (LayoutResult + stan kontrolek) i nigdy nie czyta DOM. Wskaźniki Node*
// z ramki służą UI tylko jako identyfikatory, odsyłane z powrotem do strony razem z numerem ramki.
#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "app/images.h"
#include "app/tasks.h"
#include "gm/dom.h"
#include "gm/js.h"
#include "gm/layout.h"
#include "gm/style.h"

namespace app {

/// Stan kontrolki formularza w chwili zbudowania ramki (równoległy do LayoutResult::controls).
struct ControlState {
    std::string value;
    bool checked = false;
    int selected = 0;
    bool disabled = false, readonly = false;
    int maxLength = -1;
};

struct PageFrame {
    uint64_t id = 0;                                  // numer układu (stan formularzy nie zmienia numeru)
    std::shared_ptr<const gm::LayoutResult> layout;
    std::vector<ControlState> states;
    std::string title;
};

/// Informacje dostarczane z pierwszą ramką dokumentu.
struct FirstInfo {
    std::string faviconUrl, metaRefresh;
    bool jsOnly = false;        // strona prawie pusta bez JS, a ma skrypty
    bool hasScripts = false;
};

struct NavRequest {
    std::string url;
    bool replace = false;
    bool fromInternal = false;
    std::string method = "GET", body, contentType;
    int target = 0;             // 0 = ta karta, 1 = nowa karta (aktywna), 2 = nowa karta w tle
};

class PageCtx;

/// Wywołania zwrotne do okna — zawsze na wątku UI.
class PageUi {
public:
    virtual ~PageUi() = default;
    virtual void pageFrame(PageCtx* p, std::shared_ptr<const PageFrame> frame, const FirstInfo* first) = 0;
    virtual void pageNavigate(PageCtx* p, const NavRequest& nav) = 0;
    virtual void pageOpenWindow(PageCtx* p, const std::string& url) = 0;
    virtual void pageScrollTo(PageCtx* p, float y) = 0;
    /// alert (confirm=false) / confirm (true). Zwraca wynik confirm.
    virtual bool pageDialog(PageCtx* p, const std::string& message, bool confirm) = 0;
};
void setPageUi(PageUi* ui);

struct PageSetup {
    int tabId = 0;
    uint64_t navId = 0;
    std::string url;
    bool priv = false;
    bool internal = false;      // czo:// (zaufane akcje, nigdy JS)
    bool wrapper = false;       // otoczka tekstu/obrazka (bez JS, bez favicony)
    bool jsEnabled = false;     // ustawienia pozwalają na JS dla tego hosta
    float viewportW = 1280, viewportH = 800, scrollY = 0;
};

class PageHost;

class PageCtx : public std::enable_shared_from_this<PageCtx> {
public:
    static std::shared_ptr<PageCtx> create(const PageSetup& s);
    ~PageCtx();

    /// Parsuje HTML i buduje pierwszą ramkę (na wątku strony).
    void start(std::shared_ptr<std::string> html);

    // ---- wywołania z UI (wszystkie asynchroniczne)
    void setViewport(float vw, float vh);
    void setScroll(float y);
    void imagesChanged();
    void clickLink(uint64_t frameId, gm::Node* el, float x, float y, const NavRequest& def);
    /// Kliknięcie poza linkiem i kontrolką (tylko gdy działa JS): zdarzenie trafia do najmniejszego elementu pod kursorem.
    void clickAt(float x, float y);
    void clickControl(uint64_t frameId, gm::Node* el, gm::ControlKind kind, float x, float y);
    void setValue(uint64_t frameId, gm::Node* el, const std::string& value);
    void selectOption(uint64_t frameId, gm::Node* el, int index);
    void submit(uint64_t frameId, gm::Node* el, bool fromEnter);
    void ackFrame(uint64_t frameId);
    void shutdown();

    int tabId() const { return setup_.tabId; }
    uint64_t navId() const { return setup_.navId; }
    const std::string& url() const { return setup_.url; }
    bool internal() const { return setup_.internal; }
    bool priv() const { return setup_.priv; }
    bool jsActive() const { return jsActive_; }
    size_t jsMemory() const { return jsMem_; }
    static size_t totalJsMemory();

private:
    friend class PageHost;
    explicit PageCtx(const PageSetup& s);

    // ---- wątek strony
    void build(std::string html);
    void layoutNow(bool restyle, bool first);
    /// Arkusze z bieżącego DOM (po zmianach JS): <style> i <link rel=stylesheet> w kolejności dokumentu.
    void collectLiveSheets(std::vector<gm::StyleSheetInput>& out);
    void scheduleRelayout(bool restyle, int minIntervalMs);
    void scheduleRun(int64_t delayMs);
    void afterJs();
    void publishStates();
    void maybeCollect();
    bool valid(uint64_t frameId) const { return frameId >= lastCollect_; }
    std::vector<ControlState> buildStates(const gm::LayoutResult& L);
    void post(std::function<void()> fn);
    void postDelayed(int64_t ms, std::function<void()> fn);
    void toUi(std::function<void(PageUi*)> fn);

    PageSetup setup_;
    std::string host_;
    std::shared_ptr<Strand> strand_;
    std::atomic<bool> closed_{false};
    std::atomic<bool> jsActive_{false};
    std::atomic<size_t> jsMem_{0};
    std::atomic<float> vw_{1280}, vh_{800}, scroll_{0};

    // tylko wątek strony
    std::unique_ptr<gm::Document> doc_;
    std::vector<gm::StyleSheetInput> sheets_;
    uint64_t forcedWindow_ = 0;   // wymuszone układy z getBoundingClientRect (limit na sekundę)
    int forcedCount_ = 0;
    bool inForcedLayout_ = false;
    std::string extraCss_;
    std::unique_ptr<PageHost> host_impl_;
    std::unique_ptr<gm::ScriptEngine> js_;
    std::shared_ptr<const PageFrame> frame_;   // ostatnia opublikowana ramka
    std::unordered_map<gm::Node*, gm::Rect> rects_;
    ImageRequestCtx imgCtx_;
    uint64_t frameCounter_ = 0, acked_ = 0, lastCollect_ = 0;
    float layoutW_ = 0, layoutH_ = 0;
    bool stylesDone_ = false;
    bool relayoutScheduled_ = false, pendingRestyle_ = false;
    uint64_t lastLayoutMs_ = 0;
    bool runScheduled_ = false;
    uint64_t runDue_ = 0, runToken_ = 0;
    bool scrollEventPending_ = false;
    int dialogs_ = 0;
};

}  // namespace app
