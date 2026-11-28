// CZO Engine — konwersja kodowań znaków do UTF-8 i wykrywanie kodowania (BOM, <meta charset>, heurystyka).
#include "gm/html.h"
#include "html_internal.h"

#include <cstdint>
#include <cstring>
#include <string_view>

namespace gm {

using namespace detail;

namespace {

// Wygenerowane z tabel kodowych (Python codecs). Zakres 0x80..0xFF.
static const uint16_t kIso8859_2[128] = {
    0x0080, 0x0081, 0x0082, 0x0083, 0x0084, 0x0085, 0x0086, 0x0087,
    0x0088, 0x0089, 0x008A, 0x008B, 0x008C, 0x008D, 0x008E, 0x008F,
    0x0090, 0x0091, 0x0092, 0x0093, 0x0094, 0x0095, 0x0096, 0x0097,
    0x0098, 0x0099, 0x009A, 0x009B, 0x009C, 0x009D, 0x009E, 0x009F,
    0x00A0, 0x0104, 0x02D8, 0x0141, 0x00A4, 0x013D, 0x015A, 0x00A7,
    0x00A8, 0x0160, 0x015E, 0x0164, 0x0179, 0x00AD, 0x017D, 0x017B,
    0x00B0, 0x0105, 0x02DB, 0x0142, 0x00B4, 0x013E, 0x015B, 0x02C7,
    0x00B8, 0x0161, 0x015F, 0x0165, 0x017A, 0x02DD, 0x017E, 0x017C,
    0x0154, 0x00C1, 0x00C2, 0x0102, 0x00C4, 0x0139, 0x0106, 0x00C7,
    0x010C, 0x00C9, 0x0118, 0x00CB, 0x011A, 0x00CD, 0x00CE, 0x010E,
    0x0110, 0x0143, 0x0147, 0x00D3, 0x00D4, 0x0150, 0x00D6, 0x00D7,
    0x0158, 0x016E, 0x00DA, 0x0170, 0x00DC, 0x00DD, 0x0162, 0x00DF,
    0x0155, 0x00E1, 0x00E2, 0x0103, 0x00E4, 0x013A, 0x0107, 0x00E7,
    0x010D, 0x00E9, 0x0119, 0x00EB, 0x011B, 0x00ED, 0x00EE, 0x010F,
    0x0111, 0x0144, 0x0148, 0x00F3, 0x00F4, 0x0151, 0x00F6, 0x00F7,
    0x0159, 0x016F, 0x00FA, 0x0171, 0x00FC, 0x00FD, 0x0163, 0x02D9,
};
static const uint16_t kWin1250[128] = {
    0x20AC, 0xFFFD, 0x201A, 0xFFFD, 0x201E, 0x2026, 0x2020, 0x2021,
    0xFFFD, 0x2030, 0x0160, 0x2039, 0x015A, 0x0164, 0x017D, 0x0179,
    0xFFFD, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0xFFFD, 0x2122, 0x0161, 0x203A, 0x015B, 0x0165, 0x017E, 0x017A,
    0x00A0, 0x02C7, 0x02D8, 0x0141, 0x00A4, 0x0104, 0x00A6, 0x00A7,
    0x00A8, 0x00A9, 0x015E, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x017B,
    0x00B0, 0x00B1, 0x02DB, 0x0142, 0x00B4, 0x00B5, 0x00B6, 0x00B7,
    0x00B8, 0x0105, 0x015F, 0x00BB, 0x013D, 0x02DD, 0x013E, 0x017C,
    0x0154, 0x00C1, 0x00C2, 0x0102, 0x00C4, 0x0139, 0x0106, 0x00C7,
    0x010C, 0x00C9, 0x0118, 0x00CB, 0x011A, 0x00CD, 0x00CE, 0x010E,
    0x0110, 0x0143, 0x0147, 0x00D3, 0x00D4, 0x0150, 0x00D6, 0x00D7,
    0x0158, 0x016E, 0x00DA, 0x0170, 0x00DC, 0x00DD, 0x0162, 0x00DF,
    0x0155, 0x00E1, 0x00E2, 0x0103, 0x00E4, 0x013A, 0x0107, 0x00E7,
    0x010D, 0x00E9, 0x0119, 0x00EB, 0x011B, 0x00ED, 0x00EE, 0x010F,
    0x0111, 0x0144, 0x0148, 0x00F3, 0x00F4, 0x0151, 0x00F6, 0x00F7,
    0x0159, 0x016F, 0x00FA, 0x0171, 0x00FC, 0x00FD, 0x0163, 0x02D9,
};
static const uint16_t kWin1252[128] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
    0x00A0, 0x00A1, 0x00A2, 0x00A3, 0x00A4, 0x00A5, 0x00A6, 0x00A7,
    0x00A8, 0x00A9, 0x00AA, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x00AF,
    0x00B0, 0x00B1, 0x00B2, 0x00B3, 0x00B4, 0x00B5, 0x00B6, 0x00B7,
    0x00B8, 0x00B9, 0x00BA, 0x00BB, 0x00BC, 0x00BD, 0x00BE, 0x00BF,
    0x00C0, 0x00C1, 0x00C2, 0x00C3, 0x00C4, 0x00C5, 0x00C6, 0x00C7,
    0x00C8, 0x00C9, 0x00CA, 0x00CB, 0x00CC, 0x00CD, 0x00CE, 0x00CF,
    0x00D0, 0x00D1, 0x00D2, 0x00D3, 0x00D4, 0x00D5, 0x00D6, 0x00D7,
    0x00D8, 0x00D9, 0x00DA, 0x00DB, 0x00DC, 0x00DD, 0x00DE, 0x00DF,
    0x00E0, 0x00E1, 0x00E2, 0x00E3, 0x00E4, 0x00E5, 0x00E6, 0x00E7,
    0x00E8, 0x00E9, 0x00EA, 0x00EB, 0x00EC, 0x00ED, 0x00EE, 0x00EF,
    0x00F0, 0x00F1, 0x00F2, 0x00F3, 0x00F4, 0x00F5, 0x00F6, 0x00F7,
    0x00F8, 0x00F9, 0x00FA, 0x00FB, 0x00FC, 0x00FD, 0x00FE, 0x00FF,
};

void decodeSingleByte(const std::string& in, size_t start, const uint16_t* table, std::string& out) {
    out.reserve(out.size() + (in.size() - start) + (in.size() - start) / 8);
    const unsigned char* p = (const unsigned char*)in.data() + start;
    const unsigned char* e = (const unsigned char*)in.data() + in.size();
    while (p < e) {
        // szybka ścieżka dla ASCII
        const unsigned char* q = p;
        while (q < e && *q < 0x80) q++;
        if (q > p) out.append((const char*)p, q - p);
        p = q;
        if (p >= e) break;
        uint32_t cp = table ? table[*p - 0x80] : *p;
        if (cp == 0xFFFD) cp = *p;  // niezdefiniowane bajty -> znaki sterujące C1 (jak WHATWG)
        appendUtf8(out, cp);
        p++;
    }
}

void decodeUtf16(const std::string& in, size_t start, bool bigEndian, std::string& out) {
    out.reserve(out.size() + in.size());
    size_t n = in.size();
    auto unit = [&](size_t i) -> uint32_t {
        unsigned char a = (unsigned char)in[i], b = (unsigned char)in[i + 1];
        return bigEndian ? (uint32_t(a) << 8 | b) : (uint32_t(b) << 8 | a);
    };
    size_t i = start;
    while (i + 1 < n) {
        uint32_t u = unit(i);
        i += 2;
        if (u >= 0xD800 && u <= 0xDBFF) {
            if (i + 1 < n) {
                uint32_t l = unit(i);
                if (l >= 0xDC00 && l <= 0xDFFF) {
                    i += 2;
                    appendUtf8(out, 0x10000 + ((u - 0xD800) << 10) + (l - 0xDC00));
                    continue;
                }
            }
            appendUtf8(out, 0xFFFD);
        } else if (u >= 0xDC00 && u <= 0xDFFF) {
            appendUtf8(out, 0xFFFD);
        } else {
            appendUtf8(out, u);
        }
    }
    if (i < n) appendUtf8(out, 0xFFFD);
}

/// Sprawdza poprawność UTF-8; zwraca liczbę błędów (do limitu) i ustawia hasNonAscii.
size_t countUtf8Errors(const std::string& s, size_t start, bool& hasNonAscii, size_t limit) {
    hasNonAscii = false;
    size_t errors = 0;
    const unsigned char* p = (const unsigned char*)s.data() + start;
    const unsigned char* e = (const unsigned char*)s.data() + s.size();
    while (p < e) {
        unsigned char c = *p;
        if (c < 0x80) { p++; continue; }
        hasNonAscii = true;
        int len = 0;
        uint32_t min = 0;
        if (c >= 0xC2 && c <= 0xDF) { len = 2; min = 0x80; }
        else if (c >= 0xE0 && c <= 0xEF) { len = 3; min = 0x800; }
        else if (c >= 0xF0 && c <= 0xF4) { len = 4; min = 0x10000; }
        if (len == 0) { errors++; p++; if (errors >= limit) return errors; continue; }
        if (e - p < len) {
            // ucięta sekwencja na samym końcu (np. przy częściowym pobraniu) — nie licz jako błąd
            break;
        }
        uint32_t cp = c & (0xFF >> (len + 1));
        bool ok = true;
        for (int k = 1; k < len; k++) {
            if ((p[k] & 0xC0) != 0x80) { ok = false; break; }
            cp = (cp << 6) | (p[k] & 0x3F);
        }
        if (ok && (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))) ok = false;
        if (!ok) { errors++; p++; if (errors >= limit) return errors; continue; }
        p += len;
    }
    return errors;
}

