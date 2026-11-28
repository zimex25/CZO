// GM Engine — parser HTML, kodowanie znaków, adresy URL, formularze.
#pragma once
#include <memory>
#include <string>
#include <vector>
#include "gm/dom.h"

namespace gm {

// ---------------------------------------------------------------- URL
struct Url {
    std::string scheme;    // "https", "http", "gm", "file", "data", "about" (małe litery)
    std::string host;      // małe litery, bez portu
    int port = -1;         // -1 = domyślny
    std::string path;      // zaczyna się od "/" (dla http/https/gm), bez query i fragmentu
    std::string query;     // bez "?"
    std::string fragment;  // bez "#"

    static bool parse(const std::string& s, Url& out);       // false gdy nie jest absolutnym URL
    std::string toString(bool withFragment = true) const;
    std::string origin() const;                              // "https://host[:port]"
    bool isHttp() const { return scheme == "http" || scheme == "https"; }
};

/// Rozwiązuje adres względny względem bazowego (RFC 3986). Zwraca "" gdy się nie da.
std::string resolveUrl(const std::string& base, const std::string& relative);
std::string urlEncode(const std::string& s, bool spaceAsPlus = true);   // application/x-www-form-urlencoded
std::string urlDecode(const std::string& s);
/// Domena "rejestrowalna": www.sport.wp.pl -> wp.pl, a.b.com.pl -> b.com.pl
std::string baseDomain(const std::string& host);

// ---------------------------------------------------------------- kodowanie
/// Zamienia bajty na UTF-8. charsetHint z nagłówka Content-Type (może być pusty);
/// gdy pusty — wykrywa BOM, <meta charset>, a domyślnie UTF-8 (z awaryjnym windows-1250 gdy bajty nie są poprawnym UTF-8).
/// Obsługuje: utf-8, iso-8859-1, iso-8859-2, windows-1250, windows-1252, utf-16le/be.
std::string decodeToUtf8(const std::string& bytes, const std::string& charsetHint, std::string* detected = nullptr);

// ---------------------------------------------------------------- HTML
/// Parsuje HTML (uproszczony algorytm HTML5: niejawne html/head/body, tagi bez zamknięcia,
/// automatyczne zamykanie p/li/td/tr/option itd., encje nazwane i liczbowe).
/// Zawartość <script> jest pomijana (silnik nie wykonuje JavaScriptu), <noscript> jest renderowany.
/// <style> trafia do Document::styles, <link rel=stylesheet> też. Ustawia title, baseUrl, metaRefresh.
std::unique_ptr<Document> parseHtml(const std::string& utf8, const std::string& documentUrl);

/// Zamienia encje HTML (&amp; &#261; &oacute; ...) na UTF-8.
std::string decodeEntities(const std::string& s);
/// Ucieczka tekstu do wstawienia w HTML (& < > " ').
std::string escapeHtml(const std::string& s);

// ---------------------------------------------------------------- formularze
struct FormSubmission {
    std::string method = "GET";   // "GET" albo "POST"
    std::string url;              // absolutny; dla GET z dołączonym query
    std::string body;             // dla POST (application/x-www-form-urlencoded)
    std::string contentType = "application/x-www-form-urlencoded";
};

/// Zbiera pola formularza (input/select/textarea; wartości z Node::form gdy dirty, inaczej z atrybutów).
/// submitter: kliknięty przycisk (może być nullptr). formElement: element <form> albo nullptr
/// (wtedy szuka najbliższego przodka <form> od submittera).
FormSubmission buildFormSubmission(Node* formElement, Node* submitter, const std::string& baseUrl);

/// Najbliższy przodek <form> danego elementu (albo przez atrybut form="id").
Node* findForm(Node* element, Document* doc);

/// Proste funkcje tekstowe używane w wielu modułach.
std::string toLower(std::string s);
std::string trim(const std::string& s);

}  // namespace gm
