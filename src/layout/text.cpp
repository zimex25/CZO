// CZO Engine — layout: formatowanie inline (słowa, łamanie wierszy, line boxy).
#include <algorithm>
#include <cctype>
#include "layout_internal.h"

namespace gm {
namespace lay {

// ------------------------------------------------------------------ fonts & measuring
uint16_t Ctx::fontId(const ComputedStyle* st) {
    auto it = fontOfStyle.find(st);
    if (it != fontOfStyle.end()) return it->second;
    FontDesc fd;
    fd.family = st->fontFamily;
    float sz = st->fontSize;
    if (!(sz > 0)) sz = 16;
    if (sz > 2000) sz = 2000;
    fd.size = sz;
    fd.weight = st->fontWeight;
    fd.italic = st->italic;
    uint16_t id = 0;
    bool found = false;
    for (size_t i = 0; i < fonts.size(); ++i) {
        if (fonts[i] == fd) { id = (uint16_t)i; found = true; break; }
    }
    if (!found) {
        if (fonts.size() >= 65000) id = 0;
        else {
            fonts.push_back(fd);
            FontMetrics m = tm.metrics(fd);
            if (!(m.ascent >= 0) || m.ascent > 1e4f) m.ascent = sz * 0.8f;
            if (!(m.descent >= 0) || m.descent > 1e4f) m.descent = sz * 0.2f;
            if (!(m.lineGap >= 0) || m.lineGap > 1e4f) m.lineGap = 0;
            fmetrics.push_back(m);
            id = (uint16_t)(fonts.size() - 1);
            spaceW.push_back(0);
            spaceW[id] = measureRaw(id, " ");
        }
    }
    fontOfStyle[st] = id;
    return id;
}

float Ctx::measureRaw(uint16_t f, std::string_view s) {
    if (s.empty() || f >= fonts.size()) return 0;
    float w = tm.width(fonts[f], std::string(s));
    return clampF(sane(w), 0, kMax);
}

float Ctx::measure(uint16_t f, std::string_view s) {
    if (s.empty()) return 0;
    keybuf.clear();
    keybuf.push_back((char)(f & 0xFF));
    keybuf.push_back((char)(f >> 8));
    keybuf.append(s.data(), s.size());
    auto it = wcache.find(keybuf);
    if (it != wcache.end()) return it->second;
    float w = measureRaw(f, s);
    wcache.emplace(keybuf, w);
    return w;
}

// ------------------------------------------------------------------ pieces
static bool isCjk(uint32_t cp) {
    return (cp >= 0x2E80 && cp <= 0x9FFF) || (cp >= 0xAC00 && cp <= 0xD7AF) || (cp >= 0xF900 && cp <= 0xFAFF) ||
           (cp >= 0xFF00 && cp <= 0xFFEF) || (cp >= 0x20000 && cp <= 0x2FFFF);
}

namespace {
struct PieceBuilder {
    Ctx& c;
    std::vector<Piece>& P;
    bool lastSpace = true;
    bool pendingBreak = false;
    bool capStart = true;
    float shift = 0;
    int col = 0;

    void push(Piece p) {
        if (p.kind != PieceKind::Space) {
            p.bb = p.bb || pendingBreak;
            pendingBreak = false;
        }
        p.shift = shift;
        P.push_back(p);
    }