/// Kopiuje UTF-8, zamieniając niepoprawne sekwencje na U+FFFD.
void sanitizeUtf8(const std::string& in, size_t start, std::string& out) {
    bool dummy;
    if (countUtf8Errors(in, start, dummy, 1) == 0) {
        out.append(in, start, std::string::npos);
        return;
    }
    out.reserve(in.size());
    const unsigned char* p = (const unsigned char*)in.data() + start;
    const unsigned char* e = (const unsigned char*)in.data() + in.size();
    while (p < e) {
        unsigned char c = *p;
        if (c < 0x80) { out.push_back((char)c); p++; continue; }
        int len = 0;
        uint32_t min = 0;
        if (c >= 0xC2 && c <= 0xDF) { len = 2; min = 0x80; }
        else if (c >= 0xE0 && c <= 0xEF) { len = 3; min = 0x800; }
        else if (c >= 0xF0 && c <= 0xF4) { len = 4; min = 0x10000; }
        bool ok = len > 0 && e - p >= len;
        uint32_t cp = 0;
        if (ok) {
            cp = c & (0xFF >> (len + 1));
            for (int k = 1; k < len; k++) {
                if ((p[k] & 0xC0) != 0x80) { ok = false; break; }
                cp = (cp << 6) | (p[k] & 0x3F);
            }
            if (ok && (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))) ok = false;
        }
        if (ok) { out.append((const char*)p, len); p += len; }
        else { appendUtf8(out, 0xFFFD); p++; }
    }
}

