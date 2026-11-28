// CZO Engine — wewnętrzne pomocnicze funkcje modułu html (nie jest częścią publicznego API).
#pragma once
#include <cstdint>
#include <string>
#include <string_view>

namespace gm {
namespace detail {

/// Dopisuje znak Unicode jako UTF-8 (niepoprawne kody -> U+FFFD).
void appendUtf8(std::string& out, uint32_t cp);

/// Dekoduje encje z zakresu [p, end) i dopisuje wynik do out.
/// inAttr: reguły dla wartości atrybutów (encje bez ';' nie są rozwijane, gdy po nich jest [A-Za-z0-9=]).
void decodeEntitiesInto(std::string& out, const char* p, const char* end, bool inAttr);

/// Kanoniczna nazwa kodowania dla etykiety (np. "latin2" -> "iso-8859-2"); "" gdy nieznana.
std::string canonicalCharset(std::string_view label);

inline char lowerAscii(char c) { return (c >= 'A' && c <= 'Z') ? char(c + 32) : c; }
inline bool isAsciiWs(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
inline bool isAsciiAlpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
inline bool isAsciiDigit(char c) { return c >= '0' && c <= '9'; }
inline bool isAsciiAlnum(char c) { return isAsciiAlpha(c) || isAsciiDigit(c); }

inline bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++)
        if (lowerAscii(a[i]) != lowerAscii(b[i])) return false;
    return true;
}
inline bool istartsWith(std::string_view s, std::string_view prefix) {
    return s.size() >= prefix.size() && iequals(s.substr(0, prefix.size()), prefix);
}

}  // namespace detail
}  // namespace gm
