// CZO — narzędzia wspólne dla warstwy aplikacji (Windows).
#pragma once
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace app {

/// Minimalny inteligentny wskaźnik COM (AddRef/Release).
template <class T>
class Com {
public:
    Com() = default;
    ~Com() { reset(); }
    Com(const Com& o) : p_(o.p_) { if (p_) p_->AddRef(); }
    Com(Com&& o) noexcept : p_(o.p_) { o.p_ = nullptr; }
    Com& operator=(const Com& o) {
        if (o.p_) o.p_->AddRef();
        reset();
        p_ = o.p_;
        return *this;
    }
    Com& operator=(Com&& o) noexcept {
        if (this != &o) { reset(); p_ = o.p_; o.p_ = nullptr; }
        return *this;
    }
    T* get() const { return p_; }
    T* operator->() const { return p_; }
    T** put() { reset(); return &p_; }
    explicit operator bool() const { return p_ != nullptr; }
    void reset() { if (p_) { p_->Release(); p_ = nullptr; } }
    /// Przejmuje istniejącą referencję (bez AddRef).
    void attach(T* x) { reset(); p_ = x; }
    /// Dzieli referencję (z AddRef).
    void share(T* x) { if (x) x->AddRef(); reset(); p_ = x; }
private:
    T* p_ = nullptr;
};

// ---------------------------------------------------------------- tekst
std::wstring widen(const std::string& utf8);
std::string narrow(const std::wstring& w);
std::string narrow(const wchar_t* w, size_t n);
bool startsWith(const std::string& s, const char* prefix);
bool endsWith(const std::string& s, const char* suffix);
std::string lower(std::string s);
std::vector<std::string> split(const std::string& s, char sep);
std::string replaceAll(std::string s, const std::string& from, const std::string& to);
/// Parsuje "a=1&b=x+y" (urlDecode, '+' jako spacja).
std::map<std::string, std::string> parseQuery(const std::string& q);
std::string jsonEscape(const std::string& s);
std::string formatCount(uint64_t n);   // "12 345"

// ---------------------------------------------------------------- URL
std::string hostOf(const std::string& url);
std::string schemeOf(const std::string& url);
/// Ujednolica adresy czo:// (bez końcowego "/" po nazwie strony, małe litery).
std::string normalizeInternalUrl(const std::string& url);
bool isLikelyUrl(const std::string& text);

// ---------------------------------------------------------------- pliki i czas
std::wstring dataDir();                  // %LOCALAPPDATA%\CZO (tworzony)
std::wstring downloadsDir();
bool readFile(const std::wstring& path, std::string& out);
bool writeFileAtomic(const std::wstring& path, const std::string& data);
/// Tryb diagnostyczny (wiersz poleceń): CZO.exe <url> --zrzut=plik.png [--czekaj=s] [--strony=n] [--js]
/// Okno otwiera się poza ekranem w karcie prywatnej, a do PNG trafia WYŁĄCZNIE zawartość okna CZO.
struct ShotConfig {
    std::wstring png;       // pusty = tryb wyłączony; kolejne strony: plik_1.png, plik_2.png...
    int waitMs = 12000;
    int pages = 3;
    bool forceJs = false;
};
ShotConfig& shotConfig();
/// Zapisuje zawartość okna (PrintWindow, PW_RENDERFULLCONTENT) jako PNG przez WIC.
bool saveWindowPng(HWND hwnd, const std::wstring& path);
/// Znacznik „Mark of the Web” (strumień Zone.Identifier, strefa Internet): Windows SmartScreen, Office
/// (Widok chroniony) i antywirus traktują wtedy pobrany plik jako pochodzący z internetu.
bool writeMarkOfTheWeb(const std::wstring& path, const std::string& hostUrl, const std::string& referrerUrl);
/// Usuwa z adresu parametry śledzące (utm_*, fbclid, gclid, msclkid, mc_eid, ...).
std::string stripTrackingParams(const std::string& url);
/// Adres do pokazania w pasku: domeny mieszające alfabety (np. cyrylicę udającą łacinę) jako punycode xn--.
std::string safeDisplayUrl(const std::string& url);
bool appendFile(const std::wstring& path, const std::string& data);
int64_t fileAgeSeconds(const std::wstring& path);   // -1 gdy brak pliku
int64_t unixNow();
uint64_t tickMs();

// ---------------------------------------------------------------- system
void openExternal(const std::string& url);   // ShellExecute w domyślnej przeglądarce
void copyToClipboard(HWND hwnd, const std::string& utf8);
bool systemPrefersDark();

}  // namespace app
