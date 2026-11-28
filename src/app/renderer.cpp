// CZO — rysowanie Direct2D.
#include "app/win.h"
#include "app/renderer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "app/images.h"
#include "app/text_measurer.h"

namespace app {

namespace {
inline D2D1_COLOR_F toColor(Rgb c, float a = 1.f) { return D2D1::ColorF(c.r / 255.f, c.g / 255.f, c.b / 255.f, a); }
inline D2D1_COLOR_F toColor(const gm::Color& c, float alpha = 1.f) {
    return D2D1::ColorF(c.r / 255.f, c.g / 255.f, c.b / 255.f, (c.a / 255.f) * alpha);
}
inline D2D1_RECT_F toRect(const gm::Rect& r) { return D2D1::RectF(r.x, r.y, r.x + r.w, r.y + r.h); }
}  // namespace

Renderer::~Renderer() { discard(); }

bool Renderer::init(HWND hwnd) {
    hwnd_ = hwnd;
    D2D1_FACTORY_OPTIONS fo{};
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), &fo,
                                 reinterpret_cast<void**>(factory_.put()))))
        return false;
    float dashes[] = {3.f, 2.f};
    factory_->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT,
                                                            D2D1_LINE_JOIN_MITER, 10.f, D2D1_DASH_STYLE_CUSTOM, 0.f),
                                dashes, 2, dash_.put());
    float dots[] = {1.f, 1.f};
    factory_->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT,
                                                            D2D1_LINE_JOIN_MITER, 10.f, D2D1_DASH_STYLE_CUSTOM, 0.f),
                                dots, 2, dot_.put());
    // Czcionka ikon: Segoe Fluent Icons (Win11) albo Segoe MDL2 Assets (Win10).
    iconFamily_ = L"Segoe MDL2 Assets";
    IDWriteFactory* dw = DWriteMeasurer::instance().factory();
    if (dw) {
        Com<IDWriteFontCollection> fc;
        if (SUCCEEDED(dw->GetSystemFontCollection(fc.put(), FALSE))) {
            UINT32 idx;
            BOOL exists = FALSE;
            if (SUCCEEDED(fc->FindFamilyName(L"Segoe Fluent Icons", &idx, &exists)) && exists) iconFamily_ = L"Segoe Fluent Icons";
        }
    }
    OSVERSIONINFOW vi{sizeof vi};
    colorFonts_ = true;   // Windows 8.1+ (wymagany przez aplikację)
    return true;
}

bool Renderer::createTarget() {
    if (rt_) return true;
    if (!factory_) return false;
    RECT rc;
    GetClientRect(hwnd_, &rc);
    D2D1_SIZE_U sz = D2D1::SizeU(std::max<LONG>(1, rc.right - rc.left), std::max<LONG>(1, rc.bottom - rc.top));
    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.f, 96.f);
    if (!shotConfig().png.empty()) {
        // tryb diagnostyczny: programowe renderowanie do bitmapy (okno jest poza ekranem)
        Com<IWICImagingFactory> wic;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put()))))
            return false;
        if (FAILED(wic->CreateBitmap(sz.width, sz.height, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, shotBmp_.put())))
            return false;
        D2D1_RENDER_TARGET_PROPERTIES sp = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.f, 96.f);
        if (FAILED(factory_->CreateWicBitmapRenderTarget(shotBmp_.get(), sp, rt_.put()))) return false;
    } else {
        D2D1_HWND_RENDER_TARGET_PROPERTIES hp = D2D1::HwndRenderTargetProperties(hwnd_, sz, D2D1_PRESENT_OPTIONS_NONE);
        if (FAILED(factory_->CreateHwndRenderTarget(props, hp, hwndRt_.put()))) return false;
        hwndRt_->QueryInterface(IID_PPV_ARGS(rt_.put()));
    }
    rt_->SetDpi(96.f, 96.f);   // rysujemy w pikselach fizycznych, skalę liczymy sami
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1), brush_.put());
    gen_++;
    return true;
}

void Renderer::discard() {
    brush_.reset();
    rt_.reset();
    hwndRt_.reset();
    shotBmp_.reset();
    ImageCache::instance().dropAllBitmaps();
}

bool Renderer::begin() {
    if (!createTarget()) return false;
    rt_->BeginDraw();
    rt_->SetTransform(D2D1::Matrix3x2F::Identity());
    return true;
}

