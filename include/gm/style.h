// GM Engine — CSS: parser, kaskada, wartości obliczone.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "gm/dom.h"

namespace gm {

struct Color {
    uint8_t r = 0, g = 0, b = 0, a = 255;
    bool transparent() const { return a == 0; }
    bool operator==(const Color& o) const { return r == o.r && g == o.g && b == o.b && a == o.a; }
};

/// Długość po obliczeniu: em/rem/vw/vh/pt/cm... są już zamienione na px. Zostają tylko px, % i auto/none.
struct Length {
    enum Unit : uint8_t { Auto, Px, Percent, None } unit = Auto;
    float value = 0;
    static Length px(float v) { return {Px, v}; }
    static Length pct(float v) { return {Percent, v}; }
    static Length autoLen() { return {Auto, 0}; }
    static Length none() { return {None, 0}; }
    bool isAuto() const { return unit == Auto; }
    bool isNone() const { return unit == None; }
    /// px dla Px, ref*value/100 dla Percent, fallback dla Auto/None.
    float resolve(float ref, float fallback = 0) const {
        if (unit == Px) return value;
        if (unit == Percent) return ref * value / 100.f;
        return fallback;
    }
};

enum class Display : uint8_t {
    None, Block, Inline, InlineBlock, ListItem, Flex, InlineFlex, Grid,
    Table, InlineTable, TableRowGroup, TableHeaderGroup, TableFooterGroup, TableRow, TableCell,
    TableCaption, TableColumn, TableColumnGroup, Contents
};
enum class Position : uint8_t { Static, Relative, Absolute, Fixed, Sticky };
enum class FloatMode : uint8_t { None, Left, Right };
enum class Clear : uint8_t { None, Left, Right, Both };
enum class TextAlign : uint8_t { Left, Right, Center, Justify };
enum class WhiteSpace : uint8_t { Normal, Pre, NoWrap, PreWrap, PreLine };
enum class TextTransform : uint8_t { None, Uppercase, Lowercase, Capitalize };
enum class VerticalAlign : uint8_t { Baseline, Top, Middle, Bottom, TextTop, TextBottom, Sub, Super };
enum class ListStyle : uint8_t { None, Disc, Circle, Square, Decimal, LowerAlpha, UpperAlpha, LowerRoman, UpperRoman };
enum class Overflow : uint8_t { Visible, Hidden, Scroll, Auto };
enum class BoxSizing : uint8_t { ContentBox, BorderBox };
enum class BorderStyle : uint8_t { None, Solid, Dashed, Dotted, Double, Groove, Ridge, Inset, Outset };
enum class FlexDirection : uint8_t { Row, RowReverse, Column, ColumnReverse };
enum class Justify : uint8_t { Start, End, Center, SpaceBetween, SpaceAround, SpaceEvenly };
enum class Align : uint8_t { Stretch, Start, End, Center, Baseline };
enum class ObjectFit : uint8_t { Fill, Contain, Cover, None, ScaleDown };

// ---- CSS Grid
struct GridSize {
    enum Kind : uint8_t { Px, Pct, Fr, Auto, MinContent, MaxContent };
    Kind kind = Auto;
    float v = 0;
};
struct GridTrack { GridSize min, max; };   // zwykły rozmiar: min == max; minmax(a, b)
struct GridTemplate {
    std::vector<GridTrack> tracks;                 // ścieżki jawne (auto-repeat rozwijany w layoucie)
    std::vector<std::vector<std::string>> lines;   // nazwy linii; rozmiar tracks.size() + 1
    int repeatAt = -1;                             // gdzie wstawić repeat(auto-fill|auto-fit, ...)
    std::vector<GridTrack> repeatTracks;
    std::vector<std::vector<std::string>> repeatLines;
};
struct GridArea { std::string name; int r0 = 0, c0 = 0, r1 = 0, c1 = 0; };   // 0-based, koniec wyłączny
struct GridAreas { int rows = 0, cols = 0; std::vector<GridArea> areas; };
struct GridLine {
    int line = 0;          // 0 = auto; >0 numer linii; <0 od końca
    int span = 0;          // >0 = "span n"
    std::string name;      // nazwana linia / obszar
    bool isAuto() const { return line == 0 && span == 0 && name.empty(); }
};

struct BorderSide {
    float width = 0;              // px (0 gdy style == None)
    BorderStyle style = BorderStyle::None;
    Color color;                  // domyślnie = color elementu (currentColor)
};

struct ComputedStyle {
    Display display = Display::Inline;
    Position position = Position::Static;
    FloatMode floatMode = FloatMode::None;
    Clear clear = Clear::None;
    bool visible = true;          // visibility: hidden => false
    float opacity = 1.f;
    int zIndex = 0;

    // pudełko
    Length width, height;                                   // auto
    Length minWidth = Length::px(0), minHeight = Length::px(0);
    Length maxWidth = Length::none(), maxHeight = Length::none();
    Length marginTop = Length::px(0), marginRight = Length::px(0), marginBottom = Length::px(0), marginLeft = Length::px(0);
    Length paddingTop = Length::px(0), paddingRight = Length::px(0), paddingBottom = Length::px(0), paddingLeft = Length::px(0);
    BorderSide borderTop, borderRight, borderBottom, borderLeft;
    float borderRadius = 0;       // px (jeden promień dla wszystkich rogów)
    BoxSizing boxSizing = BoxSizing::ContentBox;
    Length top, right, bottom, left;                        // auto
    Overflow overflowX = Overflow::Visible, overflowY = Overflow::Visible;

