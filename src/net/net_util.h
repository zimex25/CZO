// CZO Engine — wewnętrzne pomocnicze funkcje modułu net (niezależne od src/html).
#pragma once
#include <cstdint>
#include <string>
#include <string_view>

namespace gm {
namespace netutil {

inline char lowerChar(char c) { return (c >= 'A' && c <= 'Z') ? char(c + 32) : c; }
inline bool isAlnum(unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
inline bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; }

std::string toLower(std::string_view s);
std::string_view trim(std::string_view s);
bool iequals(std::string_view a, std::string_view b);
bool startsWith(std::string_view s, std::string_view p);
bool endsWith(std::string_view s, std::string_view p);

struct UrlParts {
    std::string scheme;   // małe litery, bez ":"
    std::string host;     // małe litery, bez portu, bez [] dla IPv6
    int port = 0;         // 0 = domyślny
    std::string path;     // ścieżka z zapytaniem, zaczyna się od "/"
    bool ok = false;
};
UrlParts parseUrl(std::string_view url);
std::string hostOf(std::string_view url);
/// Względny -> bezwzględny (uproszczony RFC 3986, na potrzeby nagłówka Location).
std::string resolveRelative(const std::string& base, const std::string& rel);

/// Domena bazowa (rejestrowalna): www.sport.wp.pl -> wp.pl, a.b.com.pl -> b.com.pl, adresy IP bez zmian.
std::string baseDomain(std::string_view host);
/// Czy domena jest (w przybliżeniu) sufiksem publicznym: "pl", "com.pl", "co.uk", "github.io"...
bool isPublicSuffix(std::string_view domain);
/// host == domain lub host kończy się na "." + domain
bool domainMatch(std::string_view host, std::string_view domain);
bool isIpAddress(std::string_view host);

/// Daty: RFC 822/1123/850, asctime, format ciasteczek, ISO 8601. Zwraca unix s lub -1.
int64_t parseDate(std::string_view s);
int64_t daysFromCivil(int64_t y, unsigned m, unsigned d);

void appendUtf8(std::string& out, uint32_t cp);

}  // namespace netutil
}  // namespace gm