void Renderer::end() {
    if (!rt_) return;
    HRESULT hr = rt_->EndDraw();
    if (hr == (HRESULT)D2DERR_RECREATE_TARGET) {
        discard();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void Renderer::resize(UINT w, UINT h) {
    if (hwndRt_) { if (FAILED(hwndRt_->Resize(D2D1::SizeU(std::max<UINT>(1, w), std::max<UINT>(1, h))))) discard(); }
    else if (shotBmp_) discard();   // bitmapa ma stały rozmiar — utworzymy nową
}

bool Renderer::savePng(const std::wstring& path) {
    if (!shotBmp_) return false;
    Com<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put())))) return false;
    Com<IWICStream> st;
    Com<IWICBitmapEncoder> enc;
    Com<IWICBitmapFrameEncode> fr;
    if (FAILED(wic->CreateStream(st.put())) || FAILED(st->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) ||
        FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, enc.put())) ||
        FAILED(enc->Initialize(st.get(), WICBitmapEncoderNoCache)) || FAILED(enc->CreateNewFrame(fr.put(), nullptr)) ||
        FAILED(fr->Initialize(nullptr)))
        return false;
    if (FAILED(fr->WriteSource(shotBmp_.get(), nullptr))) return false;
    return SUCCEEDED(fr->Commit()) && SUCCEEDED(enc->Commit());
}

ID2D1SolidColorBrush* Renderer::brush(const D2D1_COLOR_F& c) {
    brush_->SetColor(c);
    brush_->SetOpacity(1.f);
    return brush_.get();
}

void Renderer::clear(Rgb c) { rt_->Clear(toColor(c)); }

void Renderer::fillColor(const D2D1_RECT_F& r, const D2D1_COLOR_F& c, float radius) {
    if (c.a <= 0.f) return;
    if (radius > 0.f) rt_->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), brush(c));
    else rt_->FillRectangle(r, brush(c));
}

void Renderer::fill(const D2D1_RECT_F& r, Rgb c, float radius, float alpha) { fillColor(r, toColor(c, alpha), radius); }

void Renderer::stroke(const D2D1_RECT_F& r, Rgb c, float width, float radius, float alpha) {
    D2D1_RECT_F in = D2D1::RectF(r.left + width / 2, r.top + width / 2, r.right - width / 2, r.bottom - width / 2);
    if (radius > 0) rt_->DrawRoundedRectangle(D2D1::RoundedRect(in, radius, radius), brush(toColor(c, alpha)), width);
    else rt_->DrawRectangle(in, brush(toColor(c, alpha)), width);
}

void Renderer::line(float x1, float y1, float x2, float y2, Rgb c, float width, float alpha) {
    rt_->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), brush(toColor(c, alpha)), width);
}

void Renderer::ellipse(float cx, float cy, float rx, float ry, Rgb c, bool filled, float width, float alpha) {
    D2D1_ELLIPSE e = D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry);
    if (filled) rt_->FillEllipse(e, brush(toColor(c, alpha)));
    else rt_->DrawEllipse(e, brush(toColor(c, alpha)), width);
}