    // tło
    Color backgroundColor{0, 0, 0, 0};
    std::string backgroundImage;  // absolutny URL obrazka (tylko url(...); gradienty -> pierwszy kolor do backgroundColor)

    // tekst
    Color color{0, 0, 0, 255};
    std::string fontFamily = "Segoe UI";   // pierwsza dostępna rodzina; generyczne: "serif","sans-serif","monospace"
    float fontSize = 16.f;        // px
    int fontWeight = 400;
    bool italic = false;
    float lineHeight = -1.f;      // px; -1 = normal (ok. 1.2 * fontSize)
    TextAlign textAlign = TextAlign::Left;
    WhiteSpace whiteSpace = WhiteSpace::Normal;
    TextTransform textTransform = TextTransform::None;
    VerticalAlign verticalAlign = VerticalAlign::Baseline;
    bool underline = false, lineThrough = false, overline = false;
    float letterSpacing = 0;      // px
    float wordSpacing = 0;        // px
    float textIndent = 0;         // px
    bool textOverflowEllipsis = false;

    // listy
    ListStyle listStyle = ListStyle::Disc;
    bool listInside = false;

    // flex / grid (grid jest przybliżany)
    FlexDirection flexDirection = FlexDirection::Row;
    bool flexWrap = false;
    Justify justifyContent = Justify::Start;
    Align alignItems = Align::Stretch;
    Align alignSelf = Align::Stretch;   // Stretch = auto (dziedziczy alignItems rodzica)
    bool alignSelfAuto = true;
    float flexGrow = 0, flexShrink = 1;
    Length flexBasis;             // auto
    int order = 0;
    float rowGap = 0, columnGap = 0;
    int gridColumns = 0;          // liczba kolumn z grid-template-columns (0 = nieznana)
    // CSS Grid: ścieżki, nazwane obszary i położenie elementu (współdzielone, bo rzadko się zmieniają)
    std::shared_ptr<const GridTemplate> gridCols, gridRows;
    std::shared_ptr<const GridAreas> gridAreas;
    GridTrack gridAutoCols, gridAutoRows;
    bool gridFlowColumn = false;
    GridLine gridColStart, gridColEnd, gridRowStart, gridRowEnd;
    Align justifySelf = Align::Stretch;  // dla elementów siatki (justify-self / justify-items rodzica)
    bool justifySelfAuto = true;
    Align justifyItems = Align::Stretch;
    // animacje: CZO nie animuje, ale stosuje stan końcowy @keyframes (opacity/visibility), żeby treść
    // z efektem „fade-in” (opacity:0 + animation) nie zostawała na zawsze niewidoczna
    std::string animationNames;   // nazwy oddzielone przecinkami (bez animacji nieskończonych)
    bool hasMask = false;         // mask-image: tło jest kształtem ikony — bez obsługi masek nie malujemy go

    // obrazy
    ObjectFit objectFit = ObjectFit::Fill;

    // pseudo-elementy ::before / ::after (tylko content tekstowy)
    std::string beforeContent, afterContent;
    bool hasBefore = false, hasAfter = false;

    bool isBlockLevel() const {
        return display == Display::Block || display == Display::ListItem || display == Display::Flex ||
               display == Display::Grid || display == Display::Table;
    }
};

struct StyleSheetInput {
    std::string css;         // tekst CSS (UTF-8)
    std::string baseUrl;     // do rozwiązywania url(...) i @import
    std::string media;       // atrybut media ("" = all)
    bool userAgent = false;  // arkusz wbudowany (najniższy priorytet)
};

struct StyleOptions {
    float viewportWidth = 1280, viewportHeight = 800;
    bool prefersDark = false;      // @media (prefers-color-scheme: dark)
    std::string extraCss;          // np. ukrywanie reklam z filtrów: "sel{display:none!important}"
    bool scriptingEnabled = false; // true gdy JavaScript jest włączony: <noscript> => display:none
};

class StyleEngine {
public:
    /// Domyślny arkusz przeglądarki (jak html.css w innych silnikach).
    static const std::string& userAgentCss();

    /// Oblicza style dla wszystkich węzłów dokumentu: Node::style.
    /// Kolejność: UA -> sheets (w podanej kolejności) -> extraCss -> atrybut style="".
    /// Obsługuje: selektory (typ, *, #id, .klasa, [atr], [atr=v], [atr^=v], [atr$=v], [atr*=v], [atr~=v],
    /// potomek, >, +, ~, :first-child, :last-child, :nth-child(an+b), :not(prosty), :link, :root, :empty,
    /// :hover/:focus/:active/:visited — traktowane jako niepasujące), przecinki, specyficzność, !important,
    /// dziedziczenie, inherit/initial/unset, var(--x) z fallbackiem, calc() prostych wyrażeń,
    /// @media (screen, all, min/max-width, min/max-height, prefers-color-scheme, orientation), @supports (true),
    /// @import (ignorowane – ładowanie robi aplikacja), @font-face/@keyframes (pomijane).
    static void computeStyles(Document& doc, const std::vector<StyleSheetInput>& sheets, const StyleOptions& opt);

    /// Parsuje kolor CSS ("#abc", "rgb()", "rgba()", "hsl()", nazwy). false gdy nie rozpoznano.
    static bool parseColor(const std::string& s, Color& out);

    /// Zwraca adresy z @import w arkuszu (absolutne, rozwiązane względem baseUrl).
    static std::vector<std::string> findImports(const std::string& css, const std::string& baseUrl);
};

}  // namespace gm
