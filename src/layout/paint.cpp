// CZO Engine — layout: generowanie listy rysowania, linków, kontrolek, kotwic; pozycjonowanie absolutne.
#include <algorithm>
#include <unordered_map>
#include <deque>
#include <cstdio>
#include <cstdlib>
#include "layout_internal.h"

namespace gm {
namespace lay {

namespace {

struct CBRec {
    Rect r;
    size_t clipDepth;
    bool fixed;
};

struct Layer {
    Box* b;
    float ox, oy;      // abs: static position; others: border-box origin
    Rect cb;
    bool abs;
    bool fixed;
    bool hasClip;
    Rect clip;
    float opacity;
    int z;
    int ez;        // efektywny z-index (kontekst nakładania przodka); decyduje o kolejności rysowania warstw
};

static Rect intersect(const Rect& a, const Rect& b) {
    float x0 = fmax2(a.x, b.x), y0 = fmax2(a.y, b.y);
    float x1 = fmin2(a.right(), b.right()), y1 = fmin2(a.bottom(), b.bottom());
    // bez pos0(): ono przycina do kMax (1e6), a przycięcie „tylko w pionie” ma szerokość 2e6 — po przycięciu
    // prostokąt kończył się na x=0 i ukrywał całą stronę (np. onet.pl z overflow-y:hidden na kontenerze)
    return Rect{x0, y0, x1 > x0 ? x1 - x0 : 0.f, y1 > y0 ? y1 - y0 : 0.f};
}

struct Painter {
    Ctx& c;
    LayoutResult& out;
    std::vector<DLItem>* items;
    std::vector<Layer> pending;
    std::vector<Rect> clips;
    std::vector<CBRec> cbs;
    float opacity = 1;
    bool fixed = false;
    bool inLayer = false;   // rysujemy właśnie warstwę (zagnieżdżone warstwy dziedziczą jej kontekst)
    int curEz = 0;          // efektywny z-index bieżącej warstwy
    bool curCtx = false;    // bieżąca warstwa tworzy kontekst nakładania (z-index != auto/0)
    const Box* propagated = nullptr;
    float maxR = 0, maxB = 0;
    std::unordered_map<const Node*, std::string> hrefCache;
    std::unordered_map<const Node*, size_t> rectIndex;

    Painter(Ctx& cc, LayoutResult& o) : c(cc), out(o), items(&o.items) {}

    void extent(const Rect& r) {
        if (fixed || !clips.empty()) return;
        if (r.w <= 0 && r.h <= 0) return;
        maxR = fmax2(maxR, r.right());
        maxB = fmax2(maxB, r.bottom());
    }

    DLItem& add(DLType t, const Rect& r) {
        items->emplace_back();
        DLItem& it = items->back();
        it.type = t;
        it.rect = r;
        it.opacity = opacity;
        it.fixed = fixed;
        if (t != DLType::PushClip && t != DLType::PopClip) extent(r);
        return it;
    }

    void elementRect(const Node* n, const Rect& r) {
        if (!c.collectRects || !n || n->type != NodeType::Element) return;
        auto it = rectIndex.find(n);
        if (it == rectIndex.end()) {
            rectIndex.emplace(n, out.elementRects.size());
            out.elementRects.push_back({const_cast<Node*>(n), r});
        } else {
            Rect& u = out.elementRects[it->second].second;
            float x0 = fmin2(u.x, r.x), y0 = fmin2(u.y, r.y);
            float x1 = fmax2(u.right(), r.right()), y1 = fmax2(u.bottom(), r.bottom());
            u = Rect{x0, y0, x1 - x0, y1 - y0};
        }
    }

    void addLink(Node* a, const Rect& r) {
        if (!a || r.w <= 0 || r.h <= 0) return;
        if (!out.links.empty()) {
            LinkArea& l = out.links.back();
            if (l.element == a && fabsf(l.rect.y - r.y) < 0.5f && fabsf(l.rect.h - r.h) < 0.5f &&
                r.x <= l.rect.right() + 1.f && r.right() >= l.rect.x - 1.f) {
                float x0 = fmin2(l.rect.x, r.x), x1 = fmax2(l.rect.right(), r.right());
                l.rect.x = x0;
                l.rect.w = x1 - x0;
                return;
            }
        }
        LinkArea la;
        la.rect = r;
        la.element = a;
        auto it = hrefCache.find(a);
        if (it == hrefCache.end()) it = hrefCache.emplace(a, resolveUrlLocal(c.baseUrl, a->attrOr("href"))).first;
        la.href = it->second;
        la.target = a->attrOr("target");
        la.title = a->attrOr("title");
        out.links.push_back(std::move(la));
    }

