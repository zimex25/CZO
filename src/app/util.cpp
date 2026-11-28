// CZO — narzędzia wspólne.
#include "app/win.h"
#include "app/util.h"

#include <shellapi.h>
#include <wincodec.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <cstdio>
#include <ctime>
#include <algorithm>
#include <cstring>

#include "gm/html.h"

namespace app {

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n > 0 ? n : 0, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

std::string narrow(const wchar_t* w, size_t len) {
    if (!w || !len) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w, (int)len, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n : 0, '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w, (int)len, &s[0], n, nullptr, nullptr);
    return s;
}

std::string narrow(const std::wstring& w) { return narrow(w.data(), w.size()); }

bool startsWith(const std::string& s, const char* p) {
    size_t n = strlen(p);
    return s.size() >= n && s.compare(0, n, p) == 0;
}

bool endsWith(const std::string& s, const char* p) {
    size_t n = strlen(p);
    return s.size() >= n && s.compare(s.size() - n, n, p) == 0;
}

std::string lower(std::string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i <= s.size()) {
        size_t j = s.find(sep, i);
        if (j == std::string::npos) j = s.size();
        out.push_back(s.substr(i, j - i));
        i = j + 1;
    }
    return out;
}

std::string replaceAll(std::string s, const std::string& from, const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

std::map<std::string, std::string> parseQuery(const std::string& q) {
    std::map<std::string, std::string> out;
    for (auto& part : split(q, '&')) {
        if (part.empty()) continue;
        size_t eq = part.find('=');
        std::string k = eq == std::string::npos ? part : part.substr(0, eq);
        std::string v = eq == std::string::npos ? "" : part.substr(eq + 1);
        for (auto& c : k) if (c == '+') c = ' ';
        for (auto& c : v) if (c == '+') c = ' ';
        out[gm::urlDecode(k)] = gm::urlDecode(v);
    }
    return out;
}

std::string jsonEscape(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) {
                    char b[8];
                    snprintf(b, sizeof b, "\\u%04x", c);
                    o += b;
                } else {
                    o += char(c);
                }
        }
    }
    return o;
}

std::string formatCount(uint64_t n) {
    std::string s = std::to_string(n), o;
    int cnt = 0;
    for (int i = (int)s.size() - 1; i >= 0; --i) {
        o.insert(o.begin(), s[i]);
        if (++cnt % 3 == 0 && i > 0) o.insert(o.begin(), ' ');
    }
    return o;
}

std::string hostOf(const std::string& url) {
    gm::Url u;
    if (gm::Url::parse(url, u) && u.isHttp()) return u.host;
    return {};
}

std::string normalizeInternalUrl(const std::string& url) {
    // "czo://start/" -> "czo://start", "czo://settings/#kafelki" -> "czo://settings#kafelki"
    if (lower(url.substr(0, 6)) != "czo://") return url;
    size_t end = url.find_first_of("?#");
    std::string head = url.substr(0, end == std::string::npos ? url.size() : end);
    std::string tail = end == std::string::npos ? "" : url.substr(end);
    if (head.size() > 6 && head.back() == '/' && head.find('/', 6) == head.size() - 1) head.pop_back();
    return lower(head) + tail;
}

std::string schemeOf(const std::string& url) {
    size_t p = url.find(':');
    if (p == std::string::npos) return {};
    return lower(url.substr(0, p));
}

bool isLikelyUrl(const std::string& t0) {
    std::string t = gm::trim(t0);
    if (t.empty() || t.find(' ') != std::string::npos) return false;
    std::string l = lower(t);
    if (startsWith(l, "http://") || startsWith(l, "https://") || startsWith(l, "czo://") ||
        startsWith(l, "file:") || startsWith(l, "about:") || startsWith(l, "data:"))
        return true;
    if (startsWith(l, "localhost")) return true;
    // domena: zawiera kropkę, ostatnia część to litery (TLD >= 2)
    std::string hostPart = l.substr(0, l.find_first_of("/?#"));
    size_t colon = hostPart.find(':');
    if (colon != std::string::npos) hostPart = hostPart.substr(0, colon);
    size_t dot = hostPart.rfind('.');
    if (dot == std::string::npos || dot == 0 || dot + 2 > hostPart.size()) return false;
    std::string tld = hostPart.substr(dot + 1);
    bool allDigits = true;
    for (char c : hostPart) if (!((c >= '0' && c <= '9') || c == '.')) allDigits = false;
    if (allDigits) return true;  // adres IP
    for (char c : tld) if (!((c >= 'a' && c <= 'z') || (unsigned char)c >= 0x80)) return false;
    return tld.size() >= 2;
}

std::wstring dataDir() {
    static std::wstring dir;
    if (!dir.empty()) return dir;
    wchar_t* p = nullptr;
    std::wstring base;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) && p) base = p;
    if (p) CoTaskMemFree(p);
    if (base.empty()) {
        wchar_t buf[MAX_PATH];
        DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
        base = (n && n < MAX_PATH) ? buf : L".";
    }
    dir = base + L"\\CZO";
    CreateDirectoryW(dir.c_str(), nullptr);
    CreateDirectoryW((dir + L"\\lists").c_str(), nullptr);
    return dir;
}