/// Szuka wartości atrybutu w tagu (fragment od '<meta' do '>'), nazwy porównywane bez wielkości liter.
bool findAttrInTag(std::string_view tag, std::string_view name, std::string_view& value) {
    size_t i = 0, n = tag.size();
    // pomiń nazwę tagu
    while (i < n && !isAsciiWs(tag[i]) && tag[i] != '/' && tag[i] != '>') i++;
    while (i < n) {
        while (i < n && (isAsciiWs(tag[i]) || tag[i] == '/')) i++;
        if (i >= n || tag[i] == '>') break;
        size_t ns = i;
        while (i < n && !isAsciiWs(tag[i]) && tag[i] != '=' && tag[i] != '>' && tag[i] != '/') i++;
        std::string_view an = tag.substr(ns, i - ns);
        while (i < n && isAsciiWs(tag[i])) i++;
        std::string_view av;
        if (i < n && tag[i] == '=') {
            i++;
            while (i < n && isAsciiWs(tag[i])) i++;
            if (i < n && (tag[i] == '"' || tag[i] == '\'')) {
                char q = tag[i++];
                size_t vs = i;
                while (i < n && tag[i] != q) i++;
                av = tag.substr(vs, i - vs);
                if (i < n) i++;
            } else {
                size_t vs = i;
                while (i < n && !isAsciiWs(tag[i]) && tag[i] != '>') i++;
                av = tag.substr(vs, i - vs);
            }
        }
        if (iequals(an, name)) { value = av; return true; }
    }
    return false;
}

