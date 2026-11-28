// CZO Engine — layout: pudełka blokowe, szerokości/wysokości, marginesy, floaty, elementy zastępowane.
#include <cstdlib>
#include "layout_internal.h"

namespace gm {
namespace lay {

float clampF(float v, float lo, float hi) {
    if (hi < lo) hi = lo;
    return v < lo ? lo : (v > hi ? hi : v);
}

static float borderW(const BorderSide& s) {
    if (s.style == BorderStyle::None) return 0;
    float w = pos0(s.width);
    return w > 1000 ? 1000 : w;
}

static float parseAttrNum(const std::string* v, bool& pct) {
    pct = false;
    if (!v || v->empty()) return -1;
    char* end = nullptr;
    double d = std::strtod(v->c_str(), &end);
    if (end == v->c_str() || !(d >= 0) || d > 1e5) return -1;
    while (*end == ' ') ++end;
    if (*end == '%') pct = true;
    return (float)d;
}

Length effWidth(const Box* b) {
    const Length& w = b->st->width;
    if (!w.isAuto() && !w.isNone()) return w;
    if (b->node && (b->inner == Inner::Table || b->inner == Inner::Cell)) {
        bool pct;
        float v = parseAttrNum(b->node->attr("width"), pct);
        if (v > 0) return pct ? Length::pct(v) : Length::px(v);
    }
    return Length::autoLen();
}

static float tableCellPadding(const Box* b) {
    const Box* p = b->parent;
    for (int i = 0; i < 4 && p; ++i, p = p->parent) {
        if (p->inner == Inner::Table) {
            if (p->node) {
                bool pct;
                float v = parseAttrNum(p->node->attr("cellpadding"), pct);
                if (v >= 0 && !pct) return v;
            }
            return -1;
        }
    }
    return -1;
}

Edges edgesOf(const Box* b, float cbW) {
    const ComputedStyle* s = b->st;
    Edges e;
    e.mt = lenPx(s->marginTop, cbW, 0);
    e.mr = lenPx(s->marginRight, cbW, 0);
    e.mb = lenPx(s->marginBottom, cbW, 0);
    e.ml = lenPx(s->marginLeft, cbW, 0);
    e.pt = pos0(lenPx(s->paddingTop, cbW, 0));
    e.pr = pos0(lenPx(s->paddingRight, cbW, 0));
    e.pb = pos0(lenPx(s->paddingBottom, cbW, 0));
    e.pl = pos0(lenPx(s->paddingLeft, cbW, 0));
    e.bt = borderW(s->borderTop);
    e.br = borderW(s->borderRight);
    e.bb = borderW(s->borderBottom);
    e.bl = borderW(s->borderLeft);
    if (b->inner == Inner::Cell && e.pt == 0 && e.pr == 0 && e.pb == 0 && e.pl == 0) {
        float cp = tableCellPadding(b);
        if (cp > 0) e.pt = e.pr = e.pb = e.pl = cp;
    }
    return e;
}

void computeEdges(Box* b, float cbW) {
    Edges e = edgesOf(b, cbW);
    b->mt = e.mt; b->mr = e.mr; b->mb = e.mb; b->ml = e.ml;
    b->pt = e.pt; b->pr = e.pr; b->pb = e.pb; b->pl = e.pl;
    b->bt = e.bt; b->br = e.br; b->bb = e.bb; b->bl = e.bl;
}

void collectOptions(const Node* sel, std::vector<std::string>& opts, int& selected) {
    int found = -1;
    struct Walk {
        static void run(const Node* n, std::vector<std::string>& o, int& f) {
            for (auto& ch : n->children) {
                if (ch->is("option")) {
                    std::string t = ch->textContent();
                    std::string s;
                    bool sp = false;
                    for (char x : t) {
                        if (x == ' ' || x == '\n' || x == '\t' || x == '\r') { sp = true; continue; }
                        if (sp && !s.empty()) s += ' ';
                        sp = false;
                        s += x;
                    }
                    if (s.empty()) s = ch->attrOr("label");
                    if (f < 0 && ch->hasAttr("selected")) f = (int)o.size();
                    o.push_back(std::move(s));
                } else if (ch->is("optgroup")) run(ch.get(), o, f);
            }
        }
    };
    Walk::run(sel, opts, found);
    if (sel->form && sel->form->dirty) found = sel->form->selected;
    if (found < 0 || found >= (int)opts.size()) found = 0;
    selected = found;
}

// ------------------------------------------------------------------ replaced / controls
void replacedContentSize(Ctx& c, Box* b, float cbW, float cbH, float eh, float ev, float& cw, float& ch) {
    const ComputedStyle* s = b->st;
    bool bbox = s->boxSizing == BoxSizing::BorderBox;
    float natW = -1, natH = -1;
    if (b->inner == Inner::Control) {
        uint16_t f = c.fontId(s);
        float lh = c.lineHeight(s, f);
        float zero = c.measure(f, "0");
        if (zero <= 0) zero = s->fontSize * 0.5f;
        bool noEdges = eh == 0 && ev == 0;
        float px = noEdges ? 4.f : 0.f;
        switch (b->ctl) {
            case ControlKind::Checkbox:
            case ControlKind::Radio: natW = 13; natH = 13; break;
            case ControlKind::Submit: case ControlKind::Button: case ControlKind::Reset: case ControlKind::File:
                natW = c.measure(f, b->text) + (noEdges ? 16.f : 0.f) + (b->ctl == ControlKind::File ? 8.f : 0.f);
                natH = lh + (noEdges ? 6.f : 0.f);
                break;
            case ControlKind::Select: {
                std::vector<std::string> opts;
                int sel = 0;
                if (b->node) collectOptions(b->node, opts, sel);
                float mw = 0;
                for (auto& o : opts) mw = fmax2(mw, c.measure(f, o));
                natW = mw + 24 + px;
                natH = lh + px;
                break;
            }
            case ControlKind::TextArea: {
                float cols = 20, rows = 2;
                if (b->node) {
                    int v = std::atoi(b->node->attrOr("cols").c_str());
                    if (v > 0 && v < 1000) cols = (float)v;
                    v = std::atoi(b->node->attrOr("rows").c_str());
                    if (v > 0 && v < 1000) rows = (float)v;
                }
                natW = cols * zero + px;
                natH = rows * lh + px;
                break;
            }
            case ControlKind::ImageButton: {
                int w = 0, h = 0;
                if (!b->url.empty() && c.img.imageSize(b->url, w, h) && w > 0 && h > 0) { natW = (float)w; natH = (float)h; }
                else { natW = c.measure(f, b->text) + 8; natH = lh; }
                break;
            }
            default: {
                float size = 20;
                if (b->node) {
                    int v = std::atoi(b->node->attrOr("size").c_str());
                    if (v > 0 && v < 1000) size = (float)v;
                }
                natW = size * zero + px;
                natH = lh + px;
                break;
            }
        }
        cw = lenDefinite(s->width, cbW) ? lenPx(s->width, cbW, 0) - (bbox ? eh : 0) : natW;
        ch = lenDefinite(s->height, cbH) ? lenPx(s->height, cbH, 0) - (bbox ? ev : 0) : natH;
        cw = clampF(pos0(cw), 0, kMax);
        ch = clampF(pos0(ch), 0, kMax);
        float a = c.metrics(f).ascent, d = c.metrics(f).descent;
        b->lastBaseline = b->firstBaseline = b->bt + b->pt + (ch + a - d) / 2;
        return;
    }
    // images & other replaced
    float iw = b->imgW, ih = b->imgH;
    float ratio = (iw > 0 && ih > 0) ? iw / ih : -1;
    if (b->attrW > 0 && b->attrH > 0 && ratio < 0) ratio = b->attrW / b->attrH;
    bool hasW = lenDefinite(s->width, cbW), hasH = lenDefinite(s->height, cbH);
    float w = hasW ? lenPx(s->width, cbW, 0) - (bbox ? eh : 0) : -1;
    float h = hasH ? lenPx(s->height, cbH, 0) - (bbox ? ev : 0) : -1;
    if (w < 0 && !hasW) {
        if (h >= 0 && ratio > 0) w = h * ratio;
        else if (b->attrW >= 0) w = b->attrW;
        else if (iw > 0) w = iw;
        else w = 0;
    }
    if (h < 0 && !hasH) {
        if (ratio > 0 && (hasW || b->attrW >= 0 || iw > 0)) {
            if (b->attrH >= 0 && !hasW && b->attrW >= 0) h = b->attrH;
            else h = w / ratio;
        } else if (b->attrH >= 0) h = b->attrH;
        else if (ih > 0) h = ih;
        else h = 0;
    }
    w = pos0(w);
    h = pos0(h);
    // min/max with aspect ratio preservation
    float maxW = s->maxWidth.isNone() ? kInf : lenPx(s->maxWidth, cbW, kInf) - (bbox ? eh : 0);
    float maxH = s->maxHeight.isNone() ? kInf : lenPx(s->maxHeight, cbH, kInf) - (bbox ? ev : 0);
    float minW = pos0(lenPx(s->minWidth, cbW, 0) - (bbox ? eh : 0));
    float minH = pos0(lenPx(s->minHeight, cbH, 0) - (bbox ? ev : 0));
    float r2 = (w > 0 && h > 0) ? w / h : -1;
    if (w > maxW && maxW >= 0) {
        w = maxW;
        if (!hasH && r2 > 0) h = w / r2;
    }
    if (h > maxH && maxH >= 0) {
        h = maxH;
        if (!hasW && r2 > 0) w = h * r2;
    }
    if (w < minW) w = minW;
    if (h < minH) h = minH;
    cw = clampF(w, 0, kMax);
    ch = clampF(h, 0, kMax);
    b->lastBaseline = b->firstBaseline = -1;
}

// ------------------------------------------------------------------ widths
void prepareBox(Ctx& c, Box* b, float cbW, WMode mode, float forcedW, float availOverride) {
    computeEdges(b, cbW);
    const ComputedStyle* s = b->st;
    float eh = b->edgesH();
    if (b->inner == Inner::Replaced || b->inner == Inner::Control) {
        float cw, ch;
        replacedContentSize(c, b, cbW, -1, eh, b->edgesV(), cw, ch);
        b->w = forcedW >= 0 ? forcedW : cw + eh;
        b->h = ch + b->edgesV();
        b->contentH = ch;
    } else {
        bool bbox = s->boxSizing == BoxSizing::BorderBox || b->inner == Inner::Table;
        auto toC = [&](float v) { return bbox ? v - eh : v; };
        Length W = effWidth(b);
        float minW = toC(lenPx(s->minWidth, cbW, 0));
        float maxW = s->maxWidth.isNone() ? kInf : toC(lenPx(s->maxWidth, cbW, kInf));
        float content;
        if (forcedW >= 0) content = forcedW - eh;
        else if (lenDefinite(W, cbW)) content = clampF(toC(lenPx(W, cbW, 0)), minW, maxW);
        else {
            float avail = availOverride >= 0 ? availOverride : (cbW >= 0 ? cbW : 0) - b->ml - b->mr;
            if (mode == WMode::Fill && b->inner != Inner::Table) content = avail - eh;
            else {
                float mn, mx;
                intrinsic(c, b, mn, mx);
                content = fmin2(fmax2(mn, avail), mx) - eh;
            }
            content = clampF(content, minW, maxW);
        }
        if (b->inner == Inner::Table) {   // tables never narrower than their min-content
            float mn, mx;
            intrinsic(c, b, mn, mx);
            if (content < mn - eh) content = mn - eh;
        }
        b->w = clampF(pos0(content), 0, kMax) + eh;
    }
    if (mode == WMode::Fill && forcedW < 0 && cbW >= 0 && availOverride < 0) {
        bool la = s->marginLeft.isAuto(), ra = s->marginRight.isAuto();
        if (la || ra) {
            float free = cbW - b->w - (la ? 0 : b->ml) - (ra ? 0 : b->mr);
            if (free < 0) free = 0;
            if (la && ra) b->ml = b->mr = free / 2;
            else if (la) b->ml = free;
            else b->mr = free;
        }
    }
}

void layoutAtomic(Ctx& c, Box* b, float cbW) {
    prepareBox(c, b, cbW, WMode::Shrink);
    layoutContents(c, b, -1, nullptr, 0, 0);
}

// ------------------------------------------------------------------ intrinsic widths
void intrinsic(Ctx& c, Box* b, float& mn, float& mx) {
    if (b->intrDone) { mn = b->iMin; mx = b->iMax; return; }
    Edges e = edgesOf(b, -1);
    float eh = e.pl + e.pr + e.bl + e.br;
    const ComputedStyle* s = b->st;
    bool bbox = s->boxSizing == BoxSizing::BorderBox || b->inner == Inner::Table;
    Length W = effWidth(b);
    mn = mx = 0;
    if (W.unit == Length::Px && b->inner != Inner::Table) {
        mn = mx = bbox ? fmax2(W.value, eh) : W.value + eh;
    } else {
        switch (b->inner) {
            case Inner::Replaced:
            case Inner::Control: {
                float cw, ch;
                replacedContentSize(c, b, -1, -1, eh, e.pt + e.pb + e.bt + e.bb, cw, ch);
                if (b->inner == Inner::Replaced && W.unit == Length::Percent) cw = 0;
                mn = mx = cw + eh;
                break;
            }
            case Inner::Table: {
                tableIntrinsic(c, b, mn, mx);
                mn += eh;
                mx += eh;
                if (W.unit == Length::Px) { mx = fmax2(mn, W.value); mn = fmax2(mn, fmin2(mn, W.value)); }
                break;
            }
            case Inner::Flex: {
                bool row = s->flexDirection == FlexDirection::Row || s->flexDirection == FlexDirection::RowReverse;
                int n = 0;
                for (Box* k : b->kids) {
                    if (k->isAbs) continue;
                    float a, m;
                    intrinsic(c, k, a, m);
                    Edges ke = edgesOf(k, -1);
                    float mg = ke.ml + ke.mr;
                    if (row) {
                        mx += m + mg;
                        if (s->flexWrap) mn = fmax2(mn, a + mg);
                        else mn += a + mg;
                    } else {
                        mx = fmax2(mx, m + mg);
                        mn = fmax2(mn, a + mg);
                    }
                    ++n;
                }
                if (row && n > 1) {
                    mx += s->columnGap * (n - 1);
                    if (!s->flexWrap) mn += s->columnGap * (n - 1);
                }
                mn += eh;
                mx += eh;
                break;
            }
            case Inner::Grid: {
                int n = 0;
                float kmn = 0, kmx = 0;
                for (Box* k : b->kids) {
                    if (k->isAbs) continue;
                    float a, m;
                    intrinsic(c, k, a, m);
                    Edges ke = edgesOf(k, -1);
                    kmn = fmax2(kmn, a + ke.ml + ke.mr);
                    kmx = fmax2(kmx, m + ke.ml + ke.mr);
                    ++n;
                }
                int cols = s->gridColumns > 0 ? (s->gridColumns > 64 ? 64 : s->gridColumns) : 1;
                if (cols > n && n > 0) cols = n;
                mn = kmn * cols + s->columnGap * (cols - 1) + eh;
                mx = kmx * cols + s->columnGap * (cols - 1) + eh;
                break;
            }
            case Inner::Inline:
            case Inner::Text:
            case Inner::Br:
                break;
            default: {
                if (b->hasInline) inlineIntrinsic(c, b, mn, mx);
                else {
                    for (Box* k : b->kids) {
                        if (k->isAbs) continue;
                        float a, m;
                        intrinsic(c, k, a, m);
                        Edges ke = edgesOf(k, -1);
                        mn = fmax2(mn, a + ke.ml + ke.mr);
                        mx = fmax2(mx, m + ke.ml + ke.mr);
                    }
                }
                mn += eh;
                mx += eh;
                break;
            }
        }
    }
    float minW = lenPx(s->minWidth, -1, 0), maxW = s->maxWidth.unit == Length::Px ? s->maxWidth.value : kInf;
    if (!bbox) { minW += eh; maxW += eh; }
    if (s->maxWidth.unit == Length::Px) { mn = fmin2(mn, fmax2(maxW, eh)); mx = fmin2(mx, fmax2(maxW, eh)); }
    if (s->minWidth.unit == Length::Px) { mn = fmax2(mn, minW); mx = fmax2(mx, minW); }
    mn = clampF(sane(mn), 0, kMax);
    mx = clampF(sane(mx), mn, kMax);
    b->iMin = mn;
    b->iMax = mx;
    b->intrDone = true;
}

// ------------------------------------------------------------------ floats
void placeFloat(Ctx& c, Box* k, float cw, float cbH, FloatCtx* fc, float fx, float fy, float cl, float cr, float yFc) {
    prepareBox(c, k, cw, WMode::Shrink);
    layoutContents(c, k, cbH, nullptr, 0, 0);
    float ow = pos0(k->w + k->ml + k->mr), oh = pos0(k->h + k->mt + k->mb);
    if (k->st->clear != Clear::None) yFc = fmax2(yFc, fc->clearY(k->st->clear));
    float ox, oy;
    fc->place(k->st->floatMode != FloatMode::Right, ow, oh, yFc, cl, cr, ox, oy);
    k->x = ox - fx + k->ml;
    k->y = oy - fy + k->mt;
}

// ------------------------------------------------------------------ vertical shifting (table cell alignment)
void shiftContents(Box* b, float dy) {
    if (dy == 0) return;
    if (b->hasInline) {
        for (Frag& f : b->frags) {
            f.y += dy;
            f.baseline += dy;
            if (f.box && (f.kind == FragKind::Atomic || f.kind == FragKind::Float)) f.box->y += dy;
            if (f.box && f.kind == FragKind::Abs) f.box->staticPosY += dy;
        }
    } else {
        for (Box* k : b->kids) {
            if (k->isAbs) k->staticPosY += dy;
            else k->y += dy;
        }
    }
    if (b->firstBaseline >= 0) b->firstBaseline += dy;
    if (b->lastBaseline >= 0) b->lastBaseline += dy;
}

// ------------------------------------------------------------------ block flow
static bool absorbsTop(const Box* b) {
    return !b->bfcRoot && (b->inner == Inner::Flow) && !b->hasInline && b->bt + b->pt == 0 && b->parent;
}

static void addMargin(float m, float& pos, float& neg) {
    if (m > pos) pos = m;
    if (m < neg) neg = m;
}

// Collapsed top margin of k (its own + first in-flow descendants' chain). k must have edges computed.
static void topMargins(const Box* k, float& pos, float& neg) {
    addMargin(k->mt, pos, neg);
    if (!absorbsTop(k)) return;
    const Box* cur = k;
    float cw2 = pos0(k->w - k->edgesH());
    for (int d = 0; d < 128; ++d) {
        const Box* nxt = nullptr;
        for (const Box* q : cur->kids) {
            if (q->isAbs || q->isFloat) continue;
            nxt = q;
            break;
        }
        if (!nxt) break;
        Edges qe = edgesOf(nxt, cw2);
        addMargin(qe.mt, pos, neg);
        if (!(nxt->inner == Inner::Flow && !nxt->bfcRoot && !nxt->hasInline && qe.pt + qe.bt == 0)) break;
        cur = nxt;
        cw2 = pos0(cw2 - qe.pl - qe.pr - qe.bl - qe.br - qe.ml - qe.mr);
    }
}

static float layoutBlockChildren(Ctx& c, Box* b, float cw, float cbH, FloatCtx* fc, float fx, float fy, bool autoH) {
    float top = b->bt + b->pt, left = b->bl + b->pl;
    bool collapseTop = absorbsTop(b);
    bool collapseBottom = !b->bfcRoot && b->bb + b->pb == 0 && autoH && b->parent;
    float y = 0, pos = 0, neg = 0;
    bool first = true, any = false;
    for (Box* k : b->kids) {
        if (k->isAbs) {
            k->staticPosX = left;
            k->staticPosY = top + y + pos + neg;
            continue;
        }
        if (k->isFloat) {
            float cl = fx + left;
            placeFloat(c, k, cw, cbH, fc, fx, fy, cl, cl + cw, fy + top + y + pos + neg);
            continue;
        }
        prepareBox(c, k, cw, WMode::Fill);
        float kpos = 0, kneg = 0;
        topMargins(k, kpos, kneg);
        float m;
        if (first && collapseTop) m = 0;
        else m = fmax2(pos, kpos) + fmin2(neg, kneg);
        float ky = y + m;
        if (k->st->clear != Clear::None) {
            float cy = fc->clearY(k->st->clear) - (fy + top);
            if (cy > ky) ky = cy;
        }
        float kx = left + k->ml;
        if (k->bfcRoot && !fc->fl.empty() && fc->any(fy + top + ky, 1)) {
            float l, r;
            float cl = fx + left;
            fc->avail(fy + top + ky, 1, cl, cl + cw, l, r);
            if (!lenDefinite(effWidth(k), cw) && k->inner != Inner::Replaced && k->inner != Inner::Control)
                prepareBox(c, k, cw, WMode::Fill, -1, pos0(r - l - k->ml - k->mr));
            kx = l - fx + k->ml;
        }
        k->x = kx;
        k->y = top + ky;
        layoutContents(c, k, cbH, fc, fx + k->x, fy + k->y);
        bool empty = k->h <= 0 && k->edgesV() == 0 && k->inner == Inner::Flow && !k->hasInline;
        if (empty) {
            float ppos = fmax2(pos, kpos), pneg = fmin2(neg, kneg);
            addMargin(k->mbEff, ppos, pneg);
            if (first && collapseTop) { ppos = fmax2(0.f, k->mbEff); pneg = fmin2(0.f, k->mbEff); }
            pos = ppos;
            neg = pneg;
            continue;
        }
        y = ky + k->h;
        pos = fmax2(0.f, k->mbEff);
        neg = fmin2(0.f, k->mbEff);
        first = false;
        any = true;
        if (b->firstBaseline < 0 && k->firstBaseline >= 0) b->firstBaseline = k->y + k->firstBaseline;
        if (k->lastBaseline >= 0) b->lastBaseline = k->y + k->lastBaseline;
    }
    if (collapseBottom) {
        float bpos = 0, bneg = 0;
        addMargin(b->mb, bpos, bneg);
        if (any || !first) {
            bpos = fmax2(bpos, pos);
            bneg = fmin2(bneg, neg);
        }
        b->mbEff = bpos + bneg;
        return pos0(y);
    }
    return pos0(y + pos + neg);
}

void layoutContents(Ctx& c, Box* b, float cbH, FloatCtx* fc, float offX, float offY, float forcedH) {
    b->mbEff = b->mb;
    if (b->inner == Inner::Replaced || b->inner == Inner::Control) {
        if (forcedH >= 0) b->h = forcedH;
        return;
    }
    if (b->bfcRoot && b->memoValid && b->memoW == b->w && b->memoF == forcedH && b->memoCbH == cbH) {
        b->h = b->memoH;
        return;
    }
    const ComputedStyle* s = b->st;
    float cw = pos0(b->w - b->edgesH());
    float ev = b->edgesV();
    bool bbox = s->boxSizing == BoxSizing::BorderBox;
    auto toC = [&](float v) { return bbox ? v - ev : v; };
    float specH = -1;
    if (lenDefinite(s->height, cbH)) specH = pos0(toC(lenPx(s->height, cbH, 0)));
    if (forcedH >= 0) specH = pos0(forcedH - ev);
    float minH = pos0(toC(lenPx(s->minHeight, cbH, 0)));
    float maxH = s->maxHeight.isNone() ? kInf : toC(lenPx(s->maxHeight, cbH, kInf));
    if (specH >= 0) specH = clampF(specH, minH, maxH);
    float ownCbH = specH;
    if (!b->parent) ownCbH = cbH;  // initial containing block: viewport height
    b->firstBaseline = b->lastBaseline = -1;
    b->frags.clear();

    FloatCtx local;
    FloatCtx* f = fc;
    float fx = offX, fy = offY;
    if (b->bfcRoot || !fc) {
        f = &local;
        fx = fy = 0;
    }
    float contentH = 0;
    switch (b->inner) {
        case Inner::Flex: contentH = layoutFlex(c, b, cw, specH); break;
        case Inner::Grid: contentH = layoutGrid(c, b, cw, specH); break;
        case Inner::Table: contentH = layoutTable(c, b, cw); break;
        default:
            if (b->hasInline) contentH = layoutInline(c, b, cw, f, fx + b->bl + b->pl, fy + b->bt + b->pt);
            else contentH = layoutBlockChildren(c, b, cw, ownCbH, f, fx, fy, specH < 0);
            break;
    }
    if (f == &local && !local.fl.empty()) contentH = fmax2(contentH, local.maxBottom() - (b->bt + b->pt));
    contentH = clampF(sane(contentH), 0, kMax);
    float h = specH >= 0 ? specH : clampF(contentH, minH, maxH);
    b->contentH = contentH;
    b->h = h + ev;
    if (b->inner == Inner::Table) b->h = fmax2(b->h, contentH + ev);
    if (s->overflowX != Overflow::Visible || s->overflowY != Overflow::Visible) {
        if (b->inlineLevel) b->lastBaseline = -1;
    }
    if (b->bfcRoot) {
        b->memoValid = true;
        b->memoW = b->w;
        b->memoF = forcedH;
        b->memoCbH = cbH;
        b->memoH = b->h;
    }
}

// ------------------------------------------------------------------ absolute positioning
void layoutAbsBox(Ctx& c, Box* a, const Rect& cb, float sx, float sy, float& ox, float& oy) {
    const ComputedStyle* s = a->st;
    float cbW = pos0(cb.w), cbH = pos0(cb.h);
    computeEdges(a, cbW);
    bool hasL = lenDefinite(s->left, cbW), hasR = lenDefinite(s->right, cbW);
    bool hasT = lenDefinite(s->top, cbH), hasB = lenDefinite(s->bottom, cbH);
    float L = lenPx(s->left, cbW, 0), R = lenPx(s->right, cbW, 0);
    float T = lenPx(s->top, cbH, 0), B = lenPx(s->bottom, cbH, 0);
    bool replaced = a->inner == Inner::Replaced || a->inner == Inner::Control;
    float forcedW = -1, avail = -1;
    if (!replaced && !lenDefinite(effWidth(a), cbW)) {
        if (hasL && hasR) forcedW = pos0(cbW - L - R - a->ml - a->mr);
        else avail = pos0(cbW - (hasL ? L : 0) - (hasR ? R : 0) - a->ml - a->mr);
    }
    prepareBox(c, a, cbW, WMode::Shrink, forcedW, avail);
    if (forcedW >= 0) {  // re-clamp min/max
        float mn = lenPx(s->minWidth, cbW, 0), mxw = s->maxWidth.isNone() ? kInf : lenPx(s->maxWidth, cbW, kInf);
        if (s->boxSizing != BoxSizing::BorderBox) { mn += a->edgesH(); mxw += a->edgesH(); }
        a->w = clampF(a->w, mn, mxw);
    }
    float forcedH = -1;
    if (!replaced && !lenDefinite(s->height, cbH) && hasT && hasB) forcedH = pos0(cbH - T - B - a->mt - a->mb);
    layoutContents(c, a, cbH, nullptr, 0, 0, forcedH);
    if (hasL && hasR && s->marginLeft.isAuto() && s->marginRight.isAuto())
        ox = cb.x + L + fmax2(0.f, (cbW - L - R - a->w) / 2);
    else if (hasL) ox = cb.x + L + a->ml;
    else if (hasR) ox = cb.x + cbW - R - a->mr - a->w;
    else ox = sx + a->ml;
    if (hasT && hasB && s->marginTop.isAuto() && s->marginBottom.isAuto())
        oy = cb.y + T + fmax2(0.f, (cbH - T - B - a->h) / 2);
    else if (hasT) oy = cb.y + T + a->mt;
    else if (hasB) oy = cb.y + cbH - B - a->mb - a->h;
    else oy = sy + a->mt;
    ox = sane(ox);
    oy = sane(oy);
}

}  // namespace lay
}  // namespace gm