    void text(Box* k) {
        const ComputedStyle* s = k->st;
        WhiteSpace ws = s->whiteSpace;
        bool collapse = ws == WhiteSpace::Normal || ws == WhiteSpace::NoWrap || ws == WhiteSpace::PreLine;
        bool wrap = ws != WhiteSpace::NoWrap && ws != WhiteSpace::Pre;
        bool keepNl = ws == WhiteSpace::Pre || ws == WhiteSpace::PreWrap || ws == WhiteSpace::PreLine;
        uint16_t f = c.fontId(s);
        float ls = s->letterSpacing;
        if (!(ls == ls) || ls > 1000 || ls < -100) ls = 0;
        float wsp = s->wordSpacing;
        if (!(wsp == wsp) || wsp > 1000 || wsp < -100) wsp = 0;
        std::string src;
        if (s->textTransform != TextTransform::None) src = transformText(k->text, s->textTransform, capStart);
        else src.swap(k->text);
        std::string out;
        out.reserve(src.size());
        size_t wstart = std::string::npos;
        auto flushWord = [&](bool breakAfter) {
            if (wstart == std::string::npos) return;
            Piece p;
            p.kind = PieceKind::Word;
            p.font = f;
            p.box = k;
            p.off = (uint32_t)wstart;
            p.len = (uint32_t)(out.size() - wstart);
            std::string_view sv(out.data() + wstart, p.len);
            p.w = c.measure(f, sv);
            if (ls != 0) p.w = fmax2(0.f, p.w + ls * (float)utf8Count(sv));
            push(p);
            wstart = std::string::npos;
            if (breakAfter && wrap) pendingBreak = true;
        };
        auto pushSpace = [&](size_t off, size_t len, bool coll) {
            Piece p;
            p.kind = PieceKind::Space;
            p.font = f;
            p.box = k;
            p.off = (uint32_t)off;
            p.len = (uint32_t)len;
            p.collapsible = coll;
            float sw = coll ? c.spaceW[f] : c.measure(f, std::string_view(out.data() + off, len));
            p.w = pos0(sw + (wsp + ls) * (float)len);
            push(p);
            if (wrap) pendingBreak = true;
        };
        size_t i = 0, n = src.size();
        while (i < n) {
            unsigned char ch = (unsigned char)src[i];
            if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f') {
                flushWord(false);
                if (ch == '\n' && keepNl) {
                    Piece p;
                    p.kind = PieceKind::Br;
                    p.font = f;
                    p.box = k;
                    push(p);
                    lastSpace = true;
                    col = 0;
                    ++i;
                    continue;
                }
                if (collapse) {
                    if (!lastSpace) {
                        size_t off = out.size();
                        out.push_back(' ');
                        pushSpace(off, 1, true);
                        lastSpace = true;
                    }
                    ++i;
                    continue;
                }
                // preserved spaces (pre / pre-wrap)
                size_t off = out.size();
                while (i < n) {
                    char c2 = src[i];
                    if (c2 == ' ' || c2 == '\f') { out.push_back(' '); ++col; }
                    else if (c2 == '\t') {
                        int sp = 8 - (col % 8);
                        out.append((size_t)sp, ' ');
                        col += sp;
                    } else if (c2 == '\r') {
                    } else break;
                    ++i;
                }
                if (out.size() > off) pushSpace(off, out.size() - off, false);
                lastSpace = false;
                continue;
            }
            if (ch < 0x80 && ch != '-' && ch != '/') {   // fast path: plain ASCII
                if (wstart == std::string::npos) wstart = out.size();
                out.push_back((char)ch);
                ++i;
                ++col;
                lastSpace = false;
                continue;
            }
            size_t cs = i;
            uint32_t cp = utf8Next(src, i);
            if (cp == 0xAD || cp == 0x200B) {  // soft hyphen / zero width space: break opportunity
                flushWord(true);
                continue;
            }
            bool cjk = wrap && isCjk(cp);
            if (cjk) flushWord(false);
            if (wstart == std::string::npos) wstart = out.size();
            out.append(src.data() + cs, i - cs);
            ++col;
            lastSpace = false;
            if (cjk) {
                flushWord(false);
                pendingBreak = true;
            } else if (cp == '-' && wrap && out.size() - wstart > 1 && i < n) {
                unsigned char nx = (unsigned char)src[i];
                if (nx >= 0x80 || std::isalnum(nx)) flushWord(true);
            } else if (cp == '/' && wrap && out.size() - wstart > 24 && i < n) {
                flushWord(true);   // long URLs: allow break after '/'
            }
        }
        flushWord(false);
        k->text.swap(out);
    }