/// Wyciąga "charset=xxx" z wartości Content-Type.
std::string charsetFromContentType(std::string_view ct) {
    size_t n = ct.size();
    for (size_t i = 0; i + 7 <= n; i++) {
        if (iequals(ct.substr(i, 7), "charset")) {
            size_t j = i + 7;
            while (j < n && isAsciiWs(ct[j])) j++;
            if (j >= n || ct[j] != '=') continue;
            j++;
            while (j < n && isAsciiWs(ct[j])) j++;
            char q = 0;
            if (j < n && (ct[j] == '"' || ct[j] == '\'')) q = ct[j++];
            size_t s = j;
            while (j < n && (q ? ct[j] != q : !(isAsciiWs(ct[j]) || ct[j] == ';'))) j++;
            return std::string(ct.substr(s, j - s));
        }
    }
    return std::string();
}

/// Sniffing <meta charset> / <meta http-equiv=content-type> w pierwszych 2 KB (ASCII-kompatybilne).
std::string sniffMetaCharset(const std::string& bytes, size_t start) {
    size_t limit = std::min(bytes.size(), start + 2048);
    std::string_view s(bytes.data() + start, limit - start);
    size_t i = 0;
    while (i < s.size()) {
        size_t lt = s.find('<', i);
        if (lt == std::string_view::npos) break;
        if (s.compare(lt, 4, "<!--") == 0) {
            size_t end = s.find("-->", lt + 4);
            if (end == std::string_view::npos) break;
            i = end + 3;
            continue;
        }
        if (lt + 5 < s.size() && iequals(s.substr(lt + 1, 4), "meta") &&
            (isAsciiWs(s[lt + 5]) || s[lt + 5] == '/')) {
            size_t gt = s.find('>', lt);
            if (gt == std::string_view::npos) gt = s.size();
            std::string_view tag = s.substr(lt + 1, gt - lt - 1);
            std::string_view v;
            if (findAttrInTag(tag, "charset", v)) {
                std::string c = canonicalCharset(trim(std::string(v)));
                if (!c.empty()) return c;
            }
            std::string_view he, content;
            if (findAttrInTag(tag, "http-equiv", he) && iequals(trim(std::string(he)), "content-type") &&
                findAttrInTag(tag, "content", content)) {
                std::string c = canonicalCharset(charsetFromContentType(content));
                if (!c.empty()) return c;
            }
            i = gt;
            continue;
        }
        i = lt + 1;
    }
    return std::string();
}

}  // namespace