void Renderer::arc(float cx, float cy, float r, float startDeg, float sweepDeg, Rgb c, float width) {
    Com<ID2D1PathGeometry> g;
    if (FAILED(factory_->CreatePathGeometry(g.put()))) return;
    Com<ID2D1GeometrySink> sink;
    if (FAILED(g->Open(sink.put()))) return;
    const float k = 3.14159265f / 180.f;
    float a0 = startDeg * k, a1 = (startDeg + sweepDeg) * k;
    sink->BeginFigure(D2D1::Point2F(cx + r * cosf(a0), cy + r * sinf(a0)), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(cx + r * cosf(a1), cy + r * sinf(a1)), D2D1::SizeF(r, r), 0.f,
                                  D2D1_SWEEP_DIRECTION_CLOCKWISE, sweepDeg > 180 ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    rt_->DrawGeometry(g.get(), brush(toColor(c)), width);
}

IDWriteTextFormat* Renderer::uiFormat(float px, int weight, int align) {
    uint64_t key = ((uint64_t)(px * 10) << 20) | ((uint64_t)weight << 4) | (uint64_t)align;
    auto it = uiFormats_.find(key);
    if (it != uiFormats_.end()) return it->second.get();
    IDWriteFactory* dw = DWriteMeasurer::instance().factory();
    if (!dw) return nullptr;
    Com<IDWriteTextFormat> f;
    if (FAILED(dw->CreateTextFormat(L"Segoe UI", nullptr, (DWRITE_FONT_WEIGHT)weight, DWRITE_FONT_STYLE_NORMAL,
                                    DWRITE_FONT_STRETCH_NORMAL, px, L"pl-pl", f.put())))
        return nullptr;
    f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    f->SetTextAlignment(align == 1 ? DWRITE_TEXT_ALIGNMENT_CENTER
                                   : align == 2 ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
    DWRITE_TRIMMING tr{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    Com<IDWriteInlineObject> ell;
    if (SUCCEEDED(dw->CreateEllipsisTrimmingSign(f.get(), ell.put()))) f->SetTrimming(&tr, ell.get());
    if (uiFormats_.size() > 64) uiFormats_.clear();
    uiFormats_[key] = f;
    return f.get();
}

IDWriteTextFormat* Renderer::iconFormat(float px) {
    uint64_t key = ((uint64_t)(px * 10) << 20) | 0xFFFF0;
    auto it = uiFormats_.find(key);
    if (it != uiFormats_.end()) return it->second.get();
    IDWriteFactory* dw = DWriteMeasurer::instance().factory();
    if (!dw) return nullptr;
    Com<IDWriteTextFormat> f;
    if (FAILED(dw->CreateTextFormat(iconFamily_.c_str(), nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                    DWRITE_FONT_STRETCH_NORMAL, px, L"pl-pl", f.put())))
        return nullptr;
    f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    f->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    uiFormats_[key] = f;
    return f.get();
}

void Renderer::text(const std::wstring& s, const D2D1_RECT_F& r, Rgb c, float px, int weight, int align, float alpha) {
    if (s.empty() || r.right <= r.left) return;
    IDWriteTextFormat* f = uiFormat(px, weight, align);
    if (!f) return;
    rt_->DrawText(s.c_str(), (UINT32)s.size(), f, r, brush(toColor(c, alpha)), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void Renderer::icon(wchar_t glyph, const D2D1_RECT_F& r, Rgb c, float px, float alpha) {
    IDWriteTextFormat* f = iconFormat(px);
    if (!f) return;
    rt_->DrawText(&glyph, 1, f, r, brush(toColor(c, alpha)), D2D1_DRAW_TEXT_OPTIONS_NONE);
}

void Renderer::bitmap(ID2D1Bitmap* bmp, const D2D1_RECT_F& dst, float alpha) {
    if (bmp) rt_->DrawBitmap(bmp, dst, alpha, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
}

void Renderer::pushClip(const D2D1_RECT_F& r) { rt_->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_ALIASED); }
void Renderer::popClip() { rt_->PopAxisAlignedClip(); }

float Renderer::textWidth(const std::wstring& s, float px, int weight) {
    gm::FontDesc f;
    f.family = "Segoe UI";
    f.size = px;
    f.weight = weight;
    return DWriteMeasurer::instance().widthW(f, s.data(), s.size());
}

// ================================================================ strona

IDWriteTextFormat* Renderer::pageFormat(const gm::FontDesc& f, float* ascent) {
    char b[48];
    snprintf(b, sizeof b, "|%d|%d|%d", (int)(f.size * 100), f.weight, f.italic ? 1 : 0);
    std::string key = f.family + b;
    auto it = pageFormats_.find(key);
    if (it != pageFormats_.end()) {
        *ascent = it->second.ascent;
        return it->second.fmt.get();
    }
    IDWriteFactory* dw = DWriteMeasurer::instance().factory();
    if (!dw) return nullptr;
    std::wstring fam = DWriteMeasurer::instance().resolveFamily(f.family);
    Com<IDWriteTextFormat> fmt;
    int w = std::max(100, std::min(950, f.weight));
    if (FAILED(dw->CreateTextFormat(fam.c_str(), nullptr, (DWRITE_FONT_WEIGHT)w,
                                    f.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                    std::max(0.5f, f.size), L"pl-pl", fmt.put())))
        return nullptr;
    fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    gm::FontMetrics m = DWriteMeasurer::instance().metrics(f);
    // Linia bazowa pierwszego wiersza dokładnie `ascent` pod górną krawędzią (zgodnie z układem silnika).
    fmt->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, m.ascent + m.descent + m.lineGap, m.ascent);
    if (pageFormats_.size() > 300) pageFormats_.clear();
    pageFormats_[key] = PageFmt{fmt, m.ascent};
    *ascent = m.ascent;
    return fmt.get();
}

void Renderer::drawPageText(const std::string& utf8, const gm::FontDesc& f, float x, float baseline, const D2D1_COLOR_F& c) {
    float asc = 0;
    IDWriteTextFormat* fmt = pageFormat(f, &asc);
    if (!fmt) return;
    std::wstring w = widen(utf8);
    if (w.empty()) return;
    D2D1_RECT_F r = D2D1::RectF(x, baseline - asc, x + 100000.f, baseline - asc + f.size * 3 + 10);
    rt_->DrawText(w.c_str(), (UINT32)w.size(), fmt, r, brush(c),
                  colorFonts_ ? D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT : D2D1_DRAW_TEXT_OPTIONS_NONE);
}

float Renderer::caretX(const gm::FontDesc& f, const std::string& text, size_t caretByte) {
    if (caretByte > text.size()) caretByte = text.size();
    return DWriteMeasurer::instance().width(f, text.substr(0, caretByte));
}

void Renderer::paintBorder(const gm::DLItem& it, float alpha) {
    const gm::BorderSide* s = it.sides;   // góra, prawo, dół, lewo
    const gm::Rect& r = it.rect;
    bool uniform = true;
    for (int i = 1; i < 4; ++i)
        if (s[i].width != s[0].width || s[i].style != s[0].style || !(s[i].color == s[0].color)) uniform = false;
    auto strokeFor = [&](gm::BorderStyle st) -> ID2D1StrokeStyle* {
        if (st == gm::BorderStyle::Dashed) return dash_.get();
        if (st == gm::BorderStyle::Dotted) return dot_.get();
        return nullptr;
    };
    if (uniform && s[0].width > 0 && s[0].style != gm::BorderStyle::None) {
        float w = s[0].width;
        D2D1_RECT_F in = D2D1::RectF(r.x + w / 2, r.y + w / 2, r.x + r.w - w / 2, r.y + r.h - w / 2);
        ID2D1Brush* b = brush(toColor(s[0].color, alpha));
        if (it.radius > 0) {
            float rad = std::max(0.f, it.radius - w / 2);
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(in, rad, rad), b, w, strokeFor(s[0].style));
        } else {
            rt_->DrawRectangle(in, b, w, strokeFor(s[0].style));
        }
        return;
    }
    // Każdy bok osobno.
    for (int i = 0; i < 4; ++i) {
        const gm::BorderSide& b = s[i];
        if (b.width <= 0 || b.style == gm::BorderStyle::None || b.color.a == 0) continue;
        float w = b.width;
        D2D1_POINT_2F p1, p2;
        switch (i) {
            case 0: p1 = D2D1::Point2F(r.x, r.y + w / 2); p2 = D2D1::Point2F(r.x + r.w, r.y + w / 2); break;
            case 1: p1 = D2D1::Point2F(r.x + r.w - w / 2, r.y); p2 = D2D1::Point2F(r.x + r.w - w / 2, r.y + r.h); break;
            case 2: p1 = D2D1::Point2F(r.x, r.y + r.h - w / 2); p2 = D2D1::Point2F(r.x + r.w, r.y + r.h - w / 2); break;
            default: p1 = D2D1::Point2F(r.x + w / 2, r.y); p2 = D2D1::Point2F(r.x + w / 2, r.y + r.h); break;
        }
        rt_->DrawLine(p1, p2, brush(toColor(b.color, alpha)), w, strokeFor(b.style));
    }
}

void Renderer::paintImage(const gm::DLItem& it) {
    int nw = 0, nh = 0;
    ID2D1Bitmap* bmp = ImageCache::instance().bitmap(it.url, rt_.get(), gen_, &nw, &nh);
    if (!bmp) return;
    D2D1_SIZE_F bs = bmp->GetSize();   // rozmiar bitmapy (może być przeskalowana)
    const gm::Rect& r = it.rect;
    if (r.w <= 0 || r.h <= 0 || bs.width <= 0 || bs.height <= 0) return;
    D2D1_RECT_F dst = toRect(r);
    D2D1_RECT_F src = D2D1::RectF(0, 0, bs.width, bs.height);
    float iw = (float)(nw > 0 ? nw : bs.width), ih = (float)(nh > 0 ? nh : bs.height);
    bool clip = false;
    switch (it.fit) {
        case gm::ObjectFit::Fill: break;
        case gm::ObjectFit::Contain:
        case gm::ObjectFit::ScaleDown: {
            float s = std::min(r.w / iw, r.h / ih);
            if (it.fit == gm::ObjectFit::ScaleDown) s = std::min(s, 1.f);
            float w = iw * s, h = ih * s;
            dst = D2D1::RectF(r.x + (r.w - w) / 2, r.y + (r.h - h) / 2, r.x + (r.w + w) / 2, r.y + (r.h + h) / 2);
            break;
        }
        case gm::ObjectFit::Cover: {
            float s = std::max(r.w / iw, r.h / ih);
            float w = iw * s, h = ih * s;
            dst = D2D1::RectF(r.x + (r.w - w) / 2, r.y + (r.h - h) / 2, r.x + (r.w + w) / 2, r.y + (r.h + h) / 2);
            clip = true;
            break;
        }
        case gm::ObjectFit::None: {
            dst = D2D1::RectF(r.x + (r.w - iw) / 2, r.y + (r.h - ih) / 2, r.x + (r.w + iw) / 2, r.y + (r.h + ih) / 2);
            clip = true;
            break;
        }
    }
    if (clip) pushClip(toRect(r));
    if (it.radius > 0 && !clip) {
        // zaokrąglone rogi: pędzel bitmapowy
        Com<ID2D1BitmapBrush> bb;
        if (SUCCEEDED(rt_->CreateBitmapBrush(bmp, bb.put()))) {
            D2D1_MATRIX_3X2_F m = D2D1::Matrix3x2F::Scale((dst.right - dst.left) / bs.width, (dst.bottom - dst.top) / bs.height) *
                                  D2D1::Matrix3x2F::Translation(dst.left, dst.top);
            bb->SetTransform(m);
            bb->SetOpacity(it.opacity);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(dst, it.radius, it.radius), bb.get());
        }
    } else {
        rt_->DrawBitmap(bmp, dst, it.opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, src);
    }
    if (clip) popClip();
}

void Renderer::paintControl(const gm::FormControl& c, const ControlState& st, const PageView& v) {
    const gm::Rect& r = c.rect;
    D2D1_RECT_F rr = toRect(r);
    bool focused = c.element && c.element == v.focusNode;
    D2D1_COLOR_F bg = c.background.a ? toColor(c.background) : D2D1::ColorF(1, 1, 1, 1);
    D2D1_COLOR_F fg = toColor(c.color);
    D2D1_COLOR_F border = D2D1::ColorF(0.55f, 0.55f, 0.6f, 1);
    D2D1_COLOR_F accent = D2D1::ColorF(1.f, 0x5E / 255.f, 0x3A / 255.f, 1);
    gm::FontDesc font = c.font;
    if (font.size <= 0) font.size = 13;
    using K = gm::ControlKind;
    switch (c.kind) {
        case K::Checkbox:
        case K::Radio: {
            float s = std::min(r.w, r.h);
            s = std::max(10.f, std::min(s, 18.f));
            D2D1_RECT_F b = D2D1::RectF(r.x + (r.w - s) / 2, r.y + (r.h - s) / 2, r.x + (r.w + s) / 2, r.y + (r.h + s) / 2);
            bool on = st.checked;
            if (c.kind == K::Radio) {
                D2D1_ELLIPSE e = D2D1::Ellipse(D2D1::Point2F((b.left + b.right) / 2, (b.top + b.bottom) / 2), s / 2 - 0.5f, s / 2 - 0.5f);
                rt_->FillEllipse(e, brush(on ? accent : D2D1::ColorF(1, 1, 1, 1)));
                rt_->DrawEllipse(e, brush(on ? accent : border), 1.f);
                if (on) {
                    D2D1_ELLIPSE d = D2D1::Ellipse(e.point, s * 0.2f, s * 0.2f);
                    rt_->FillEllipse(d, brush(D2D1::ColorF(1, 1, 1, 1)));
                }
            } else {
                fillColor(b, on ? accent : D2D1::ColorF(1, 1, 1, 1), 3.f);
                rt_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(b.left + .5f, b.top + .5f, b.right - .5f, b.bottom - .5f), 3, 3),
                                          brush(on ? accent : border), 1.f);
                if (on) {
                    ID2D1Brush* w = brush(D2D1::ColorF(1, 1, 1, 1));
                    rt_->DrawLine(D2D1::Point2F(b.left + s * 0.22f, b.top + s * 0.52f), D2D1::Point2F(b.left + s * 0.42f, b.top + s * 0.72f), w, s * 0.14f);
                    rt_->DrawLine(D2D1::Point2F(b.left + s * 0.42f, b.top + s * 0.72f), D2D1::Point2F(b.left + s * 0.78f, b.top + s * 0.3f), w, s * 0.14f);
                }
            }
            return;
        }
        case K::Submit:
        case K::Button:
        case K::Reset:
        case K::File: {
            D2D1_COLOR_F b = c.background.a ? bg : D2D1::ColorF(0.93f, 0.93f, 0.95f, 1);
            fillColor(rr, b, 6.f);
            if (!c.background.a)
                rt_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(rr.left + .5f, rr.top + .5f, rr.right - .5f, rr.bottom - .5f), 6, 6),
                                          brush(border), 1.f);
            std::string label = c.label.empty() ? (c.kind == K::File ? "Wybierz plik" : c.kind == K::Reset ? "Wyczyść" : "Wyślij") : c.label;
            float tw = DWriteMeasurer::instance().width(font, label);
            gm::FontMetrics m = DWriteMeasurer::instance().metrics(font);
            float base = r.y + (r.h - (m.ascent + m.descent)) / 2 + m.ascent;
            pushClip(rr);
            drawPageText(label, font, r.x + std::max(4.f, (r.w - tw) / 2), base, c.color.a ? fg : D2D1::ColorF(0.1f, 0.1f, 0.12f, 1));
            popClip();
            return;
        }
        case K::ImageButton:
            return;   // obrazek rysuje display list
        default: break;
    }
    // Pola tekstowe, select, textarea.
    fillColor(rr, bg, 5.f);
    rt_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(rr.left + .5f, rr.top + .5f, rr.right - .5f, rr.bottom - .5f), 5, 5),
                              brush(focused ? accent : border), focused ? 2.f : 1.f);
    gm::FontMetrics m = DWriteMeasurer::instance().metrics(font);
    float lineH = m.ascent + m.descent + m.lineGap;
    float pad = 6.f;
    D2D1_RECT_F inner = D2D1::RectF(rr.left + 2, rr.top + 2, rr.right - 2, rr.bottom - 2);
    pushClip(inner);
    if (c.kind == K::Select) {
        std::string label;
        int sel = st.selected;
        if (sel >= 0 && sel < (int)c.options.size()) label = c.options[sel];
        else label = c.label;
        float base = r.y + (r.h - (m.ascent + m.descent)) / 2 + m.ascent;
        drawPageText(label, font, r.x + pad, base, fg);
        // strzałka
        float ax = r.x + r.w - 14, ay = r.y + r.h / 2;
        ID2D1Brush* b = brush(D2D1::ColorF(0.45f, 0.45f, 0.5f, 1));
        rt_->DrawLine(D2D1::Point2F(ax - 4, ay - 2), D2D1::Point2F(ax, ay + 2), b, 1.5f);
        rt_->DrawLine(D2D1::Point2F(ax, ay + 2), D2D1::Point2F(ax + 4, ay - 2), b, 1.5f);
    } else {
        std::string value = focused ? v.focusValue : st.value;
        bool pass = c.kind == K::Password;
        std::string shown = value;
        if (pass) {
            shown.clear();
            for (size_t i = 0; i < value.size(); i = utf8Next(value, i)) shown += "\xE2\x80\xA2";
        }
        bool placeholder = value.empty();
        // placeholder: silnik układu podaje go w label dla pól tekstowych
        std::string ph = c.label;
        D2D1_COLOR_F phColor = D2D1::ColorF(0.55f, 0.55f, 0.6f, 1);
        if (c.kind == K::TextArea) {
            // proste wiele wierszy: podział po '\n' (bez zawijania)
            float y = r.y + pad + m.ascent;
            if (placeholder) {
                drawPageText(ph, font, r.x + pad, y, phColor);
            } else {
                size_t start = 0;
                while (start <= shown.size()) {
                    size_t e = shown.find('\n', start);
                    if (e == std::string::npos) e = shown.size();
                    drawPageText(shown.substr(start, e - start), font, r.x + pad, y, fg);
                    if (focused && v.caretVisible && v.caret >= start && v.caret <= e) {
                        float cx = r.x + pad + caretX(font, shown.substr(start), v.caret - start);
                        rt_->DrawLine(D2D1::Point2F(cx, y - m.ascent), D2D1::Point2F(cx, y + m.descent), brush(fg), 1.f);
                    }
                    y += lineH;
                    start = e + 1;
                }
            }
            if (focused && v.caretVisible && placeholder) {
                float y0 = r.y + pad;
                rt_->DrawLine(D2D1::Point2F(r.x + pad, y0), D2D1::Point2F(r.x + pad, y0 + m.ascent + m.descent), brush(fg), 1.f);
            }
        } else {
            float base = r.y + (r.h - (m.ascent + m.descent)) / 2 + m.ascent;
            // przewinięcie poziome, aby kursor był widoczny
            size_t caretShown = v.caret;
            if (pass) {
                size_t cnt = 0;
                for (size_t i = 0; i < value.size() && i < v.caret; i = utf8Next(value, i)) cnt++;
                caretShown = cnt * 3;
            }
            float cx = focused ? caretX(font, shown, caretShown) : 0;
            float avail = r.w - pad * 2;
            float off = cx > avail ? cx - avail : 0;
            if (placeholder) drawPageText(ph, font, r.x + pad, base, phColor);
            else drawPageText(shown, font, r.x + pad - off, base, fg);
            if (focused && v.caretVisible) {
                float x = r.x + pad + cx - off;
                rt_->DrawLine(D2D1::Point2F(x, base - m.ascent), D2D1::Point2F(x, base + m.descent), brush(fg), 1.f);
            }
        }
    }
    popClip();
}