std::wstring downloadsDir() {
    wchar_t* p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &p)) && p) out = p;
    if (p) CoTaskMemFree(p);
    return out;
}

bool readFile(const std::wstring& path, std::string& out) {
    out.clear();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart > (1LL << 30)) { CloseHandle(h); return false; }
    out.resize((size_t)sz.QuadPart);
    DWORD got = 0;
    size_t done = 0;
    while (done < out.size()) {
        DWORD chunk = (DWORD)std::min<size_t>(out.size() - done, 1u << 24);
        if (!ReadFile(h, &out[done], chunk, &got, nullptr) || got == 0) break;
        done += got;
    }
    out.resize(done);
    CloseHandle(h);
    return true;
}

static bool writeAll(HANDLE h, const std::string& data) {
    size_t done = 0;
    while (done < data.size()) {
        DWORD w = 0;
        DWORD chunk = (DWORD)std::min<size_t>(data.size() - done, 1u << 24);
        if (!WriteFile(h, data.data() + done, chunk, &w, nullptr) || w == 0) return false;
        done += w;
    }
    return true;
}

bool writeFileAtomic(const std::wstring& path, const std::string& data) {
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = writeAll(h, data);
    CloseHandle(h);
    if (!ok) { DeleteFileW(tmp.c_str()); return false; }
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

bool appendFile(const std::wstring& path, const std::string& data) {
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = writeAll(h, data);
    CloseHandle(h);
    return ok;
}

int64_t fileAgeSeconds(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) return -1;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER a, b;
    a.LowPart = fa.ftLastWriteTime.dwLowDateTime; a.HighPart = fa.ftLastWriteTime.dwHighDateTime;
    b.LowPart = now.dwLowDateTime; b.HighPart = now.dwHighDateTime;
    if (b.QuadPart < a.QuadPart) return 0;
    return (int64_t)((b.QuadPart - a.QuadPart) / 10000000ULL);
}

int64_t unixNow() { return (int64_t)time(nullptr); }
uint64_t tickMs() { return GetTickCount64(); }