    void anchor(const Node* n, float y) {
        if (!n || n->type != NodeType::Element) return;
        if (const std::string* id = n->attr("id")) if (!id->empty()) out.anchors.push_back({*id, y});
        if (n->tag == "a") if (const std::string* nm = n->attr("name")) if (!nm->empty()) out.anchors.push_back({*nm, y});
    }

    void background(const ComputedStyle* s, const Rect& r, bool skipColor) {
        if (!skipColor && !s->hasMask && !s->backgroundColor.transparent() && r.w > 0 && r.h > 0) {
            DLItem& it = add(DLType::Rect, r);
            it.color = s->backgroundColor;
            it.radius = pos0(s->borderRadius);
        }
        if (!s->backgroundImage.empty() && r.w > 0 && r.h > 0) {
            int iw = 0, ih = 0;
            Rect ir = r;
            if (c.img.imageSize(s->backgroundImage, iw, ih) && iw > 0 && ih > 0) {
                ir.w = (float)iw;
                ir.h = (float)ih;
            }
            DLItem& pc = add(DLType::PushClip, r);
            pc.radius = pos0(s->borderRadius);
            DLItem& im = add(DLType::Image, ir);
            im.url = s->backgroundImage;
            im.fit = ObjectFit::None;
            add(DLType::PopClip, r);
        }
    }

    void borders(const ComputedStyle* s, const Rect& r, bool openL = true, bool openR = true) {
        BorderSide sides[4] = {s->borderTop, s->borderRight, s->borderBottom, s->borderLeft};
        if (!openR) sides[1].width = 0;
        if (!openL) sides[3].width = 0;
        bool any = false;
        for (auto& sd : sides) {
            if (sd.style == BorderStyle::None || !(sd.width > 0) || sd.color.transparent()) sd.width = 0;
            else { sd.width = fmin2(sd.width, 1000); any = true; }
        }
        if (!any) return;
        DLItem& it = add(DLType::Border, r);
        for (int i = 0; i < 4; ++i) it.sides[i] = sides[i];
        it.radius = pos0(s->borderRadius);
    }

    Rect clipNow() const {
        Rect r{-kMax, -kMax, 2 * kMax, 2 * kMax};
        for (const Rect& q : clips) r = intersect(r, q);
        return r;
    }

    void relOffset(const Box* b, float& dx, float& dy) {
        const ComputedStyle* s = b->st;
        float cbW = b->parent ? pos0(b->parent->w - b->parent->edgesH()) : c.vw;
        dx = dy = 0;
        // sticky: top/left to próg przyklejenia przy przewijaniu, nie przesunięcie — w układzie dokumentu
        // element stoi w swoim normalnym miejscu (wcześniej był przesuwany jak relative)
        if (s->position == Position::Sticky) return;
        if (lenDefinite(s->left, cbW)) dx = lenPx(s->left, cbW, 0);
        else if (lenDefinite(s->right, cbW)) dx = -lenPx(s->right, cbW, 0);
        if (s->top.unit == Length::Px) dy = s->top.value;
        else if (s->bottom.unit == Length::Px) dy = -s->bottom.value;
    }

    void defer(Box* b, float ox, float oy, bool abs) {
        Layer l;
        l.b = b;
        l.ox = ox;
        l.oy = oy;
        l.abs = abs;
        l.opacity = opacity;
        l.z = b->st->zIndex;
        // warstwa zagnieżdżona w kontekście nakładania przodka nie może wyjść ponad jego sąsiadów
        if (!inLayer) l.ez = l.z;
        else if (curCtx) l.ez = curEz;
        else l.ez = l.z != 0 ? l.z : curEz;
        l.hasClip = false;
        if (abs && b->isFixed) {
            l.fixed = true;
            l.cb = Rect{0, 0, c.vw, c.vh};
        } else if (abs) {
            const CBRec& cb = cbs.back();
            l.fixed = cb.fixed;
            l.cb = cb.r;
            if (clips.size() > cb.clipDepth) {
                Rect r{-kMax, -kMax, 2 * kMax, 2 * kMax};
                for (size_t i = cb.clipDepth; i < clips.size(); ++i) r = intersect(r, clips[i]);
                l.hasClip = true;
                l.clip = r;
            }
        } else {
            l.fixed = fixed;
            l.cb = Rect{};
            if (!clips.empty()) { l.hasClip = true; l.clip = clipNow(); }
        }
        pending.push_back(l);
    }