    void inl(Box* b, int depth) {
        for (Box* k : b->kids) {
            switch (k->inner) {
                case Inner::Text: text(k); break;
                case Inner::Br: {
                    Piece p;
                    p.kind = PieceKind::Br;
                    p.font = c.fontId(k->st);
                    p.box = k;
                    push(p);
                    lastSpace = true;
                    col = 0;
                    break;
                }
                case Inner::Inline: {
                    float savedShift = shift;
                    VerticalAlign va = k->st->verticalAlign;
                    if (va == VerticalAlign::Sub) shift += k->st->fontSize * 0.25f;
                    else if (va == VerticalAlign::Super) shift -= k->st->fontSize * 0.4f;
                    if (k->needsOpen) {
                        computeEdges(k, -1);
                        Piece p;
                        p.kind = PieceKind::Open;
                        p.box = k;
                        p.font = c.fontId(k->st);
                        p.w = pos0(k->ml + k->bl + k->pl);
                        push(p);
                    }
                    if (depth < 1000) inl(k, depth + 1);
                    if (k->needsOpen) {
                        Piece p;
                        p.kind = PieceKind::Close;
                        p.box = k;
                        p.font = c.fontId(k->st);
                        p.w = pos0(k->mr + k->br + k->pr);
                        P.push_back(p);
                        P.back().shift = shift;
                    }
                    shift = savedShift;
                    break;
                }
                default: {
                    Piece p;
                    p.box = k;
                    if (k->isAbs) {
                        p.kind = PieceKind::Abs;
                        P.push_back(p);
                    } else if (k->isFloat) {
                        p.kind = PieceKind::Float;
                        P.push_back(p);
                    } else {
                        WhiteSpace ws = b->st->whiteSpace;
                        bool wrap = ws != WhiteSpace::NoWrap && ws != WhiteSpace::Pre;
                        p.kind = PieceKind::Atomic;
                        p.bb = wrap;
                        push(p);
                        pendingBreak = wrap;
                        lastSpace = false;
                    }
                    break;
                }
            }
        }
    }
};
}  // namespace

std::vector<Piece>& ensurePieces(Ctx& c, Box* b) {
    if (b->pieces) return *b->pieces;
    b->pieces.reset(new std::vector<Piece>());
    PieceBuilder pb{c, *b->pieces};
    pb.inl(b, 0);
    b->pieces->shrink_to_fit();
    return *b->pieces;
}

// ------------------------------------------------------------------ intrinsic
void inlineIntrinsic(Ctx& c, Box* b, float& mn, float& mx) {
    std::vector<Piece>& P = ensurePieces(c, b);
    float line = 0, run = 0;
    mn = mx = 0;
    for (const Piece& p : P) {
        switch (p.kind) {
            case PieceKind::Br:
                mx = fmax2(mx, line);
                mn = fmax2(mn, run);
                line = run = 0;
                break;
            case PieceKind::Abs: break;
            case PieceKind::Atomic:
            case PieceKind::Float: {
                float a, m;
                intrinsic(c, p.box, a, m);
                Edges e = edgesOf(p.box, -1);
                float mg = e.ml + e.mr;
                if (p.bb || p.kind == PieceKind::Float) { mn = fmax2(mn, run); run = 0; }
                run += a + mg;
                mn = fmax2(mn, run);
                if (p.kind == PieceKind::Float) run = 0;
                line += m + mg;
                break;
            }
            case PieceKind::Space:
                line += p.w;
                if (p.collapsible) { mn = fmax2(mn, run); run = 0; }
                else run += p.w;
                break;
            default:
                if (p.bb) { mn = fmax2(mn, run); run = 0; }
                run += p.w;
                line += p.w;
                break;
        }
    }
    mx = fmax2(mx, line);
    mn = fmax2(mn, run);
    float ind = b->st->textIndent;
    if (ind > 0 && ind < kMax) mx += ind;
    mn = fmin2(mn, kMax);
    mx = fmin2(fmax2(mx, mn), kMax);
}

// ------------------------------------------------------------------ line layout
namespace {

struct LI {
    uint32_t pi;
    float x;
};

struct LineCtx {
    Ctx& c;
    Box* b;
    std::vector<Piece>& P;
    FloatCtx* fc;
    float fx, fy;   // content box origin in fc coordinates
    float cw;
    float left, top;  // content box origin in b's border box coordinates
    std::vector<LI> line;
    struct OpenRec { Box* box; float x; bool openL; uint32_t seq; };
    std::vector<OpenRec> open;
    uint32_t seq = 0;
    std::vector<std::pair<uint32_t, Frag>> decor;

