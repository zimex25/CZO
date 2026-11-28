// CZO Engine — pobieranie HTTP(S) przez WinHTTP (tylko Windows).
#include "gm/net.h"

#ifdef _WIN32

#include <windows.h>
#include <winhttp.h>

#include <algorithm>

#include "net_util.h"

#ifdef _MSC_VER
#pragma comment(lib, "winhttp.lib")
#endif

// Stałe z nowszych SDK (na wypadek starszych nagłówków).
#ifndef WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL
#define WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL 133
#endif
#ifndef WINHTTP_PROTOCOL_FLAG_HTTP2
#define WINHTTP_PROTOCOL_FLAG_HTTP2 0x1
#endif
#ifndef WINHTTP_OPTION_DECOMPRESSION
#define WINHTTP_OPTION_DECOMPRESSION 118
#endif
#ifndef WINHTTP_DECOMPRESSION_FLAG_GZIP
#define WINHTTP_DECOMPRESSION_FLAG_GZIP 0x00000001
#endif
#ifndef WINHTTP_DECOMPRESSION_FLAG_DEFLATE
#define WINHTTP_DECOMPRESSION_FLAG_DEFLATE 0x00000002
#endif
#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 0x00000800
#endif
#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3 0x00002000
#endif
#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif
#ifndef ERROR_WINHTTP_SECURE_FAILURE
#define ERROR_WINHTTP_SECURE_FAILURE 12175
#endif
#ifndef ERROR_WINHTTP_SECURE_FAILURE_REVOCATION_OFFLINE
#define ERROR_WINHTTP_SECURE_FAILURE_REVOCATION_OFFLINE 12057
#endif

namespace gm {
using namespace netutil;

namespace {

std::wstring toWide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), &w[0], n);
    return w;
}

std::string toUtf8(const wchar_t* w, size_t len) {
    if (!w || len == 0) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w, int(len), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return std::string();
    std::string s(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, int(len), &s[0], n, nullptr, nullptr);
    return s;
}

struct HInternet {
    HINTERNET h = nullptr;
    HInternet() = default;
    explicit HInternet(HINTERNET x) : h(x) {}
    ~HInternet() {
        if (h) WinHttpCloseHandle(h);
    }
    HInternet(const HInternet&) = delete;
    HInternet& operator=(const HInternet&) = delete;
    void reset(HINTERNET x) {
        if (h) WinHttpCloseHandle(h);
        h = x;
    }
    explicit operator bool() const { return h != nullptr; }
};

