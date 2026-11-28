// CZO Engine — CSS: wartości (długości, calc(), min/max/clamp) i stosowanie właściwości do ComputedStyle.
#include <algorithm>
#include <cmath>
#include <cstring>
#include "css_internal.h"

namespace gm {
namespace css {

// ------------------------------------------------------------ tokenizing helpers
static void splitTop(sv s, std::vector<sv>& out, char sep = 0) {
    size_t i = 0, n = s.size();
    size_t st = 0;
    bool inTok = false;
    auto flush = [&](size_t e) {
        sv t = trimv(s.substr(st, e - st));
        if (!t.empty() || sep) out.push_back(t);
    };
    if (sep) {
        while (i < n) {
            char c = s[i];
            if (c == '(' || c == '[') { i = findClose(s, i) + 1; continue; }
            if (c == '"' || c == '\'') { std::string t; i = readString(s, i, t); continue; }
            if (c == sep) { flush(i); st = i + 1; }
            i++;
        }
        flush(n);
        return;
    }
    while (i < n) {
        char c = s[i];
        if (isWs(c)) {
            if (inTok) { out.push_back(s.substr(st, i - st)); inTok = false; }
            i++;
            continue;
        }
        if (!inTok) { st = i; inTok = true; }
        if (c == '(' || c == '[') { i = std::min(n, findClose(s, i) + 1); continue; }
        if (c == '"' || c == '\'') { std::string t; i = readString(s, i, t); continue; }
        if (c == '/' ) {
            // '/' jako osobny token (font: 12px/1.5, border-radius a / b)
            if (i > st) out.push_back(s.substr(st, i - st));
            out.push_back(s.substr(i, 1));
            inTok = false;
            i++;
            continue;
        }
        i++;
    }
    if (inTok) out.push_back(s.substr(st));
}

// ------------------------------------------------------------ calc
namespace {

struct CV {
    float px = 0, pct = 0, num = 0;
    bool hasLen = false, hasPct = false, isNum = false;
};

struct CalcParser {
    sv s;
    size_t p = 0;
    const LenCtx& c;
    bool ok = true;
    int depth = 0;

    void ws() { while (p < s.size() && isWs(s[p])) p++; }

    bool unitToPx(float v, sv u, float& out) {
        char b[8];
        if (u.size() >= sizeof(b)) return false;
        for (size_t i = 0; i < u.size(); i++) b[i] = lowerc(u[i]);
        b[u.size()] = 0;
        if (!strcmp(b, "px")) out = v;
        else if (!strcmp(b, "em")) out = v * c.em;
        else if (!strcmp(b, "rem")) out = v * c.rem;
        else if (!strcmp(b, "vw") || !strcmp(b, "dvw") || !strcmp(b, "svw") || !strcmp(b, "lvw") ||
                 !strcmp(b, "cqw") || !strcmp(b, "vi") || !strcmp(b, "cqi")) out = v * c.vw / 100.f;
        else if (!strcmp(b, "vh") || !strcmp(b, "dvh") || !strcmp(b, "svh") || !strcmp(b, "lvh") ||
                 !strcmp(b, "cqh") || !strcmp(b, "vb") || !strcmp(b, "cqb")) out = v * c.vh / 100.f;
        else if (!strcmp(b, "vmin") || !strcmp(b, "cqmin") || !strcmp(b, "dvmin") || !strcmp(b, "svmin"))
            out = v * std::min(c.vw, c.vh) / 100.f;
        else if (!strcmp(b, "vmax") || !strcmp(b, "cqmax") || !strcmp(b, "dvmax") || !strcmp(b, "svmax"))
            out = v * std::max(c.vw, c.vh) / 100.f;
        else if (!strcmp(b, "pt")) out = v * 96.f / 72.f;
        else if (!strcmp(b, "pc")) out = v * 16.f;
        else if (!strcmp(b, "cm")) out = v * 96.f / 2.54f;
        else if (!strcmp(b, "mm")) out = v * 96.f / 25.4f;
        else if (!strcmp(b, "q")) out = v * 96.f / 101.6f;
        else if (!strcmp(b, "in")) out = v * 96.f;
        else if (!strcmp(b, "ch") || !strcmp(b, "ex") || !strcmp(b, "ic")) out = v * c.em * 0.5f;
        else if (!strcmp(b, "cap")) out = v * c.em * 0.7f;
        else if (!strcmp(b, "lh") ) out = v * c.em * 1.2f;
        else if (!strcmp(b, "rlh")) out = v * c.rem * 1.2f;
        else if (!strcmp(b, "fr")) out = 0;
        else return false;
        return true;
    }

    CV primary() {
        ws();
        CV r;
        if (p >= s.size()) { ok = false; return r; }
        char ch = s[p];
        if (ch == '(') {
            p++;
            r = sum();
            ws();
            if (p < s.size() && s[p] == ')') p++; else ok = false;
            return r;
        }
        if (isAlpha(ch) || (ch == '-' && p + 1 < s.size() && isAlpha(s[p + 1]))) {
            size_t st = p;
            while (p < s.size() && (isNameChar(s[p]))) p++;
            std::string fn = lowerStr(s.substr(st, p - st));
            if (p < s.size() && s[p] == '(') {
                size_t cl = findClose(s, p);
                sv inner = s.substr(p + 1, cl > p ? cl - p - 1 : 0);
                p = cl + 1;
                return func(fn, inner);
            }
            // stałe
            if (fn == "pi") { r.isNum = true; r.num = 3.14159265f; return r; }
            if (fn == "e") { r.isNum = true; r.num = 2.7182818f; return r; }
            if (fn == "infinity") { r.isNum = true; r.num = 1e9f; return r; }
            if (fn == "-infinity") { r.isNum = true; r.num = -1e9f; return r; }
            ok = false;
            return r;
        }
        float v;
        size_t n = parseNumber(s.substr(p), v);
        if (n == 0) { ok = false; return r; }
        p += n;
        if (p < s.size() && s[p] == '%') { p++; r.pct = v; r.hasPct = true; return r; }
        size_t st = p;
        while (p < s.size() && isAlpha(s[p])) p++;
        if (p == st) { r.isNum = true; r.num = v; return r; }
        float px;
        if (!unitToPx(v, s.substr(st, p - st), px)) { ok = false; return r; }
        r.px = px;
        r.hasLen = true;
        return r;
    }

    CV func(const std::string& fn, sv inner) {
        CV r;
        if (++depth > 16) { ok = false; return r; }
        std::vector<sv> args;
        splitTop(inner, args, ',');
        std::vector<CV> vals;
        for (auto a : args) {
            CalcParser sub{a, 0, c};
            sub.depth = depth;
            CV v = sub.sum();
            sub.ws();
            if (!sub.ok || sub.p < a.size()) { ok = false; return r; }
            vals.push_back(v);
        }
        depth--;
        if (fn == "calc" || fn == "-webkit-calc" || fn == "-moz-calc") {
            if (vals.size() != 1) ok = false;
            return vals.empty() ? r : vals[0];
        }
        if (fn == "min" || fn == "max" || fn == "clamp") {
            if (vals.empty() || (fn == "clamp" && vals.size() != 3)) { ok = false; return r; }
            bool allPx = true, allPct = true;
            for (auto& v : vals) {
                if (v.hasPct) allPx = false;
                if (v.hasLen || v.isNum) allPct = false;
            }
            if (allPx || allPct) {
                auto val = [&](const CV& v) { return v.isNum ? v.num : allPct ? v.pct : v.px; };
                float res = val(vals[0]);
                if (fn == "min") for (auto& v : vals) res = std::min(res, val(v));
                else if (fn == "max") for (auto& v : vals) res = std::max(res, val(v));
                else res = std::max(val(vals[0]), std::min(val(vals[1]), val(vals[2])));
                CV o;
                if (vals[0].isNum && allPx) { o.isNum = true; o.num = res; }
                else if (allPct) { o.hasPct = true; o.pct = res; }
                else { o.hasLen = true; o.px = res; }
                return o;
            }
            // mieszane — pierwszy argument wyrażalny w px (dla clamp: preferowany środkowy, potem min)
            if (fn == "clamp") {
                if (!vals[1].hasPct) return vals[1];
                if (!vals[0].hasPct) return vals[0];
                return vals[2];
            }
            for (auto& v : vals) if (!v.hasPct) return v;
            return vals[0];
        }
        if (fn == "abs" && vals.size() == 1) {
            CV v = vals[0]; v.px = std::fabs(v.px); v.pct = std::fabs(v.pct); v.num = std::fabs(v.num); return v;
        }
        if (fn == "round" || fn == "mod" || fn == "rem") {
            // round(strategy?, A, B?) — przybliżenie: zwróć A
            for (auto& v : vals) if (v.hasLen || v.hasPct || v.isNum) return v;
            ok = false;
            return r;
        }
        if (fn == "env") {
            // env(nazwa, fallback)
            if (args.size() >= 2) {
                CalcParser sub{args[1], 0, c};
                CV v = sub.sum();
                if (sub.ok) return v;
            }
            r.hasLen = true;
            return r;
        }
        ok = false;
        return r;
    }

    CV product() {
        CV a = primary();
        while (ok) {
            ws();
            if (p >= s.size()) break;
            char op = s[p];
            if (op != '*' && op != '/') break;
            p++;
            CV b = primary();
            if (!ok) break;
            if (op == '*') {
                if (b.isNum) { a.px *= b.num; a.pct *= b.num; a.num *= b.num; }
                else if (a.isNum) {
                    float k = a.num;
                    a = b;
                    a.px *= k; a.pct *= k; a.num *= k;
                } else ok = false;
            } else {
                if (!b.isNum || b.num == 0) { ok = false; break; }
                a.px /= b.num; a.pct /= b.num; a.num /= b.num;
            }
        }
        return a;
    }