    bool lineHasContent() const {
        for (const LI& li : line) {
            const Piece& p = P[li.pi];
            if (p.kind == PieceKind::Word || p.kind == PieceKind::Atomic || p.kind == PieceKind::Br ||
                (p.kind == PieceKind::Space && !p.collapsible) ||
                ((p.kind == PieceKind::Open || p.kind == PieceKind::Close) && p.w > 0))
                return true;
        }
        return false;
    }
};

static void boxDecorVert(Ctx& c, Box* ib, float baseline, float& y, float& h) {
    uint16_t f = c.fontId(ib->st);
    const FontMetrics& m = c.metrics(f);
    y = baseline - m.ascent - ib->pt - ib->bt;
    h = m.ascent + m.descent + ib->pt + ib->pb + ib->bt + ib->bb;
}

static bool hasVisualDecor(const Box* ib) {
    const ComputedStyle* s = ib->st;
    return !s->backgroundColor.transparent() || !s->backgroundImage.empty() || ib->bt > 0 || ib->br > 0 ||
           ib->bb > 0 || ib->bl > 0;
}

}  // namespace

float layoutInline(Ctx& c, Box* b, float cw, FloatCtx* fc, float fx, float fy) {
    std::vector<Piece>& P = ensurePieces(c, b);
    LineCtx L{c, b, P, fc, fx, fy, cw, b->bl + b->pl, b->bt + b->pt, {}, {}, 0, {}};
    const ComputedStyle* cs = b->st;
    uint16_t cf = c.fontId(cs);
    const FontMetrics cm = c.metrics(cf);
    float strutL = c.lineHeight(cs, cf);
    float strutHl = (strutL - (cm.ascent + cm.descent)) / 2;
    bool wrapAll = cs->whiteSpace != WhiteSpace::NoWrap && cs->whiteSpace != WhiteSpace::Pre;
    float indent = cs->textIndent;
    if (!(indent == indent) || indent > kMax || indent < -kMax) indent = 0;

    // size atomic inlines
    for (Piece& p : P) {
        if (p.kind == PieceKind::Atomic) {
            layoutAtomic(c, p.box, cw);
            p.w = pos0(p.box->w + p.box->ml + p.box->mr);
        }
    }

    float y = 0;
    size_t i = 0, n = P.size();
    bool firstLine = true;
    std::vector<Box*> deferredFloats;
    int guard = 0;
    while (i < n) {
        if (++guard > 2000000) break;
        // skip leading collapsible spaces
        while (i < n && P[i].kind == PieceKind::Space && P[i].collapsible) ++i;
        if (i >= n) break;
        // available width at y (move below floats if the first piece cannot fit)
        float lx = fx, lr = fx + cw;
        float firstW = 0;
        for (size_t q = i; q < n; ++q) {
            const Piece& pq = P[q];
            if (pq.kind == PieceKind::Word || pq.kind == PieceKind::Atomic) { firstW = pq.w; break; }
            if (pq.kind == PieceKind::Br || pq.kind == PieceKind::Float) break;
        }
        for (int g = 0; g < 100; ++g) {
            fc->avail(fy + y, strutL, fx, fx + cw, lx, lr);
            if (lr - lx >= firstW || !fc->any(fy + y, strutL)) break;
            float ny = fc->nextBottom(fy + y) - fy;
            if (ny <= y) break;
            y = ny;
        }
        float startX = lx - fx + (firstLine ? indent : 0);
        float avail = lr - fx - startX;

        L.line.clear();
        float x = 0;
        size_t brk = (size_t)-1;
        size_t j = i;
        bool forced = false;
        for (; j < n; ++j) {
            Piece& p = P[j];
            if (p.kind == PieceKind::Br) {
                L.line.push_back({(uint32_t)j, x});
                ++j;
                forced = true;
                break;
            }
            if (p.kind == PieceKind::Abs) {
                L.line.push_back({(uint32_t)j, x});
                continue;
            }
            if (p.kind == PieceKind::Float) {
                Box* fb = p.box;
                bool fits = true;
                if (L.lineHasContent()) {
                    prepareBox(c, fb, cw, WMode::Shrink);
                    fits = fb->w + fb->ml + fb->mr <= avail - x;
                }
                if (!L.lineHasContent() || fits) {
                    placeFloat(c, fb, cw, -1, fc, fx - L.left, fy - L.top, fx, fx + cw, fy + y);
                    float nl, nr;
                    fc->avail(fy + y, strutL, fx, fx + cw, nl, nr);
                    float nsx = nl - fx + (firstLine ? indent : 0);
                    // shift already placed pieces when a left float pushed the line start
                    if (nsx > startX) startX = nsx;
                    avail = nr - fx - startX;
                } else {
                    deferredFloats.push_back(fb);
                }
                L.line.push_back({(uint32_t)j, x});
                continue;
            }
            if (p.bb && !L.line.empty()) brk = L.line.size();
            bool hang = p.kind == PieceKind::Space && p.collapsible;
            if (!hang && p.w > 0 && x + p.w > avail + 0.01f && L.lineHasContent()) {
                if (brk != (size_t)-1 && brk > 0) {
                    if (brk < L.line.size()) {
                        j = L.line[brk].pi;
                        L.line.resize(brk);
                    }
                    break;
                }
            }
            if (p.kind == PieceKind::Word && wrapAll && p.w > avail + 0.01f && avail > 0 && p.len > 1 &&
                !L.lineHasContent() && p.box->st->whiteSpace != WhiteSpace::NoWrap &&
                p.box->st->whiteSpace != WhiteSpace::Pre) {
                // split an overlong word at character boundaries
                std::string_view s(p.box->text.data() + p.off, p.len);
                float ls = p.box->st->letterSpacing;
                if (!(ls == ls) || ls > 1000 || ls < -100) ls = 0;
                size_t lo = 0;
                float lw = 0;
                size_t k = 0;
                // linear scan over characters (with prefix measuring every step is O(n^2); use estimate + fix)
                float avgW = p.w / (float)fmax2(1.f, (float)utf8Count(s));
                size_t est = (size_t)fmax2(1.f, avail / fmax2(avgW, 0.01f));
                size_t chars = 0;
                while (k < s.size() && chars < est) { utf8Next(s, k); ++chars; }
                lo = k;
                lw = c.measureRaw(p.font, s.substr(0, lo)) + ls * (float)chars;
                while (lo > 0 && lw > avail && chars > 1) {
                    size_t pk = lo - 1;
                    while (pk > 0 && ((unsigned char)s[pk] & 0xC0) == 0x80) --pk;
                    lo = pk;
                    --chars;
                    lw = c.measureRaw(p.font, s.substr(0, lo)) + ls * (float)chars;
                }
                if (lo == 0) { size_t t = 0; utf8Next(s, t); lo = t; }
                if (lo < s.size()) {
                    Piece rest = p;
                    rest.off = p.off + (uint32_t)lo;
                    rest.len = p.len - (uint32_t)lo;
                    rest.bb = true;
                    std::string_view rs(p.box->text.data() + rest.off, rest.len);
                    rest.w = c.measureRaw(p.font, rs) + ls * (float)utf8Count(rs);
                    p.len = (uint32_t)lo;
                    p.w = lw;
                    P.insert(P.begin() + (long)j + 1, rest);
                    n = P.size();
                }
                Piece& pp = P[j];
                L.line.push_back({(uint32_t)j, x});
                x += pp.w;
                continue;
            }
            L.line.push_back({(uint32_t)j, x});
            x += p.w;
        }
        if (j == i) j = i + 1;   // guarantee progress
        i = j;
        (void)forced;

        // trailing collapsible spaces
        while (!L.line.empty() && P[L.line.back().pi].kind == PieceKind::Space && P[L.line.back().pi].collapsible)
            L.line.pop_back();
        float lineW = 0;
        for (const LI& li : L.line) lineW = fmax2(lineW, li.x + P[li.pi].w);
        float off = 0;
        float freeW = avail - lineW;
        if (freeW > 0) {
            if (cs->textAlign == TextAlign::Right) off = freeW;
            else if (cs->textAlign == TextAlign::Center) off = freeW / 2;
        }
        float baseX = startX + off;

        // vertical metrics
        bool content = L.lineHasContent();
        float above = 0, below = 0, tbH = 0;
        if (content) {
            above = cm.ascent + strutHl;
            below = cm.descent + strutHl;
        }
        float xh = cs->fontSize * 0.25f;
        for (const LI& li : L.line) {
            const Piece& p = P[li.pi];
            if (p.kind == PieceKind::Word || p.kind == PieceKind::Space || p.kind == PieceKind::Br) {
                if (p.kind == PieceKind::Space && p.collapsible) continue;
                const ComputedStyle* ps = p.box->st;
                const FontMetrics& m = c.metrics(p.font);
                float lh = c.lineHeight(ps, p.font);
                float hl = (lh - (m.ascent + m.descent)) / 2;
                above = fmax2(above, m.ascent + hl - p.shift);
                below = fmax2(below, m.descent + hl + p.shift);
            } else if (p.kind == PieceKind::Atomic) {
                Box* ab = p.box;
                float H = pos0(ab->h + ab->mt + ab->mb);
                VerticalAlign va = ab->st->verticalAlign;
                if (va == VerticalAlign::Middle) {
                    above = fmax2(above, H / 2 + xh);
                    below = fmax2(below, H / 2 - xh);
                } else if (va == VerticalAlign::Top || va == VerticalAlign::Bottom || va == VerticalAlign::TextTop ||
                           va == VerticalAlign::TextBottom) {
                    tbH = fmax2(tbH, H);
                } else {
                    float bl = ab->lastBaseline >= 0 ? ab->mt + ab->lastBaseline : H;
                    if (va == VerticalAlign::Sub) bl -= ab->st->fontSize * 0.25f;
                    if (va == VerticalAlign::Super) bl += ab->st->fontSize * 0.4f;
                    above = fmax2(above, bl);
                    below = fmax2(below, H - bl);
                }
            }
        }
        float lineH = above + below;
        if (tbH > lineH) {
            below += tbH - lineH;
            lineH = tbH;
        }
        float baseline = y + above;

        // emit fragments
        size_t lineFragStart = b->frags.size();
        L.decor.clear();
        for (auto& o : L.open) { o.x = baseX; o.openL = false; }
        Frag* run = nullptr;
        for (size_t q = 0; q < L.line.size(); ++q) {
            const LI& li = L.line[q];
            const Piece& p = P[li.pi];
            float px = L.left + baseX + li.x;
            switch (p.kind) {
                case PieceKind::Word:
                case PieceKind::Space: {
                    Box* tb = p.box;
                    if (run && run->box->st == tb->st && run->box->link == tb->link && run->box->deco == tb->deco &&
                        run->font == p.font && run->shift == p.shift && fabsf(run->x + run->w - px) < 0.5f) {
                        run->text.append(tb->text, p.off, p.len);
                        run->w = px + p.w - run->x;
                    } else {
                        if (p.kind == PieceKind::Space && p.collapsible && !run) break;
                        const FontMetrics& m = c.metrics(p.font);
                        Frag f;
                        f.kind = FragKind::Text;
                        f.font = p.font;
                        f.box = tb;
                        f.x = px;
                        f.w = p.w;
                        f.baseline = L.top + baseline + p.shift;
                        f.y = f.baseline - m.ascent;
                        f.h = m.ascent + m.descent;
                        f.shift = p.shift;
                        f.text.assign(tb->text, p.off, p.len);
                        b->frags.push_back(std::move(f));
                        run = &b->frags.back();
                    }
                    break;
                }
                case PieceKind::Br: run = nullptr; break;
                case PieceKind::Atomic: {
                    run = nullptr;
                    Box* ab = p.box;
                    float H = pos0(ab->h + ab->mt + ab->mb);
                    VerticalAlign va = ab->st->verticalAlign;
                    float mtop;
                    if (va == VerticalAlign::Middle) mtop = baseline - xh - H / 2;
                    else if (va == VerticalAlign::Top || va == VerticalAlign::TextTop) mtop = y;
                    else if (va == VerticalAlign::Bottom || va == VerticalAlign::TextBottom) mtop = y + lineH - H;
                    else {
                        float bl = ab->lastBaseline >= 0 ? ab->mt + ab->lastBaseline : H;
                        if (va == VerticalAlign::Sub) bl -= ab->st->fontSize * 0.25f;
                        if (va == VerticalAlign::Super) bl += ab->st->fontSize * 0.4f;
                        mtop = baseline - bl;
                    }
                    ab->x = px + ab->ml;
                    ab->y = L.top + mtop + ab->mt;
                    Frag f;
                    f.kind = FragKind::Atomic;
                    f.box = ab;
                    f.x = ab->x;
                    f.y = ab->y;
                    f.w = ab->w;
                    f.h = ab->h;
                    b->frags.push_back(std::move(f));
                    break;
                }
                case PieceKind::Float: {
                    run = nullptr;
                    Frag f;
                    f.kind = FragKind::Float;
                    f.box = p.box;
                    b->frags.push_back(std::move(f));
                    break;
                }
                case PieceKind::Abs: {
                    run = nullptr;
                    p.box->staticPosX = px;
                    p.box->staticPosY = L.top + y;
                    Frag f;
                    f.kind = FragKind::Abs;
                    f.box = p.box;
                    b->frags.push_back(std::move(f));
                    break;
                }
                case PieceKind::Open: {
                    run = nullptr;
                    Box* ib = p.box;
                    Node* nd = ib->node;
                    if (nd && (nd->hasAttr("id") || (nd->is("a") && nd->hasAttr("name")))) {
                        Frag f;
                        f.kind = FragKind::Anchor;
                        f.box = ib;
                        f.x = px;
                        f.y = L.top + y;
                        b->frags.push_back(std::move(f));
                    }
                    L.open.push_back({ib, baseX + li.x + ib->ml, true, L.seq++});
                    break;
                }
                case PieceKind::Close: {
                    run = nullptr;
                    Box* ib = p.box;
                    for (size_t o = L.open.size(); o-- > 0;) {
                        if (L.open[o].box != ib) continue;
                        if (hasVisualDecor(ib) || c.collectRects) {
                            Frag f;
                            f.kind = FragKind::Decor;
                            f.box = ib;
                            f.openL = L.open[o].openL;
                            f.openR = true;
                            f.x = L.left + L.open[o].x;
                            f.w = pos0(L.left + baseX + li.x + p.w - ib->mr - f.x);
                            boxDecorVert(c, ib, L.top + baseline, f.y, f.h);
                            L.decor.push_back({L.open[o].seq, std::move(f)});
                        }
                        L.open.erase(L.open.begin() + (long)o);
                        break;
                    }
                    break;
                }
            }
        }
        // boxes continuing on the next line
        for (auto& o : L.open) {
            if (!(hasVisualDecor(o.box) || c.collectRects)) continue;
            if (!content && !o.openL) continue;
            Frag f;
            f.kind = FragKind::Decor;
            f.box = o.box;
            f.openL = o.openL;
            f.openR = false;
            f.x = L.left + o.x;
            f.w = pos0(L.left + baseX + lineW - f.x);
            boxDecorVert(c, o.box, L.top + baseline, f.y, f.h);
            L.decor.push_back({o.seq, std::move(f)});
        }
        if (!L.decor.empty()) {
            std::sort(L.decor.begin(), L.decor.end(),
                      [](const std::pair<uint32_t, Frag>& a, const std::pair<uint32_t, Frag>& b2) { return a.first < b2.first; });
            std::vector<Frag> ins;
            ins.reserve(L.decor.size());
            for (auto& d : L.decor) ins.push_back(std::move(d.second));
            b->frags.insert(b->frags.begin() + (long)lineFragStart, std::make_move_iterator(ins.begin()),
                            std::make_move_iterator(ins.end()));
        }
        if (content) {
            if (b->firstBaseline < 0) b->firstBaseline = L.top + baseline;
            b->lastBaseline = L.top + baseline;
            firstLine = false;
        }
        y += lineH;
        for (Box* fb : deferredFloats) placeFloat(c, fb, cw, -1, fc, fx - L.left, fy - L.top, fx, fx + cw, fy + y);
        deferredFloats.clear();
    }
    return pos0(y);
}

}  // namespace lay
}  // namespace gm