std::string errorMessage(DWORD err, DWORD secureFlags) {
    switch (err) {
        case ERROR_WINHTTP_NAME_NOT_RESOLVED:
            return "Nie można znaleźć serwera (błąd DNS). Sprawdź adres lub połączenie z internetem.";
        case ERROR_WINHTTP_CANNOT_CONNECT:
            return "Nie można połączyć się z serwerem. Sprawdź połączenie z internetem.";
        case ERROR_WINHTTP_CONNECTION_ERROR:
            return "Połączenie z serwerem zostało przerwane.";
        case ERROR_WINHTTP_TIMEOUT:
            return "Przekroczono czas oczekiwania na odpowiedź serwera.";
        case ERROR_WINHTTP_SECURE_FAILURE:
            if (secureFlags & WINHTTP_CALLBACK_STATUS_FLAG_CERT_DATE_INVALID)
                return "Certyfikat strony jest nieprawidłowy (wygasł lub jeszcze nie obowiązuje).";
            if (secureFlags & WINHTTP_CALLBACK_STATUS_FLAG_CERT_CN_INVALID)
                return "Certyfikat strony jest nieprawidłowy (wystawiony dla innej domeny).";
            if (secureFlags & WINHTTP_CALLBACK_STATUS_FLAG_INVALID_CA)
                return "Certyfikat strony jest nieprawidłowy (niezaufany wystawca).";
            if (secureFlags & WINHTTP_CALLBACK_STATUS_FLAG_CERT_REVOKED)
                return "Certyfikat strony jest nieprawidłowy (unieważniony).";
            return "Certyfikat strony jest nieprawidłowy. Połączenie nie jest bezpieczne.";
        case ERROR_WINHTTP_SECURE_CERT_DATE_INVALID:
            return "Certyfikat strony jest nieprawidłowy (wygasł lub jeszcze nie obowiązuje).";
        case ERROR_WINHTTP_SECURE_CERT_CN_INVALID:
            return "Certyfikat strony jest nieprawidłowy (wystawiony dla innej domeny).";
        case ERROR_WINHTTP_SECURE_INVALID_CA:
            return "Certyfikat strony jest nieprawidłowy (niezaufany wystawca).";
        case ERROR_WINHTTP_SECURE_CERT_REVOKED:
            return "Certyfikat strony jest nieprawidłowy (unieważniony).";
        case ERROR_WINHTTP_SECURE_INVALID_CERT:
        case ERROR_WINHTTP_SECURE_CERT_REV_FAILED:
        case ERROR_WINHTTP_SECURE_CERT_WRONG_USAGE:
            return "Certyfikat strony jest nieprawidłowy";
        case ERROR_WINHTTP_SECURE_CHANNEL_ERROR:
            return "Nie udało się nawiązać bezpiecznego połączenia (TLS).";
        case ERROR_WINHTTP_INVALID_URL:
        case ERROR_WINHTTP_UNRECOGNIZED_SCHEME:
            return "Nieprawidłowy adres.";
        case ERROR_WINHTTP_INVALID_SERVER_RESPONSE:
            return "Serwer zwrócił nieprawidłową odpowiedź.";
        case ERROR_WINHTTP_REDIRECT_FAILED:
            return "Nie udało się wykonać przekierowania.";
        case ERROR_WINHTTP_OPERATION_CANCELLED:
            return "Pobieranie zostało anulowane.";
        case ERROR_WINHTTP_CLIENT_AUTH_CERT_NEEDED:
            return "Serwer wymaga certyfikatu klienta.";
        case ERROR_WINHTTP_AUTO_PROXY_SERVICE_ERROR:
        case ERROR_WINHTTP_UNABLE_TO_DOWNLOAD_SCRIPT:
            return "Błąd konfiguracji serwera proxy.";
        case 12163:  // ERROR_INTERNET_DISCONNECTED
        case ERROR_NETWORK_UNREACHABLE:
        case ERROR_HOST_UNREACHABLE:
            return "Brak połączenia z internetem.";
        case ERROR_NOT_ENOUGH_MEMORY:
        case ERROR_OUTOFMEMORY:
            return "Za mało pamięci.";
        default:
            break;
    }
    return "Błąd sieci (kod " + std::to_string(err) + ").";
}

const wchar_t* acceptFor(ResourceType t) {
    switch (t) {
        case ResourceType::Document:
            return L"text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8";
        case ResourceType::Stylesheet: return L"text/css,*/*;q=0.1";
        case ResourceType::Image: return L"image/webp,image/png,image/jpeg,image/gif,image/svg+xml,image/*;q=0.8,*/*;q=0.5";
        case ResourceType::Font: return L"font/woff2,font/woff,font/ttf,application/font-woff,*/*;q=0.5";
        case ResourceType::Script: return L"*/*";
        default: return L"*/*";
    }
}

std::string originOf(const std::string& url) {
    UrlParts u = parseUrl(url);
    if (!u.ok || (u.scheme != "http" && u.scheme != "https")) return "";
    std::string o = u.scheme + "://" + (u.host.find(':') != std::string::npos ? "[" + u.host + "]" : u.host);
    if (u.port && !((u.scheme == "https" && u.port == 443) || (u.scheme == "http" && u.port == 80)))
        o += ":" + std::to_string(u.port);
    return o + "/";
}

// Callback zapisujący przyczynę błędu TLS (flagi WINHTTP_CALLBACK_STATUS_FLAG_*) do DWORD w kontekście.
void CALLBACK secureFailureCallback(HINTERNET, DWORD_PTR context, DWORD status, LPVOID info, DWORD infoLen) {
    if (status == WINHTTP_CALLBACK_STATUS_SECURE_FAILURE && context && info && infoLen >= sizeof(DWORD))
        *reinterpret_cast<DWORD*>(context) = *reinterpret_cast<DWORD*>(info);
}

bool isRedirect(int s) { return s == 301 || s == 302 || s == 303 || s == 307 || s == 308; }