    CV sum() {
        CV a = product();
        while (ok) {
            size_t save = p;
            ws();
            if (p >= s.size()) break;
            char op = s[p];
            if (op != '+' && op != '-') { p = save; break; }
            p++;
            CV b = product();
            if (!ok) break;
            float k = op == '+' ? 1.f : -1.f;
            if (a.isNum != b.isNum && !(a.isNum && a.num == 0) && !(b.isNum && b.num == 0)) { ok = false; break; }
            a.px += k * b.px; a.pct += k * b.pct; a.num += k * b.num;
            a.hasLen |= b.hasLen; a.hasPct |= b.hasPct;
            a.isNum = a.isNum && b.isNum;
        }
        return a;
    }
};

}  // namespace

bool parseLengthV(sv v, const LenCtx& c, Length& out, bool allowUnitless) {
    v = trimv(v);
    if (v.empty()) return false;
    CalcParser cp{v, 0, c};
    CV r = cp.primary();
    if (!cp.ok) return false;
    cp.ws();
    if (cp.p < v.size()) return false;
    if (r.isNum) {
        if (r.num != 0 && !allowUnitless) return false;
        out = Length::px(r.num);
        return true;
    }
    if (r.hasPct && (r.pct != 0 || !r.hasLen)) {
        // calc(100% - 20px): przesunięcie w px nie mieści się w Length — zostaje sam procent
        out = Length::pct(r.pct);
        return true;
    }
    out = Length::px(r.px);
    return true;
}

static bool parseNumberV(sv v, float& out) {
    v = trimv(v);
    LenCtx c;
    CalcParser cp{v, 0, c};
    CV r = cp.primary();
    cp.ws();
    if (!cp.ok || cp.p < v.size() || !r.isNum) return false;
    out = r.num;
    return true;
}

// ------------------------------------------------------------ property table
namespace {
struct PropName { const char* name; int id; };
const PropName kProps[] = {
    {"align-items", P_AlignItems}, {"align-self", P_AlignSelf}, {"all", P_All},
    {"-webkit-box-align", P_BoxAlign}, {"-webkit-box-orient", P_BoxOrient}, {"-webkit-box-pack", P_BoxPack},
    {"background", P_Background}, {"background-color", P_BackgroundColor}, {"background-image", P_BackgroundImage},
    {"block-size", P_Height}, {"border", P_Border}, {"border-block", P_BorderBlock},
    {"border-block-end", P_BorderBottom}, {"border-block-end-color", P_BorderBottomColor},
    {"border-block-end-style", P_BorderBottomStyle}, {"border-block-end-width", P_BorderBottomWidth},
    {"border-block-start", P_BorderTop}, {"border-block-start-color", P_BorderTopColor},
    {"border-block-start-style", P_BorderTopStyle}, {"border-block-start-width", P_BorderTopWidth},
    {"border-bottom", P_BorderBottom}, {"border-bottom-color", P_BorderBottomColor},
    {"border-bottom-left-radius", P_BorderCornerRadius}, {"border-bottom-right-radius", P_BorderCornerRadius},
    {"border-bottom-style", P_BorderBottomStyle}, {"border-bottom-width", P_BorderBottomWidth},
    {"border-color", P_BorderColor}, {"border-end-end-radius", P_BorderCornerRadius},
    {"border-end-start-radius", P_BorderCornerRadius}, {"border-inline", P_BorderInline},
    {"border-inline-end", P_BorderRight}, {"border-inline-end-color", P_BorderRightColor},
    {"border-inline-end-style", P_BorderRightStyle}, {"border-inline-end-width", P_BorderRightWidth},
    {"border-inline-start", P_BorderLeft}, {"border-inline-start-color", P_BorderLeftColor},
    {"border-inline-start-style", P_BorderLeftStyle}, {"border-inline-start-width", P_BorderLeftWidth},
    {"border-left", P_BorderLeft}, {"border-left-color", P_BorderLeftColor}, {"border-left-style", P_BorderLeftStyle},
    {"border-left-width", P_BorderLeftWidth}, {"border-radius", P_BorderRadius}, {"border-right", P_BorderRight},
    {"border-right-color", P_BorderRightColor}, {"border-right-style", P_BorderRightStyle},
    {"border-right-width", P_BorderRightWidth}, {"border-start-end-radius", P_BorderCornerRadius},
    {"border-start-start-radius", P_BorderCornerRadius}, {"border-style", P_BorderStyle}, {"border-top", P_BorderTop},
    {"border-top-color", P_BorderTopColor}, {"border-top-left-radius", P_BorderCornerRadius},
    {"border-top-right-radius", P_BorderCornerRadius}, {"border-top-style", P_BorderTopStyle},
    {"border-top-width", P_BorderTopWidth}, {"border-width", P_BorderWidth}, {"bottom", P_Bottom},
    {"box-sizing", P_BoxSizing}, {"clear", P_Clear}, {"color", P_Color}, {"column-gap", P_ColumnGap},
    {"content", P_Content}, {"display", P_Display}, {"flex", P_Flex}, {"flex-basis", P_FlexBasis},
    {"flex-direction", P_FlexDirection}, {"flex-flow", P_FlexFlow}, {"flex-grow", P_FlexGrow},
    {"flex-shrink", P_FlexShrink}, {"flex-wrap", P_FlexWrap}, {"float", P_Float}, {"font", P_Font},
    {"font-family", P_FontFamily}, {"font-size", P_FontSize}, {"font-style", P_FontStyle},
    {"font-weight", P_FontWeight}, {"gap", P_Gap}, {"grid-column-gap", P_ColumnGap}, {"grid-gap", P_Gap},
    {"grid-row-gap", P_RowGap}, {"grid-template", P_GridTemplate}, {"grid-template-columns", P_GridTemplateColumns},
    {"grid-template-rows", P_GridTemplateRows}, {"grid-template-areas", P_GridTemplateAreas}, {"grid-area", P_GridArea},
    {"grid-column", P_GridColumn}, {"grid-row", P_GridRow}, {"grid-column-start", P_GridColumnStart},
    {"grid-column-end", P_GridColumnEnd}, {"grid-row-start", P_GridRowStart}, {"grid-row-end", P_GridRowEnd},
    {"grid-auto-columns", P_GridAutoColumns}, {"grid-auto-rows", P_GridAutoRows}, {"grid-auto-flow", P_GridAutoFlow},
    {"animation", P_Animation}, {"animation-name", P_AnimationName}, {"-webkit-animation", P_Animation},
    {"-webkit-animation-name", P_AnimationName}, {"mask", P_Mask}, {"mask-image", P_Mask}, {"-webkit-mask", P_Mask},
    {"-webkit-mask-image", P_Mask}, {"-webkit-mask-box-image", P_Mask},
    {"grid", P_Grid}, {"justify-items", P_JustifyItems}, {"justify-self", P_JustifySelf}, {"place-self", P_PlaceSelf},
    {"height", P_Height}, {"inline-size", P_Width}, {"inset", P_Inset}, {"inset-block", P_InsetBlock},
    {"inset-block-end", P_Bottom}, {"inset-block-start", P_Top}, {"inset-inline", P_InsetInline},
    {"inset-inline-end", P_Right}, {"inset-inline-start", P_Left}, {"justify-content", P_JustifyContent},
    {"left", P_Left}, {"letter-spacing", P_LetterSpacing}, {"line-height", P_LineHeight},
    {"list-style", P_ListStyle}, {"list-style-position", P_ListStylePosition}, {"list-style-type", P_ListStyleType},
    {"margin", P_Margin}, {"margin-block", P_MarginBlock}, {"margin-block-end", P_MarginBottom},
    {"margin-block-start", P_MarginTop}, {"margin-bottom", P_MarginBottom}, {"margin-inline", P_MarginInline},
    {"margin-inline-end", P_MarginRight}, {"margin-inline-start", P_MarginLeft}, {"margin-left", P_MarginLeft},
    {"margin-right", P_MarginRight}, {"margin-top", P_MarginTop}, {"max-block-size", P_MaxHeight},
    {"max-height", P_MaxHeight}, {"max-inline-size", P_MaxWidth}, {"max-width", P_MaxWidth},
    {"min-block-size", P_MinHeight}, {"min-height", P_MinHeight}, {"min-inline-size", P_MinWidth},
    {"min-width", P_MinWidth}, {"object-fit", P_ObjectFit}, {"opacity", P_Opacity}, {"order", P_Order},
    {"overflow", P_Overflow}, {"overflow-block", P_OverflowY}, {"overflow-inline", P_OverflowX},
    {"overflow-wrap", -1}, {"overflow-x", P_OverflowX}, {"overflow-y", P_OverflowY},
    {"padding", P_Padding}, {"padding-block", P_PaddingBlock}, {"padding-block-end", P_PaddingBottom},
    {"padding-block-start", P_PaddingTop}, {"padding-bottom", P_PaddingBottom}, {"padding-inline", P_PaddingInline},
    {"padding-inline-end", P_PaddingRight}, {"padding-inline-start", P_PaddingLeft}, {"padding-left", P_PaddingLeft},
    {"padding-right", P_PaddingRight}, {"padding-top", P_PaddingTop}, {"place-content", P_PlaceContent},
    {"place-items", P_PlaceItems}, {"position", P_Position}, {"right", P_Right}, {"row-gap", P_RowGap},
    {"text-align", P_TextAlign}, {"text-decoration", P_TextDecoration}, {"text-decoration-line", P_TextDecoration},
    {"text-indent", P_TextIndent}, {"text-overflow", P_TextOverflow}, {"text-transform", P_TextTransform},
    {"text-wrap", P_TextWrap}, {"text-wrap-mode", P_TextWrap}, {"top", P_Top}, {"vertical-align", P_VerticalAlign},
    {"visibility", P_Visibility}, {"white-space", P_WhiteSpace}, {"width", P_Width},
    {"word-spacing", P_WordSpacing}, {"z-index", P_ZIndex},
    {"-webkit-box-flex", P_FlexGrow}, {"-webkit-box-ordinal-group", P_Order}, {"-webkit-flex", P_Flex},
    {"-webkit-flex-direction", P_FlexDirection}, {"-webkit-flex-wrap", P_FlexWrap},
    {"-webkit-justify-content", P_JustifyContent}, {"-webkit-align-items", P_AlignItems},
    {"-webkit-align-self", P_AlignSelf}, {"-webkit-flex-grow", P_FlexGrow}, {"-webkit-flex-shrink", P_FlexShrink},
    {"-webkit-flex-basis", P_FlexBasis}, {"-webkit-box-sizing", P_BoxSizing}, {"-moz-box-sizing", P_BoxSizing},
    {"-webkit-border-radius", P_BorderRadius}, {"-moz-border-radius", P_BorderRadius},
    {"-webkit-text-decoration", P_TextDecoration}, {"-ms-flex", P_Flex}, {"-webkit-order", P_Order},
};
}  // namespace

int propId(sv lowerName) {
    static std::unordered_map<std::string, int> map = [] {
        std::unordered_map<std::string, int> m;
        for (auto& p : kProps) m.emplace(p.name, p.id);
        return m;
    }();
    auto it = map.find(std::string(lowerName));
    return it == map.end() ? -1 : it->second;
}

bool propInherited(int p) {
    switch (p) {
        case P_Color: case P_FontFamily: case P_FontSize: case P_FontWeight: case P_FontStyle: case P_Font:
        case P_LineHeight: case P_TextAlign: case P_WhiteSpace: case P_TextWrap: case P_TextTransform:
        case P_LetterSpacing: case P_WordSpacing: case P_TextIndent: case P_Visibility: case P_ListStyle:
        case P_ListStyleType: case P_ListStylePosition: case P_TextDecoration:
            return true;
        default: return false;
    }
}

bool propPhase1(int p) {
    return p == P_FontSize || p == P_Font || p == P_FontFamily || p == P_FontWeight || p == P_FontStyle ||
           p == P_LineHeight || p == P_Color || p == P_All;
}

// ------------------------------------------------------------ keyword helpers
#define KW(x) ieq(v, x)

static bool parseBorderStyle(sv v, BorderStyle& s) {
    if (KW("none") || KW("hidden")) s = BorderStyle::None;
    else if (KW("solid")) s = BorderStyle::Solid;
    else if (KW("dashed")) s = BorderStyle::Dashed;
    else if (KW("dotted")) s = BorderStyle::Dotted;
    else if (KW("double")) s = BorderStyle::Double;
    else if (KW("groove")) s = BorderStyle::Groove;
    else if (KW("ridge")) s = BorderStyle::Ridge;
    else if (KW("inset")) s = BorderStyle::Inset;
    else if (KW("outset")) s = BorderStyle::Outset;
    else return false;
    return true;
}

static bool parseBorderWidth(sv v, const LenCtx& lc, float& w) {
    if (KW("thin")) { w = 1; return true; }
    if (KW("medium")) { w = 3; return true; }
    if (KW("thick")) { w = 5; return true; }
    Length l;
    if (!parseLengthV(v, lc, l, false) || l.unit != Length::Px || l.value < 0) return false;
    w = l.value;
    if (w > 0 && w < 1) w = 1;   // cienkie ramki zaokrąglane do 1px jak w przeglądarkach
    return true;
}

static bool parseAlignV(sv v, Align& a) {
    if (KW("stretch") || KW("normal")) a = Align::Stretch;
    else if (KW("flex-start") || KW("start") || KW("self-start") || KW("left")) a = Align::Start;
    else if (KW("flex-end") || KW("end") || KW("self-end") || KW("right")) a = Align::End;
    else if (KW("center")) a = Align::Center;
    else if (KW("baseline") || KW("first baseline") || KW("last baseline")) a = Align::Baseline;
    else {
        // "safe center", "unsafe end"
        std::vector<sv> t;
        splitTop(v, t);
        if (t.size() == 2 && (ieq(t[0], "safe") || ieq(t[0], "unsafe"))) return parseAlignV(t[1], a);
        return false;
    }
    return true;
}

static bool parseJustifyV(sv v, Justify& j) {
    if (KW("flex-start") || KW("start") || KW("left") || KW("normal") || KW("stretch")) j = Justify::Start;
    else if (KW("flex-end") || KW("end") || KW("right")) j = Justify::End;
    else if (KW("center")) j = Justify::Center;
    else if (KW("space-between")) j = Justify::SpaceBetween;
    else if (KW("space-around")) j = Justify::SpaceAround;
    else if (KW("space-evenly")) j = Justify::SpaceEvenly;
    else {
        std::vector<sv> t;
        splitTop(v, t);
        if (t.size() == 2 && (ieq(t[0], "safe") || ieq(t[0], "unsafe"))) return parseJustifyV(t[1], j);
        return false;
    }
    return true;
}

static bool parseListType(sv v, ListStyle& ls) {
    if (KW("none")) ls = ListStyle::None;
    else if (KW("disc")) ls = ListStyle::Disc;
    else if (KW("circle")) ls = ListStyle::Circle;
    else if (KW("square")) ls = ListStyle::Square;
    else if (KW("decimal") || KW("decimal-leading-zero") || KW("arabic-indic") || KW("cjk-decimal")) ls = ListStyle::Decimal;
    else if (KW("lower-alpha") || KW("lower-latin") || KW("lower-greek")) ls = ListStyle::LowerAlpha;
    else if (KW("upper-alpha") || KW("upper-latin")) ls = ListStyle::UpperAlpha;
    else if (KW("lower-roman")) ls = ListStyle::LowerRoman;
    else if (KW("upper-roman")) ls = ListStyle::UpperRoman;
    else if (KW("disclosure-open") || KW("disclosure-closed")) ls = ListStyle::Disc;
    else if (!v.empty() && (v[0] == '"' || v[0] == '\'')) ls = ListStyle::None;   // własny znacznik — pomijamy
    else if (!v.empty() && isAlpha(v[0]) && v.find('(') == sv::npos) ls = ListStyle::Decimal;  // inne systemy liczbowe
    else return false;
    return true;
}

static float fontSizeKeyword(sv v, float parent, bool& ok) {
    ok = true;
    if (KW("medium")) return 16;
    if (KW("xx-small")) return 9;
    if (KW("x-small")) return 10;
    if (KW("small")) return 13;
    if (KW("large")) return 18;
    if (KW("x-large")) return 24;
    if (KW("xx-large")) return 32;
    if (KW("xxx-large") || KW("-webkit-xxx-large")) return 48;
    if (KW("smaller")) return parent / 1.2f;
    if (KW("larger")) return parent * 1.2f;
    ok = false;
    return 0;
}

static bool parseFontWeight(sv v, int parent, int& w) {
    if (KW("normal")) w = 400;
    else if (KW("bold")) w = 700;
    else if (KW("bolder")) w = parent < 350 ? 400 : parent < 550 ? 700 : 900;
    else if (KW("lighter")) w = parent < 100 ? parent : parent < 550 ? 100 : parent < 750 ? 400 : 700;
    else {
        float f;
        if (!parseNumberV(v, f) || f < 1 || f > 1000) return false;
        w = int(f);
    }
    return true;
}

static std::string normalizeFamily(sv v) {
    std::vector<sv> parts;
    splitTop(v, parts, ',');
    std::string out;
    for (auto p : parts) {
        p = trimv(p);
        std::string name;
        if (!p.empty() && (p[0] == '"' || p[0] == '\'')) readString(p, 0, name);
        else {
            // ciąg identyfikatorów rozdzielony spacjami
            bool sp = false;
            for (char c : p) {
                if (isWs(c)) { sp = true; continue; }
                if (sp && !name.empty()) name += ' ';
                sp = false;
                name += c;
            }
            std::string l = lowerStr(name);
            if (l == "inherit" || l == "initial" || l == "unset") continue;
        }
        if (name.empty()) continue;
        if (!out.empty()) out += ", ";
        out += name;
    }
    return out;
}

static bool isSystemFont(sv v) {
    return KW("caption") || KW("icon") || KW("menu") || KW("message-box") || KW("small-caption") ||
           KW("status-bar") || KW("-webkit-small-control") || KW("-webkit-control") || KW("system-ui");
}

static bool parseFontSizeV(sv v, ComputedStyle& s, ApplyCtx& c, float& out) {
    float parent = c.parent ? c.parent->fontSize : 16.f;
    bool ok;
    float k = fontSizeKeyword(v, parent, ok);
    if (ok) { out = k; return true; }
    LenCtx lc;
    lc.em = parent;
    lc.rem = c.rootFontSize;
    lc.vw = c.opt->viewportWidth;
    lc.vh = c.opt->viewportHeight;
    Length l;
    if (!parseLengthV(v, lc, l, false)) return false;
    float px = l.unit == Length::Percent ? parent * l.value / 100.f : l.value;
    if (px < 0) return false;
    out = std::min(px, 10000.f);
    return true;
}

// Bierze pierwszy przystanek koloru z gradientu.
static bool gradientColor(sv v, Color& out, const Color& cur, bool dark) {
    size_t paren = v.find('(');
    if (paren == sv::npos) return false;
    sv fn = v.substr(0, paren);
    if (fn.find("gradient") == sv::npos) return false;
    size_t cl = findClose(v, paren);
    sv inner = v.substr(paren + 1, cl > paren ? cl - paren - 1 : 0);
    std::vector<sv> args;
    splitTop(inner, args, ',');
    bool gotAny = false;
    Color first;
    for (auto a : args) {
        std::vector<sv> toks;
        splitTop(a, toks);
        for (auto t : toks) {
            Color c;
            if (parseColorV(t, c, cur, dark)) {
                if (!gotAny) { first = c; gotAny = true; }
                if (c.a > 0) { out = c; return true; }
                break;
            }
        }
    }
    if (gotAny) { out = first; return true; }
    return false;
}

static bool extractUrl(sv v, std::string& raw) {
    // url(...) / image-set(url(..) 1x, ...) / "-webkit-image-set"
    size_t u = 0;
    while (true) {
        u = v.find("url(", u);
        if (u == sv::npos) {
            // image-set("a.png" 1x)
            size_t is = v.find("image-set(");
            if (is == sv::npos) return false;
            sv in = trimv(v.substr(is + 10));
            if (!in.empty() && (in[0] == '"' || in[0] == '\'')) { readString(in, 0, raw); return !raw.empty(); }
            return false;
        }
        if (u > 0 && (isNameChar(v[u - 1]))) { u += 4; continue; }
        break;
    }
    size_t cl = findClose(v, u + 3);
    sv in = trimv(v.substr(u + 4, cl > u + 4 ? cl - u - 4 : 0));
    if (!in.empty() && (in[0] == '"' || in[0] == '\'')) readString(in, 0, raw);
    else raw = std::string(in);
    return !raw.empty();
}

static void applyBackgroundImage(ComputedStyle& s, sv v, ApplyCtx& c, bool setColorFromGradient) {
    std::string raw;
    if (extractUrl(v, raw)) {
        if (raw.compare(0, 5, "data:") == 0 && raw.size() > 200000) s.backgroundImage.clear();
        else s.backgroundImage = resolveUrlLocal(c.baseUrl ? *c.baseUrl : std::string(), raw);
    }
    if (setColorFromGradient) {
        std::vector<sv> layers;
        splitTop(v, layers, ',');
        for (auto l : layers) {
            Color g;
            if (gradientColor(trimv(l), g, s.color, c.opt->prefersDark)) {
                s.backgroundColor = g;
                c.bgColorFromGradient = true;
                break;
            }
        }
    }
}

static int countTracks(sv v, float vw) {
    std::vector<sv> t;
    splitTop(v, t);
    int n = 0;
    for (auto tok : t) {
        if (tok.empty() || tok[0] == '[') continue;
        if (istarts(tok, "repeat(")) {
            size_t cl = findClose(tok, 6);
            sv inner = tok.substr(7, cl > 7 ? cl - 7 : 0);
            std::vector<sv> a;
            splitTop(inner, a, ',');
            if (a.size() < 2) continue;
            int inn = countTracks(a[1], vw);
            float cnt;
            sv first = trimv(a[0]);
            if (ieq(first, "auto-fill") || ieq(first, "auto-fit")) {
                // szacunek: szerokość okna / minimalny rozmiar ścieżki
                float minPx = 0;
                std::vector<sv> tr;
                splitTop(a[1], tr);
                for (auto x : tr) {
                    sv y = x;
                    if (istarts(y, "minmax(")) {
                        size_t c2 = findClose(y, 6);
                        std::vector<sv> mm;
                        splitTop(y.substr(7, c2 > 7 ? c2 - 7 : 0), mm, ',');
                        if (!mm.empty()) y = trimv(mm[0]);
                    }
                    LenCtx lc;
                    lc.vw = vw;
                    Length l;
                    if (parseLengthV(y, lc, l, false) && l.unit == Length::Px) minPx += l.value;
                }
                int k = minPx > 0 ? std::max(1, int(std::min(vw, 1400.f) / minPx)) : 1;
                n += k * std::max(1, inn);
            } else if (parseNumber(first, cnt) > 0) {
                n += int(cnt) * std::max(1, inn);
            }
            continue;
        }
        n++;
    }
    return n;
}

static void setSides(Length* t, Length* r, Length* b, Length* l, const std::vector<Length>& v) {
    if (v.empty()) return;
    *t = v[0];
    *r = v.size() > 1 ? v[1] : v[0];
    *b = v.size() > 2 ? v[2] : v[0];
    *l = v.size() > 3 ? v[3] : *r;
}

// ------------------------------------------------------------ applyProp

static bool parseLen(sv v, ComputedStyle& s, ApplyCtx& c, Length& out, bool allowAuto, bool allowNone) {
    if (allowAuto && (KW("auto"))) { out = Length::autoLen(); return true; }
    if (allowNone && KW("none")) { out = Length::none(); return true; }
    LenCtx lc;
    lc.em = s.fontSize;
    lc.rem = c.rootFontSize;
    lc.vw = c.opt->viewportWidth;
    lc.vh = c.opt->viewportHeight;
    return parseLengthV(v, lc, out, false);
}

static LenCtx lenCtx(const ComputedStyle& s, const ApplyCtx& c) {
    LenCtx lc;
    lc.em = s.fontSize;
    lc.rem = c.rootFontSize;
    lc.vw = c.opt->viewportWidth;
    lc.vh = c.opt->viewportHeight;
    return lc;
}

static bool sizeLen(sv v, ComputedStyle& s, ApplyCtx& c, Length& out, bool isMax, bool isMin) {
    if (KW("auto")) { out = isMin ? Length::px(0) : Length::autoLen(); return true; }
    if (KW("none")) { if (!isMax) return false; out = Length::none(); return true; }
    if (KW("max-content") || KW("min-content") || KW("fit-content") || KW("-webkit-fit-content") ||
        KW("-moz-fit-content") || KW("-webkit-fill-available") || KW("-moz-available") || KW("stretch") ||
        istarts(v, "fit-content(") || KW("-webkit-max-content") || KW("-moz-max-content") || KW("intrinsic") ||
        KW("min-intrinsic")) {
        if (KW("-webkit-fill-available") || KW("-moz-available") || KW("stretch")) {
            out = isMax ? Length::none() : isMin ? Length::px(0) : Length::autoLen();
            return true;
        }
        out = isMax ? Length::none() : isMin ? Length::px(0) : Length::autoLen();
        return true;
    }
    if (!parseLen(v, s, c, out, false, false)) return false;
    if (out.value < 0) return false;
    return true;
}

static bool parseBorderShorthand(sv v, ComputedStyle& s, ApplyCtx& c, float& w, BorderStyle& st, Color& col,
                                 bool& hasW, bool& hasS, bool& hasC) {
    std::vector<sv> t;
    splitTop(v, t);
    w = 3; st = BorderStyle::None; col = s.color;
    hasW = hasS = hasC = false;
    LenCtx lc = lenCtx(s, c);
    for (auto x : t) {
        BorderStyle bs;
        float bw;
        Color cc;
        if (!hasS && parseBorderStyle(x, bs)) { st = bs; hasS = true; }
        else if (!hasW && parseBorderWidth(x, lc, bw)) { w = bw; hasW = true; }
        else if (!hasC && parseColorV(x, cc, s.color, c.opt->prefersDark)) { col = cc; hasC = true; }
        else return false;
    }
    return !t.empty();
}

static void setBorderSide(ComputedStyle& s, ApplyCtx& c, int side, float w, BorderStyle st, Color col, bool hasC) {
    BorderSide* b[4] = {&s.borderTop, &s.borderRight, &s.borderBottom, &s.borderLeft};
    b[side]->width = w;
    b[side]->style = st;
    b[side]->color = col;
    c.bwSet[side] = true;
    c.bcSet[side] = hasC;
}

// ------------------------------------------------------------ CSS Grid
static sv fnArgs(sv tok, size_t nameLen) {   // "repeat(...)" -> zawartość nawiasu
    size_t cl = findClose(tok, nameLen);
    if (cl <= nameLen + 1 || cl > tok.size()) return sv();
    return tok.substr(nameLen + 1, cl - nameLen - 1);
}

static bool parseGridSize(sv v, ComputedStyle& s, ApplyCtx& c, GridSize& out) {
    v = trimv(v);
    if (KW("auto")) { out = {GridSize::Auto, 0}; return true; }
    if (KW("min-content")) { out = {GridSize::MinContent, 0}; return true; }
    if (KW("max-content")) { out = {GridSize::MaxContent, 0}; return true; }
    if (v.size() > 2 && (v.substr(v.size() - 2) == "fr" || v.substr(v.size() - 2) == "FR")) {
        float f;
        if (!parseNumberV(v.substr(0, v.size() - 2), f) || f < 0) return false;
        out = {GridSize::Fr, f};
        return true;
    }
    Length l;
    if (!parseLen(v, s, c, l, false, false) || l.value < 0) return false;
    out = {l.unit == Length::Percent ? GridSize::Pct : GridSize::Px, l.value};
    return true;
}

static bool parseGridTrack(sv tok, ComputedStyle& s, ApplyCtx& c, GridTrack& out) {
    if (istarts(tok, "minmax(")) {
        std::vector<sv> a;
        splitTop(fnArgs(tok, 6), a, ',');
        if (a.size() != 2) return false;
        if (!parseGridSize(a[0], s, c, out.min) || !parseGridSize(a[1], s, c, out.max)) return false;
        if (out.min.kind == GridSize::Fr) out.min = {GridSize::Auto, 0};
        return true;
    }
    if (istarts(tok, "fit-content(")) {
        out.min = {GridSize::Auto, 0};
        out.max = {GridSize::MaxContent, 0};
        return true;
    }
    if (!parseGridSize(tok, s, c, out.min)) return false;
    out.max = out.min;
    if (out.min.kind == GridSize::Fr) out.min = {GridSize::Auto, 0};
    return true;
}

static void lineNamesInto(sv tok, std::vector<std::string>& names) {   // "[a b]"
    std::vector<sv> n;
    splitTop(tok.substr(1, tok.size() >= 2 ? tok.size() - 2 : 0), n);
    for (auto x : n) names.emplace_back(x);
}

/// Lista ścieżek (grid-template-columns/rows). Zwraca false przy błędzie składni.
static bool parseTrackList(sv v, ComputedStyle& s, ApplyCtx& c, GridTemplate& g) {
    std::vector<sv> t;
    splitTop(v, t);
    g.lines.assign(1, {});
    for (auto tok : t) {
        if (tok.empty()) continue;
        if (tok[0] == '[') { lineNamesInto(tok, g.lines.back()); continue; }
        if (istarts(tok, "repeat(")) {
            std::vector<sv> a;
            splitTop(fnArgs(tok, 6), a, ',');
            if (a.size() < 2) return false;
            sv first = trimv(a[0]);
            GridTemplate inner;
            if (!parseTrackList(a[1], s, c, inner) || inner.tracks.empty()) return false;
            if (ieq(first, "auto-fill") || ieq(first, "auto-fit")) {
                if (g.repeatAt >= 0) return false;
                g.repeatAt = (int)g.tracks.size();
                g.repeatTracks = inner.tracks;
                g.repeatLines = inner.lines;
                continue;
            }
            float cnt;
            if (!parseNumberV(first, cnt) || cnt < 1) return false;
            int n = (int)std::min(cnt, 1000.f);
            for (int r = 0; r < n && g.tracks.size() < 1000; ++r) {
                for (size_t i = 0; i < inner.tracks.size(); ++i) {
                    for (auto& nm : inner.lines[i]) g.lines.back().push_back(nm);
                    g.tracks.push_back(inner.tracks[i]);
                    g.lines.emplace_back();
                }
                for (auto& nm : inner.lines.back()) g.lines.back().push_back(nm);
            }
            continue;
        }
        GridTrack tr;
        if (!parseGridTrack(tok, s, c, tr)) return false;
        if (g.tracks.size() >= 1000) break;
        g.tracks.push_back(tr);
        g.lines.emplace_back();
    }
    return !g.tracks.empty() || g.repeatAt >= 0;
}

/// grid-template-areas: "a a b" "c c b"
static bool parseAreas(const std::vector<std::string>& rows, GridAreas& out) {
    std::vector<std::vector<std::string>> cells;
    for (auto& r : rows) {
        std::vector<std::string> row;
        size_t i = 0;
        while (i < r.size()) {
            while (i < r.size() && isWs(r[i])) i++;
            if (i >= r.size()) break;
            size_t st = i;
            if (r[i] == '.') { while (i < r.size() && r[i] == '.') i++; row.emplace_back(); continue; }
            while (i < r.size() && !isWs(r[i]) && r[i] != '.') i++;
            row.emplace_back(r.substr(st, i - st));
        }
        if (row.empty()) return false;
        if (!cells.empty() && row.size() != cells[0].size()) return false;
        cells.push_back(std::move(row));
        if (cells.size() > 1000) return false;
    }
    if (cells.empty()) return false;
    out.rows = (int)cells.size();
    out.cols = (int)cells[0].size();
    for (int r = 0; r < out.rows; ++r)
        for (int col = 0; col < out.cols; ++col) {
            const std::string& n = cells[r][col];
            if (n.empty()) continue;
            GridArea* a = nullptr;
            for (auto& x : out.areas) if (x.name == n) { a = &x; break; }
            if (!a) { out.areas.push_back({n, r, col, r + 1, col + 1}); continue; }
            a->r0 = std::min(a->r0, r); a->c0 = std::min(a->c0, col);
            a->r1 = std::max(a->r1, r + 1); a->c1 = std::max(a->c1, col + 1);
        }
    return true;
}

static bool parseGridLine(sv v, GridLine& out) {
    v = trimv(v);
    out = GridLine();
    if (v.empty()) return false;
    if (KW("auto")) return true;
    std::vector<sv> t;
    splitTop(v, t);
    bool span = false;
    for (auto x : t) {
        float f;
        if (ieq(x, "span")) span = true;
        else if (parseNumberV(x, f)) { if (f == 0 || std::fabs(f) > 10000) return false; out.line = (int)f; }
        else out.name.assign(x);
    }
    if (span) { out.span = out.line > 0 ? out.line : 1; out.line = 0; }
    return true;
}

/// "a / b" -> dwie linie; samo "a" -> koniec = nazwa (dla nazw) albo auto
static bool parseLinePair(sv v, GridLine& a, GridLine& b) {
    size_t sl = v.find('/');
    if (sl == sv::npos) {
        if (!parseGridLine(v, a)) return false;
        b = GridLine();
        if (!a.name.empty() && a.line == 0 && a.span == 0) b.name = a.name;
        return true;
    }
    return parseGridLine(v.substr(0, sl), a) && parseGridLine(v.substr(sl + 1), b);
}

/// grid-template (skrót): "rows / columns" albo z obszarami: "[a] "x y" 40px [b] "z z" 1fr / 1fr 2fr"
static bool parseGridTemplateShorthand(sv v, ComputedStyle& s, ApplyCtx& c) {
    if (KW("none")) { s.gridCols.reset(); s.gridRows.reset(); s.gridAreas.reset(); s.gridColumns = 0; return true; }
    // ostatni '/' poza cudzysłowami i nawiasami
    size_t slash = sv::npos;
    for (size_t i = 0; i < v.size(); ++i) {
        char ch = v[i];
        if (ch == '(' || ch == '[') { i = findClose(v, i); continue; }
        if (ch == '"' || ch == '\'') { std::string tmp; i = readString(v, i, tmp) - 1; continue; }
        if (ch == '/') slash = i;
    }
    sv rowsPart = slash == sv::npos ? v : v.substr(0, slash);
    sv colsPart = slash == sv::npos ? sv() : v.substr(slash + 1);
    auto cols = std::make_shared<GridTemplate>();
    if (!colsPart.empty()) {
        if (!parseTrackList(colsPart, s, c, *cols)) return false;
    }
    if (rowsPart.find('"') != sv::npos || rowsPart.find('\'') != sv::npos) {
        std::vector<sv> t;
        splitTop(rowsPart, t);
        std::vector<std::string> areaRows;
        auto rows = std::make_shared<GridTemplate>();
        rows->lines.assign(1, {});
        bool pendingRow = false;
        for (auto tok : t) {
            if (tok.empty()) continue;
            if (tok[0] == '"' || tok[0] == '\'') {
                if (pendingRow) { rows->tracks.push_back({{GridSize::Auto, 0}, {GridSize::Auto, 0}}); rows->lines.emplace_back(); }
                std::string str;
                readString(tok, 0, str);
                areaRows.push_back(str);
                pendingRow = true;
            } else if (tok[0] == '[') {
                lineNamesInto(tok, rows->lines.back());
            } else {
                GridTrack tr;
                if (!pendingRow || !parseGridTrack(tok, s, c, tr)) return false;
                rows->tracks.push_back(tr);
                rows->lines.emplace_back();
                pendingRow = false;
            }
        }
        if (pendingRow) { rows->tracks.push_back({{GridSize::Auto, 0}, {GridSize::Auto, 0}}); rows->lines.emplace_back(); }
        auto areas = std::make_shared<GridAreas>();
        if (!parseAreas(areaRows, *areas)) return false;
        s.gridAreas = areas;
        s.gridRows = rows;
    } else {
        auto rows = std::make_shared<GridTemplate>();
        if (!parseTrackList(rowsPart, s, c, *rows)) return false;
        s.gridRows = rows;
        s.gridAreas.reset();
    }
    if (!cols->tracks.empty() || cols->repeatAt >= 0) {
        s.gridCols = cols;
        s.gridColumns = (int)cols->tracks.size() + (cols->repeatAt >= 0 ? 1 : 0);
    } else {
        s.gridCols.reset();
    }
    return true;
}

bool applyProp(ComputedStyle& s, int prop, sv v, ApplyCtx& c) {
    v = trimv(v);
    if (v.empty()) return false;
    bool dark = c.opt->prefersDark;
    switch (prop) {
        case P_Display: {
            std::vector<sv> t;
            splitTop(v, t);
            if (t.size() == 2) {
                bool inl = ieq(t[0], "inline") || ieq(t[1], "inline");
                sv other = ieq(t[0], "inline") || ieq(t[0], "block") || ieq(t[0], "run-in") ? t[1] : t[0];
                if (ieq(other, "flow") || ieq(other, "flow-root")) s.display = inl ? (ieq(other, "flow") ? Display::Inline : Display::InlineBlock) : Display::Block;
                else if (ieq(other, "flex")) s.display = inl ? Display::InlineFlex : Display::Flex;
                else if (ieq(other, "grid")) s.display = inl ? Display::InlineBlock : Display::Grid;
                else if (ieq(other, "table")) s.display = inl ? Display::InlineTable : Display::Table;
                else if (ieq(other, "list-item")) s.display = Display::ListItem;
                else if (ieq(t[0], "block") && ieq(t[1], "block")) s.display = Display::Block;
                else return false;
                return true;
            }
            if (t.size() == 3) {   // "block flow list-item"
                for (auto x : t) if (ieq(x, "list-item")) { s.display = Display::ListItem; return true; }
                return false;
            }
            if (KW("block") || KW("flow-root") || KW("run-in") || KW("-webkit-box-flow")) s.display = Display::Block;
            else if (KW("inline")) s.display = Display::Inline;
            else if (KW("inline-block")) s.display = Display::InlineBlock;
            else if (KW("list-item")) s.display = Display::ListItem;
            else if (KW("flex") || KW("-webkit-box") || KW("-webkit-flex") || KW("-ms-flexbox") || KW("-moz-box"))
                s.display = Display::Flex;
            else if (KW("inline-flex") || KW("-webkit-inline-box") || KW("-webkit-inline-flex") || KW("-ms-inline-flexbox"))
                s.display = Display::InlineFlex;
            else if (KW("grid") || KW("-ms-grid")) s.display = Display::Grid;
            else if (KW("inline-grid") || KW("-ms-inline-grid")) s.display = Display::InlineBlock;
            else if (KW("table")) s.display = Display::Table;
            else if (KW("inline-table")) s.display = Display::InlineTable;
            else if (KW("table-row-group")) s.display = Display::TableRowGroup;
            else if (KW("table-header-group")) s.display = Display::TableHeaderGroup;
            else if (KW("table-footer-group")) s.display = Display::TableFooterGroup;
            else if (KW("table-row")) s.display = Display::TableRow;
            else if (KW("table-cell")) s.display = Display::TableCell;
            else if (KW("table-caption")) s.display = Display::TableCaption;
            else if (KW("table-column")) s.display = Display::TableColumn;
            else if (KW("table-column-group")) s.display = Display::TableColumnGroup;
            else if (KW("contents")) s.display = Display::Contents;
            else if (KW("none")) s.display = Display::None;
            else if (KW("ruby") || KW("ruby-text") || KW("ruby-base") || KW("math")) s.display = Display::Inline;
            else return false;
            return true;
        }
        case P_Position:
            if (KW("static")) s.position = Position::Static;
            else if (KW("relative")) s.position = Position::Relative;
            else if (KW("absolute")) s.position = Position::Absolute;
            else if (KW("fixed")) s.position = Position::Fixed;
            else if (KW("sticky") || KW("-webkit-sticky")) s.position = Position::Sticky;
            else return false;
            return true;
        case P_Float:
            if (KW("none")) s.floatMode = FloatMode::None;
            else if (KW("left") || KW("inline-start")) s.floatMode = FloatMode::Left;
            else if (KW("right") || KW("inline-end")) s.floatMode = FloatMode::Right;
            else return false;
            return true;
        case P_Clear:
            if (KW("none")) s.clear = Clear::None;
            else if (KW("left") || KW("inline-start")) s.clear = Clear::Left;
            else if (KW("right") || KW("inline-end")) s.clear = Clear::Right;
            else if (KW("both")) s.clear = Clear::Both;
            else return false;
            return true;
        case P_Visibility:
            if (KW("visible")) s.visible = true;
            else if (KW("hidden") || KW("collapse")) s.visible = false;
            else return false;
            return true;
        case P_Opacity: {
            float f;
            if (!v.empty() && v.back() == '%') {
                if (parseNumber(v, f) != v.size() - 1) return false;
                f /= 100.f;
            } else if (!parseNumberV(v, f)) return false;
            s.opacity = std::max(0.f, std::min(1.f, f));
            return true;
        }
        case P_ZIndex: {
            if (KW("auto")) { s.zIndex = 0; return true; }
            float f;
            if (!parseNumberV(v, f)) return false;
            s.zIndex = int(std::max(-2147483647.f, std::min(2147483647.f, f)));
            return true;
        }
        case P_Width: return sizeLen(v, s, c, s.width, false, false);
        case P_Height: return sizeLen(v, s, c, s.height, false, false);
        case P_MinWidth: return sizeLen(v, s, c, s.minWidth, false, true);
        case P_MinHeight: return sizeLen(v, s, c, s.minHeight, false, true);
        case P_MaxWidth: return sizeLen(v, s, c, s.maxWidth, true, false);
        case P_MaxHeight: return sizeLen(v, s, c, s.maxHeight, true, false);
        case P_MarginTop: return parseLen(v, s, c, s.marginTop, true, false);
        case P_MarginRight: return parseLen(v, s, c, s.marginRight, true, false);
        case P_MarginBottom: return parseLen(v, s, c, s.marginBottom, true, false);
        case P_MarginLeft: return parseLen(v, s, c, s.marginLeft, true, false);
        case P_Margin: case P_Padding: case P_Inset: {
            std::vector<sv> t;
            splitTop(v, t);
            if (t.empty() || t.size() > 4) return false;
            std::vector<Length> ls;
            bool isPad = prop == P_Padding;
            for (auto x : t) {
                Length l;
                if (!parseLen(x, s, c, l, !isPad, false)) return false;
                if (isPad && l.value < 0) return false;
                ls.push_back(l);
            }
            if (prop == P_Margin) setSides(&s.marginTop, &s.marginRight, &s.marginBottom, &s.marginLeft, ls);
            else if (prop == P_Padding) setSides(&s.paddingTop, &s.paddingRight, &s.paddingBottom, &s.paddingLeft, ls);
            else setSides(&s.top, &s.right, &s.bottom, &s.left, ls);
            return true;
        }
        case P_MarginInline: case P_MarginBlock: case P_PaddingInline: case P_PaddingBlock:
        case P_InsetInline: case P_InsetBlock: {
            std::vector<sv> t;
            splitTop(v, t);
            if (t.empty() || t.size() > 2) return false;
            bool isPad = prop == P_PaddingInline || prop == P_PaddingBlock;
            Length a, b;
            if (!parseLen(t[0], s, c, a, !isPad, false)) return false;
            b = a;
            if (t.size() == 2 && !parseLen(t[1], s, c, b, !isPad, false)) return false;
            switch (prop) {
                case P_MarginInline: s.marginLeft = a; s.marginRight = b; break;
                case P_MarginBlock: s.marginTop = a; s.marginBottom = b; break;
                case P_PaddingInline: s.paddingLeft = a; s.paddingRight = b; break;
                case P_PaddingBlock: s.paddingTop = a; s.paddingBottom = b; break;
                case P_InsetInline: s.left = a; s.right = b; break;
                default: s.top = a; s.bottom = b; break;
            }
            return true;
        }
        case P_PaddingTop: case P_PaddingRight: case P_PaddingBottom: case P_PaddingLeft: {
            Length l;
            if (!parseLen(v, s, c, l, false, false) || l.value < 0) return false;
            (prop == P_PaddingTop ? s.paddingTop : prop == P_PaddingRight ? s.paddingRight
             : prop == P_PaddingBottom ? s.paddingBottom : s.paddingLeft) = l;
            return true;
        }
        case P_Top: return parseLen(v, s, c, s.top, true, false);
        case P_Right: return parseLen(v, s, c, s.right, true, false);
        case P_Bottom: return parseLen(v, s, c, s.bottom, true, false);
        case P_Left: return parseLen(v, s, c, s.left, true, false);

        case P_BorderTopWidth: case P_BorderRightWidth: case P_BorderBottomWidth: case P_BorderLeftWidth: {
            float w;
            if (!parseBorderWidth(v, lenCtx(s, c), w)) return false;
            int side = prop - P_BorderTopWidth;
            BorderSide* b[4] = {&s.borderTop, &s.borderRight, &s.borderBottom, &s.borderLeft};
            b[side]->width = w;
            c.bwSet[side] = true;
            return true;
        }
        case P_BorderTopStyle: case P_BorderRightStyle: case P_BorderBottomStyle: case P_BorderLeftStyle: {
            BorderStyle bs;
            if (!parseBorderStyle(v, bs)) return false;
            int side = prop - P_BorderTopStyle;
            BorderSide* b[4] = {&s.borderTop, &s.borderRight, &s.borderBottom, &s.borderLeft};
            b[side]->style = bs;
            return true;
        }
        case P_BorderTopColor: case P_BorderRightColor: case P_BorderBottomColor: case P_BorderLeftColor: {
            Color col;
            if (!parseColorV(v, col, s.color, dark)) return false;
            int side = prop - P_BorderTopColor;
            BorderSide* b[4] = {&s.borderTop, &s.borderRight, &s.borderBottom, &s.borderLeft};
            b[side]->color = col;
            c.bcSet[side] = !(ieq(v, "currentcolor"));
            return true;
        }
        case P_BorderTop: case P_BorderRight: case P_BorderBottom: case P_BorderLeft: case P_Border:
        case P_BorderInline: case P_BorderBlock: {
            float w; BorderStyle st; Color col; bool hw, hs, hc;
            if (KW("none") || KW("0")) { w = 0; st = BorderStyle::None; col = s.color; hc = false; }
            else if (!parseBorderShorthand(v, s, c, w, st, col, hw, hs, hc)) return false;
            if (prop == P_Border) for (int i = 0; i < 4; i++) setBorderSide(s, c, i, w, st, col, hc);
            else if (prop == P_BorderInline) { setBorderSide(s, c, 1, w, st, col, hc); setBorderSide(s, c, 3, w, st, col, hc); }
            else if (prop == P_BorderBlock) { setBorderSide(s, c, 0, w, st, col, hc); setBorderSide(s, c, 2, w, st, col, hc); }
            else setBorderSide(s, c, prop - P_BorderTop, w, st, col, hc);
            return true;
        }
        case P_BorderWidth: case P_BorderStyle: case P_BorderColor: {
            std::vector<sv> t;
            splitTop(v, t);
            if (t.empty() || t.size() > 4) return false;
            BorderSide* b[4] = {&s.borderTop, &s.borderRight, &s.borderBottom, &s.borderLeft};
            int map4[4][4] = {{0, 0, 0, 0}, {0, 1, 0, 1}, {0, 1, 2, 1}, {0, 1, 2, 3}};
            int* m = map4[t.size() - 1];
            if (prop == P_BorderWidth) {
                float w[4];
                LenCtx lc = lenCtx(s, c);
                for (size_t i = 0; i < t.size(); i++) if (!parseBorderWidth(t[i], lc, w[i])) return false;
                for (int i = 0; i < 4; i++) { b[i]->width = w[m[i]]; c.bwSet[i] = true; }
            } else if (prop == P_BorderStyle) {
                BorderStyle st[4];
                for (size_t i = 0; i < t.size(); i++) if (!parseBorderStyle(t[i], st[i])) return false;
                for (int i = 0; i < 4; i++) b[i]->style = st[m[i]];
            } else {
                Color col[4];
                for (size_t i = 0; i < t.size(); i++) if (!parseColorV(t[i], col[i], s.color, dark)) return false;
                for (int i = 0; i < 4; i++) { b[i]->color = col[m[i]]; c.bcSet[i] = !ieq(t[m[i]], "currentcolor"); }
            }
            return true;
        }
        case P_BorderRadius: case P_BorderCornerRadius: {
            std::vector<sv> t;
            splitTop(v, t);
            if (t.empty()) return false;
            Length l;
            if (!parseLen(t[0], s, c, l, false, false) || l.value < 0) return false;
            float r = 0;
            if (l.unit == Length::Percent) {
                if (s.width.unit == Length::Px) r = s.width.value * l.value / 100.f;
                else { c.radiusPct = l.value; r = l.value >= 25 ? 9999.f : 0.f; }
            } else r = l.value;
            if (prop == P_BorderRadius) { s.borderRadius = r; if (l.unit != Length::Percent) c.radiusPct = -1; }
            else s.borderRadius = std::max(s.borderRadius, r);
            return true;
        }
        case P_BoxSizing:
            if (KW("border-box")) s.boxSizing = BoxSizing::BorderBox;
            else if (KW("content-box") || KW("padding-box")) s.boxSizing = BoxSizing::ContentBox;
            else return false;
            return true;
        case P_Overflow: case P_OverflowX: case P_OverflowY: {
            std::vector<sv> t;
            splitTop(v, t);
            if (t.empty() || t.size() > 2) return false;
            Overflow o[2];
            for (size_t i = 0; i < t.size(); i++) {
                sv x = t[i];
                if (ieq(x, "visible")) o[i] = Overflow::Visible;
                else if (ieq(x, "hidden") || ieq(x, "clip")) o[i] = Overflow::Hidden;
                else if (ieq(x, "scroll")) o[i] = Overflow::Scroll;
                else if (ieq(x, "auto") || ieq(x, "overlay")) o[i] = Overflow::Auto;
                else if (ieq(x, "-moz-scrollbars-none") || ieq(x, "-moz-hidden-unscrollable")) o[i] = Overflow::Hidden;
                else return false;
            }
            if (prop == P_OverflowX) s.overflowX = o[0];
            else if (prop == P_OverflowY) s.overflowY = o[0];
            else { s.overflowX = o[0]; s.overflowY = t.size() > 1 ? o[1] : o[0]; }
            return true;
        }
        case P_BackgroundColor: {
            Color col;
            if (!parseColorV(v, col, s.color, dark)) return false;
            s.backgroundColor = col;
            c.bgColorFromGradient = false;
            return true;
        }
        case P_BackgroundImage:
            if (KW("none")) {
                s.backgroundImage.clear();
                if (c.bgColorFromGradient) { s.backgroundColor = Color{0, 0, 0, 0}; c.bgColorFromGradient = false; }
                return true;
            }
            applyBackgroundImage(s, v, c, true);
            return true;
        case P_Background: {
            if (KW("none")) {
                s.backgroundColor = Color{0, 0, 0, 0};
                s.backgroundImage.clear();
                return true;
            }
            std::vector<sv> layers;
            splitTop(v, layers, ',');
            Color col{0, 0, 0, 0};
            bool gotColor = false;
            if (!layers.empty()) {
                std::vector<sv> t;
                splitTop(layers.back(), t);
                for (auto x : t) {
                    if (x.find('(') != sv::npos && !(istarts(x, "rgb") || istarts(x, "hsl") || istarts(x, "hwb") ||
                                                      istarts(x, "lab") || istarts(x, "lch") || istarts(x, "oklab") ||
                                                      istarts(x, "oklch") || istarts(x, "color") || istarts(x, "light-dark")))
                        continue;
                    Color cc;
                    if (parseColorV(x, cc, s.color, dark)) { col = cc; gotColor = true; }
                }
            }
            s.backgroundColor = col;
            s.backgroundImage.clear();
            c.bgColorFromGradient = false;
            applyBackgroundImage(s, v, c, !gotColor || col.a == 0);
            return true;
        }
        case P_Color: {
            Color col;
            const Color& cur = c.parent ? c.parent->color : s.color;
            if (!parseColorV(v, col, cur, dark)) return false;
            s.color = col;
            return true;
        }
        case P_FontFamily: {
            std::string f = normalizeFamily(v);
            if (f.empty()) return false;
            s.fontFamily = f;
            return true;
        }
        case P_FontSize: {
            float px;
            if (!parseFontSizeV(v, s, c, px)) return false;
            s.fontSize = px;
            return true;
        }
        case P_FontWeight: {
            int w;
            if (!parseFontWeight(v, c.parent ? c.parent->fontWeight : 400, w)) return false;
            s.fontWeight = w;
            return true;
        }
        case P_FontStyle:
            if (KW("normal")) s.italic = false;
            else if (KW("italic") || istarts(v, "oblique")) s.italic = true;
            else return false;
            return true;
        case P_Font: {
            if (isSystemFont(v)) {
                s.fontFamily = "Segoe UI";
                s.fontSize = KW("-webkit-small-control") || KW("-webkit-control") ? 13.333f : KW("system-ui") ? s.fontSize : 12.f;
                if (KW("system-ui")) { s.fontFamily = "system-ui"; return true; }
                s.fontWeight = 400;
                s.italic = false;
                c.pendingLH = "normal"; c.hasPendingLH = true;
                return true;
            }
            std::vector<sv> t;
            splitTop(v, t);
            bool italic = false;
            int weight = 400;
            size_t i = 0;
            float size = -1;
            std::string lh;
            for (; i < t.size(); i++) {
                sv x = t[i];
                int w;
                if (ieq(x, "normal")) continue;
                if (ieq(x, "italic") || ieq(x, "oblique")) { italic = true; continue; }
                if (ieq(x, "small-caps") || ieq(x, "condensed") || ieq(x, "expanded") || ieq(x, "semi-condensed") ||
                    ieq(x, "semi-expanded") || ieq(x, "ultra-condensed") || ieq(x, "extra-condensed") ||
                    ieq(x, "extra-expanded") || ieq(x, "ultra-expanded"))
                    continue;
                bool isNumOnly = true;
                for (char ch : x) if (!isDigit(ch)) { isNumOnly = false; break; }
                if ((isNumOnly || ieq(x, "bold") || ieq(x, "bolder") || ieq(x, "lighter")) &&
                    parseFontWeight(x, c.parent ? c.parent->fontWeight : 400, w)) {
                    weight = w;
                    continue;
                }
                break;
            }
            if (i >= t.size()) return false;
            if (!parseFontSizeV(t[i], s, c, size)) return false;
            i++;
            if (i < t.size() && t[i] == "/") {
                if (i + 1 >= t.size()) return false;
                lh = std::string(t[i + 1]);
                i += 2;
            }
            if (i >= t.size()) return false;   // rodzina jest wymagana
            sv fam(t[i].data(), (v.data() + v.size()) - t[i].data());
            std::string f = normalizeFamily(fam);
            if (f.empty()) return false;
            s.italic = italic;
            s.fontWeight = weight;
            s.fontSize = size;
            s.fontFamily = f;
            c.pendingLH = lh.empty() ? std::string("normal") : lh;
            c.hasPendingLH = true;
            return true;
        }
        case P_LineHeight:
            c.pendingLH = std::string(v);
            c.hasPendingLH = true;
            return true;
        case P_TextAlign:
            if (KW("left") || KW("start") || KW("-webkit-left") || KW("-moz-left")) s.textAlign = TextAlign::Left;
            else if (KW("right") || KW("end") || KW("-webkit-right") || KW("-moz-right")) s.textAlign = TextAlign::Right;
            else if (KW("center") || KW("-webkit-center") || KW("-moz-center")) s.textAlign = TextAlign::Center;
            else if (KW("justify") || KW("justify-all")) s.textAlign = TextAlign::Justify;
            else if (KW("match-parent")) s.textAlign = c.parent ? c.parent->textAlign : TextAlign::Left;
            else return false;
            return true;
        case P_WhiteSpace: {
            if (KW("normal")) s.whiteSpace = WhiteSpace::Normal;
            else if (KW("pre")) s.whiteSpace = WhiteSpace::Pre;
            else if (KW("nowrap")) s.whiteSpace = WhiteSpace::NoWrap;
            else if (KW("pre-wrap") || KW("break-spaces")) s.whiteSpace = WhiteSpace::PreWrap;
            else if (KW("pre-line")) s.whiteSpace = WhiteSpace::PreLine;
            else {
                // nowa składnia: "collapse nowrap", "preserve wrap"...
                std::vector<sv> t;
                splitTop(v, t);
                bool preserve = false, nowrap = false, ok = false;
                for (auto x : t) {
                    if (ieq(x, "preserve") || ieq(x, "preserve-breaks") || ieq(x, "preserve-spaces")) { preserve = true; ok = true; }
                    else if (ieq(x, "collapse")) ok = true;
                    else if (ieq(x, "nowrap")) { nowrap = true; ok = true; }
                    else if (ieq(x, "wrap")) ok = true;
                }
                if (!ok) return false;
                s.whiteSpace = preserve ? (nowrap ? WhiteSpace::Pre : WhiteSpace::PreWrap)
                                        : (nowrap ? WhiteSpace::NoWrap : WhiteSpace::Normal);
            }
            return true;
        }
        case P_TextWrap:
            if (KW("nowrap")) {
                if (s.whiteSpace == WhiteSpace::Normal) s.whiteSpace = WhiteSpace::NoWrap;
                else if (s.whiteSpace == WhiteSpace::PreWrap) s.whiteSpace = WhiteSpace::Pre;
            } else if (KW("wrap") || KW("balance") || KW("pretty") || KW("stable")) {
                if (s.whiteSpace == WhiteSpace::NoWrap) s.whiteSpace = WhiteSpace::Normal;
                else if (s.whiteSpace == WhiteSpace::Pre) s.whiteSpace = WhiteSpace::PreWrap;
            } else return false;
            return true;
        case P_TextTransform:
            if (KW("none")) s.textTransform = TextTransform::None;
            else if (KW("uppercase")) s.textTransform = TextTransform::Uppercase;
            else if (KW("lowercase")) s.textTransform = TextTransform::Lowercase;
            else if (KW("capitalize")) s.textTransform = TextTransform::Capitalize;
            else if (KW("full-width") || KW("full-size-kana")) s.textTransform = TextTransform::None;
            else return false;
            return true;
        case P_VerticalAlign:
            if (KW("baseline")) s.verticalAlign = VerticalAlign::Baseline;
            else if (KW("top")) s.verticalAlign = VerticalAlign::Top;
            else if (KW("middle") || KW("-webkit-baseline-middle")) s.verticalAlign = VerticalAlign::Middle;
            else if (KW("bottom")) s.verticalAlign = VerticalAlign::Bottom;
            else if (KW("text-top")) s.verticalAlign = VerticalAlign::TextTop;
            else if (KW("text-bottom")) s.verticalAlign = VerticalAlign::TextBottom;
            else if (KW("sub")) s.verticalAlign = VerticalAlign::Sub;
            else if (KW("super")) s.verticalAlign = VerticalAlign::Super;
            else {
                Length l;
                if (!parseLen(v, s, c, l, false, false)) return false;
                s.verticalAlign = l.value > 0 ? VerticalAlign::Super : l.value < 0 ? VerticalAlign::Sub : VerticalAlign::Baseline;
            }
            return true;
        case P_TextDecoration: {
            std::vector<sv> t;
            splitTop(v, t);
            bool u = false, lt = false, ov = false, any = false;
            for (auto x : t) {
                if (ieq(x, "underline")) { u = true; any = true; }
                else if (ieq(x, "line-through")) { lt = true; any = true; }
                else if (ieq(x, "overline")) { ov = true; any = true; }
                else if (ieq(x, "none")) any = true;
                else if (ieq(x, "blink")) any = true;
            }
            if (!any) {
                // tylko kolor/styl (np. "text-decoration: dotted") — bez zmiany linii
                return true;
            }
            s.underline = u; s.lineThrough = lt; s.overline = ov;
            c.decoSet = true;
            return true;
        }
        case P_LetterSpacing: case P_WordSpacing: {
            float px = 0;
            if (!KW("normal")) {
                Length l;
                if (!parseLen(v, s, c, l, false, false)) return false;
                px = l.unit == Length::Percent ? s.fontSize * 0.25f * l.value / 100.f : l.value;
            }
            (prop == P_LetterSpacing ? s.letterSpacing : s.wordSpacing) = px;
            return true;
        }
        case P_TextIndent: {
            std::vector<sv> t;
            splitTop(v, t);
            if (t.empty()) return false;
            Length l;
            if (!parseLen(t[0], s, c, l, false, false)) return false;
            s.textIndent = l.unit == Length::Percent ? l.value / 100.f * c.opt->viewportWidth * 0.5f : l.value;
            if (l.unit == Length::Percent && std::fabs(l.value) >= 100) s.textIndent = l.value > 0 ? 9999.f : -9999.f;
            return true;
        }
        case P_TextOverflow: {
            std::vector<sv> t;
            splitTop(v, t);
            bool e = false;
            for (auto x : t) if (ieq(x, "ellipsis")) e = true;
            s.textOverflowEllipsis = e;
            return true;
        }
        case P_ListStyleType: return parseListType(v, s.listStyle);
        case P_ListStylePosition:
            if (KW("inside")) s.listInside = true;
            else if (KW("outside")) s.listInside = false;
            else return false;
            return true;
        case P_ListStyle: {
            std::vector<sv> t;
            splitTop(v, t);
            ListStyle ls = ListStyle::Disc;
            bool inside = false;
            int nones = 0;
            bool typeSet = false;
            for (auto x : t) {
                if (ieq(x, "inside")) inside = true;
                else if (ieq(x, "outside")) inside = false;
                else if (ieq(x, "none")) nones++;
                else if (istarts(x, "url(") || istarts(x, "linear-gradient(")) {}
                else if (parseListType(x, ls)) typeSet = true;
                else return false;
            }
            if (!typeSet && nones > 0) ls = ListStyle::None;
            s.listStyle = ls;
            s.listInside = inside;
            return true;
        }
        case P_FlexDirection:
            if (KW("row")) s.flexDirection = FlexDirection::Row;
            else if (KW("row-reverse")) s.flexDirection = FlexDirection::RowReverse;
            else if (KW("column")) s.flexDirection = FlexDirection::Column;
            else if (KW("column-reverse")) s.flexDirection = FlexDirection::ColumnReverse;
            else return false;
            return true;
        case P_BoxOrient:
            if (KW("vertical") || KW("block-axis")) s.flexDirection = FlexDirection::Column;
            else if (KW("horizontal") || KW("inline-axis")) s.flexDirection = FlexDirection::Row;
            else return false;
            return true;
        case P_FlexWrap:
            if (KW("nowrap")) s.flexWrap = false;
            else if (KW("wrap") || KW("wrap-reverse")) s.flexWrap = true;
            else return false;
            return true;
        case P_FlexFlow: {
            std::vector<sv> t;
            splitTop(v, t);
            for (auto x : t) {
                if (!applyProp(s, P_FlexDirection, x, c) && !applyProp(s, P_FlexWrap, x, c)) return false;
            }
            return !t.empty();
        }
        case P_JustifyContent: case P_BoxPack: {
            Justify j;
            if (prop == P_BoxPack && KW("justify")) j = Justify::SpaceBetween;
            else if (!parseJustifyV(v, j)) return false;
            s.justifyContent = j;
            return true;
        }
        case P_AlignItems: case P_BoxAlign: {
            Align a;
            if (!parseAlignV(v, a)) return false;
            s.alignItems = a;
            return true;
        }
        case P_AlignSelf: {
            if (KW("auto")) { s.alignSelfAuto = true; s.alignSelf = Align::Stretch; return true; }
            Align a;
            if (!parseAlignV(v, a)) return false;
            s.alignSelf = a;
            s.alignSelfAuto = false;
            return true;
        }
        case P_PlaceItems: {
            std::vector<sv> t;
            splitTop(v, t);
            if (t.empty()) return false;
            Align a;
            if (!parseAlignV(t[0], a)) return false;
            s.alignItems = a;
            return true;
        }
        case P_PlaceContent: {
            std::vector<sv> t;
            splitTop(v, t);
            if (t.empty()) return false;
            Justify j;
            if (!parseJustifyV(t.size() > 1 ? t[1] : t[0], j)) return false;
            s.justifyContent = j;
            return true;
        }
        case P_Flex: {
            if (KW("none")) { s.flexGrow = 0; s.flexShrink = 0; s.flexBasis = Length::autoLen(); return true; }
            if (KW("auto")) { s.flexGrow = 1; s.flexShrink = 1; s.flexBasis = Length::autoLen(); return true; }
            if (KW("initial")) { s.flexGrow = 0; s.flexShrink = 1; s.flexBasis = Length::autoLen(); return true; }
            std::vector<sv> t;
            splitTop(v, t);
            if (t.empty() || t.size() > 3) return false;
            float g = 1, sh = 1;
            Length basis = Length::px(0);
            int nums = 0;
            bool basisSet = false;
            for (auto x : t) {
                float f;
                if (nums < 2 && parseNumberV(x, f) && !(basisSet && nums == 0)) {
                    if (f < 0) return false;
                    if (nums == 0) g = f; else sh = f;
                    nums++;
                    continue;
                }
                if (basisSet) return false;
                Length l;
                if (ieq(x, "auto") || ieq(x, "content")) l = Length::autoLen();
                else if (!sizeLen(x, s, c, l, false, false)) return false;
                basis = l;
                basisSet = true;
            }
            s.flexGrow = g;
            s.flexShrink = sh;
            s.flexBasis = basis;
            return true;
        }
        case P_FlexGrow: case P_FlexShrink: {
            float f;
            if (!parseNumberV(v, f) || f < 0) return false;
            (prop == P_FlexGrow ? s.flexGrow : s.flexShrink) = f;
            return true;
        }
        case P_FlexBasis: {
            if (KW("content")) { s.flexBasis = Length::autoLen(); return true; }
            return sizeLen(v, s, c, s.flexBasis, false, false);
        }
        case P_Order: {
            float f;
            if (!parseNumberV(v, f)) return false;
            s.order = int(f);
            return true;
        }
        case P_Gap: case P_RowGap: case P_ColumnGap: {
            std::vector<sv> t;
            splitTop(v, t);
            if (t.empty() || t.size() > 2 || (prop != P_Gap && t.size() != 1)) return false;
            float g[2];
            for (size_t i = 0; i < t.size(); i++) {
                if (ieq(t[i], "normal")) { g[i] = 0; continue; }
                Length l;
                if (!parseLen(t[i], s, c, l, false, false) || l.value < 0) return false;
                g[i] = l.unit == Length::Percent ? 0 : l.value;
            }
            if (prop == P_RowGap) s.rowGap = g[0];
            else if (prop == P_ColumnGap) s.columnGap = g[0];
            else { s.rowGap = g[0]; s.columnGap = t.size() > 1 ? g[1] : g[0]; }
            return true;
        }
        case P_GridTemplateColumns:
        case P_GridTemplateRows: {
            bool cols = prop == P_GridTemplateColumns;
            if (KW("none") || KW("subgrid") || istarts(v, "subgrid") || KW("masonry")) {
                if (cols) { s.gridColumns = 0; s.gridCols.reset(); } else s.gridRows.reset();
                return true;
            }
            auto g = std::make_shared<GridTemplate>();
            if (!parseTrackList(v, s, c, *g)) {
                if (cols) s.gridColumns = countTracks(v, c.opt->viewportWidth);   // stare przybliżenie
                return cols;
            }
            if (cols) {
                s.gridColumns = (int)g->tracks.size() + (g->repeatAt >= 0 ? 1 : 0);
                s.gridCols = g;
            } else {
                s.gridRows = g;
            }
            return true;
        }
        case P_GridTemplate:
            return parseGridTemplateShorthand(v, s, c);
        case P_Grid: {
            // grid: <grid-template> (wariant z auto-flow upraszczamy do auto)
            if (v.find("auto-flow") != sv::npos) { s.gridCols.reset(); s.gridRows.reset(); s.gridAreas.reset(); s.gridColumns = 0; return true; }
            return parseGridTemplateShorthand(v, s, c);
        }
        case P_GridTemplateAreas: {
            if (KW("none")) { s.gridAreas.reset(); return true; }
            std::vector<sv> t;
            splitTop(v, t);
            std::vector<std::string> rows;
            for (auto tok : t) {
                if (tok.empty() || (tok[0] != '"' && tok[0] != '\'')) return false;
                std::string str;
                readString(tok, 0, str);
                rows.push_back(str);
            }
            auto a = std::make_shared<GridAreas>();
            if (!parseAreas(rows, *a)) return false;
            s.gridAreas = a;
            return true;
        }
        case P_GridArea: {
            // "name" albo "r0 / c0 / r1 / c1"
            std::vector<sv> parts;
            splitTop(v, parts, '/');
            if (parts.empty() || parts.size() > 4) return false;
            GridLine l[4];
            for (size_t i = 0; i < parts.size(); ++i) if (!parseGridLine(parts[i], l[i])) return false;
            auto dflt = [&](const GridLine& from) { GridLine g; if (!from.name.empty() && from.line == 0 && from.span == 0) g.name = from.name; return g; };
            if (parts.size() < 2) l[1] = dflt(l[0]);
            if (parts.size() < 3) l[2] = dflt(l[0]);
            if (parts.size() < 4) l[3] = dflt(l[1]);
            s.gridRowStart = l[0]; s.gridColStart = l[1]; s.gridRowEnd = l[2]; s.gridColEnd = l[3];
            return true;
        }
        case P_GridColumn: return parseLinePair(v, s.gridColStart, s.gridColEnd);
        case P_GridRow: return parseLinePair(v, s.gridRowStart, s.gridRowEnd);
        case P_GridColumnStart: return parseGridLine(v, s.gridColStart);
        case P_GridColumnEnd: return parseGridLine(v, s.gridColEnd);
        case P_GridRowStart: return parseGridLine(v, s.gridRowStart);
        case P_GridRowEnd: return parseGridLine(v, s.gridRowEnd);
        case P_GridAutoColumns:
        case P_GridAutoRows: {
            std::vector<sv> t;
            splitTop(v, t);
            if (t.empty()) return false;
            GridTrack tr;
            if (!parseGridTrack(t[0], s, c, tr)) return false;
            (prop == P_GridAutoColumns ? s.gridAutoCols : s.gridAutoRows) = tr;
            return true;
        }
        case P_Animation:
        case P_AnimationName: {
            // lista animacji; z każdej bierzemy nazwę, pomijając animacje nieskończone (spinnery, karuzele)
            std::vector<sv> list;
            splitTop(v, list, ',');
            std::string names;
            for (auto one : list) {
                std::vector<sv> t;
                splitTop(one, t);
                std::string name;
                bool infinite = false;
                for (auto x : t) {
                    if (ieq(x, "infinite")) { infinite = true; continue; }
                    if (prop == P_AnimationName) { name.assign(x); continue; }
                    static const char* kw[] = {"none", "ease", "ease-in", "ease-out", "ease-in-out", "linear", "step-start",
                                               "step-end", "normal", "reverse", "alternate", "alternate-reverse", "forwards",
                                               "backwards", "both", "running", "paused", "initial", "inherit", "unset"};
                    bool isKw = false;
                    for (auto k : kw) if (ieq(x, k)) isKw = true;
                    bool numeric = !x.empty() && (std::isdigit((unsigned char)x[0]) || x[0] == '.' ||
                                                  (x[0] == '-' && x.size() > 1 && std::isdigit((unsigned char)x[1])));
                    if (isKw || x.empty() || numeric || istarts(x, "cubic-bezier(") || istarts(x, "steps(") ||
                        istarts(x, "linear(") || istarts(x, "var("))
                        continue;
                    if (name.empty()) name.assign(x);
                }
                if (name.size() >= 2 && (name[0] == '"' || name[0] == '\'')) name = name.substr(1, name.size() - 2);
                if (name.empty() || ieq(name, "none") || infinite) continue;
                if (!names.empty()) names += ',';
                names += name;
            }
            s.animationNames = names;
            return true;
        }
        case P_GridAutoFlow:
            s.gridFlowColumn = v.find("column") != sv::npos;
            return true;
        case P_Mask:
            s.hasMask = !KW("none") && !v.empty();
            return true;
        case P_JustifyItems: {
            Align a;
            if (KW("legacy") || KW("normal")) { s.justifyItems = Align::Stretch; return true; }
            if (!parseAlignV(v, a)) return false;
            s.justifyItems = a;
            return true;
        }
        case P_JustifySelf: case P_PlaceSelf: {
            std::vector<sv> t;
            splitTop(v, t);
            if (t.empty()) return false;
            sv j = prop == P_PlaceSelf && t.size() > 1 ? t[1] : t[0];
            if (prop == P_PlaceSelf) {
                Align a;
                if (ieq(t[0], "auto")) { s.alignSelfAuto = true; s.alignSelf = Align::Stretch; }
                else if (parseAlignV(t[0], a)) { s.alignSelf = a; s.alignSelfAuto = false; }
                else return false;
            }
            if (ieq(j, "auto")) { s.justifySelfAuto = true; s.justifySelf = Align::Stretch; return true; }
            Align a;
            if (!parseAlignV(j, a)) return false;
            s.justifySelf = a;
            s.justifySelfAuto = false;
            return true;
        }
        case P_ObjectFit:
            if (KW("fill")) s.objectFit = ObjectFit::Fill;
            else if (KW("contain")) s.objectFit = ObjectFit::Contain;
            else if (KW("cover")) s.objectFit = ObjectFit::Cover;
            else if (KW("none")) s.objectFit = ObjectFit::None;
            else if (KW("scale-down")) s.objectFit = ObjectFit::ScaleDown;
            else return false;
            return true;
        default:
            return false;
    }
}

void resolveLineHeight(ComputedStyle& s, ApplyCtx& c) {
    if (c.hasPendingLH) {
        sv v = trimv(c.pendingLH);
        c.hasPendingLH = false;
        if (KW("normal")) { s.lineHeight = -1; c.lhFactor = -1; return; }
        float f;
        if (parseNumberV(v, f)) {
            if (f < 0) return;
            c.lhFactor = f;
            s.lineHeight = f * s.fontSize;
            return;
        }
        Length l;
        if (parseLen(v, s, c, l, false, false) && l.value >= 0) {
            c.lhFactor = -1;
            s.lineHeight = l.unit == Length::Percent ? s.fontSize * l.value / 100.f : l.value;
        }
        return;
    }
    if (c.lhFactor > 0) s.lineHeight = c.lhFactor * s.fontSize;
}

// ------------------------------------------------------------ copyProp (inherit / initial / unset)
void copyProp(int prop, ComputedStyle& d, const ComputedStyle& s, ApplyCtx& c, bool fromParent) {
    auto side = [&](int i) -> BorderSide& {
        return i == 0 ? d.borderTop : i == 1 ? d.borderRight : i == 2 ? d.borderBottom : d.borderLeft;
    };
    auto sside = [&](int i) -> const BorderSide& {
        return i == 0 ? s.borderTop : i == 1 ? s.borderRight : i == 2 ? s.borderBottom : s.borderLeft;
    };
    switch (prop) {
        case P_All:
            for (int p = P_Display; p < P_Count; p++) {
                if (p == P_Content) continue;
                copyProp(p, d, s, c, fromParent);
            }
            break;
        case P_Display: d.display = s.display; break;
        case P_Position: d.position = s.position; break;
        case P_Float: d.floatMode = s.floatMode; break;
        case P_Clear: d.clear = s.clear; break;
        case P_Visibility: d.visible = s.visible; break;
        case P_Opacity: d.opacity = s.opacity; break;
        case P_ZIndex: d.zIndex = s.zIndex; break;
        case P_Width: d.width = s.width; break;
        case P_Height: d.height = s.height; break;
        case P_MinWidth: d.minWidth = s.minWidth; break;
        case P_MinHeight: d.minHeight = s.minHeight; break;
        case P_MaxWidth: d.maxWidth = s.maxWidth; break;
        case P_MaxHeight: d.maxHeight = s.maxHeight; break;
        case P_MarginTop: d.marginTop = s.marginTop; break;
        case P_MarginRight: d.marginRight = s.marginRight; break;
        case P_MarginBottom: d.marginBottom = s.marginBottom; break;
        case P_MarginLeft: d.marginLeft = s.marginLeft; break;
        case P_Margin: d.marginTop = s.marginTop; d.marginRight = s.marginRight; d.marginBottom = s.marginBottom; d.marginLeft = s.marginLeft; break;
        case P_MarginInline: d.marginLeft = s.marginLeft; d.marginRight = s.marginRight; break;
        case P_MarginBlock: d.marginTop = s.marginTop; d.marginBottom = s.marginBottom; break;
        case P_PaddingTop: d.paddingTop = s.paddingTop; break;
        case P_PaddingRight: d.paddingRight = s.paddingRight; break;
        case P_PaddingBottom: d.paddingBottom = s.paddingBottom; break;
        case P_PaddingLeft: d.paddingLeft = s.paddingLeft; break;
        case P_Padding: d.paddingTop = s.paddingTop; d.paddingRight = s.paddingRight; d.paddingBottom = s.paddingBottom; d.paddingLeft = s.paddingLeft; break;
        case P_PaddingInline: d.paddingLeft = s.paddingLeft; d.paddingRight = s.paddingRight; break;
        case P_PaddingBlock: d.paddingTop = s.paddingTop; d.paddingBottom = s.paddingBottom; break;
        case P_BorderTopWidth: case P_BorderRightWidth: case P_BorderBottomWidth: case P_BorderLeftWidth: {
            int i = prop - P_BorderTopWidth; side(i).width = sside(i).width; c.bwSet[i] = true; break;
        }
        case P_BorderTopStyle: case P_BorderRightStyle: case P_BorderBottomStyle: case P_BorderLeftStyle: {
            int i = prop - P_BorderTopStyle; side(i).style = sside(i).style; break;
        }
        case P_BorderTopColor: case P_BorderRightColor: case P_BorderBottomColor: case P_BorderLeftColor: {
            int i = prop - P_BorderTopColor; side(i).color = sside(i).color; c.bcSet[i] = fromParent; break;
        }
        case P_BorderTop: case P_BorderRight: case P_BorderBottom: case P_BorderLeft: {
            int i = prop - P_BorderTop; side(i) = sside(i); c.bwSet[i] = true; c.bcSet[i] = fromParent; break;
        }
        case P_Border: case P_BorderWidth: case P_BorderStyle: case P_BorderColor: case P_BorderInline: case P_BorderBlock:
            for (int i = 0; i < 4; i++) {
                if (prop == P_BorderInline && (i == 0 || i == 2)) continue;
                if (prop == P_BorderBlock && (i == 1 || i == 3)) continue;
                if (prop == P_Border || prop == P_BorderInline || prop == P_BorderBlock) {
                    side(i) = sside(i); c.bwSet[i] = true; c.bcSet[i] = fromParent;
                } else if (prop == P_BorderWidth) { side(i).width = sside(i).width; c.bwSet[i] = true; }
                else if (prop == P_BorderStyle) side(i).style = sside(i).style;
                else { side(i).color = sside(i).color; c.bcSet[i] = fromParent; }
            }
            break;
        case P_BorderRadius: case P_BorderCornerRadius: d.borderRadius = s.borderRadius; break;
        case P_BoxSizing: d.boxSizing = s.boxSizing; break;
        case P_Top: d.top = s.top; break;
        case P_Right: d.right = s.right; break;
        case P_Bottom: d.bottom = s.bottom; break;
        case P_Left: d.left = s.left; break;
        case P_Inset: d.top = s.top; d.right = s.right; d.bottom = s.bottom; d.left = s.left; break;
        case P_InsetInline: d.left = s.left; d.right = s.right; break;
        case P_InsetBlock: d.top = s.top; d.bottom = s.bottom; break;
        case P_Overflow: d.overflowX = s.overflowX; d.overflowY = s.overflowY; break;
        case P_OverflowX: d.overflowX = s.overflowX; break;
        case P_OverflowY: d.overflowY = s.overflowY; break;
        case P_Background: d.backgroundColor = s.backgroundColor; d.backgroundImage = s.backgroundImage; break;
        case P_BackgroundColor: d.backgroundColor = s.backgroundColor; break;
        case P_BackgroundImage: d.backgroundImage = s.backgroundImage; break;
        case P_Color: d.color = s.color; break;
        case P_FontFamily: d.fontFamily = s.fontFamily; break;
        case P_FontSize: d.fontSize = s.fontSize; break;
        case P_FontWeight: d.fontWeight = s.fontWeight; break;
        case P_FontStyle: d.italic = s.italic; break;
        case P_Font:
            d.fontFamily = s.fontFamily; d.fontSize = s.fontSize; d.fontWeight = s.fontWeight; d.italic = s.italic;
            // fallthrough do line-height
            /* fallthrough */
        case P_LineHeight:
            c.hasPendingLH = false;
            if (fromParent) {
                c.lhFactor = c.parentLhFactor;
                d.lineHeight = s.lineHeight;
            } else {
                c.lhFactor = -1;
                d.lineHeight = -1;
            }
            break;
        case P_TextAlign: d.textAlign = s.textAlign; break;
        case P_WhiteSpace: case P_TextWrap: d.whiteSpace = s.whiteSpace; break;
        case P_TextTransform: d.textTransform = s.textTransform; break;
        case P_VerticalAlign: d.verticalAlign = s.verticalAlign; break;
        case P_TextDecoration: d.underline = s.underline; d.lineThrough = s.lineThrough; d.overline = s.overline; c.decoSet = true; break;
        case P_LetterSpacing: d.letterSpacing = s.letterSpacing; break;
        case P_WordSpacing: d.wordSpacing = s.wordSpacing; break;
        case P_TextIndent: d.textIndent = s.textIndent; break;
        case P_TextOverflow: d.textOverflowEllipsis = s.textOverflowEllipsis; break;
        case P_ListStyle: d.listStyle = s.listStyle; d.listInside = s.listInside; break;
        case P_ListStyleType: d.listStyle = s.listStyle; break;
        case P_ListStylePosition: d.listInside = s.listInside; break;
        case P_FlexDirection: case P_BoxOrient: d.flexDirection = s.flexDirection; break;
        case P_FlexWrap: d.flexWrap = s.flexWrap; break;
        case P_FlexFlow: d.flexDirection = s.flexDirection; d.flexWrap = s.flexWrap; break;
        case P_JustifyContent: case P_BoxPack: case P_PlaceContent: d.justifyContent = s.justifyContent; break;
        case P_AlignItems: case P_BoxAlign: case P_PlaceItems: d.alignItems = s.alignItems; break;
        case P_AlignSelf: d.alignSelf = s.alignSelf; d.alignSelfAuto = s.alignSelfAuto; break;
        case P_Flex: d.flexGrow = s.flexGrow; d.flexShrink = s.flexShrink; d.flexBasis = s.flexBasis; break;
        case P_FlexGrow: d.flexGrow = s.flexGrow; break;
        case P_FlexShrink: d.flexShrink = s.flexShrink; break;
        case P_FlexBasis: d.flexBasis = s.flexBasis; break;
        case P_Order: d.order = s.order; break;
        case P_Gap: d.rowGap = s.rowGap; d.columnGap = s.columnGap; break;
        case P_RowGap: d.rowGap = s.rowGap; break;
        case P_ColumnGap: d.columnGap = s.columnGap; break;
        case P_GridTemplateColumns: d.gridColumns = s.gridColumns; d.gridCols = s.gridCols; break;
        case P_GridTemplateRows: d.gridRows = s.gridRows; break;
        case P_GridTemplateAreas: d.gridAreas = s.gridAreas; break;
        case P_GridTemplate: case P_Grid:
            d.gridColumns = s.gridColumns; d.gridCols = s.gridCols; d.gridRows = s.gridRows; d.gridAreas = s.gridAreas;
            break;
        case P_GridArea:
            d.gridRowStart = s.gridRowStart; d.gridColStart = s.gridColStart; d.gridRowEnd = s.gridRowEnd; d.gridColEnd = s.gridColEnd;
            break;
        case P_GridColumn: d.gridColStart = s.gridColStart; d.gridColEnd = s.gridColEnd; break;
        case P_GridRow: d.gridRowStart = s.gridRowStart; d.gridRowEnd = s.gridRowEnd; break;
        case P_GridColumnStart: d.gridColStart = s.gridColStart; break;
        case P_GridColumnEnd: d.gridColEnd = s.gridColEnd; break;
        case P_GridRowStart: d.gridRowStart = s.gridRowStart; break;
        case P_GridRowEnd: d.gridRowEnd = s.gridRowEnd; break;
        case P_GridAutoColumns: d.gridAutoCols = s.gridAutoCols; break;
        case P_GridAutoRows: d.gridAutoRows = s.gridAutoRows; break;
        case P_GridAutoFlow: d.gridFlowColumn = s.gridFlowColumn; break;
        case P_Animation: case P_AnimationName: d.animationNames = s.animationNames; break;
        case P_Mask: d.hasMask = s.hasMask; break;
        case P_JustifyItems: d.justifyItems = s.justifyItems; break;
        case P_JustifySelf: d.justifySelf = s.justifySelf; d.justifySelfAuto = s.justifySelfAuto; break;
        case P_PlaceSelf:
            d.justifySelf = s.justifySelf; d.justifySelfAuto = s.justifySelfAuto;
            d.alignSelf = s.alignSelf; d.alignSelfAuto = s.alignSelfAuto;
            break;
        case P_ObjectFit: d.objectFit = s.objectFit; break;
        default: break;
    }
}

// ------------------------------------------------------------ content
bool parseContent(sv v, const Node* e, std::string& out) {
    v = trimv(v);
    if (KW("none") || KW("normal")) return false;
    std::vector<sv> t;
    splitTop(v, t);
    out.clear();
    for (auto x : t) {
        if (x == "/") break;   // tekst alternatywny po '/'
        if (!x.empty() && (x[0] == '"' || x[0] == '\'')) { std::string s; readString(x, 0, s); out += s; }
        else if (istarts(x, "attr(")) {
            size_t cl = findClose(x, 4);
            sv in = trimv(x.substr(5, cl > 5 ? cl - 5 : 0));
            std::vector<sv> a;
            splitTop(in, a, ',');
            if (!a.empty()) {
                std::string name = lowerStr(trimv(a[0]));
                size_t sp = name.find(' ');
                if (sp != std::string::npos) name.resize(sp);
                const std::string* val = e ? e->attr(name) : nullptr;
                if (val) out += *val;
                else if (a.size() > 1) { sv fb = trimv(a[1]); if (!fb.empty() && (fb[0] == '"' || fb[0] == '\'')) { std::string s; readString(fb, 0, s); out += s; } }
            }
        } else if (ieq(x, "open-quote")) out += "\xE2\x80\x9C";
        else if (ieq(x, "close-quote")) out += "\xE2\x80\x9D";
        else if (ieq(x, "no-open-quote") || ieq(x, "no-close-quote")) {}
        else if (istarts(x, "counter(") || istarts(x, "counters(") || istarts(x, "url(") ||
                 istarts(x, "linear-gradient(") || istarts(x, "image-set(") || istarts(x, "-webkit-image-set(")) {}
        else return false;   // nieprawidłowe
    }
    return true;
}

}  // namespace css
}  // namespace gm
