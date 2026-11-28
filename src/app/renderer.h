// CZO — rysowanie Direct2D: prymitywy interfejsu oraz display list silnika CZO Engine.
#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <string>
#include <unordered_map>
#include <vector>

#include "app/tab.h"
#include "app/ui_theme.h"
#include "app/util.h"
#include "gm/layout.h"

namespace app {

/// Parametry rysowania strony w oknie (piksele fizyczne).
struct PageView {
    const gm::LayoutResult* layout = nullptr;
    D2D1_RECT_F area{};       // obszar treści w oknie
    float scale = 1.f;        // DPI * powiększenie
    float scrollY = 0;        // px CSS
    const std::vector<ControlState>* states = nullptr;   // stan kontrolek z ramki (równoległy do controls)
    gm::Node* focusNode = nullptr;
    std::string focusValue;   // lokalny bufor edycji aktywnego pola (ma pierwszeństwo przed states)
    size_t caret = 0;
    bool caretVisible = false;
};

class Renderer {
public:
    ~Renderer();
    bool init(HWND hwnd);
    /// Rozpoczyna rysowanie (tworzy render target, jeśli trzeba). false = nie da się rysować teraz.
    bool begin();
    /// Kończy rysowanie; obsługuje utratę urządzenia (D2DERR_RECREATE_TARGET).
    void end();
    void resize(UINT w, UINT h);
    void discard();                 // zwalnia zasoby zależne od urządzenia
    /// Tryb --zrzut: rysowanie do bitmapy WIC zamiast do okna; savePng zapisuje ostatnią klatkę.
    bool savePng(const std::wstring& path);
    ID2D1RenderTarget* rt() const { return rt_.get(); }
    uint64_t generation() const { return gen_; }

    // ---- prymitywy (piksele)
    void clear(Rgb c);
    void fill(const D2D1_RECT_F& r, Rgb c, float radius = 0, float alpha = 1.f);
    void fillColor(const D2D1_RECT_F& r, const D2D1_COLOR_F& c, float radius = 0);
    void stroke(const D2D1_RECT_F& r, Rgb c, float width, float radius = 0, float alpha = 1.f);
    void line(float x1, float y1, float x2, float y2, Rgb c, float width, float alpha = 1.f);
    void ellipse(float cx, float cy, float rx, float ry, Rgb c, bool filled, float width = 1.f, float alpha = 1.f);
    void arc(float cx, float cy, float r, float startDeg, float sweepDeg, Rgb c, float width);
    /// Tekst w prostokącie, wyśrodkowany w pionie, z wielokropkiem. align: 0 lewo, 1 środek, 2 prawo.
    void text(const std::wstring& s, const D2D1_RECT_F& r, Rgb c, float px, int weight = 400, int align = 0,
              float alpha = 1.f);
    /// Glif ikony (Segoe Fluent Icons / Segoe MDL2 Assets), wyśrodkowany w prostokącie.
    void icon(wchar_t glyph, const D2D1_RECT_F& r, Rgb c, float px, float alpha = 1.f);
    void bitmap(ID2D1Bitmap* bmp, const D2D1_RECT_F& dst, float alpha = 1.f);
    void pushClip(const D2D1_RECT_F& r);
    void popClip();
    float textWidth(const std::wstring& s, float px, int weight = 400);

    // ---- strona
    void paintPage(const PageView& v);
    /// Wołać po podmianie LayoutResult (unieważnia indeks widoczności).
    void invalidateIndex() { idxFor_ = nullptr; chunks_.clear(); }
    /// Pozycja x kursora tekstowego w polu (px CSS względem początku tekstu).
    float caretX(const gm::FontDesc& f, const std::string& text, size_t caretByte);

private:
    bool createTarget();
    ID2D1SolidColorBrush* brush(const D2D1_COLOR_F& c);
    IDWriteTextFormat* uiFormat(float px, int weight, int align);
    IDWriteTextFormat* iconFormat(float px);
    IDWriteTextFormat* pageFormat(const gm::FontDesc& f, float* ascent);
    void drawPageText(const std::string& utf8, const gm::FontDesc& f, float x, float baseline, const D2D1_COLOR_F& c);
    void paintBorder(const gm::DLItem& it, float alpha);
    void paintImage(const gm::DLItem& it);
    void paintControl(const gm::FormControl& c, const ControlState& st, const PageView& v);

    HWND hwnd_ = nullptr;
    Com<ID2D1Factory> factory_;
    Com<ID2D1RenderTarget> rt_;            // okno albo (tryb --zrzut) bitmapa WIC
    Com<ID2D1HwndRenderTarget> hwndRt_;
    Com<IWICBitmap> shotBmp_;
    Com<ID2D1SolidColorBrush> brush_;
    Com<ID2D1StrokeStyle> dash_, dot_;
    uint64_t gen_ = 1;
    bool colorFonts_ = false;
    std::wstring iconFamily_;
    std::unordered_map<uint64_t, Com<IDWriteTextFormat>> uiFormats_;
    struct PageFmt { Com<IDWriteTextFormat> fmt; float ascent; };
    std::unordered_map<std::string, PageFmt> pageFormats_;

    /// Indeks widoczności: display list dzielona na kawałki po 256 elementów z zakresem y.
    /// Kawałki z clipami / elementami fixed są zawsze odwiedzane (zachowana kolejność rysowania).
    struct Chunk { size_t begin, end; float minY, maxY; bool special; };
    void ensureIndex(const gm::LayoutResult& L);
    const gm::LayoutResult* idxFor_ = nullptr;
    size_t idxCount_ = 0;
    float idxHeight_ = -1;
    std::vector<Chunk> chunks_;
};

}  // namespace app
