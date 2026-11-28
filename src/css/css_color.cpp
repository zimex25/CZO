// CZO Engine — CSS: kolory (hex, rgb, hsl, hwb, oklab/oklch, lab/lch, nazwy, kolory systemowe).
#include <algorithm>
#include <cmath>
#include <cstring>
#include "css_internal.h"

namespace gm {
namespace css {

namespace {

struct NamedColor { const char* name; uint32_t rgb; };

// 148 nazw kolorów CSS (posortowane alfabetycznie — wyszukiwanie binarne).
const NamedColor kNamed[] = {
    {"aliceblue", 0xF0F8FF}, {"antiquewhite", 0xFAEBD7}, {"aqua", 0x00FFFF}, {"aquamarine", 0x7FFFD4},
    {"azure", 0xF0FFFF}, {"beige", 0xF5F5DC}, {"bisque", 0xFFE4C4}, {"black", 0x000000},
    {"blanchedalmond", 0xFFEBCD}, {"blue", 0x0000FF}, {"blueviolet", 0x8A2BE2}, {"brown", 0xA52A2A},
    {"burlywood", 0xDEB887}, {"cadetblue", 0x5F9EA0}, {"chartreuse", 0x7FFF00}, {"chocolate", 0xD2691E},
    {"coral", 0xFF7F50}, {"cornflowerblue", 0x6495ED}, {"cornsilk", 0xFFF8DC}, {"crimson", 0xDC143C},
    {"cyan", 0x00FFFF}, {"darkblue", 0x00008B}, {"darkcyan", 0x008B8B}, {"darkgoldenrod", 0xB8860B},
    {"darkgray", 0xA9A9A9}, {"darkgreen", 0x006400}, {"darkgrey", 0xA9A9A9}, {"darkkhaki", 0xBDB76B},
    {"darkmagenta", 0x8B008B}, {"darkolivegreen", 0x556B2F}, {"darkorange", 0xFF8C00}, {"darkorchid", 0x9932CC},
    {"darkred", 0x8B0000}, {"darksalmon", 0xE9967A}, {"darkseagreen", 0x8FBC8F}, {"darkslateblue", 0x483D8B},
    {"darkslategray", 0x2F4F4F}, {"darkslategrey", 0x2F4F4F}, {"darkturquoise", 0x00CED1}, {"darkviolet", 0x9400D3},
    {"deeppink", 0xFF1493}, {"deepskyblue", 0x00BFFF}, {"dimgray", 0x696969}, {"dimgrey", 0x696969},
    {"dodgerblue", 0x1E90FF}, {"firebrick", 0xB22222}, {"floralwhite", 0xFFFAF0}, {"forestgreen", 0x228B22},
    {"fuchsia", 0xFF00FF}, {"gainsboro", 0xDCDCDC}, {"ghostwhite", 0xF8F8FF}, {"gold", 0xFFD700},
    {"goldenrod", 0xDAA520}, {"gray", 0x808080}, {"green", 0x008000}, {"greenyellow", 0xADFF2F},
    {"grey", 0x808080}, {"honeydew", 0xF0FFF0}, {"hotpink", 0xFF69B4}, {"indianred", 0xCD5C5C},
    {"indigo", 0x4B0082}, {"ivory", 0xFFFFF0}, {"khaki", 0xF0E68C}, {"lavender", 0xE6E6FA},
    {"lavenderblush", 0xFFF0F5}, {"lawngreen", 0x7CFC00}, {"lemonchiffon", 0xFFFACD}, {"lightblue", 0xADD8E6},
    {"lightcoral", 0xF08080}, {"lightcyan", 0xE0FFFF}, {"lightgoldenrodyellow", 0xFAFAD2}, {"lightgray", 0xD3D3D3},
    {"lightgreen", 0x90EE90}, {"lightgrey", 0xD3D3D3}, {"lightpink", 0xFFB6C1}, {"lightsalmon", 0xFFA07A},
    {"lightseagreen", 0x20B2AA}, {"lightskyblue", 0x87CEFA}, {"lightslategray", 0x778899}, {"lightslategrey", 0x778899},
    {"lightsteelblue", 0xB0C4DE}, {"lightyellow", 0xFFFFE0}, {"lime", 0x00FF00}, {"limegreen", 0x32CD32},
    {"linen", 0xFAF0E6}, {"magenta", 0xFF00FF}, {"maroon", 0x800000}, {"mediumaquamarine", 0x66CDAA},
    {"mediumblue", 0x0000CD}, {"mediumorchid", 0xBA55D3}, {"mediumpurple", 0x9370DB}, {"mediumseagreen", 0x3CB371},
    {"mediumslateblue", 0x7B68EE}, {"mediumspringgreen", 0x00FA9A}, {"mediumturquoise", 0x48D1CC},
    {"mediumvioletred", 0xC71585}, {"midnightblue", 0x191970}, {"mintcream", 0xF5FFFA}, {"mistyrose", 0xFFE4E1},
    {"moccasin", 0xFFE4B5}, {"navajowhite", 0xFFDEAD}, {"navy", 0x000080}, {"oldlace", 0xFDF5E6},
    {"olive", 0x808000}, {"olivedrab", 0x6B8E23}, {"orange", 0xFFA500}, {"orangered", 0xFF4500},
    {"orchid", 0xDA70D6}, {"palegoldenrod", 0xEEE8AA}, {"palegreen", 0x98FB98}, {"paleturquoise", 0xAFEEEE},
    {"palevioletred", 0xDB7093}, {"papayawhip", 0xFFEFD5}, {"peachpuff", 0xFFDAB9}, {"peru", 0xCD853F},
    {"pink", 0xFFC0CB}, {"plum", 0xDDA0DD}, {"powderblue", 0xB0E0E6}, {"purple", 0x800080},
    {"rebeccapurple", 0x663399}, {"red", 0xFF0000}, {"rosybrown", 0xBC8F8F}, {"royalblue", 0x4169E1},
    {"saddlebrown", 0x8B4513}, {"salmon", 0xFA8072}, {"sandybrown", 0xF4A460}, {"seagreen", 0x2E8B57},
    {"seashell", 0xFFF5EE}, {"sienna", 0xA0522D}, {"silver", 0xC0C0C0}, {"skyblue", 0x87CEEB},
    {"slateblue", 0x6A5ACD}, {"slategray", 0x708090}, {"slategrey", 0x708090}, {"snow", 0xFFFAFA},
    {"springgreen", 0x00FF7F}, {"steelblue", 0x4682B4}, {"tan", 0xD2B48C}, {"teal", 0x008080},
    {"thistle", 0xD8BFD8}, {"tomato", 0xFF6347}, {"turquoise", 0x40E0D0}, {"violet", 0xEE82EE},
    {"wheat", 0xF5DEB3}, {"white", 0xFFFFFF}, {"whitesmoke", 0xF5F5F5}, {"yellow", 0xFFFF00},
    {"yellowgreen", 0x9ACD32},
};

struct SysColor { const char* name; uint32_t light, dark; };
const SysColor kSystem[] = {
    {"accentcolor", 0x0078D4, 0x4CC2FF}, {"accentcolortext", 0xFFFFFF, 0x000000},
    {"activeborder", 0xB4B4B4, 0x5A5A5A}, {"activecaption", 0x99B4D1, 0x2B2B2B},
    {"activetext", 0xFF0000, 0xFF6666}, {"buttonborder", 0x767676, 0x8A8A8A}, {"buttonface", 0xEFEFEF, 0x3B3B3B},
    {"buttonhighlight", 0xFFFFFF, 0x555555}, {"buttonshadow", 0xA0A0A0, 0x222222},
    {"buttontext", 0x000000, 0xFFFFFF}, {"canvas", 0xFFFFFF, 0x121212}, {"canvastext", 0x000000, 0xE8E8E8},
    {"field", 0xFFFFFF, 0x3B3B3B}, {"fieldtext", 0x000000, 0xFFFFFF}, {"graytext", 0x6D6D6D, 0x9A9A9A},
    {"highlight", 0x0078D7, 0x264F78}, {"highlighttext", 0xFFFFFF, 0xFFFFFF}, {"infobackground", 0xFFFFE1, 0x2B2B2B},
    {"infotext", 0x000000, 0xFFFFFF}, {"linktext", 0x0645AD, 0x8AB4F8}, {"mark", 0xFFFF00, 0xFFFF00},
    {"marktext", 0x000000, 0x000000}, {"menu", 0xF0F0F0, 0x2B2B2B}, {"menutext", 0x000000, 0xFFFFFF},
    {"selecteditem", 0x0078D7, 0x264F78}, {"selecteditemtext", 0xFFFFFF, 0xFFFFFF},
    {"threeddarkshadow", 0x696969, 0x111111}, {"threedface", 0xF0F0F0, 0x3B3B3B},
    {"visitedtext", 0x551A8B, 0xC58AF9}, {"window", 0xFFFFFF, 0x121212}, {"windowframe", 0x646464, 0x646464},
    {"windowtext", 0x000000, 0xE8E8E8},
};

Color fromRgb(uint32_t v) { return Color{uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v), 255}; }

uint8_t clamp8(float v) {
    if (!(v > 0)) return 0;
    if (v >= 255) return 255;
    return uint8_t(v + 0.5f);
}

// Rozbija argumenty funkcji koloru: przecinki, spacje i '/' — zwraca wartości i flagę '/'.
bool splitArgs(sv in, std::vector<sv>& vals, int& slashAt) {
    slashAt = -1;
    size_t i = 0;
    while (i < in.size()) {
        char c = in[i];
        if (isWs(c) || c == ',') { i++; continue; }
        if (c == '/') { slashAt = (int)vals.size(); i++; continue; }
        size_t j = i;
        if (isAlpha(c) || c == '-' || c == '+' || c == '.' || isDigit(c) || c == '%') {
            // ident/liczba z jednostką lub funkcja
            while (j < in.size() && !isWs(in[j]) && in[j] != ',' && in[j] != '/') {
                if (in[j] == '(') { j = findClose(in, j) + 1; continue; }
                j++;
            }
        } else return false;
        vals.push_back(in.substr(i, j - i));
        i = j;
    }
    return true;
}

// Liczba lub procent (pct → scale*v/100). "none" → 0.
bool numOrPct(sv t, float scale, float& out, bool* wasPct = nullptr) {
    t = trimv(t);
    if (ieq(t, "none")) { out = 0; return true; }
    if (istarts(t, "calc(")) {
        // proste calc w kolorach: oblicz liczby
        Length l;
        LenCtx c;
        if (!parseLengthV(t, c, l, true)) return false;
        out = l.unit == Length::Percent ? l.value * scale / 100.f : l.value;
        return true;
    }
    float v;
    size_t n = parseNumber(t, v);
    if (n == 0) return false;
    sv u = t.substr(n);
    if (u == "%") { out = v * scale / 100.f; if (wasPct) *wasPct = true; return true; }
    if (u.empty()) { out = v; if (wasPct) *wasPct = false; return true; }
    return false;
}

bool parseHue(sv t, float& deg) {
    t = trimv(t);
    if (ieq(t, "none")) { deg = 0; return true; }
    float v;
    size_t n = parseNumber(t, v);
    if (n == 0) return false;
    sv u = t.substr(n);
    if (u.empty() || ieq(u, "deg")) deg = v;
    else if (ieq(u, "rad")) deg = v * 57.2957795f;
    else if (ieq(u, "grad")) deg = v * 0.9f;
    else if (ieq(u, "turn")) deg = v * 360.f;
    else return false;
    deg = std::fmod(deg, 360.f);
    if (deg < 0) deg += 360.f;
    return true;
}

bool parseAlpha(const std::vector<sv>& vals, size_t idx, uint8_t& a) {
    if (idx >= vals.size()) { a = 255; return true; }
    float v;
    if (!numOrPct(vals[idx], 1.f, v)) return false;
    a = clamp8(v * 255.f);
    return true;
}

void hslToRgb(float h, float s, float l, float& r, float& g, float& b) {
    s = std::max(0.f, std::min(1.f, s));
    l = std::max(0.f, std::min(1.f, l));
    auto f = [&](float n) {
        float k = std::fmod(n + h / 30.f, 12.f);
        float a = s * std::min(l, 1 - l);
        return l - a * std::max(-1.f, std::min(std::min(k - 3, 9 - k), 1.f));
    };
    r = f(0); g = f(8); b = f(4);
}

float linToSrgb(float x) {
    float s = x < 0 ? -1.f : 1.f;
    x = std::fabs(x);
    float v = x <= 0.0031308f ? 12.92f * x : 1.055f * std::pow(x, 1.f / 2.4f) - 0.055f;
    return s * v;
}

void oklabToRgb(float L, float a, float b, float& R, float& G, float& B) {
    float l_ = L + 0.3963377774f * a + 0.2158037573f * b;
    float m_ = L - 0.1055613458f * a - 0.0638541728f * b;
    float s_ = L - 0.0894841775f * a - 1.2914855480f * b;
    float l = l_ * l_ * l_, m = m_ * m_ * m_, s = s_ * s_ * s_;
    R = linToSrgb(+4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s);
    G = linToSrgb(-1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s);
    B = linToSrgb(-0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s);
}

void labToRgb(float L, float a, float b, float& R, float& G, float& B) {
    // CIE Lab (D50) -> XYZ -> sRGB (z adaptacją Bradforda D50->D65)
    float fy = (L + 16.f) / 116.f, fx = fy + a / 500.f, fz = fy - b / 200.f;
    const float e = 216.f / 24389.f, k = 24389.f / 27.f;
    float xr = fx * fx * fx > e ? fx * fx * fx : (116.f * fx - 16.f) / k;
    float yr = L > k * e ? fy * fy * fy : L / k;
    float zr = fz * fz * fz > e ? fz * fz * fz : (116.f * fz - 16.f) / k;
    float X = xr * 0.3457f / 0.3585f, Y = yr, Z = zr * (1.f - 0.3457f - 0.3585f) / 0.3585f;
    // Bradford D50 -> D65
    float X2 = 0.9554734527f * X - 0.0230985368f * Y + 0.0632593086f * Z;
    float Y2 = -0.0283697093f * X + 1.0099954580f * Y + 0.0210413990f * Z;
    float Z2 = 0.0123140016f * X - 0.0205076964f * Y + 1.3303659366f * Z;
    R = linToSrgb(3.2409699419f * X2 - 1.5373831776f * Y2 - 0.4986107603f * Z2);
    G = linToSrgb(-0.9692436363f * X2 + 1.8759675015f * Y2 + 0.0415550574f * Z2);
    B = linToSrgb(0.0556300797f * X2 - 0.2039769589f * Y2 + 1.0569715142f * Z2);
}

bool parseHex(sv h, Color& out) {
    for (char c : h) if (!isHex(c)) return false;
    auto hv = [](char c) -> int { return isDigit(c) ? c - '0' : lowerc(c) - 'a' + 10; };
    if (h.size() == 3 || h.size() == 4) {
        out.r = uint8_t(hv(h[0]) * 17); out.g = uint8_t(hv(h[1]) * 17); out.b = uint8_t(hv(h[2]) * 17);
        out.a = h.size() == 4 ? uint8_t(hv(h[3]) * 17) : 255;
        return true;
    }
    if (h.size() == 6 || h.size() == 8) {
        out.r = uint8_t(hv(h[0]) * 16 + hv(h[1]));
        out.g = uint8_t(hv(h[2]) * 16 + hv(h[3]));
        out.b = uint8_t(hv(h[4]) * 16 + hv(h[5]));
        out.a = h.size() == 8 ? uint8_t(hv(h[6]) * 16 + hv(h[7])) : 255;
        return true;
    }
    return false;
}

}  // namespace

bool parseColorV(sv v, Color& out, const Color& current, bool dark) {
    v = trimv(v);
    if (v.empty()) return false;
    if (v[0] == '#') return parseHex(v.substr(1), out);
    size_t paren = v.find('(');
    if (paren == sv::npos) {
        if (v.size() > 32) return false;
        char buf[40];
        size_t n = v.size();
        for (size_t i = 0; i < n; i++) buf[i] = lowerc(v[i]);
        buf[n] = 0;
        if (!strcmp(buf, "transparent")) { out = Color{0, 0, 0, 0}; return true; }
        if (!strcmp(buf, "currentcolor")) { out = current; return true; }
        size_t lo = 0, hi = sizeof(kNamed) / sizeof(kNamed[0]);
        while (lo < hi) {
            size_t mid = (lo + hi) / 2;
            int c = strcmp(buf, kNamed[mid].name);
            if (c == 0) { out = fromRgb(kNamed[mid].rgb); return true; }
            if (c < 0) hi = mid; else lo = mid + 1;
        }
        for (auto& s : kSystem)
            if (!strcmp(buf, s.name)) { out = fromRgb(dark ? s.dark : s.light); return true; }
        return false;
    }
    if (v.back() != ')') return false;
    std::string fn = lowerStr(trimv(v.substr(0, paren)));
    sv inner = v.substr(paren + 1, v.size() - paren - 2);
    if (fn == "light-dark") {
        size_t comma = sv::npos;
        size_t i = 0;
        while (i < inner.size()) {
            if (inner[i] == '(') { i = findClose(inner, i) + 1; continue; }
            if (inner[i] == ',') { comma = i; break; }
            i++;
        }
        if (comma == sv::npos) return false;
        return parseColorV(dark ? inner.substr(comma + 1) : inner.substr(0, comma), out, current, dark);
    }
    if (fn == "color-mix") {
        // color-mix(in srgb, A p%, B q%) — mieszanie liniowe w sRGB (przybliżenie)
        std::vector<sv> parts;
        size_t i = 0, st = 0;
        while (i <= inner.size()) {
            if (i < inner.size() && inner[i] == '(') { i = findClose(inner, i) + 1; continue; }
            if (i == inner.size() || inner[i] == ',') { parts.push_back(trimv(inner.substr(st, i - st))); st = i + 1; }
            i++;
        }
        if (parts.size() != 3) return false;
        Color c[2];
        float p[2] = {-1, -1};
        for (int k = 0; k < 2; k++) {
            sv t = parts[k + 1];
            // ostatni token może być procentem
            size_t sp = t.size();
            while (sp > 0 && !isWs(t[sp - 1])) sp--;
            sv last = t.substr(sp);
            float pv;
            if (sp > 0 && !last.empty() && last.back() == '%' && parseNumber(last, pv) == last.size() - 1) {
                p[k] = pv / 100.f;
                t = trimv(t.substr(0, sp));
            } else if (!t.empty() && isDigit(t[0])) {
                size_t e = 0;
                while (e < t.size() && !isWs(t[e])) e++;
                sv first = t.substr(0, e);
                if (!first.empty() && first.back() == '%' && parseNumber(first, pv) == first.size() - 1) {
                    p[k] = pv / 100.f;
                    t = trimv(t.substr(e));
                }
            }
            if (!parseColorV(t, c[k], current, dark)) return false;
        }
        if (p[0] < 0 && p[1] < 0) p[0] = p[1] = 0.5f;
        else if (p[0] < 0) p[0] = 1 - p[1];
        else if (p[1] < 0) p[1] = 1 - p[0];
        float sum = p[0] + p[1];
        if (sum <= 0) return false;
        float w0 = p[0] / sum, w1 = p[1] / sum;
        float a0 = c[0].a / 255.f, a1 = c[1].a / 255.f;
        float a = a0 * w0 + a1 * w1;
        auto mix = [&](uint8_t x, uint8_t y) {
            if (a <= 0) return uint8_t(0);
            return clamp8((x * a0 * w0 + y * a1 * w1) / a);
        };
        out = Color{mix(c[0].r, c[1].r), mix(c[0].g, c[1].g), mix(c[0].b, c[1].b),
                    clamp8(a * std::min(1.f, sum) * 255.f)};
        return true;
    }
    std::vector<sv> vals;
    int slash;
    if (!splitArgs(inner, vals, slash)) return false;
    if (fn == "rgb" || fn == "rgba") {
        if (vals.size() < 3 || vals.size() > 4) return false;
        float c[3];
        for (int k = 0; k < 3; k++) if (!numOrPct(vals[k], 255.f, c[k])) return false;
        uint8_t a;
        if (!parseAlpha(vals, 3, a)) return false;
        out = Color{clamp8(c[0]), clamp8(c[1]), clamp8(c[2]), a};
        return true;
    }
    if (fn == "hsl" || fn == "hsla") {
        if (vals.size() < 3 || vals.size() > 4) return false;
        float h, s, l;
        if (!parseHue(vals[0], h)) return false;
        if (!numOrPct(vals[1], 1.f, s) || !numOrPct(vals[2], 1.f, l)) return false;
        // bez % (składnia nowoczesna) — liczby 0..100
        if (vals[1].back() != '%') s /= 100.f;
        if (vals[2].back() != '%') l /= 100.f;
        uint8_t a;
        if (!parseAlpha(vals, 3, a)) return false;
        float r, g, b;
        hslToRgb(h, s, l, r, g, b);
        out = Color{clamp8(r * 255), clamp8(g * 255), clamp8(b * 255), a};
        return true;
    }
    if (fn == "hwb") {
        if (vals.size() < 3) return false;
        float h, w, bl;
        if (!parseHue(vals[0], h) || !numOrPct(vals[1], 1.f, w) || !numOrPct(vals[2], 1.f, bl)) return false;
        if (w + bl >= 1) { float g = w / (w + bl); out = Color{clamp8(g * 255), clamp8(g * 255), clamp8(g * 255), 255}; }
        else {
            float r, g, b;
            hslToRgb(h, 1, 0.5f, r, g, b);
            auto t = [&](float x) { return clamp8((x * (1 - w - bl) + w) * 255); };
            out = Color{t(r), t(g), t(b), 255};
        }
        uint8_t a;
        if (!parseAlpha(vals, 3, a)) return false;
        out.a = a;
        return true;
    }
    if (fn == "oklab" || fn == "oklch" || fn == "lab" || fn == "lch") {
        if (vals.size() < 3) return false;
        bool ok = fn[0] == 'o';
        float L, a, b;
        if (!numOrPct(vals[0], ok ? 1.f : 100.f, L)) return false;
        if (ok && vals[0].back() != '%' && L > 1.5f) L /= 100.f;   // tolerancja
        bool polar = fn.back() == 'h';
        if (polar) {
            float C, H;
            if (!numOrPct(vals[1], ok ? 0.4f : 150.f, C) || !parseHue(vals[2], H)) return false;
            a = C * std::cos(H * 0.0174532925f);
            b = C * std::sin(H * 0.0174532925f);
        } else {
            if (!numOrPct(vals[1], ok ? 0.4f : 125.f, a) || !numOrPct(vals[2], ok ? 0.4f : 125.f, b)) return false;
        }
        float R, G, B;
        if (ok) oklabToRgb(L, a, b, R, G, B);
        else labToRgb(L, a, b, R, G, B);
        uint8_t al;
        if (!parseAlpha(vals, 3, al)) return false;
        out = Color{clamp8(R * 255), clamp8(G * 255), clamp8(B * 255), al};
        return true;
    }
    if (fn == "color") {
        // color(srgb r g b / a) i display-p3 (przybliżone jako sRGB)
        if (vals.size() < 4) return false;
        float c[3];
        for (int k = 0; k < 3; k++) if (!numOrPct(vals[k + 1], 1.f, c[k])) return false;
        uint8_t a;
        if (!parseAlpha(vals, 4, a)) return false;
        out = Color{clamp8(c[0] * 255), clamp8(c[1] * 255), clamp8(c[2] * 255), a};
        return true;
    }
    return false;
}

}  // namespace css

bool StyleEngine::parseColor(const std::string& s, Color& out) {
    return css::parseColorV(s, out, Color{0, 0, 0, 255}, false);
}

}  // namespace gm