    void child(Box* k, float ox, float oy) {
        if (k->isAbs) {
            defer(k, ox + k->staticPosX, oy + k->staticPosY, true);
            return;
        }
        if (k->positioned) {
            float dx, dy;
            relOffset(k, dx, dy);
            defer(k, ox + k->x + dx, oy + k->y + dy, false);
            return;
        }
        box(k, ox + k->x, oy + k->y);
    }

    void frags(Box* b, float ox, float oy) {
        for (Frag& f : b->frags) {
            switch (f.kind) {
                case FragKind::Text: {
                    Box* tb = f.box;
                    Rect r{ox + f.x, oy + f.y, f.w, f.h};
                    if (tb->st->visible && !f.text.empty()) {
                        DLItem& it = add(DLType::Text, r);
                        it.text = f.text;
                        it.color = tb->st->color;
                        it.font = c.fonts[f.font];
                        it.baseline = oy + f.baseline;
                        it.underline = (tb->deco & 1) != 0;
                        it.lineThrough = (tb->deco & 2) != 0;
                        it.overline = (tb->deco & 4) != 0;
                    }
                    if (tb->link) addLink(tb->link, r);
                    break;
                }
                case FragKind::Decor: {
                    Box* ib = f.box;
                    Rect r{ox + f.x, oy + f.y, f.w, f.h};
                    if (ib->st->visible && ib->st->opacity > 0) {
                        float so = opacity;
                        opacity *= clampF(ib->st->opacity, 0, 1);
                        background(ib->st, r, false);
                        borders(ib->st, r, f.openL, f.openR);
                        opacity = so;
                    }
                    if (ib->link && (ib->pt + ib->pl + ib->pr + ib->pb > 0)) addLink(ib->link, r);
                    elementRect(ib->node, r);
                    break;
                }
                case FragKind::Atomic:
                case FragKind::Float: {
                    Box* ab = f.box;
                    if (ab->link && f.kind == FragKind::Atomic)
                        addLink(ab->link, Rect{ox + ab->x, oy + ab->y, ab->w, ab->h});
                    child(ab, ox, oy);
                    break;
                }
                case FragKind::Abs: child(f.box, ox, oy); break;
                case FragKind::Anchor: anchor(f.box->node, oy + f.y); break;
            }
        }
    }

    void control(Box* b, const Rect& r) {
        FormControl fc;
        fc.kind = b->ctl;
        fc.element = b->node;
        fc.rect = r;
        fc.font = c.fonts[c.fontId(b->st)];
        fc.color = b->st->color;
        fc.background = b->st->backgroundColor;
        fc.fixed = fixed;
        fc.drawn = !b->authorButton;
        if (b->ctl == ControlKind::Select && b->node) {
            int sel = 0;
            collectOptions(b->node, fc.options, sel);
            if (!fc.options.empty()) fc.label = fc.options[(size_t)sel];
        } else fc.label = b->text;
        out.controls.push_back(std::move(fc));
        extent(r);
    }