class WinHttpFetcher : public Fetcher {
public:
    explicit WinHttpFetcher(const std::string& ua) {
        std::wstring wua = toWide(ua);
        session_ = WinHttpOpen(wua.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                               WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session_) {
            // Starszy Windows (przed 8.1) nie zna AUTOMATIC_PROXY
            session_ = WinHttpOpen(wua.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                                   WINHTTP_NO_PROXY_BYPASS, 0);
        }
        if (session_) {
            DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
            if (!WinHttpSetOption(session_, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols))) {
                protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;  // system bez TLS 1.3
                WinHttpSetOption(session_, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));
            }
            DWORD decomp = WINHTTP_DECOMPRESSION_FLAG_GZIP | WINHTTP_DECOMPRESSION_FLAG_DEFLATE;
            WinHttpSetOption(session_, WINHTTP_OPTION_DECOMPRESSION, &decomp, sizeof(decomp));
            DWORD h2 = WINHTTP_PROTOCOL_FLAG_HTTP2;
            WinHttpSetOption(session_, WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, &h2, sizeof(h2));
            DWORD maxConns = 8;
            WinHttpSetOption(session_, WINHTTP_OPTION_MAX_CONNS_PER_SERVER, &maxConns, sizeof(maxConns));
        }
    }
    ~WinHttpFetcher() override {
        if (session_) WinHttpCloseHandle(session_);
    }
    bool ok() const { return session_ != nullptr; }

    HttpResponse fetch(const HttpRequest& req, CookieJar* jar) override {
        HttpResponse resp;
        std::string url = req.url;
        std::string method = req.method.empty() ? "GET" : req.method;
        std::string body = req.body;
        bool dropContentType = false;
        // host strony najwyższego poziomu dla polityki ciasteczek
        std::string topLevelHost =
            req.type == ResourceType::Document || req.referrer.empty() ? hostOf(url) : hostOf(req.referrer);
        std::string referrerOrigin = originOf(req.referrer);
        // Mixed content: zasób strony HTTPS nigdy nie idzie otwartym tekstem — podnosimy http:// do https://
        // (jak Chrome/Firefox). Dotyczy też przekierowań w trakcie pobierania.
        const bool secureContext = req.type != ResourceType::Document && startsWith(req.referrer, "https://");
        auto upgrade = [&](std::string& u) {
            if (secureContext && startsWith(u, "http://")) u = "https://" + u.substr(7);
        };
        upgrade(url);
        bool checkRevocation = true;

        for (int hop = 0; hop <= 10; ++hop) {
            if (req.type == ResourceType::Document) topLevelHost = hostOf(url);
            DWORD err = 0;
            HttpResponse r = once(req, url, method, body, dropContentType, referrerOrigin, topLevelHost, jar, checkRevocation, &err);
            if (r.status == 0 && checkRevocation &&
                (err == ERROR_WINHTTP_SECURE_CERT_REV_FAILED || err == ERROR_WINHTTP_SECURE_FAILURE_REVOCATION_OFFLINE)) {
                // Serwer listy unieważnień (OCSP/CRL) niedostępny — łagodna porażka jak w Firefoksie.
                // Certyfikat faktycznie UNIEWAŻNIONY (CERT_REVOKED) nadal blokuje stronę.
                checkRevocation = false;
                r = once(req, url, method, body, dropContentType, referrerOrigin, topLevelHost, jar, false, &err);
            }
            if (r.status == 0) {
                r.finalUrl = url;
                return r;
            }
            if (isRedirect(r.status)) {
                std::string loc = r.header("location");
                if (!loc.empty()) {
                    if (hop == 10) {
                        resp = std::move(r);
                        resp.status = 0;
                        resp.body.clear();
                        resp.error = "Zbyt wiele przekierowań.";
                        resp.finalUrl = url;
                        return resp;
                    }
                    std::string next = resolveRelative(url, loc);
                    upgrade(next);
                    UrlParts nu = parseUrl(next);
                    if (!nu.ok || (nu.scheme != "http" && nu.scheme != "https")) {
                        r.finalUrl = url;
                        return r;
                    }
                    if (r.status == 303 || ((r.status == 301 || r.status == 302) && method == "POST")) {
                        if (method != "HEAD") method = "GET";
                        body.clear();
                        dropContentType = true;
                    }
                    url = next;
                    continue;
                }
            }
            r.finalUrl = url;
            return r;
        }
        resp.error = "Zbyt wiele przekierowań.";
        resp.finalUrl = url;
        return resp;
    }

