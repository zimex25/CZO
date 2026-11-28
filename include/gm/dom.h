// GM Engine — DOM (Document Object Model). Własny kod, bez zależności zewnętrznych.
#pragma once
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace gm {

struct ComputedStyle;

enum class NodeType { Document, Element, Text, Comment };

/// Stan kontrolki formularza edytowany przez użytkownika (wartość z atrybutów do pierwszej edycji).
struct FormState {
    std::string value;      // UTF-8
    bool checked = false;
    int selected = 0;       // indeks <option>
    bool dirty = false;     // true = użytkownik zmienił, nie nadpisuj z atrybutów
};

struct Node {
    NodeType type = NodeType::Element;
    std::string tag;   // nazwa elementu małymi literami ("div"); pusta dla tekstu
    std::string text;  // treść węzła Text/Comment (UTF-8)
    std::vector<std::pair<std::string, std::string>> attrs;  // nazwy małymi literami
    std::vector<std::unique_ptr<Node>> children;
    Node* parent = nullptr;

    std::shared_ptr<ComputedStyle> style;   // ustawia StyleEngine; Text dziedziczy styl rodzica
    std::unique_ptr<FormState> form;        // tylko dla input/textarea/select (tworzone leniwie)
    void* scriptData = nullptr;             // wskaźnik modułu JS (obiekt-opakowanie węzła); nie dotykać poza src/js

    bool isElement() const { return type == NodeType::Element; }
    bool isText() const { return type == NodeType::Text; }
    bool is(const char* t) const { return type == NodeType::Element && tag == t; }

    const std::string* attr(const std::string& name) const {
        for (auto& a : attrs) if (a.first == name) return &a.second;
        return nullptr;
    }
    bool hasAttr(const std::string& name) const { return attr(name) != nullptr; }
    std::string attrOr(const std::string& name, const std::string& def = "") const {
        auto* v = attr(name);
        return v ? *v : def;
    }
    void setAttr(const std::string& name, const std::string& value) {
        for (auto& a : attrs) if (a.first == name) { a.second = value; return; }
        attrs.emplace_back(name, value);
    }
    bool hasClass(const std::string& cls) const {
        auto* c = attr("class");
        if (!c || cls.empty()) return false;
        const std::string& s = *c;
        size_t i = 0, n = s.size();
        while (i < n) {
            while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r' || s[i] == '\f')) i++;
            size_t j = i;
            while (j < n && !(s[j] == ' ' || s[j] == '\t' || s[j] == '\n' || s[j] == '\r' || s[j] == '\f')) j++;
            if (j > i && s.compare(i, j - i, cls) == 0 && j - i == cls.size()) return true;
            i = j;
        }
        return false;
    }

    Node* appendChild(std::unique_ptr<Node> child) {
        child->parent = this;
        children.push_back(std::move(child));
        return children.back().get();
    }

    /// Cały tekst potomków (jak DOM textContent).
    std::string textContent() const {
        if (type == NodeType::Text) return text;
        std::string out;
        for (auto& c : children) if (c->type != NodeType::Comment) out += c->textContent();
        return out;
    }

    Node* firstElement(const char* t) {
        for (auto& c : children) {
            if (c->is(t)) return c.get();
            if (Node* f = c->firstElement(t)) return f;
        }
        return nullptr;
    }
};

/// Źródło stylów w kolejności występowania w dokumencie.
struct StyleSource {
    bool isLink = false;   // true: <link rel=stylesheet href=...>, false: <style>...</style>
    std::string content;   // href (surowy, do rozwiązania względem baseUrl) albo tekst CSS
    std::string media;     // atrybut media ("" = all)
};

/// Skrypt z dokumentu w kolejności występowania (wykonywany tylko gdy JavaScript jest włączony w ustawieniach).
struct ScriptSource {
    Node* element = nullptr;  // element <script> w drzewie (bez dzieci — treść jest w `code`)
    std::string src;          // atrybut src (surowy, do rozwiązania względem baseUrl); pusty = skrypt wbudowany
    std::string code;         // treść skryptu wbudowanego (UTF-8)
    std::string type;         // atrybut type małymi literami ("" = classic JS)
    bool async = false, defer = false;
    bool isModule() const { return type == "module"; }
    /// true dla klasycznego JS i modułów; false dla JSON-LD, szablonów itd.
    bool isJavaScript() const {
        return type.empty() || type == "module" || type == "text/javascript" || type == "application/javascript" ||
               type == "application/x-javascript" || type == "text/ecmascript" || type == "application/ecmascript";
    }
};

struct Document : Node {
    Document() { type = NodeType::Document; }

    std::string url;        // adres dokumentu (absolutny)
    std::string baseUrl;    // z <base href> albo url
    std::string title;
    std::string charset;    // wykryte kodowanie źródła
    std::string metaRefresh;  // URL z <meta http-equiv=refresh> (jeśli jest)
    std::vector<StyleSource> styles;
    std::vector<ScriptSource> scripts;   // wszystkie <script> (zbierane zawsze; wykonuje je tylko moduł JS)

    Node* html() { return firstElement("html"); }
    Node* head() { return firstElement("head"); }
    Node* body() { return firstElement("body"); }

    Node* getElementById(const std::string& id) { return findId(this, id); }

private:
    static Node* findId(Node* n, const std::string& id) {
        if (n->isElement()) { auto* v = n->attr("id"); if (v && *v == id) return n; }
        for (auto& c : n->children) if (Node* f = findId(c.get(), id)) return f;
        return nullptr;
    }
};

}  // namespace gm