    void box(Box* b, float ox, float oy) {
        const ComputedStyle* s = b->st;
        float so = opacity;
        opacity *= clampF(s->opacity == s->opacity ? s->opacity : 1.f, 0, 1);
        if (opacity <= 0.002f) { opacity = so; return; }
        bool vis = s->visible;
        Rect r{ox, oy, b->w, b->h};
        if (b->node && !b->anon) {
            anchor(b->node, oy);
            elementRect(b->node, r);
        }
        if (vis && b->inner != Inner::Row && b->inner != Inner::RowGroup) {
            background(s, r, b == propagated);
            borders(s, r);
        } else if (vis) {
            background(s, r, b == propagated);
        }
        if (b->link && b->node == b->link && !b->inlineLevel) addLink(b->link, r);
        Rect content{ox + b->bl + b->pl, oy + b->bt + b->pt, pos0(b->w - b->edgesH()), pos0(b->h - b->edgesV())};
        if (b->inner == Inner::Replaced) {
            if (vis && !b->url.empty() && content.w > 0 && content.h > 0) {
                DLItem& it = add(DLType::Image, content);
                it.url = b->url;
                it.fit = s->objectFit;
            }
            opacity = so;
            return;
        }
        if (b->inner == Inner::Control) {
            if (vis) {
                if (b->ctl == ControlKind::ImageButton && !b->url.empty()) {
                    DLItem& it = add(DLType::Image, content);
                    it.url = b->url;
                }
                control(b, r);
            }
            opacity = so;
            return;
        }
        if (vis && b->authorButton) control(b, r);   // obszar kliknięcia (wysłanie formularza bez JS)
        if (vis && !b->marker.empty()) {
            uint16_t f = c.fontId(s);
            const FontMetrics& m = c.metrics(f);
            float mw = c.measure(f, b->marker);
            float base = oy + (b->firstBaseline >= 0 ? b->firstBaseline : b->bt + b->pt + m.ascent);
            DLItem& it = add(DLType::ListMarker, Rect{content.x - mw - s->fontSize * 0.5f, base - m.ascent, mw, m.ascent + m.descent});
            it.text = b->marker;
            it.font = c.fonts[f];
            it.color = s->color;
            it.baseline = base;
        }
        bool pushedCb = false;
        if (b->positioned) {
            Rect pad{ox + b->bl, oy + b->bt, pos0(b->w - b->bl - b->br), pos0(b->h - b->bt - b->bb)};
            cbs.push_back({pad, clips.size(), fixed});
            pushedCb = true;
        }
        bool clip = (s->overflowX != Overflow::Visible || s->overflowY != Overflow::Visible) && b->inner != Inner::Inline;
        if (clip) {
            Rect pad{ox + b->bl, oy + b->bt, pos0(b->w - b->bl - b->br), pos0(b->h - b->bt - b->bb)};
            if (s->overflowX == Overflow::Visible) { pad.x = -kMax; pad.w = 2 * kMax; }
            if (s->overflowY == Overflow::Visible) { pad.y = -kMax; pad.h = 2 * kMax; }
            DLItem& pc = add(DLType::PushClip, pad);
            pc.radius = pos0(s->borderRadius);
            clips.push_back(pad);
        }
        if (b->hasInline) frags(b, ox, oy);
        else for (Box* k : b->kids) child(k, ox, oy);
        if (clip) {
            clips.pop_back();
            add(DLType::PopClip, Rect{});
        }
        if (pushedCb) cbs.pop_back();
        opacity = so;
    }

    void layer(const Layer& l) {
        std::vector<Rect> savedClips;
        savedClips.swap(clips);
        std::vector<CBRec> savedCbs;
        savedCbs.swap(cbs);
        float so = opacity;
        bool sf = fixed;
        opacity = l.opacity;
        fixed = l.fixed;
        cbs.push_back({Rect{0, 0, c.vw, c.vh}, 0, false});
        Box* b = l.b;
        float ox = l.ox, oy = l.oy;
        if (l.abs) layoutAbsBox(c, b, l.cb, l.ox, l.oy, ox, oy);
        bool skip = false;
        if (b->isFixed || b->st->position == Position::Sticky) {
            Rect vr{0, 0, c.vw, c.vh};
            Rect br{ox, oy, b->w, b->h};
            if (b->st->position == Position::Sticky) { br.y = oy; }
            Rect is = intersect(vr, br);
            // Nakładki (modale „zapisz się”, ściany logowania): pomijamy, gdy zasłaniają większość ekranu albo są
            // dużym oknem pośrodku. Paski przyklejone do górnej/dolnej krawędzi (nagłówki, menu) zostają.
            float cover = is.w * is.h / fmax2(1.f, c.vw * c.vh);
            bool atEdge = is.y <= 1.f || is.y + is.h >= c.vh - 1.f;
            if (cover > 0.55f || (cover > 0.3f && !atEdge)) skip = true;
            if (skip && std::getenv("CZO_DEBUG_FIXED"))
                std::fprintf(stderr, "[fixed-skip] <%s class=%s> [%.0f,%.0f %.0fx%.0f]\n", b->node ? b->node->tag.c_str() : "?",
                             b->node ? b->node->attrOr("class").substr(0, 60).c_str() : "", ox, oy, b->w, b->h);
        }
        if (!skip) {
            if (l.hasClip) {
                add(DLType::PushClip, l.clip);
                clips.push_back(l.clip);
            }
            box(b, ox, oy);
            if (l.hasClip) add(DLType::PopClip, Rect{});
        }
        clips.swap(savedClips);
        cbs.swap(savedCbs);
        opacity = so;
        fixed = sf;
    }