void Renderer::ensureIndex(const gm::LayoutResult& L) {
    if (idxFor_ == &L && idxCount_ == L.items.size() && idxHeight_ == L.contentHeight) return;
    idxFor_ = &L;
    idxCount_ = L.items.size();
    idxHeight_ = L.contentHeight;
    chunks_.clear();
    const size_t kChunk = 256;
    for (size_t b = 0; b < L.items.size(); b += kChunk) {
        Chunk c{b, std::min(L.items.size(), b + kChunk), 1e30f, -1e30f, false};
        for (size_t i = c.begin; i < c.end; ++i) {
            const gm::DLItem& it = L.items[i];
            if (it.type == gm::DLType::PushClip || it.type == gm::DLType::PopClip || it.fixed) c.special = true;
            float y0 = it.rect.y, y1 = it.rect.y + it.rect.h;
            if (it.type == gm::DLType::Text) {
                y0 = std::min(y0, it.baseline - it.font.size * 1.2f);
                y1 = std::max(y1, it.baseline + it.font.size * 0.5f);
            }
            c.minY = std::min(c.minY, y0);
            c.maxY = std::max(c.maxY, y1);
        }
        chunks_.push_back(c);
    }
}

void Renderer::paintPage(const PageView& v) {
    if (!v.layout || !rt_) return;
    const gm::LayoutResult& L = *v.layout;
    float viewH = (v.area.bottom - v.area.top) / v.scale;
    float viewW = (v.area.right - v.area.left) / v.scale;
    D2D1_MATRIX_3X2_F scrolled = D2D1::Matrix3x2F::Translation(0, -v.scrollY) * D2D1::Matrix3x2F::Scale(v.scale, v.scale) *
                                 D2D1::Matrix3x2F::Translation(v.area.left, v.area.top);
    D2D1_MATRIX_3X2_F fixedM = D2D1::Matrix3x2F::Scale(v.scale, v.scale) * D2D1::Matrix3x2F::Translation(v.area.left, v.area.top);

    pushClip(v.area);
    fillColor(v.area, toColor(L.canvasBackground.a ? L.canvasBackground : gm::Color{255, 255, 255, 255}));

    float top = v.scrollY - 50, bottom = v.scrollY + viewH + 50;
    int clipDepth = 0;
    bool curFixed = false;
    rt_->SetTransform(scrolled);
    ensureIndex(L);
    for (const Chunk& ch : chunks_) {
    if (!ch.special && (ch.maxY < top || ch.minY > bottom)) continue;
    for (size_t ii = ch.begin; ii < ch.end; ++ii) {
        const gm::DLItem& it = L.items[ii];
        if (it.type == gm::DLType::PopClip) {
            if (clipDepth > 0) { rt_->PopAxisAlignedClip(); clipDepth--; }
            continue;
        }
        if (it.fixed != curFixed) {
            curFixed = it.fixed;
            rt_->SetTransform(curFixed ? fixedM : scrolled);
        }
        if (it.type == gm::DLType::PushClip) {
            rt_->PushAxisAlignedClip(toRect(it.rect), D2D1_ANTIALIAS_MODE_ALIASED);
            clipDepth++;
            continue;
        }
        // pomijanie elementów poza widokiem
        float y0 = it.rect.y, y1 = it.rect.y + it.rect.h;
        if (it.type == gm::DLType::Text) {
            y0 = std::min(y0, it.baseline - it.font.size * 1.2f);
            y1 = std::max(y1, it.baseline + it.font.size * 0.5f);
        }
        if (it.fixed) {
            if (y1 < -50 || y0 > viewH + 50) continue;
        } else if (y1 < top || y0 > bottom) {
            continue;
        }
        if (it.rect.x > viewW + 4000) continue;
        float alpha = it.opacity;
        switch (it.type) {
            case gm::DLType::Rect:
                fillColor(toRect(it.rect), toColor(it.color, alpha), it.radius);
                break;
            case gm::DLType::Border:
                paintBorder(it, alpha);
                break;
            case gm::DLType::Text: {
                if (it.color.a == 0) break;
                D2D1_COLOR_F c = toColor(it.color, alpha);
                drawPageText(it.text, it.font, it.rect.x, it.baseline, c);
                float th = std::max(1.f, it.font.size / 15.f);
                float w = it.rect.w;
                if (w <= 0 && (it.underline || it.lineThrough || it.overline))
                    w = DWriteMeasurer::instance().width(it.font, it.text);
                if (it.underline)
                    rt_->FillRectangle(D2D1::RectF(it.rect.x, it.baseline + it.font.size * 0.1f, it.rect.x + w,
                                                   it.baseline + it.font.size * 0.1f + th), brush(c));
                if (it.lineThrough)
                    rt_->FillRectangle(D2D1::RectF(it.rect.x, it.baseline - it.font.size * 0.3f, it.rect.x + w,
                                                   it.baseline - it.font.size * 0.3f + th), brush(c));
                if (it.overline)
                    rt_->FillRectangle(D2D1::RectF(it.rect.x, it.baseline - it.font.size * 0.95f, it.rect.x + w,
                                                   it.baseline - it.font.size * 0.95f + th), brush(c));
                break;
            }
            case gm::DLType::Image:
                paintImage(it);
                break;
            case gm::DLType::ListMarker: {
                D2D1_COLOR_F c = toColor(it.color, alpha);
                const std::string& t = it.text;
                if (t == "\xE2\x80\xA2" || t == "\xE2\x97\xA6" || t == "\xE2\x96\xAA" || t.empty()) {
                    // kropka / kółko / kwadrat rysowane geometrycznie (ostrzej niż glif)
                    float s = std::max(4.f, it.font.size * 0.36f);
                    float cy = it.baseline > 0 ? it.baseline - it.font.size * 0.32f : it.rect.y + it.rect.h / 2;
                    float cx = it.rect.x + it.rect.w - s - it.font.size * 0.4f;
                    if (it.rect.w <= 0) cx = it.rect.x;
                    if (t == "\xE2\x96\xAA") rt_->FillRectangle(D2D1::RectF(cx, cy - s / 2, cx + s, cy + s / 2), brush(c));
                    else if (t == "\xE2\x97\xA6") rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx + s / 2, cy), s / 2, s / 2), brush(c), 1.f);
                    else rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + s / 2, cy), s / 2, s / 2), brush(c));
                } else {
                    float base = it.baseline > 0 ? it.baseline : it.rect.y + it.font.size;
                    float tw = DWriteMeasurer::instance().width(it.font, t);
                    float x = it.rect.w > 0 ? it.rect.x + it.rect.w - tw - it.font.size * 0.3f : it.rect.x;
                    drawPageText(t, it.font, x, base, c);
                }
                break;
            }
            default: break;
        }
    }
    }
    while (clipDepth-- > 0) rt_->PopAxisAlignedClip();

    // Kontrolki formularzy (na wierzchu treści).
    static const ControlState kEmpty;
    for (size_t ci = 0; ci < L.controls.size(); ++ci) {
        const gm::FormControl& c = L.controls[ci];
        const ControlState& st = (v.states && ci < v.states->size()) ? (*v.states)[ci] : kEmpty;
        rt_->SetTransform(c.fixed ? fixedM : scrolled);
        if (!c.fixed && (c.rect.y + c.rect.h < top || c.rect.y > bottom)) continue;
        if (!c.drawn) continue;   // <button> z treścią: rysuje go sama strona
        paintControl(c, st, v);
    }
    rt_->SetTransform(D2D1::Matrix3x2F::Identity());
    popClip();
}

}  // namespace app
