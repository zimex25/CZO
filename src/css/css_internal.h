// CZO Engine — CSS: wewnętrzne struktury modułu css (nie jest częścią publicznego API).
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "gm/style.h"

namespace gm {
namespace css {

using sv = std::string_view;

// ------------------------------------------------------------ small helpers
inline char lowerc(char c) { return (c >= 'A' && c <= 'Z') ? char(c + 32) : c; }
inline bool isWs(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
inline bool isDigit(char c) { return c >= '0' && c <= '9'; }
inline bool isAlpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
inline bool isHex(char c) { return isDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
inline bool isNameStart(char c) { return isAlpha(c) || c == '_' || (unsigned char)c >= 0x80; }
inline bool isNameChar(char c) { return isNameStart(c) || isDigit(c) || c == '-'; }

bool ieq(sv a, sv b);
bool istarts(sv s, sv prefix);
std::string lowerStr(sv s);
sv trimv(sv s);
uint64_t hashStr(sv s, uint64_t salt);
void appendUtf8(std::string& out, uint32_t cp);
/// Rozwiązuje url względem bazowego (absolutny, //, /ścieżka, względny z ../).
std::string resolveUrlLocal(const std::string& base, sv rel);
/// Odczytuje zawartość łańcucha CSS (pos wskazuje na cudzysłów), dekoduje escape'y. Zwraca pozycję za łańcuchem.
size_t readString(sv s, size_t pos, std::string& out);
/// Odczytuje identyfikator z escape'ami (pos na pierwszym znaku). Zwraca pozycję za nim (== pos gdy brak).
size_t readIdent(sv s, size_t pos, std::string& out);
/// Pozycja pasującego nawiasu zamykającego dla s[open] in "([{" (albo s.size()).
size_t findClose(sv s, size_t open);
/// Liczba (bez jednostki) na początku s. Zwraca długość odczytu (0 = brak liczby).
size_t parseNumber(sv s, float& out);

// ------------------------------------------------------------ selectors
enum class Comb : uint8_t { None, Descendant, Child, Adjacent, Sibling };
enum class PseudoEl : uint8_t { None, Before, After, Other };

enum class PC : uint8_t {
    Never, Always, Link, Root, Empty, FirstChild, LastChild, OnlyChild, FirstOfType, LastOfType,
    OnlyOfType, NthChild, NthLastChild, NthOfType, NthLastOfType, Not, Is, Where, Checked, Disabled,
    Enabled, Required, Optional, ReadOnly, ReadWrite, Lang, Open, Default, PlaceholderShown
};

struct ComplexSel;

struct SimpleSel {
    enum Kind : uint8_t { Id, Class, Attr, Pseudo } kind = Id;
    enum AttrOp : uint8_t { Exists, Eq, Includes, Dash, Prefix, Suffix, Substr } op = Exists;
    PC pc = PC::Never;
    bool ci = false;          // [a=b i]
    int a = 0, b = 0;         // an+b
    std::string name, value;
    std::vector<ComplexSel> args;   // :not/:is/:where, nth-child(... of S)
};

struct Compound {
    std::string tag;                 // "" = dowolny
    std::vector<SimpleSel> simples;
    Comb comb = Comb::None;          // relacja do następnego (lewego) członu
};

struct ComplexSel {
    std::vector<Compound> parts;     // parts[0] = najbardziej prawy (podmiot)
    uint32_t spec = 0;               // a<<20 | b<<10 | c
    PseudoEl pe = PseudoEl::None;
    uint32_t anc[4] = {0, 0, 0, 0};  // skróty przodków dla filtra Blooma
    uint8_t nAnc = 0;
};

/// Parsuje listę selektorów. forgiving: nieprawidłowe elementy pomijane (:is/:where).
bool parseSelectorList(sv s, std::vector<ComplexSel>& out, bool forgiving);

/// Pamięć podręczna pozycji wśród rodzeństwa (na jedno wywołanie computeStyles).
struct SiblingInfo { uint32_t pos = 0; uint32_t elemIndex = 0; uint32_t elemCount = 0; };
struct MatchCtx {
    std::unordered_map<const Node*, SiblingInfo> sib;
    const Node* root = nullptr;
    const SiblingInfo& info(const Node* e);
};
bool matchComplex(const ComplexSel& sel, const Node* e, MatchCtx& mc);

/// Skrót nazwy do filtra przodków i kubełków.
inline uint32_t tagHash(sv s) { return (uint32_t)hashStr(s, 0x7461); }
inline uint32_t idHash(sv s) { return (uint32_t)hashStr(s, 0x2369); }
inline uint32_t classHash(sv s) { return (uint32_t)hashStr(s, 0x2e63); }
inline uint32_t attrHash(sv s) { return (uint32_t)hashStr(s, 0x5b61); }

// ------------------------------------------------------------ properties
enum Prop : uint16_t {
    P_Custom = 0, P_All, P_Display, P_Position, P_Float, P_Clear, P_Visibility, P_Opacity, P_ZIndex,
    P_Width, P_Height, P_MinWidth, P_MinHeight, P_MaxWidth, P_MaxHeight,
    P_MarginTop, P_MarginRight, P_MarginBottom, P_MarginLeft, P_Margin, P_MarginInline, P_MarginBlock,
    P_PaddingTop, P_PaddingRight, P_PaddingBottom, P_PaddingLeft, P_Padding, P_PaddingInline, P_PaddingBlock,
    P_BorderTopWidth, P_BorderRightWidth, P_BorderBottomWidth, P_BorderLeftWidth,
    P_BorderTopStyle, P_BorderRightStyle, P_BorderBottomStyle, P_BorderLeftStyle,
    P_BorderTopColor, P_BorderRightColor, P_BorderBottomColor, P_BorderLeftColor,
    P_BorderTop, P_BorderRight, P_BorderBottom, P_BorderLeft, P_Border, P_BorderWidth, P_BorderStyle,
    P_BorderColor, P_BorderInline, P_BorderBlock, P_BorderRadius, P_BorderCornerRadius,
    P_BoxSizing, P_Top, P_Right, P_Bottom, P_Left, P_Inset, P_InsetInline, P_InsetBlock,
    P_Overflow, P_OverflowX, P_OverflowY,
    P_Background, P_BackgroundColor, P_BackgroundImage,
    P_Color, P_FontFamily, P_FontSize, P_FontWeight, P_FontStyle, P_Font, P_LineHeight,
    P_TextAlign, P_WhiteSpace, P_TextWrap, P_TextTransform, P_VerticalAlign, P_TextDecoration,
    P_LetterSpacing, P_WordSpacing, P_TextIndent, P_TextOverflow,
    P_ListStyle, P_ListStyleType, P_ListStylePosition,
    P_FlexDirection, P_FlexWrap, P_FlexFlow, P_JustifyContent, P_AlignItems, P_AlignSelf, P_Flex,
    P_FlexGrow, P_FlexShrink, P_FlexBasis, P_Order, P_Gap, P_RowGap, P_ColumnGap, P_PlaceItems,
    P_PlaceContent, P_GridTemplateColumns, P_GridTemplate, P_ObjectFit, P_Content, P_BoxOrient,
    P_BoxPack, P_BoxAlign,
    P_GridTemplateRows, P_GridTemplateAreas, P_GridArea, P_GridColumn, P_GridRow, P_GridColumnStart,
    P_GridColumnEnd, P_GridRowStart, P_GridRowEnd, P_GridAutoColumns, P_GridAutoRows, P_GridAutoFlow, P_Grid,
    P_JustifyItems, P_JustifySelf, P_PlaceSelf, P_Animation, P_AnimationName, P_Mask,
    P_Count
};

/// Id właściwości dla nazwy (małe litery); -1 = nieznana/ignorowana.
int propId(sv lowerName);
bool propInherited(int prop);
bool propPhase1(int prop);

struct Decl {
    uint16_t prop = 0;
    bool important = false;
    std::string name;    // tylko dla --custom
    std::string value;
};

/// Parsuje blok deklaracji (bez klamer, np. atrybut style=""). Zagnieżdżone reguły pomijane.
void parseDeclarations(sv block, std::vector<Decl>& out);

// ------------------------------------------------------------ stylesheet
struct StyleRule {
    std::vector<ComplexSel> sels;
    std::vector<Decl> decls;
    uint32_t media = 0;   // indeks w ParsedSheet::medias (0 = brak warunku)
};

struct RuleEntry {
    uint32_t rule;
    uint16_t sel;
    PseudoEl pe;
    uint32_t spec;
};

struct ParsedSheet {
    std::string baseUrl;
    std::vector<StyleRule> rules;
    std::vector<std::vector<std::string>> medias;   // [0] = pusty (zawsze)
    std::vector<std::string> imports;
    std::vector<RuleEntry> entries;
    std::unordered_map<uint32_t, std::vector<uint32_t>> byId, byClass, byAttr, byTag;
    std::vector<uint32_t> universal;
    /// @keyframes: nazwa -> deklaracje ostatniej klatki (to / 100%)
    std::unordered_map<std::string, std::vector<Decl>> keyframesEnd;
};

std::shared_ptr<const ParsedSheet> parseSheet(const std::string& css, const std::string& baseUrl);
/// Z pamięcią podręczną LRU (32 arkusze) według skrótu treści.
std::shared_ptr<const ParsedSheet> getSheet(const std::string& css, const std::string& baseUrl);

bool evalMediaList(sv query, const StyleOptions& opt);

// ------------------------------------------------------------ values
struct ApplyCtx {
    const ComputedStyle* parent = nullptr;
    const ComputedStyle* initial = nullptr;
    const StyleOptions* opt = nullptr;
    const std::string* baseUrl = nullptr;
    float rootFontSize = 16.f;
    float parentLhFactor = -1.f;        // line-height parenta jako mnożnik (-1 = brak)
    float lhFactor = -1.f;              // wynik dla elementu
    std::string pendingLH;              // line-height do rozwiązania po font-size
    bool hasPendingLH = false;
    bool lhInherit = false;
    float radiusPct = -1.f;             // border-radius w % (rozwiązywany na końcu)
    bool bwSet[4] = {false, false, false, false};   // border-*-width ustawione jawnie
    bool bcSet[4] = {false, false, false, false};   // border-*-color ustawione jawnie
    bool bgColorFromGradient = false;
    bool decoSet = false;               // text-decoration ustawione jawnie
};
struct LenCtx {
    float em = 16, rem = 16, vw = 1280, vh = 800;
};

bool parseLengthV(sv v, const LenCtx& c, Length& out, bool allowUnitless);
bool parseColorV(sv v, Color& out, const Color& current, bool dark);
/// Stosuje deklarację (po podstawieniu var()). false gdy wartość nieprawidłowa.
bool applyProp(ComputedStyle& s, int prop, sv value, ApplyCtx& c);
/// Kopiuje właściwość (lub wszystkie longhandy skrótu) z src do dst.
void copyProp(int prop, ComputedStyle& dst, const ComputedStyle& src, ApplyCtx& c, bool fromParent);
void resolveLineHeight(ComputedStyle& s, ApplyCtx& c);
/// Treść content dla ::before/::after. false = brak pseudo-elementu.
bool parseContent(sv v, const Node* e, std::string& out);

}  // namespace css
}  // namespace gm
