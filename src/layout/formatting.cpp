// CZO Engine — layout: flexbox, grid (przybliżenie), tabele.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include "layout_internal.h"

namespace gm {
namespace lay {

// ------------------------------------------------------------------ flex
namespace {
struct FItem {
    Box* k;
    float base = 0, hyp = 0, target = 0, minM = 0, maxM = kInf, edges = 0, margins = 0, cross = 0;
    bool autoMs = false, autoMe = false;
};
}  // namespace

static Align alignOf(const Box* parent, const Box* k) {
    return k->st->alignSelfAuto ? parent->st->alignItems : k->st->alignSelf;
}

float layoutFlex(Ctx& c, Box* b, float cw, float specH) {
    const ComputedStyle* s = b->st;
    bool row = s->flexDirection == FlexDirection::Row || s->flexDirection == FlexDirection::RowReverse;
    bool rev = s->flexDirection == FlexDirection::RowReverse || s->flexDirection == FlexDirection::ColumnReverse;
    float left = b->bl + b->pl, top = b->bt + b->pt;
    float gapM = pos0(row ? s->columnGap : s->rowGap), gapC = pos0(row ? s->rowGap : s->columnGap);
    std::vector<FItem> items;
    items.reserve(b->kids.size());
    for (Box* k : b->kids) {
        if (k->isAbs) {
            k->staticPosX = left;
            k->staticPosY = top;
            continue;
        }
        items.push_back(FItem{k});
    }
    std::stable_sort(items.begin(), items.end(), [](const FItem& a, const FItem& b2) { return a.k->st->order < b2.k->st->order; });
    float mainSize = row ? cw : specH;
    for (FItem& it : items) {
        Box* k = it.k;
        const ComputedStyle* ks = k->st;
        bool replaced = k->inner == Inner::Replaced || k->inner == Inner::Control;
        if (row) {
            prepareBox(c, k, cw, WMode::Shrink);   // computes edges (+ size for replaced)
            float eh = k->edgesH();
            bool bbox = ks->boxSizing == BoxSizing::BorderBox;
            Length W = effWidth(k);
            if (lenDefinite(ks->flexBasis, cw)) it.base = lenPx(ks->flexBasis, cw, 0) - (bbox ? eh : 0);
            else if (lenDefinite(W, cw)) it.base = lenPx(W, cw, 0) - (bbox ? eh : 0);
            else if (replaced) it.base = k->w - eh;
            else {
                float mn, mx;
                intrinsic(c, k, mn, mx);
                it.base = mx - eh;
            }
            it.base = pos0(it.base);
            it.minM = pos0(lenPx(ks->minWidth, cw, 0) - (bbox ? eh : 0));
            it.maxM = ks->maxWidth.isNone() ? kInf : lenPx(ks->maxWidth, cw, kInf) - (bbox ? eh : 0);
            it.edges = eh;
            it.autoMs = ks->marginLeft.isAuto();
            it.autoMe = ks->marginRight.isAuto();
            it.margins = k->ml + k->mr;
        } else {
            Align al = alignOf(b, k);
            bool stretch = al == Align::Stretch && !lenDefinite(effWidth(k), cw);
            prepareBox(c, k, cw, stretch ? WMode::Fill : WMode::Shrink);
            if (stretch && (ks->marginLeft.isAuto() || ks->marginRight.isAuto())) prepareBox(c, k, cw, WMode::Shrink);
            float ev = k->edgesV();
            bool bbox = ks->boxSizing == BoxSizing::BorderBox;
            if (specH >= 0 && lenDefinite(ks->flexBasis, specH)) it.base = lenPx(ks->flexBasis, specH, 0) - (bbox ? ev : 0);
            else {
                layoutContents(c, k, specH, nullptr, 0, 0);
                it.base = k->h - ev;
            }
            it.base = pos0(it.base);
            it.minM = pos0(lenPx(ks->minHeight, specH, 0) - (bbox ? ev : 0));
            it.maxM = ks->maxHeight.isNone() ? kInf : lenPx(ks->maxHeight, specH, kInf) - (bbox ? ev : 0);
            it.edges = ev;
            it.autoMs = ks->marginTop.isAuto();
            it.autoMe = ks->marginBottom.isAuto();
            it.margins = k->mt + k->mb;
        }
        it.hyp = clampF(it.base, it.minM, it.maxM);
    }
    // lines
    std::vector<std::pair<size_t, size_t>> lines;
    if (!s->flexWrap || mainSize < 0) lines.push_back({0, items.size()});
    else {
        size_t st = 0;
        float sum = 0;
        for (size_t i = 0; i < items.size(); ++i) {
            float o = items[i].hyp + items[i].edges + items[i].margins;
            if (i > st && sum + gapM + o > mainSize + 0.01f) {
                lines.push_back({st, i});
                st = i;
                sum = o;
            } else sum += (i > st ? gapM : 0) + o;
        }
        lines.push_back({st, items.size()});
    }
    float crossPos = 0, usedMainMax = 0;
    bool singleLine = lines.size() == 1;
    for (auto& ln : lines) {
        size_t a = ln.first, e = ln.second;
        if (a >= e) continue;
        float sumOuter = gapM * (float)(e - a - 1);
        for (size_t i = a; i < e; ++i) sumOuter += items[i].hyp + items[i].edges + items[i].margins;
        float free = mainSize >= 0 ? mainSize - sumOuter : 0;
        for (size_t i = a; i < e; ++i) items[i].target = items[i].hyp;
        if (free > 0) {
            float tg = 0;
            for (size_t i = a; i < e; ++i) tg += pos0(items[i].k->st->flexGrow);
            if (tg > 0) {
                float distributable = tg < 1 ? free * tg : free;
                for (size_t i = a; i < e; ++i) {
                    FItem& it = items[i];
                    float g = pos0(it.k->st->flexGrow);
                    if (g > 0) it.target = clampF(it.hyp + distributable * g / tg, it.minM, it.maxM);
                }
            }
        } else if (free < 0) {
            float ts = 0;
            for (size_t i = a; i < e; ++i) ts += pos0(items[i].k->st->flexShrink) * items[i].hyp;
            if (ts > 0) {
                for (size_t i = a; i < e; ++i) {
                    FItem& it = items[i];
                    float sh = pos0(it.k->st->flexShrink) * it.hyp;
                    it.target = clampF(it.hyp + free * sh / ts, it.minM, it.maxM);
                }
            }
        }
        // size items, measure cross
        float lineCross = 0;
        for (size_t i = a; i < e; ++i) {
            FItem& it = items[i];
            Box* k = it.k;
            if (row) {
                prepareBox(c, k, cw, WMode::Fill, pos0(it.target) + it.edges);
                layoutContents(c, k, specH, nullptr, 0, 0);
                it.cross = k->h + k->mt + k->mb;
            } else {
                float want = pos0(it.target) + it.edges;
                if (fabsf(want - k->h) > 0.01f) layoutContents(c, k, specH, nullptr, 0, 0, want);
                it.cross = k->w + k->ml + k->mr;
            }
            lineCross = fmax2(lineCross, it.cross);
        }
        if (singleLine) {
            if (row && specH >= 0) lineCross = specH;
            if (!row) lineCross = cw;
        }
        // main axis positions
        float used = gapM * (float)(e - a - 1);
        int autoCount = 0;
        for (size_t i = a; i < e; ++i) {
            FItem& it = items[i];
            used += (row ? it.k->w : it.k->h) + it.margins;
            autoCount += (it.autoMs ? 1 : 0) + (it.autoMe ? 1 : 0);
        }
        float rem = mainSize >= 0 ? mainSize - used : 0;
        float autoM = 0;
        if (rem > 0 && autoCount > 0) {
            autoM = rem / (float)autoCount;
            rem = 0;
        }
        size_t cnt = e - a;
        float start = 0, between = 0;
        Justify j = s->justifyContent;
        if (rev) {
            if (j == Justify::Start) j = Justify::End;
            else if (j == Justify::End) j = Justify::Start;
        }
        switch (j) {
            case Justify::Start: break;
            case Justify::End: start = rem; break;
            case Justify::Center: start = rem / 2; break;
            case Justify::SpaceBetween: if (cnt > 1 && rem > 0) between = rem / (float)(cnt - 1); break;
            case Justify::SpaceAround: if (rem > 0) { between = rem / (float)cnt; start = between / 2; } break;
            case Justify::SpaceEvenly: if (rem > 0) { between = rem / (float)(cnt + 1); start = between; } break;
        }
        float mpos = start;
        for (size_t q = 0; q < cnt; ++q) {
            FItem& it = items[rev ? e - 1 - q : a + q];
            Box* k = it.k;
            Align al = alignOf(b, k);
            if (row) {
                float ml = it.autoMs ? autoM : k->ml, mr = it.autoMe ? autoM : k->mr;
                k->x = left + mpos + ml;
                mpos += ml + k->w + mr + gapM + between;
                bool autoH = !lenDefinite(k->st->height, specH);
                if (al == Align::Stretch && autoH && k->inner != Inner::Replaced) {
                    float nh = pos0(lineCross - k->mt - k->mb);
                    if (nh > k->h) {
                        float mxh = k->st->maxHeight.isNone() ? kInf : lenPx(k->st->maxHeight, specH, kInf) + k->edgesV();
                        k->h = fmin2(nh, fmax2(mxh, k->h));
                    }
                }
                float outer = k->h + k->mt + k->mb;
                float off = 0;
                if (al == Align::End) off = lineCross - outer;
                else if (al == Align::Center) off = (lineCross - outer) / 2;
                if (k->st->marginTop.isAuto() && k->st->marginBottom.isAuto()) off = (lineCross - outer) / 2;
                k->y = top + crossPos + off + k->mt;
            } else {
                float mt = it.autoMs ? autoM : k->mt, mb = it.autoMe ? autoM : k->mb;
                k->y = top + mpos + mt;
                mpos += mt + k->h + mb + gapM + between;
                float outer = k->w + k->ml + k->mr;
                float off = 0;
                if (al == Align::End) off = lineCross - outer;
                else if (al == Align::Center) off = (lineCross - outer) / 2;
                if (k->st->marginLeft.isAuto() && k->st->marginRight.isAuto()) off = (lineCross - outer) / 2;
                k->x = left + crossPos + off + k->ml;
            }
            if (b->firstBaseline < 0 && k->firstBaseline >= 0) b->firstBaseline = k->y + k->firstBaseline;
            if (k->lastBaseline >= 0) b->lastBaseline = k->y + k->lastBaseline;
        }
        usedMainMax = fmax2(usedMainMax, mpos - between - (cnt ? gapM : 0));
        crossPos += lineCross + gapC;
    }
    if (!lines.empty() && !items.empty()) crossPos -= gapC;
    if (row) return pos0(crossPos);
    return pos0(usedMainMax);
}

// ------------------------------------------------------------------ grid
// CSS Grid: jawne ścieżki (px, %, fr, auto, minmax, repeat, auto-fill/auto-fit), nazwane linie i obszary
// (grid-template-areas, grid-area), położenie grid-column/grid-row (liczby, ujemne, span, nazwy),
// automatyczne rozmieszczanie (wierszami), ścieżki niejawne (grid-auto-rows/columns), gap, align/justify-self.
// Uproszczenia: brak "dense", brak subgrid, rozmiar ścieżek auto liczony z szerokości max-content elementów.
namespace {

struct GTrack { GridTrack t; float base = 0; float size = 0; };

struct GItem {
    Box* k;
    int c0 = -1, cs = 1, r0 = -1, rs = 1;
};

float gsizePx(const GridSize& g, float ref) {
    if (g.kind == GridSize::Px) return g.v;
    if (g.kind == GridSize::Pct) return ref >= 0 ? g.v * ref / 100.f : 0;
    return -1;
}

/// Rozwija repeat(auto-fill/auto-fit) i dokleja nazwy linii z obszarów ("a-start"/"a-end").
void expandTemplate(const GridTemplate* tpl, const GridTrack& autoTrack, float avail, float gap, int minCount,
                    std::vector<GTrack>& tracks, std::vector<std::vector<std::string>>& lines) {
    tracks.clear();
    lines.assign(1, {});
    if (tpl) {
        int reps = 0;
        if (tpl->repeatAt >= 0 && !tpl->repeatTracks.empty()) {
            float fixed = 0, per = 0;
            for (auto& t : tpl->tracks) {
                float v = gsizePx(t.max, avail);
                if (v < 0) v = gsizePx(t.min, avail);
                fixed += fmax2(0, v) + gap;
            }
            for (auto& t : tpl->repeatTracks) {
                float v = gsizePx(t.max, avail);
                float m = gsizePx(t.min, avail);
                if (v < 0 || (m > 0 && t.max.kind == GridSize::Fr)) v = m;
                per += fmax2(v, 0) + gap;
            }
            if (avail > 0 && per > gap) reps = (int)std::floor((avail - fixed + gap) / per);
            reps = std::max(1, std::min(reps, 500));
        }
        auto addLineNames = [&](const std::vector<std::string>& n) { for (auto& x : n) lines.back().push_back(x); };
        for (size_t i = 0; i <= tpl->tracks.size(); ++i) {
            if ((int)i == tpl->repeatAt) {
                for (int r = 0; r < reps; ++r) {
                    for (size_t j = 0; j < tpl->repeatTracks.size(); ++j) {
                        if (j < tpl->repeatLines.size()) addLineNames(tpl->repeatLines[j]);
                        tracks.push_back({tpl->repeatTracks[j]});
                        lines.emplace_back();
                    }
                    if (!tpl->repeatLines.empty()) addLineNames(tpl->repeatLines.back());
                }
            }
            if (i < tpl->lines.size()) addLineNames(tpl->lines[i]);
            if (i < tpl->tracks.size()) {
                tracks.push_back({tpl->tracks[i]});
                lines.emplace_back();
            }
        }
    }
    while ((int)tracks.size() < minCount) {
        tracks.push_back({autoTrack});
        lines.emplace_back();
    }
}

int findLine(const std::vector<std::vector<std::string>>& lines, const std::string& name) {
    for (size_t i = 0; i < lines.size(); ++i)
        for (auto& n : lines[i]) if (n == name) return (int)i;
    return -1;
}

/// Linia (0-based) dla GridLine albo -1 (auto). nLines = ścieżki + 1.
int resolveLine(const GridLine& g, const std::vector<std::vector<std::string>>& lines, bool isStart) {
    int nLines = (int)lines.size();
    if (g.span > 0) return -1;
    if (!g.name.empty()) {
        int l = findLine(lines, g.name + (isStart ? "-start" : "-end"));
        if (l < 0) l = findLine(lines, g.name);
        return l;   // nieznana nazwa -> auto (uproszczenie)
    }
    if (g.line > 0) return g.line - 1;
    if (g.line < 0) return std::max(0, nLines + g.line);
    return -1;
}

void resolveAxis(const GridLine& a, const GridLine& b, const std::vector<std::vector<std::string>>& lines, int& start,
                 int& span) {
    int s = resolveLine(a, lines, true), e = resolveLine(b, lines, false);
    span = 1;
    if (s >= 0 && e >= 0) {
        if (e < s) std::swap(s, e);
        span = std::max(1, e - s);
        start = s;
        return;
    }
    if (s >= 0) { start = s; span = b.span > 0 ? b.span : 1; return; }
    if (e >= 0) { span = a.span > 0 ? a.span : 1; start = std::max(0, e - span); return; }
    start = -1;
    span = a.span > 0 ? a.span : (b.span > 0 ? b.span : 1);
}

struct Occupancy {
    int cols;
    std::vector<std::vector<char>> rows;
    explicit Occupancy(int c) : cols(c) {}
    bool fits(int r, int c, int rs, int cs) {
        if (c + cs > cols) return false;
        for (int y = r; y < r + rs; ++y) {
            if (y >= (int)rows.size()) return true;
            for (int x = c; x < c + cs; ++x) if (rows[y][x]) return false;
        }
        return true;
    }
    void mark(int r, int c, int rs, int cs) {
        while ((int)rows.size() < r + rs) rows.emplace_back(cols, 0);
        for (int y = r; y < r + rs; ++y)
            for (int x = c; x < c + cs && x < cols; ++x) rows[y][x] = 1;
    }
};

/// Rozmiar ścieżek wzdłuż osi: bazowe (px/%/treść), potem fr albo rozciągnięcie auto.
void sizeTracks(std::vector<GTrack>& tr, float avail, float gap, const std::vector<float>& contentNeed, bool stretchAuto) {
    float sumBase = 0;
    for (size_t i = 0; i < tr.size(); ++i) {
        GTrack& t = tr[i];
        float mn = gsizePx(t.t.min, avail), mx = gsizePx(t.t.max, avail);
        float need = i < contentNeed.size() ? contentNeed[i] : 0;
        if (mn >= 0 && mx >= 0) t.base = fmax2(mn, mx);                       // px, % albo minmax(px, px)
        else if (mn >= 0) t.base = t.t.max.kind == GridSize::Fr ? mn : fmax2(mn, need);
        else if (mx >= 0) t.base = fmin2(need, mx);                           // minmax(auto, 300px)
        else t.base = need;                                                   // auto / fr z minimum auto
        t.size = t.base;
        sumBase += t.base;
    }
    if (avail < 0 || tr.empty()) return;
    float gaps = gap * (float)(tr.size() - 1);
    bool anyFr = false;
    for (auto& t : tr) if (t.t.max.kind == GridSize::Fr) anyFr = true;
    if (anyFr) {
        // ułamek fr: wolne miejsce / max(suma fr, 1); ścieżki, którym base > udział, są nieelastyczne
        std::vector<char> flex(tr.size(), 0);
        for (size_t i = 0; i < tr.size(); ++i) flex[i] = tr[i].t.max.kind == GridSize::Fr;
        float frPx = 0;
        for (int iter = 0; iter < 8; ++iter) {
            float space = avail - gaps, sumFr = 0;
            for (size_t i = 0; i < tr.size(); ++i) {
                if (flex[i]) sumFr += tr[i].t.max.v;
                else space -= tr[i].base;
            }
            frPx = pos0(space) / fmax2(sumFr, 1.f);
            bool changed = false;
            for (size_t i = 0; i < tr.size(); ++i)
                if (flex[i] && tr[i].base > tr[i].t.max.v * frPx) { flex[i] = 0; changed = true; }
            if (!changed) break;
        }
        for (size_t i = 0; i < tr.size(); ++i)
            if (flex[i]) tr[i].size = fmax2(tr[i].base, tr[i].t.max.v * frPx);
        return;
    }
    float free = avail - sumBase - gaps;
    if (free > 0 && stretchAuto) {
        int nAuto = 0;
        for (auto& t : tr) if (t.t.max.kind == GridSize::Auto) ++nAuto;
        if (nAuto) for (auto& t : tr) if (t.t.max.kind == GridSize::Auto) t.size += free / (float)nAuto;
    }
}
}  // namespace

float layoutGrid(Ctx& c, Box* b, float cw, float specH) {
    const ComputedStyle* s = b->st;
    float left = b->bl + b->pl, top = b->bt + b->pt;
    float rg = pos0(s->rowGap), cg = pos0(s->columnGap);
    std::vector<GItem> items;
    for (Box* k : b->kids) {
        if (k->isAbs) { k->staticPosX = left; k->staticPosY = top; continue; }
        items.push_back({k});
    }
    std::stable_sort(items.begin(), items.end(), [](const GItem& a, const GItem& b2) { return a.k->st->order < b2.k->st->order; });
    if (items.empty()) {
        float h = 0;
        if (s->gridRows) for (auto& t : s->gridRows->tracks) h += fmax2(0, gsizePx(t.min, specH)) + rg;
        return pos0(h - rg);
    }
    if (items.size() > 20000) items.resize(20000);

    // --- ścieżki jawne + nazwy linii (w tym z obszarów)
    const GridAreas* areas = s->gridAreas.get();
    std::vector<GTrack> cols, rows;
    std::vector<std::vector<std::string>> cLines, rLines;
    expandTemplate(s->gridCols.get(), s->gridAutoCols, cw, cg, areas ? areas->cols : 0, cols, cLines);
    expandTemplate(s->gridRows.get(), s->gridAutoRows, specH, rg, areas ? areas->rows : 0, rows, rLines);
    if (areas) {
        for (auto& a : areas->areas) {
            if (a.c0 < (int)cLines.size()) cLines[a.c0].push_back(a.name + "-start");
            if (a.c1 < (int)cLines.size()) cLines[a.c1].push_back(a.name + "-end");
            if (a.r0 < (int)rLines.size()) rLines[a.r0].push_back(a.name + "-start");
            if (a.r1 < (int)rLines.size()) rLines[a.r1].push_back(a.name + "-end");
        }
    }
    if (cols.empty()) { cols.push_back({s->gridAutoCols}); cLines.emplace_back(); }

    // --- rozmieszczenie
    for (auto& it : items) {
        const ComputedStyle* ks = it.k->st;
        resolveAxis(ks->gridColStart, ks->gridColEnd, cLines, it.c0, it.cs);
        resolveAxis(ks->gridRowStart, ks->gridRowEnd, rLines, it.r0, it.rs);
        it.cs = std::min(it.cs, 1000);
        it.rs = std::min(it.rs, 1000);
    }
    int nCols = (int)cols.size();
    for (auto& it : items) nCols = std::max(nCols, (it.c0 >= 0 ? it.c0 : 0) + it.cs);
    nCols = std::min(nCols, 1000);
    Occupancy occ(nCols);
    for (auto& it : items)   // najpierw elementy z określonym wierszem i kolumną
        if (it.c0 >= 0 && it.r0 >= 0) occ.mark(it.r0, it.c0, it.rs, it.cs);
    int curR = 0, curC = 0;
    for (auto& it : items) {
        if (it.c0 >= 0 && it.r0 >= 0) continue;
        if (it.r0 >= 0) {   // stały wiersz, szukamy kolumny
            int cc = 0;
            while (cc + it.cs <= nCols && !occ.fits(it.r0, cc, it.rs, it.cs)) ++cc;
            it.c0 = cc + it.cs <= nCols ? cc : 0;
            occ.mark(it.r0, it.c0, it.rs, std::min(it.cs, nCols));
            continue;
        }
        if (it.c0 >= 0) {   // stała kolumna, szukamy wiersza od kursora
            int rr = curR;
            if (it.c0 < curC) ++rr;
            while (rr < 100000 && !occ.fits(rr, it.c0, it.rs, std::min(it.cs, nCols - it.c0))) ++rr;
            it.r0 = rr;
            occ.mark(it.r0, it.c0, it.rs, std::min(it.cs, nCols - it.c0));
            curR = rr; curC = it.c0 + it.cs;
            continue;
        }
        int cs = std::min(it.cs, nCols);
        for (int guard = 0; guard < 200000; ++guard) {
            if (curC + cs > nCols) { curC = 0; ++curR; continue; }
            if (occ.fits(curR, curC, it.rs, cs)) break;
            ++curC;
        }
        it.r0 = curR; it.c0 = curC; it.cs = cs;
        occ.mark(curR, curC, it.rs, cs);
        curC += cs;
    }
    while ((int)cols.size() < nCols) cols.push_back({s->gridAutoCols});
    int nRows = (int)rows.size();
    for (auto& it : items) nRows = std::max(nRows, it.r0 + it.rs);
    nRows = std::min(nRows, 100000);
    while ((int)rows.size() < nRows) rows.push_back({s->gridAutoRows});

    // --- szerokości kolumn: potrzeby treści z elementów zajmujących jedną kolumnę
    std::vector<float> needC((size_t)nCols, 0.f);
    for (auto& it : items) {
        if (it.cs != 1 || it.c0 < 0 || it.c0 >= nCols) continue;
        const GridTrack& t = cols[it.c0].t;
        bool content = t.min.kind == GridSize::Auto || t.min.kind == GridSize::MinContent ||
                       t.min.kind == GridSize::MaxContent || t.max.kind == GridSize::Auto ||
                       t.max.kind == GridSize::MaxContent || t.max.kind == GridSize::MinContent;
        if (!content) continue;
        float mn, mx;
        intrinsic(c, it.k, mn, mx);
        Edges ke = edgesOf(it.k, cw);
        float use = t.max.kind == GridSize::MinContent ? mn : (t.max.kind == GridSize::Fr ? mn : mx);
        needC[it.c0] = fmax2(needC[it.c0], use + ke.ml + ke.mr);
    }
    bool stretch = s->justifyContent == Justify::Start;   // "normal" = rozciąganie ścieżek auto
    sizeTracks(cols, cw, cg, needC, stretch);
    std::vector<float> cx((size_t)nCols + 1, 0.f);
    for (int i = 0; i < nCols; ++i) cx[i + 1] = cx[i] + cols[i].size + (i + 1 < nCols ? cg : 0);
    float usedW = cx[nCols];
    float jOff = 0, jGap = 0;
    if (usedW < cw) {
        float fr = cw - usedW;
        switch (s->justifyContent) {
            case Justify::Center: jOff = fr / 2; break;
            case Justify::End: jOff = fr; break;
            case Justify::SpaceBetween: if (nCols > 1) jGap = fr / (nCols - 1); break;
            case Justify::SpaceAround: jGap = fr / nCols; jOff = jGap / 2; break;
            case Justify::SpaceEvenly: jGap = fr / (nCols + 1); jOff = jGap; break;
            default: break;
        }
    }
    auto colX = [&](int i) { return jOff + cx[i] + jGap * i; };

    // --- układ elementów w szerokości obszaru
    std::vector<float> needR((size_t)nRows, 0.f);
    for (auto& it : items) {
        Box* k = it.k;
        int ce = std::min(nCols, it.c0 + it.cs);
        float areaW = pos0(colX(ce) - colX(it.c0) - (ce < nCols ? cg + jGap : 0));
        if (ce >= nCols) areaW = pos0(colX(nCols - 1) + cols[nCols - 1].size - colX(it.c0));
        computeEdges(k, areaW);
        Align js = k->st->justifySelfAuto ? s->justifyItems : k->st->justifySelf;
        if (js == Align::Stretch || lenDefinite(effWidth(k), areaW)) prepareBox(c, k, areaW, WMode::Fill);
        else prepareBox(c, k, areaW, WMode::Shrink);
        float rowSpecH = -1;
        if (it.rs == 1 && it.r0 < (int)rows.size()) {
            float px = gsizePx(rows[it.r0].t.max, specH);
            if (px >= 0 && gsizePx(rows[it.r0].t.min, specH) >= 0) rowSpecH = px;
        }
        layoutContents(c, k, rowSpecH >= 0 ? rowSpecH : specH, nullptr, 0, 0);
        float outer = k->h + k->mt + k->mb;
        if (it.rs == 1) needR[it.r0] = fmax2(needR[it.r0], outer);
        k->x = colX(it.c0) + k->ml;
        if (js == Align::Center) k->x += pos0(areaW - k->w - k->ml - k->mr) / 2;
        else if (js == Align::End) k->x += pos0(areaW - k->w - k->ml - k->mr);
    }
    bool rowsDefinite = specH >= 0;
    sizeTracks(rows, rowsDefinite ? specH : -1, rg, needR, false);
    // elementy na kilka wierszy: brakującą wysokość dokładamy do ostatniego wiersza ścieżki
    for (auto& it : items) {
        if (it.rs <= 1) continue;
        float have = 0;
        int re = std::min(nRows, it.r0 + it.rs);
        for (int r = it.r0; r < re; ++r) have += rows[r].size + (r + 1 < re ? rg : 0);
        float outer = it.k->h + it.k->mt + it.k->mb;
        if (outer > have && re > it.r0) rows[re - 1].size += outer - have;
    }
    std::vector<float> ry((size_t)nRows + 1, 0.f);
    for (int i = 0; i < nRows; ++i) ry[i + 1] = ry[i] + rows[i].size + (i + 1 < nRows ? rg : 0);

    for (auto& it : items) {
        Box* k = it.k;
        int re = std::min(nRows, it.r0 + it.rs);
        float y0 = ry[it.r0], areaH = pos0(ry[re] - y0 - (re < nRows ? rg : 0));
        if (re >= nRows) areaH = pos0(ry[nRows] - y0);
        Align al = alignOf(b, k);
        float outer = k->h + k->mt + k->mb, off = 0;
        if (al == Align::Stretch && !lenDefinite(k->st->height, specH) && k->inner != Inner::Replaced)
            k->h = fmax2(k->h, areaH - k->mt - k->mb);
        else if (al == Align::Center) off = (areaH - outer) / 2;
        else if (al == Align::End) off = areaH - outer;
        k->x += left;
        k->y = top + y0 + off + k->mt;
        if (b->firstBaseline < 0 && k->firstBaseline >= 0 && it.r0 == 0) b->firstBaseline = k->y + k->firstBaseline;
    }
    return pos0(ry[nRows]);
}

// ------------------------------------------------------------------ tables
static void buildTable(Box* b) {
    if (b->table) return;
    b->table.reset(new TableInfo());
    TableInfo& t = *b->table;
    if (b->node) {
        const std::string* cs = b->node->attr("cellspacing");
        if (cs) {
            float v = (float)std::atof(cs->c_str());
            if (v >= 0 && v < 1000) t.spacing = v;
        }
    }
    std::vector<Box*> head, body, foot;
    for (Box* k : b->kids) {
        if (k->isAbs) continue;
        if (k->inner == Inner::RowGroup) {
            if (k->st->display == Display::TableHeaderGroup) head.push_back(k);
            else if (k->st->display == Display::TableFooterGroup) foot.push_back(k);
            else body.push_back(k);
        } else if (k->inner == Inner::Row) body.push_back(k);
        else t.captions.push_back(k);
    }
    std::vector<int> spanLeft;
    auto addRow = [&](Box* r) {
        int ri = (int)t.rows.size();
        t.rows.push_back(r);
        int col = 0;
        for (Box* cell : r->kids) {
            if (cell->inner != Inner::Cell) continue;
            while (col < (int)spanLeft.size() && spanLeft[col] > 0) ++col;
            int cs = cell->colspan < 1 ? 1 : cell->colspan;
            int rs = cell->rowspan < 1 ? 1 : cell->rowspan;
            if (col + cs > 1000) cs = 1;
            if (col + cs > 1000) break;
            t.cells.push_back({cell, ri, col, cs, rs});
            if ((int)spanLeft.size() < col + cs) spanLeft.resize((size_t)(col + cs), 0);
            for (int q = col; q < col + cs; ++q) spanLeft[q] = rs;
            col += cs;
        }
        for (int& v : spanLeft) if (v > 0) --v;
        t.ncols = std::max(t.ncols, (int)spanLeft.size());
    };
    auto addGroupOrRow = [&](Box* k) {
        if (k->inner == Inner::Row) { addRow(k); return; }
        int first = (int)t.rows.size();
        for (Box* r : k->kids) if (r->inner == Inner::Row) addRow(r);
        t.groups.push_back({k, first, (int)t.rows.size()});
    };
    for (Box* k : head) addGroupOrRow(k);
    for (Box* k : body) addGroupOrRow(k);
    for (Box* k : foot) addGroupOrRow(k);
    // trim rowspans that run past the table end
    for (auto& cl : t.cells)
        if (cl.row + cl.rs > (int)t.rows.size()) cl.rs = (int)t.rows.size() - cl.row;
}

static void tableColumns(Ctx& c, Box* b) {
    TableInfo& t = *b->table;
    if (t.colsDone) return;
    t.colsDone = true;
    size_t n = (size_t)t.ncols;
    t.colMin.assign(n, 0);
    t.colMax.assign(n, 0);
    t.colPct.assign(n, 0);
    for (int pass = 0; pass < 2; ++pass) {
        for (auto& cl : t.cells) {
            if ((pass == 0) != (cl.cs == 1)) continue;
            float mn, mx;
            intrinsic(c, cl.box, mn, mx);
            Length W = effWidth(cl.box);
            if (cl.cs == 1) {
                size_t i = (size_t)cl.col;
                t.colMin[i] = fmax2(t.colMin[i], mn);
                t.colMax[i] = fmax2(t.colMax[i], mx);
                if (W.unit == Length::Percent) t.colPct[i] = fmax2(t.colPct[i], clampF(W.value, 0, 100));
            } else {
                float smin = t.spacing * (float)(cl.cs - 1), smax = smin;
                size_t a = (size_t)cl.col, e = std::min(n, a + (size_t)cl.cs);
                for (size_t i = a; i < e; ++i) { smin += t.colMin[i]; smax += t.colMax[i]; }
                if (e <= a) continue;
                float k = (float)(e - a);
                if (mn > smin) for (size_t i = a; i < e; ++i) t.colMin[i] += (mn - smin) / k;
                if (mx > smax) for (size_t i = a; i < e; ++i) t.colMax[i] += (mx - smax) / k;
            }
        }
    }
    for (size_t i = 0; i < n; ++i) t.colMax[i] = fmax2(t.colMax[i], t.colMin[i]);
}

void tableIntrinsic(Ctx& c, Box* b, float& mn, float& mx) {
    buildTable(b);
    tableColumns(c, b);
    TableInfo& t = *b->table;
    float sp = t.ncols > 0 ? t.spacing * (float)(t.ncols + 1) : 0;
    mn = sp;
    mx = sp;
    for (int i = 0; i < t.ncols; ++i) { mn += t.colMin[i]; mx += t.colMax[i]; }
    for (Box* cap : t.captions) {
        float a, m;
        intrinsic(c, cap, a, m);
        mn = fmax2(mn, a);
    }
}

float layoutTable(Ctx& c, Box* b, float cw) {
    buildTable(b);
    tableColumns(c, b);
    TableInfo& t = *b->table;
    float left = b->bl + b->pl, top = b->bt + b->pt;
    int n = t.ncols;
    float sp = t.spacing;
    float avail = pos0(cw - (n > 0 ? sp * (float)(n + 1) : 0));
    std::vector<float> colW((size_t)n, 0);
    float pctSum = 0, restMin = 0, restMax = 0;
    for (int i = 0; i < n; ++i) {
        if (t.colPct[i] > 0) {
            colW[i] = fmax2(t.colMin[i], avail * t.colPct[i] / 100.f);
            pctSum += colW[i];
        } else {
            restMin += t.colMin[i];
            restMax += t.colMax[i];
        }
    }
    float rest = pos0(avail - pctSum);
    int restCount = 0;
    for (int i = 0; i < n; ++i) if (t.colPct[i] <= 0) ++restCount;
    for (int i = 0; i < n; ++i) {
        if (t.colPct[i] > 0) continue;
        if (rest >= restMax) {
            float extra = rest - restMax;
            if (restMax > 0) colW[i] = t.colMax[i] + extra * t.colMax[i] / restMax;
            else colW[i] = restCount ? rest / (float)restCount : 0;
        } else if (rest >= restMin && restMax > restMin) {
            colW[i] = t.colMin[i] + (t.colMax[i] - t.colMin[i]) * (rest - restMin) / (restMax - restMin);
        } else colW[i] = t.colMin[i];
    }
    std::vector<float> colX((size_t)n + 1, 0);
    float xx = sp;
    for (int i = 0; i < n; ++i) { colX[i] = xx; xx += colW[i] + sp; }
    colX[n] = xx;
    float y = 0;
    for (Box* cap : t.captions) {
        prepareBox(c, cap, cw, WMode::Fill);
        layoutContents(c, cap, -1, nullptr, 0, 0);
        cap->x = left + cap->ml;
        cap->y = top + y + cap->mt;
        y += cap->h + cap->mt + cap->mb;
    }
    size_t nr = t.rows.size();
    std::vector<float> rowY(nr, 0), rowH(nr, 0);
    // lay out cells
    for (auto& cl : t.cells) {
        float w = colX[std::min(n, cl.col + cl.cs)] - colX[cl.col] - sp;
        prepareBox(c, cl.box, cw, WMode::Fill, pos0(w));
        layoutContents(c, cl.box, -1, nullptr, 0, 0);
    }
    for (size_t r = 0; r < nr; ++r) {
        Box* row = t.rows[r];
        rowH[r] = pos0(lenPx(row->st->height, -1, 0));
    }
    for (auto& cl : t.cells)
        if (cl.rs <= 1) rowH[(size_t)cl.row] = fmax2(rowH[(size_t)cl.row], cl.box->h);
    // rowspan cells: grow the last spanned row if needed
    for (auto& cl : t.cells) {
        if (cl.rs <= 1) continue;
        float sum = sp * (float)(cl.rs - 1);
        for (int q = 0; q < cl.rs; ++q) sum += rowH[(size_t)(cl.row + q)];
        if (cl.box->h > sum) rowH[(size_t)(cl.row + cl.rs - 1)] += cl.box->h - sum;
    }
    float ry = y + (nr ? sp : 0);
    for (size_t r = 0; r < nr; ++r) {
        rowY[r] = ry;
        ry += rowH[r] + sp;
    }
    float total = nr ? ry : y;
    // cells: final height + vertical alignment
    for (auto& cl : t.cells) {
        Box* cell = cl.box;
        float h = rowH[(size_t)cl.row];
        if (cl.rs > 1) h = rowY[(size_t)(cl.row + cl.rs - 1)] + rowH[(size_t)(cl.row + cl.rs - 1)] - rowY[(size_t)cl.row];
        float natural = cell->h;
        float inner = cell->contentH + cell->edgesV();
        cell->h = fmax2(h, natural);
        float free = cell->h - fmax2(inner, 0.f);
        VerticalAlign va = cell->st->verticalAlign;
        if (va == VerticalAlign::Top || va == VerticalAlign::TextTop) free = 0;
        else if (va == VerticalAlign::Bottom || va == VerticalAlign::TextBottom) {}
        else free /= 2;
        if (free > 0.01f) shiftContents(cell, free);
        cell->memoValid = false;
        cell->x = colX[cl.col];
        cell->y = 0;
    }
    // rows and groups geometry
    std::vector<Box*> rowGroup(nr, nullptr);
    for (auto& g : t.groups) {
        if (g.first >= g.last) {
            g.box->x = left;
            g.box->y = top + y;
            g.box->w = cw;
            g.box->h = 0;
            continue;
        }
        g.box->x = left;
        g.box->y = top + rowY[(size_t)g.first];
        g.box->w = cw;
        g.box->h = rowY[(size_t)g.last - 1] + rowH[(size_t)g.last - 1] - rowY[(size_t)g.first];
        for (int r = g.first; r < g.last; ++r) rowGroup[(size_t)r] = g.box;
    }
    for (size_t r = 0; r < nr; ++r) {
        Box* row = t.rows[r];
        row->w = cw;
        row->h = rowH[r];
        if (rowGroup[r]) {
            row->x = 0;
            row->y = rowY[r] - (rowGroup[r]->y - top);
        } else {
            row->x = left;
            row->y = top + rowY[r];
        }
    }
    // baseline: first row's first cell
    for (auto& cl : t.cells) {
        if (cl.box->firstBaseline >= 0) {
            b->firstBaseline = top + rowY[(size_t)cl.row] + cl.box->firstBaseline;
            break;
        }
    }
    b->lastBaseline = b->firstBaseline;
    // abs children of the table
    for (Box* k : b->kids) if (k->isAbs) { k->staticPosX = left; k->staticPosY = top; }
    return pos0(total);
}

}  // namespace lay
}  // namespace gm