void openExternal(const std::string& url) {
    std::string l = lower(url);
    // Tylko adresy http(s) — nie uruchamiamy dowolnych programów.
    if (!startsWith(l, "http://") && !startsWith(l, "https://")) return;
    ShellExecuteW(nullptr, L"open", widen(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void copyToClipboard(HWND hwnd, const std::string& utf8) {
    std::wstring w = widen(utf8);
    if (!OpenClipboard(hwnd)) return;
    EmptyClipboard();
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t));
    if (mem) {
        void* p = GlobalLock(mem);
        if (p) {
            memcpy(p, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
            GlobalUnlock(mem);
            if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
}

bool systemPrefersDark() {
    DWORD v = 1, sz = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS)
        return v == 0;
    return false;
}

// ---------------------------------------------------------------- ochrona prywatności i przed phishingiem

bool writeMarkOfTheWeb(const std::wstring& path, const std::string& hostUrl, const std::string& referrerUrl) {
    auto clean = [](std::string u) {   // bez danych logowania i znaków nowej linii
        for (auto& ch : u) if (ch == '\r' || ch == '\n') ch = ' ';
        size_t at = u.find('@'), sch = u.find("://");
        if (sch != std::string::npos && at != std::string::npos && at < u.find('/', sch + 3)) u.erase(sch + 3, at - sch - 2);
        return u;
    };
    std::string data = "[ZoneTransfer]\r\nZoneId=3\r\n";
    if (!referrerUrl.empty() && startsWith(referrerUrl, "http")) data += "ReferrerUrl=" + clean(referrerUrl) + "\r\n";
    if (!hostUrl.empty() && startsWith(hostUrl, "http")) data += "HostUrl=" + clean(hostUrl) + "\r\n";
    std::wstring ads = path + L":Zone.Identifier";
    HANDLE h = CreateFileW(ads.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;   // np. FAT32/exFAT bez strumieni NTFS
    DWORD w = 0;
    bool ok = WriteFile(h, data.data(), (DWORD)data.size(), &w, nullptr) && w == data.size();
    CloseHandle(h);
    return ok;
}

std::string stripTrackingParams(const std::string& url) {
    size_t q = url.find('?');
    if (q == std::string::npos) return url;
    size_t hash = url.find('#', q);
    std::string query = url.substr(q + 1, hash == std::string::npos ? std::string::npos : hash - q - 1);
    static const char* exact[] = {"fbclid", "gclid", "gclsrc", "dclid", "gbraid", "wbraid", "msclkid", "mc_eid", "mc_cid",
                                  "yclid", "igshid", "twclid", "ttclid", "li_fat_id", "_hsenc", "_hsmi", "mkt_tok",
                                  "oly_anon_id", "oly_enc_id", "vero_id", "srsltid", "_ga", "_gl", "s_cid", "ef_id",
                                  "epik", "rb_clickid", "wickedid", "irclickid", "ncid", "cmpid", "ref_src"};
    std::string out;
    size_t i = 0;
    bool removed = false;
    while (i <= query.size()) {
        size_t a = query.find('&', i);
        if (a == std::string::npos) a = query.size();
        std::string kv = query.substr(i, a - i);
        std::string key = lower(kv.substr(0, kv.find('=')));
        bool drop = startsWith(key, "utm_") || startsWith(key, "pk_") || startsWith(key, "mtm_");
        for (auto e : exact) if (key == e) drop = true;
        if (drop) removed = true;
        else if (!kv.empty()) { if (!out.empty()) out += '&'; out += kv; }
        i = a + 1;
    }
    if (!removed) return url;
    std::string r = url.substr(0, q);
    if (!out.empty()) r += "?" + out;
    if (hash != std::string::npos) r += url.substr(hash);
    return r;
}

std::string safeDisplayUrl(const std::string& url) {
    size_t sch = url.find("://");
    if (sch == std::string::npos) return url;
    size_t hs = sch + 3;
    size_t he = url.find_first_of("/?#", hs);
    if (he == std::string::npos) he = url.size();
    std::string host = url.substr(hs, he - hs);
    size_t at = host.rfind('@');
    std::string prefix;
    if (at != std::string::npos) { prefix = host.substr(0, at + 1); host = host.substr(at + 1); }
    size_t colon = host.rfind(':');
    std::string port;
    if (colon != std::string::npos && host.find(']') == std::string::npos) { port = host.substr(colon); host = host.substr(0, colon); }
    bool nonAscii = false;
    for (unsigned char ch : host) if (ch >= 0x80) nonAscii = true;
    if (!nonAscii) return url;
    std::wstring wh = widen(host);
    bool latin = false, other = false;
    for (wchar_t ch : wh) {
        if ((ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z')) latin = true;
        else if ((ch >= 0x0370 && ch <= 0x03FF) || (ch >= 0x0400 && ch <= 0x052F) || (ch >= 0x0530 && ch <= 0x058F) ||
                 (ch >= 0x13A0 && ch <= 0x13FF) || (ch >= 0xFF00 && ch <= 0xFFEF) || ch == 0x0131 || ch == 0x0261)
            other = true;   // grecki, cyrylica, ormiański, czirokeski, pełna szerokość, ı, ɡ — typowe homografy
    }
    // Same polskie/łacińskie znaki (np. żółw.pl) pokazujemy normalnie; mieszanka lub cyrylica w domenie z łacińską
    // domeną najwyższego poziomu -> punycode, żeby „аррlе.com” nie udawało „apple.com”.
    size_t dot = wh.rfind(L'.');
    bool tldLatin = dot != std::wstring::npos;
    if (tldLatin) for (size_t k = dot + 1; k < wh.size(); ++k) if (wh[k] >= 0x80) tldLatin = false;
    if (!other || (!latin && !tldLatin)) return url;
    wchar_t buf[512];
    int n = IdnToAscii(0, wh.c_str(), (int)wh.size(), buf, 512);
    if (n <= 0) return url;
    return url.substr(0, hs) + prefix + narrow(std::wstring(buf, (size_t)n)) + port + url.substr(he);
}

// ---------------------------------------------------------------- tryb diagnostyczny --zrzut
ShotConfig& shotConfig() {
    static ShotConfig c;
    return c;
}

bool saveWindowPng(HWND hwnd, const std::wstring& path) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return false;
    HDC wdc = GetDC(hwnd);
    HDC mem = CreateCompatibleDC(wdc);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(wdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mem, bmp);
    BOOL ok = PrintWindow(hwnd, mem, PW_CLIENTONLY | 2 /*PW_RENDERFULLCONTENT*/);
    SelectObject(mem, old);
    DeleteDC(mem);
    ReleaseDC(hwnd, wdc);
    bool saved = false;
    if (ok && bits) {
        IWICImagingFactory* f = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) {
            IWICStream* st = nullptr;
            IWICBitmapEncoder* enc = nullptr;
            IWICBitmapFrameEncode* fr = nullptr;
            if (SUCCEEDED(f->CreateStream(&st)) && SUCCEEDED(st->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
                SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
                SUCCEEDED(enc->Initialize(st, WICBitmapEncoderNoCache)) && SUCCEEDED(enc->CreateNewFrame(&fr, nullptr)) &&
                SUCCEEDED(fr->Initialize(nullptr)) && SUCCEEDED(fr->SetSize((UINT)w, (UINT)h))) {
                WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGR;
                fr->SetPixelFormat(&pf);
                saved = SUCCEEDED(fr->WritePixels((UINT)h, (UINT)w * 4, (UINT)w * 4 * h, (BYTE*)bits)) &&
                        SUCCEEDED(fr->Commit()) && SUCCEEDED(enc->Commit());
            }
            if (fr) fr->Release();
            if (enc) enc->Release();
            if (st) st->Release();
            f->Release();
        }
    }
    DeleteObject(bmp);
    return saved;
}

}  // namespace app