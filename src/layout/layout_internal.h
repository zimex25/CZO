// CZO Engine — layout: wewnętrzne struktury (drzewo pudełek, kontekst, fragmenty linii).
#pragma once
#include <cmath>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
#include "gm/layout.h"

namespace gm {
namespace lay {

constexpr float kMax = 1e6f;   // clamp for all sizes / coordinates
constexpr float kInf = 1e9f;

inline float sane(float v) {
    if (!(v == v)) return 0.f;
    if (v > kMax) return kMax;
    if (v < -kMax) return -kMax;
    return v;
}
inline float pos0(float v) {
    v = sane(v);
    return v < 0 ? 0.f : v;
}
inline float fmax2(float a, float b) { return a > b ? a : b; }
inline float fmin2(float a, float b) { return a < b ? a : b; }

/// Px -> value, Percent -> ref*v/100 (only when ref >= 0), otherwise fallback.
inline float lenPx(const Length& l, float ref, float fallback) {
    if (l.unit == Length::Px) return sane(l.value);
    if (l.unit == Length::Percent) return ref >= 0 ? sane(ref * l.value / 100.f) : fallback;
    return fallback;
}
inline bool lenDefinite(const Length& l, float ref) {
    return l.unit == Length::Px || (l.unit == Length::Percent && ref >= 0);
}

enum class Inner : uint8_t { Flow, Inline, Text, Br, Replaced, Control, Table, RowGroup, Row, Cell, Flex, Grid };
enum class FragKind : uint8_t { Text, Atomic, Float, Decor, Abs, Anchor };
enum class PieceKind : uint8_t { Word, Space, Open, Close, Atomic, Br, Float, Abs };

struct Box;

/// Fragment of inline content of a block container (coordinates relative to container border box).
struct Frag {
    FragKind kind = FragKind::Text;
    bool openL = true, openR = true;   // Decor: draw left/right edge on this line
    uint16_t font = 0;
    float x = 0, y = 0, w = 0, h = 0;
    float baseline = 0;
    Box* box = nullptr;                // Text: text box; Atomic/Float/Abs: the box; Decor: inline box
    float shift = 0;                   // Text: baseline shift (sub/super)
    std::string text;                  // Text: merged words of this run
};

/// Unit of inline content used by the line breaker.
struct Piece {
    PieceKind kind = PieceKind::Word;
    bool bb = false;            // break opportunity before this piece
    bool collapsible = false;   // Space: removable at line start/end
    uint16_t font = 0;
    float w = 0;
    Box* box = nullptr;
    uint32_t off = 0, len = 0;  // Word/Space: range in box->text
    float shift = 0;            // baseline shift (sub/super), + = down
};

struct TableInfo {
    struct Cell { Box* box; int row, col, cs, rs; };
    struct Group { Box* box; int first, last; };   // rows [first, last)
    std::vector<Box*> rows;
    std::vector<Group> groups;
    std::vector<Box*> captions;
    std::vector<Cell> cells;
    int ncols = 0;
    float spacing = 2;
    std::vector<float> colMin, colMax, colPct;
    bool colsDone = false;
};

struct Box {
    Node* node = nullptr;               // nullptr for anonymous / generated boxes
    const ComputedStyle* st = nullptr;
    Box* parent = nullptr;
    std::vector<Box*> kids;
    Inner inner = Inner::Flow;
    ControlKind ctl = ControlKind::Text;
    bool inlineLevel = false;
    bool isFloat = false, isAbs = false, isFixed = false, positioned = false;
    bool hasInline = false, anon = false, bfcRoot = false;
    bool authorButton = false;          // <button>: zwykłe pudełko z dziećmi + niewidoczna kontrolka do kliknięć
    bool intrDone = false, needsOpen = false;
    uint8_t deco = 0;                   // 1 underline, 2 line-through, 4 overline
    Node* link = nullptr;               // nearest <a href> ancestor (or self)
    std::string text;                   // Text: text (processed after piece building); Control: label
    std::string marker;                 // outside list marker text
    std::string url;                    // Replaced / image button
    float imgW = 0, imgH = 0, attrW = -1, attrH = -1;
    float x = 0, y = 0, w = 0, h = 0;   // border box; x,y relative to coordinate parent's border box
    float mt = 0, mr = 0, mb = 0, ml = 0, pt = 0, pr = 0, pb = 0, pl = 0, bt = 0, br = 0, bb = 0, bl = 0;
    float mbEff = 0, contentH = 0;
    float firstBaseline = -1, lastBaseline = -1;   // relative to border-box top
    float iMin = 0, iMax = 0;
    float staticPosX = 0, staticPosY = 0;   // abs: static position (margin-box) relative to parent border box
    float memoW = -1, memoF = -2, memoCbH = -2, memoH = 0;   // layout memo (BFC roots only)
    bool memoValid = false;
    int colspan = 1, rowspan = 1;
    std::vector<Frag> frags;
    std::unique_ptr<std::vector<Piece>> pieces;
    std::unique_ptr<TableInfo> table;

    float edgesH() const { return pl + pr + bl + br; }
    float edgesV() const { return pt + pb + bt + bb; }
};

struct FloatRec { float x, y, w, h; bool left; };

/// Floats of one block formatting context (coordinates relative to BFC root content box).
struct FloatCtx {
    std::vector<FloatRec> fl;
    float lastTop = -kInf;