private:
    HINTERNET session_ = nullptr;

    HttpResponse once(const HttpRequest& req, const std::string& url, const std::string& method,
                      const std::string& body, bool dropContentType, const std::string& referrerOrigin,
                      const std::string& topLevelHost, CookieJar* jar, bool checkRevocation, DWORD* errOut) {
        HttpResponse resp;
        if (!session_) {
            resp.error = "Nie udało się zainicjować WinHTTP.";
            return resp;
        }
        UrlParts u = parseUrl(url);
        if (!u.ok || (u.scheme != "http" && u.scheme != "https")) {
            resp.error = "Nieprawidłowy adres.";
            return resp;
        }
        bool https = u.scheme == "https";
        INTERNET_PORT port = INTERNET_PORT(u.port ? u.port : (https ? 443 : 80));
        std::wstring whost = toWide(u.host);
        HInternet conn(WinHttpConnect(session_, whost.c_str(), port, 0));
        if (!conn) {
            resp.error = errorMessage(GetLastError(), 0);
            return resp;
        }
        std::wstring wmethod = toWide(method);
        std::wstring wpath = toWide(u.path.empty() ? "/" : u.path);
        HInternet hreq(WinHttpOpenRequest(conn.h, wmethod.c_str(), wpath.c_str(), nullptr, WINHTTP_NO_REFERER,
                                          WINHTTP_DEFAULT_ACCEPT_TYPES,
                                          (https ? WINHTTP_FLAG_SECURE : 0) | WINHTTP_FLAG_ESCAPE_DISABLE |
                                              WINHTTP_FLAG_ESCAPE_DISABLE_QUERY));
        if (!hreq) {
            resp.error = errorMessage(GetLastError(), 0);
            return resp;
        }
        DWORD secFlags = 0;
        DWORD_PTR ctx = reinterpret_cast<DWORD_PTR>(&secFlags);
        WinHttpSetOption(hreq.h, WINHTTP_OPTION_CONTEXT_VALUE, &ctx, sizeof(ctx));
        WinHttpSetStatusCallback(hreq.h, secureFailureCallback, WINHTTP_CALLBACK_FLAG_SECURE_FAILURE, 0);
        int t = req.timeoutMs > 0 ? req.timeoutMs : 20000;
        WinHttpSetTimeouts(hreq.h, t, t, t, t);
        DWORD disable = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES;
        WinHttpSetOption(hreq.h, WINHTTP_OPTION_DISABLE_FEATURE, &disable, sizeof(disable));
        DWORD decomp = WINHTTP_DECOMPRESSION_FLAG_GZIP | WINHTTP_DECOMPRESSION_FLAG_DEFLATE;
        WinHttpSetOption(hreq.h, WINHTTP_OPTION_DECOMPRESSION, &decomp, sizeof(decomp));
        DWORD h2 = WINHTTP_PROTOCOL_FLAG_HTTP2;
        WinHttpSetOption(hreq.h, WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, &h2, sizeof(h2));
        if (https && checkRevocation) {
            DWORD feat = WINHTTP_ENABLE_SSL_REVOCATION;   // sprawdzanie unieważnionych certyfikatów
            WinHttpSetOption(hreq.h, WINHTTP_OPTION_ENABLE_FEATURE, &feat, sizeof(feat));
        }

        // nagłówki
        std::wstring headers;
        auto add = [&](const std::wstring& name, const std::wstring& value) {
            headers += name;
            headers += L": ";
            headers += value;
            headers += L"\r\n";
        };
        bool hasAccept = false, hasCT = false;
        for (auto& h : req.headers) {
            std::string ln = toLower(h.first);
            if (ln == "accept") hasAccept = true;
            if (ln == "content-type") {
                if (dropContentType) continue;
                hasCT = true;
            }
            if (ln == "cookie" || ln == "referer" || ln == "host" || ln == "content-length") continue;
            if (h.first.find_first_of("\r\n:") != std::string::npos || h.second.find_first_of("\r\n") != std::string::npos)
                continue;
            add(toWide(h.first), toWide(h.second));
        }
        if (!hasAccept) add(L"Accept", acceptFor(req.type));
        add(L"Accept-Language", L"pl-PL,pl;q=0.9,en;q=0.6");
        if (!referrerOrigin.empty()) {
            // Nie wysyłamy Referer z HTTPS do HTTP (jak strict-origin).
            if (https || startsWith(referrerOrigin, "http://")) add(L"Referer", toWide(referrerOrigin));
        }
        add(L"Sec-GPC", L"1");
        add(L"DNT", L"1");
        if (jar) {
            std::string ck = jar->headerFor(url, topLevelHost);
            if (!ck.empty() && ck.find_first_of("\r\n") == std::string::npos) add(L"Cookie", toWide(ck));
        }
        if (!body.empty() && !hasCT && !dropContentType && method != "GET")
            add(L"Content-Type", L"application/x-www-form-urlencoded");

        BOOL sent = WinHttpSendRequest(hreq.h, headers.c_str(), DWORD(headers.size()),
                                       body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)body.data(), DWORD(body.size()),
                                       DWORD(body.size()), 0);
        if (!sent || !WinHttpReceiveResponse(hreq.h, nullptr)) {
            DWORD err = GetLastError();  // błędów certyfikatu NIE ignorujemy
            if (err == ERROR_WINHTTP_SECURE_FAILURE && (secFlags & WINHTTP_CALLBACK_STATUS_FLAG_CERT_REV_FAILED) &&
                !(secFlags & ~(DWORD)WINHTTP_CALLBACK_STATUS_FLAG_CERT_REV_FAILED))
                err = ERROR_WINHTTP_SECURE_CERT_REV_FAILED;   // tylko brak odpowiedzi OCSP/CRL
            if (errOut) *errOut = err;
            resp.error = errorMessage(err, secFlags);
            return resp;
        }

        DWORD status = 0, sz = sizeof(status);
        WinHttpQueryHeaders(hreq.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                            &status, &sz, WINHTTP_NO_HEADER_INDEX);
        resp.status = int(status);

        // surowe nagłówki
        DWORD hlen = 0;
        WinHttpQueryHeaders(hreq.h, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER,
                            &hlen, WINHTTP_NO_HEADER_INDEX);
        if (GetLastError() == ERROR_INSUFFICIENT_BUFFER && hlen > 0) {
            std::wstring raw(hlen / sizeof(wchar_t) + 1, L'\0');
            if (WinHttpQueryHeaders(hreq.h, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, &raw[0], &hlen,
                                    WINHTTP_NO_HEADER_INDEX)) {
                std::string all = toUtf8(raw.data(), hlen / sizeof(wchar_t));
                size_t pos = all.find("\r\n");  // pomijamy linię statusu
                while (pos != std::string::npos && pos < all.size()) {
                    pos += 2;
                    size_t e = all.find("\r\n", pos);
                    std::string line = all.substr(pos, e == std::string::npos ? std::string::npos : e - pos);
                    pos = e;
                    size_t colon = line.find(':');
                    if (line.empty() || colon == std::string::npos || colon == 0) continue;
                    std::string name = toLower(trim(std::string_view(line).substr(0, colon)));
                    std::string value(trim(std::string_view(line).substr(colon + 1)));
                    if (name == "set-cookie" && jar) jar->setFromHeader(url, value, topLevelHost);
                    resp.headers.emplace_back(std::move(name), std::move(value));
                }
            }
        }

        // treść (bez ciała dla przekierowań — nie jest potrzebne)
        if (isRedirect(resp.status) && !resp.header("location").empty()) return resp;
        if (method == "HEAD") return resp;
        size_t cap = req.maxBytes ? req.maxBytes : (40u * 1024 * 1024);
        std::string cl = resp.header("content-length");
        if (!cl.empty()) {
            unsigned long long n = std::strtoull(cl.c_str(), nullptr, 10);
            if (n > 0 && n <= cap) resp.body.reserve(size_t(n));
        }
        char buf[64 * 1024];
        while (true) {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(hreq.h, &avail)) {
                resp.error = errorMessage(GetLastError(), 0);
                resp.status = 0;
                resp.body.clear();
                return resp;
            }
            if (avail == 0) break;
            while (avail > 0) {
                DWORD toRead = std::min<DWORD>(avail, DWORD(sizeof(buf)));
                DWORD got = 0;
                if (!WinHttpReadData(hreq.h, buf, toRead, &got)) {
                    resp.error = errorMessage(GetLastError(), 0);
                    resp.status = 0;
                    resp.body.clear();
                    return resp;
                }
                if (got == 0) {
                    avail = 0;
                    break;
                }
                if (resp.body.size() + got > cap) {
                    resp.body.append(buf, cap - resp.body.size());
                    resp.error = "Plik jest zbyt duży (przekroczono limit rozmiaru).";
                    return resp;
                }
                resp.body.append(buf, got);
                avail -= std::min(avail, got);
            }
        }
        return resp;
    }
};

}  // namespace

std::unique_ptr<Fetcher> createWinHttpFetcher(const std::string& userAgent) {
    auto f = std::make_unique<WinHttpFetcher>(userAgent);
    if (!f->ok()) return nullptr;
    return f;
}

}  // namespace gm

#else  // !_WIN32

namespace gm {
std::unique_ptr<Fetcher> createWinHttpFetcher(const std::string&) { return nullptr; }
}  // namespace gm

#endif