    void run(Box* icb) {
        // Każda warstwa (element pozycjonowany) rysuje się do własnego bloku; na końcu bloki są łączone
        // w kolejności (efektywny z-index, kolejność dokumentu). Wcześniej warstwy zagnieżdżone rysowały się
        // „w następnej rundzie” — ponad elementami fixed z wysokim z-index (np. baner zasłonięty zdjęciem).
        struct Block { int ez; size_t seq; std::vector<DLItem> it; };
        std::deque<Block> blocks;
        blocks.push_back(Block{0, 0, {}});
        items = &blocks.back().it;
        cbs.push_back({Rect{0, 0, c.vw, c.vh}, 0, false});
        box(icb, 0, 0);
        size_t seq = 1;
        int rounds = 0;
        while (!pending.empty() && rounds++ < 10000) {
            std::vector<Layer> cur;
            cur.swap(pending);
            std::stable_sort(cur.begin(), cur.end(), [](const Layer& a, const Layer& b) { return a.ez < b.ez; });
            for (const Layer& l : cur) {
                blocks.push_back(Block{l.ez, seq++, {}});
                items = &blocks.back().it;
                inLayer = true;
                curEz = l.ez;
                curCtx = l.z != 0;
                layer(l);
            }
        }
        inLayer = false;
        std::vector<size_t> order(blocks.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            if (blocks[a].ez != blocks[b].ez) return blocks[a].ez < blocks[b].ez;
            return blocks[a].seq < blocks[b].seq;
        });
        size_t total = 0;
        for (auto& b : blocks) total += b.it.size();
        out.items.clear();
        out.items.reserve(total);
        for (size_t i : order)
            for (auto& it : blocks[i].it) out.items.push_back(std::move(it));
        items = &out.items;
    }
};

}  // namespace

void paintTree(Ctx& c, Box* icb, LayoutResult& out) {
    Painter p(c, out);
    // canvas background propagation
    Box* html = nullptr;
    Box* body = nullptr;
    for (Box* k : icb->kids) if (k->node && k->node->is("html")) html = k;
    if (html) for (Box* k : html->kids) if (k->node && k->node->is("body")) { body = k; break; }
    Color canvas{255, 255, 255, 255};
    if (html && !html->st->backgroundColor.transparent()) {
        canvas = html->st->backgroundColor;
        p.propagated = html;
    } else if (body && !body->st->backgroundColor.transparent()) {
        canvas = body->st->backgroundColor;
        p.propagated = body;
    }
    if (canvas.a < 255) {   // blend over white
        float a = canvas.a / 255.f;
        canvas.r = (uint8_t)(canvas.r * a + 255 * (1 - a));
        canvas.g = (uint8_t)(canvas.g * a + 255 * (1 - a));
        canvas.b = (uint8_t)(canvas.b * a + 255 * (1 - a));
        canvas.a = 255;
    }
    out.canvasBackground = canvas;
    p.run(icb);
    float rootH = 0, rootW = 0;
    for (Box* k : icb->kids) {
        rootH = fmax2(rootH, k->y + k->h + fmax2(0.f, k->mbEff));
        rootW = fmax2(rootW, k->x + k->w);
    }
    out.contentWidth = clampF(fmax2(rootW, p.maxR), 0, kMax);
    out.contentHeight = clampF(fmax2(rootH, p.maxB), 0, kMax);
}

}  // namespace lay

// ------------------------------------------------------------------ public API
LayoutResult LayoutEngine::layout(Document& doc, float vw, float vh, TextMeasurer& measurer, ImageProvider& images) {
    return layout(doc, vw, vh, measurer, images, false);
}

LayoutResult LayoutEngine::layout(Document& doc, float vw, float vh, TextMeasurer& measurer, ImageProvider& images,
                                  bool collectElementRects) {
    using namespace lay;
    LayoutResult out;
    if (!(vw > 0)) vw = 1280;
    if (!(vh > 0)) vh = 800;
    vw = clampF(vw, 1, 1e5f);
    vh = clampF(vh, 1, 1e5f);
    Ctx c(measurer, images);
    c.vw = vw;
    c.vh = vh;
    c.collectRects = collectElementRects;
    c.baseUrl = doc.baseUrl.empty() ? doc.url : doc.baseUrl;
    Box* icb = buildBoxTree(c, doc);
    icb->x = icb->y = 0;
    icb->w = vw;
    layoutContents(c, icb, vh, nullptr, 0, 0);
    if (icb->h < vh) icb->h = vh;
    paintTree(c, icb, out);
    return out;
}

}  // namespace gm