namespace detail {

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
    if (cp < 0x80) {
        out.push_back((char)cp);
    } else if (cp < 0x800) {
        out.push_back((char)(0xC0 | (cp >> 6)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back((char)(0xE0 | (cp >> 12)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else {
        out.push_back((char)(0xF0 | (cp >> 18)));
        out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    }
}

std::string canonicalCharset(std::string_view labelIn) {
    std::string l;
    l.reserve(labelIn.size());
    for (char c : labelIn) {
        if (isAsciiWs(c) || c == '"' || c == '\'') continue;
        l.push_back(lowerAscii(c));
    }
    if (l.empty()) return l;
    static const struct { const char* label; const char* canon; } kAliases[] = {
        {"utf-8", "utf-8"}, {"utf8", "utf-8"}, {"unicode-1-1-utf-8", "utf-8"}, {"x-unicode20utf8", "utf-8"},
        {"unicode20utf8", "utf-8"},
        {"iso-8859-1", "windows-1252"}, {"iso8859-1", "windows-1252"}, {"iso_8859-1", "windows-1252"},
        {"iso88591", "windows-1252"}, {"latin1", "windows-1252"}, {"l1", "windows-1252"},
        {"us-ascii", "windows-1252"}, {"ascii", "windows-1252"}, {"cp819", "windows-1252"},
        {"ibm819", "windows-1252"}, {"iso-ir-100", "windows-1252"}, {"csisolatin1", "windows-1252"},
        {"iso_8859-1:1987", "windows-1252"}, {"windows-1252", "windows-1252"}, {"cp1252", "windows-1252"},
        {"x-cp1252", "windows-1252"}, {"ansi_x3.4-1968", "windows-1252"},
        {"iso-8859-2", "iso-8859-2"}, {"iso8859-2", "iso-8859-2"}, {"iso_8859-2", "iso-8859-2"},
        {"iso88592", "iso-8859-2"}, {"latin2", "iso-8859-2"}, {"l2", "iso-8859-2"},
        {"iso-ir-101", "iso-8859-2"}, {"csisolatin2", "iso-8859-2"}, {"iso_8859-2:1987", "iso-8859-2"},
        {"windows-1250", "windows-1250"}, {"cp1250", "windows-1250"}, {"x-cp1250", "windows-1250"},
        {"win-1250", "windows-1250"}, {"win1250", "windows-1250"}, {"windows1250", "windows-1250"},
        {"utf-16le", "utf-16le"}, {"utf-16", "utf-16le"}, {"utf16", "utf-16le"}, {"ucs-2", "utf-16le"},
        {"unicode", "utf-16le"}, {"csunicode", "utf-16le"}, {"iso-10646-ucs-2", "utf-16le"},
        {"unicodefeff", "utf-16le"}, {"utf-16be", "utf-16be"}, {"unicodefffe", "utf-16be"},
    };
    for (auto& a : kAliases)
        if (l == a.label) return a.canon;
    return std::string();
}

}  // namespace detail

std::string decodeToUtf8(const std::string& bytes, const std::string& charsetHint, std::string* detected) {
    std::string enc;
    size_t start = 0;
    const unsigned char* b = (const unsigned char*)bytes.data();
    // 1. BOM ma pierwszeństwo (jak w WHATWG)
    if (bytes.size() >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF) { enc = "utf-8"; start = 3; }
    else if (bytes.size() >= 2 && b[0] == 0xFF && b[1] == 0xFE) { enc = "utf-16le"; start = 2; }
    else if (bytes.size() >= 2 && b[0] == 0xFE && b[1] == 0xFF) { enc = "utf-16be"; start = 2; }
    // 2. Nagłówek HTTP
    if (enc.empty() && !charsetHint.empty()) {
        enc = canonicalCharset(charsetHint);
        if (enc.empty()) enc = canonicalCharset(charsetFromContentType(charsetHint));
    }
    // 3. <meta charset>
    if (enc.empty()) {
        enc = sniffMetaCharset(bytes, 0);
        // meta deklarujące UTF-16 w dokumencie ASCII-kompatybilnym oznacza UTF-8 (WHATWG)
        if (enc == "utf-16le" || enc == "utf-16be") enc = "utf-8";
    }
    // 4. Heurystyka: poprawny UTF-8 -> UTF-8, inaczej windows-1250 (polskie strony)
    bool fromHeuristic = false;
    if (enc.empty()) {
        bool nonAscii = false;
        size_t errs = countUtf8Errors(bytes, start, nonAscii, 4);
        enc = errs > 0 ? "windows-1250" : "utf-8";
        fromHeuristic = true;
    } else if (enc == "utf-8" && start == 0 && charsetHint.empty()) {
        // meta mówi utf-8, ale treść ewidentnie nie jest UTF-8 — częsty błąd na starych stronach
        bool nonAscii = false;
        size_t errs = countUtf8Errors(bytes, 0, nonAscii, 64);
        if (errs >= 64) enc = "windows-1250";
    }
    (void)fromHeuristic;

    std::string out;
    if (enc == "utf-8") sanitizeUtf8(bytes, start, out);
    else if (enc == "windows-1250") decodeSingleByte(bytes, start, kWin1250, out);
    else if (enc == "windows-1252") decodeSingleByte(bytes, start, kWin1252, out);
    else if (enc == "iso-8859-2") decodeSingleByte(bytes, start, kIso8859_2, out);
    else if (enc == "utf-16le") decodeUtf16(bytes, start, false, out);
    else if (enc == "utf-16be") decodeUtf16(bytes, start, true, out);
    else { enc = "utf-8"; sanitizeUtf8(bytes, start, out); }
    if (detected) *detected = enc;
    return out;
}

}  // namespace gm
