// GM Engine — układ strony (layout) i lista rysowania (display list).
#pragma once
#include <string>
#include <utility>
#include <vector>
#include "gm/dom.h"
#include "gm/style.h"

namespace gm {

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    bool contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    float right() const { return x + w; }
    float bottom() const { return y + h; }
};

struct FontDesc {
    std::string family;   // jak w ComputedStyle::fontFamily
    float size = 16;
    int weight = 400;
    bool italic = false;
    bool operator==(const FontDesc& o) const {
        return size == o.size && weight == o.weight && italic == o.italic && family == o.family;
    }
};

struct FontMetrics { float ascent = 12, descent = 4, lineGap = 0; };

/// Mierzenie tekstu — dostarcza platforma (DirectWrite na Windows, stała szerokość w testach).
class TextMeasurer {
public:
    virtual ~TextMeasurer() = default;
    virtual float width(const FontDesc& font, const std::string& utf8) = 0;
    virtual FontMetrics metrics(const FontDesc& font) = 0;
};

/// Rozmiary obrazków — dostarcza aplikacja (pobieranie w tle).
class ImageProvider {
public:
    virtual ~ImageProvider() = default;
    /// true + w,h gdy obrazek jest już pobrany i zdekodowany; false = jeszcze nieznany
    /// (aplikacja zaczyna pobieranie i później wywoła ponowny layout).
    virtual bool imageSize(const std::string& absUrl, int& w, int& h) = 0;
};

enum class DLType : uint8_t { Rect, Border, Text, Image, ListMarker, PushClip, PopClip };

/// Element listy rysowania. Współrzędne w px dokumentu (0,0 = lewy górny róg strony, bez przewijania).
struct DLItem {
    DLType type = DLType::Rect;
    Rect rect;
    Color color;              // Rect: wypełnienie; Text: kolor; ListMarker: kolor
    float radius = 0;         // Rect/Border: zaokrąglenie
    BorderSide sides[4];      // Border: góra, prawo, dół, lewo
    std::string text;         // Text (UTF-8, już po text-transform i zwijaniu spacji); ListMarker: "•", "1." ...
    FontDesc font;            // Text, ListMarker
    float baseline = 0;       // Text: absolutne y linii bazowej
    bool underline = false, lineThrough = false, overline = false;
    std::string url;          // Image: absolutny adres
    ObjectFit fit = ObjectFit::Fill;
    float opacity = 1.f;
    bool fixed = false;       // position: fixed — rysować bez przewijania
};

struct LinkArea {
    Rect rect;
    std::string href;         // absolutny
    std::string target;       // "_blank" itd.
    std::string title;
    Node* element = nullptr;  // element <a>
};

enum class ControlKind : uint8_t { Text, Password, Search, Email, Number, Checkbox, Radio, Submit, Button, Reset, Select, TextArea, ImageButton, File };

/// Kontrolka formularza do narysowania i obsługi przez aplikację (wartości trzymane w Node::form).
struct FormControl {
    ControlKind kind = ControlKind::Text;
    Node* element = nullptr;  // input/select/textarea/button
    Rect rect;                // obszar kontrolki
    std::string label;        // tekst przycisku / wybranej opcji / placeholder
    std::vector<std::string> options;   // dla Select: etykiety opcji
    FontDesc font;
    Color color, background;
    bool fixed = false;
    bool drawn = true;        // false: wygląd daje sama strona (np. <button> z treścią) — tylko obszar kliknięcia
};

struct LayoutResult {
    std::vector<DLItem> items;
    std::vector<LinkArea> links;          // obszary klikalne (jedno <a> może mieć wiele prostokątów)
    std::vector<FormControl> controls;
    std::vector<std::pair<std::string, float>> anchors;   // id/name -> y (dla #fragment)
    float contentWidth = 0, contentHeight = 0;
    Color canvasBackground{255, 255, 255, 255};           // tło html/body (propagacja jak w CSS)
    std::vector<std::pair<Node*, Rect>> elementRects;     // tylko gdy collectElementRects == true
};

class LayoutEngine {
public:
    /// Buduje drzewo pudełek z Node::style i rozmieszcza je.
    /// Obsługuje: block/inline/inline-block, łamanie wierszy (słowa, white-space), text-align, line-height,
    /// marginesy (z zapadaniem pionowym), padding, ramki, width/height/min/max, box-sizing, auto-marginesy (centrowanie),
    /// float left/right (uproszczone), listy z markerami, tabele (automatyczna szerokość kolumn, colspan), flex (row/column,
    /// wrap, grow/shrink, justify/align, gap), grid (przybliżenie przez kolumny), position relative/absolute/fixed
    /// (absolute/fixed względem najbliższego przodka z pozycją lub okna), obrazki <img> (width/height atrybuty/CSS,
    /// proporcje), tło, <br>, <hr>, kontrolki formularzy, ::before/::after, overflow:hidden (przycinanie), display:none.
    static LayoutResult layout(Document& doc, float viewportWidth, float viewportHeight,
                               TextMeasurer& measurer, ImageProvider& images);
    /// Jak wyżej; collectElementRects == true wypełnia elementRects (border-box w px dokumentu
    /// dla każdego elementu, który wygenerował pudełko; elementy inline: suma fragmentów).
    static LayoutResult layout(Document& doc, float viewportWidth, float viewportHeight,
                               TextMeasurer& measurer, ImageProvider& images, bool collectElementRects);
};

}  // namespace gm