    void avail(float y, float h, float cl, float cr, float& l, float& r) const {
        l = cl; r = cr;
        if (h < 1) h = 1;
        for (const FloatRec& f : fl) {
            if (f.y < y + h && f.y + f.h > y && f.h > 0) {
                if (f.left) l = fmax2(l, f.x + f.w);
                else r = fmin2(r, f.x);
            }
        }
    }
    bool any(float y, float h) const {
        if (h < 1) h = 1;
        for (const FloatRec& f : fl) if (f.y < y + h && f.y + f.h > y && f.h > 0) return true;
        return false;
    }
    float nextBottom(float y) const {
        float best = kInf;
        for (const FloatRec& f : fl) {
            float b = f.y + f.h;
            if (b > y + 0.01f && b < best) best = b;
        }
        return best >= kInf ? y : best;
    }
    float clearY(Clear c) const {
        float y = -kInf;
        for (const FloatRec& f : fl) {
            if (c == Clear::Both || (c == Clear::Left && f.left) || (c == Clear::Right && !f.left))
                y = fmax2(y, f.y + f.h);
        }
        return y;
    }
    float maxBottom() const {
        float y = 0;
        for (const FloatRec& f : fl) y = fmax2(y, f.y + f.h);
        return y;
    }
    void place(bool left, float w, float h, float y, float cl, float cr, float& ox, float& oy) {
        if (y < lastTop) y = lastTop;
        for (int guard = 0; guard < 200; ++guard) {
            float l, r;
            avail(y, h, cl, cr, l, r);
            if (r - l >= w - 0.01f || !any(y, h)) {
                ox = left ? l : r - w;
                oy = y;
                fl.push_back({ox, oy, w, h, left});
                lastTop = y;
                return;
            }
            float ny = nextBottom(y);
            if (ny <= y) break;
            y = ny;
        }
        ox = left ? cl : cr - w;
        oy = y;
        fl.push_back({ox, oy, w, h, left});
        lastTop = y;
    }
};

enum class WMode : uint8_t { Fill, Shrink };

struct Ctx {
    TextMeasurer& tm;
    ImageProvider& img;
    float vw = 1280, vh = 800;
    std::string baseUrl;
    std::deque<Box> boxes;
    std::deque<ComputedStyle> styles;
    std::map<std::pair<const ComputedStyle*, int>, const ComputedStyle*> anonCache;
    std::vector<FontDesc> fonts;
    std::vector<FontMetrics> fmetrics;
    std::vector<float> spaceW;
    std::unordered_map<const ComputedStyle*, uint16_t> fontOfStyle;
    std::unordered_map<std::string, float> wcache;
    std::string keybuf;
    ComputedStyle defaultStyle;
    bool collectRects = false;

    Ctx(TextMeasurer& t, ImageProvider& i) : tm(t), img(i) {}

    Box* newBox() {
        boxes.emplace_back();
        return &boxes.back();
    }
    uint16_t fontId(const ComputedStyle* st);
    const FontMetrics& metrics(uint16_t f) const { return fmetrics[f]; }
    float measure(uint16_t f, std::string_view s);        // cached
    float measureRaw(uint16_t f, std::string_view s);     // uncached
    float lineHeight(const ComputedStyle* st, uint16_t f) const {
        if (st->lineHeight >= 0 && st->lineHeight == st->lineHeight) return fmin2(st->lineHeight, 1e4f);
        const FontMetrics& m = fmetrics[f];
        return m.ascent + m.descent + m.lineGap;
    }
};

// ---- box_tree.cpp
Box* buildBoxTree(Ctx& c, Document& doc);
std::string resolveUrlLocal(const std::string& base, const std::string& rel);
uint32_t utf8Next(std::string_view s, size_t& i);
size_t utf8Count(std::string_view s);
std::string transformText(std::string_view s, TextTransform t, bool& wordStart);
bool isWsOnlyText(const Box* b);

// ---- block.cpp
struct Edges { float mt, mr, mb, ml, pt, pr, pb, pl, bt, br, bb, bl; };
Edges edgesOf(const Box* b, float cbW);
void computeEdges(Box* b, float cbW);
Length effWidth(const Box* b);
float clampF(float v, float lo, float hi);
void prepareBox(Ctx& c, Box* b, float cbW, WMode mode, float forcedW = -1, float availOverride = -1);
void placeFloat(Ctx& c, Box* k, float cw, float cbH, FloatCtx* fc, float fx, float fy, float cl, float cr, float yFc);
void shiftContents(Box* b, float dy);
void collectOptions(const Node* sel, std::vector<std::string>& opts, int& selected);
void layoutContents(Ctx& c, Box* b, float cbH, FloatCtx* fc, float offX, float offY, float forcedH = -1);
void layoutAtomic(Ctx& c, Box* b, float cbW);
void intrinsic(Ctx& c, Box* b, float& mn, float& mx);
void replacedContentSize(Ctx& c, Box* b, float cbW, float cbH, float eh, float ev, float& cw, float& ch);
/// Lays out an absolutely positioned box against containing block rect (document or viewport coords).
/// sx, sy = static position (margin-box top-left) in the same coordinates. Returns border-box origin.
void layoutAbsBox(Ctx& c, Box* a, const Rect& cb, float sx, float sy, float& ox, float& oy);

// ---- text.cpp
std::vector<Piece>& ensurePieces(Ctx& c, Box* b);
float layoutInline(Ctx& c, Box* b, float cw, FloatCtx* fc, float offX, float offY);
void inlineIntrinsic(Ctx& c, Box* b, float& mn, float& mx);

// ---- formatting.cpp
float layoutFlex(Ctx& c, Box* b, float cw, float specH);
float layoutGrid(Ctx& c, Box* b, float cw, float specH);
float layoutTable(Ctx& c, Box* b, float cw);
void tableIntrinsic(Ctx& c, Box* b, float& mn, float& mx);

// ---- paint.cpp
void paintTree(Ctx& c, Box* icb, LayoutResult& out);

}  // namespace lay
}  // namespace gm
