// CZO Engine — formularze: wyszukiwanie <form> i budowanie zgłoszenia (application/x-www-form-urlencoded).
#include "gm/html.h"
#include "html_internal.h"

#include <cstdlib>
#include <utility>
#include <vector>

namespace gm {

using namespace detail;

namespace {

bool isControl(const Node* n) {
    return n->isElement() && (n->tag == "input" || n->tag == "select" || n->tag == "textarea" || n->tag == "button");
}

Node* rootOf(Node* n) {
    while (n->parent) n = n->parent;
    return n;
}

/// Czy element jest wyłączony (atrybut disabled lub w wyłączonym <fieldset> — poza jego pierwszą <legend>).
bool isDisabled(const Node* n) {
    if (n->hasAttr("disabled")) return true;
    const Node* child = n;
    for (const Node* a = n->parent; a; child = a, a = a->parent) {
        if (a->is("fieldset") && a->hasAttr("disabled")) {
            const Node* firstLegend = nullptr;
            for (auto& c : a->children)
                if (c->is("legend")) { firstLegend = c.get(); break; }
            if (child != firstLegend) return true;
        }
        if (a->is("form")) break;
    }
    return false;
}

std::string inputType(const Node* n) {
    std::string t = toLower(trim(n->attrOr("type", "text")));
    return t.empty() ? "text" : t;
}

void collectOptions(Node* n, std::vector<Node*>& out) {
    for (auto& c : n->children) {
        if (c->is("option")) out.push_back(c.get());
        else if (c->is("optgroup")) collectOptions(c.get(), out);
    }
}

std::string optionValue(const Node* opt) {
    if (const std::string* v = opt->attr("value")) return *v;
    // tekst opcji ze zwiniętymi białymi znakami
    std::string raw = opt->textContent(), out;
    bool space = false;
    for (char c : raw) {
        if (isAsciiWs(c)) { space = !out.empty(); continue; }
        if (space) { out.push_back(' '); space = false; }
        out.push_back(c);
    }
    return out;
}

/// Wybrane opcje <select> (wg stanu użytkownika albo atrybutów selected).
std::vector<Node*> selectedOptions(Node* sel) {
    std::vector<Node*> opts;
    collectOptions(sel, opts);
    std::vector<Node*> out;
    if (opts.empty()) return out;
    bool multiple = sel->hasAttr("multiple");
    if (sel->form && sel->form->dirty) {
        int i = sel->form->selected;
        if (i >= 0 && i < (int)opts.size()) out.push_back(opts[i]);
        return out;
    }
    for (Node* o : opts) {
        if (o->hasAttr("selected")) {
            out.push_back(o);
            if (!multiple) {
                // przy pojedynczym wyborze wygrywa ostatnia oznaczona opcja
                out.clear();
                out.push_back(o);
            }
        }
    }
    if (out.empty() && !multiple) {
        int size = 1;
        std::string sz = trim(sel->attrOr("size"));
        if (!sz.empty()) size = std::atoi(sz.c_str());
        if (size <= 1) {
            for (Node* o : opts)
                if (!isDisabled(o)) { out.push_back(o); break; }
        }
    }
    return out;
}

/// Czy kontrolka należy do danego formularza.
bool belongsTo(Node* control, Node* form, Document* doc) { return findForm(control, doc) == form; }

void collectControls(Node* n, std::vector<Node*>& out) {
    for (auto& c : n->children) {
        if (!c->isElement()) continue;
        if (isControl(c.get())) out.push_back(c.get());
        if (c->tag != "select") collectControls(c.get(), out);  // opcje nie są kontrolkami
    }
}

std::string normalizeNewlines(const std::string& s) {
    // wartości textarea: wszystkie końce linii jako CRLF (wymóg serializacji formularzy)
    std::string out;
    out.reserve(s.size() + 8);
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (c == '\r') {
            out += "\r\n";
            if (i + 1 < s.size() && s[i + 1] == '\n') i++;
        } else if (c == '\n') {
            out += "\r\n";
        } else {
            out.push_back(c);
        }
    }
    return out;
}

}  // namespace

Node* findForm(Node* element, Document* doc) {
    if (!element) return nullptr;
    if (element->is("form")) return element;
    if (isControl(element) || element->is("fieldset") || element->is("output") || element->is("object")) {
        if (const std::string* fid = element->attr("form")) {
            if (!doc) {
                Node* r = rootOf(element);
                if (r->type == NodeType::Document) doc = static_cast<Document*>(r);
            }
            if (doc && !fid->empty()) {
                Node* f = doc->getElementById(*fid);
                if (f && f->is("form")) return f;
            }
            return nullptr;  // atrybut form= wskazuje niepoprawnie — brak formularza (zgodnie z HTML)
        }
    }
    for (Node* a = element->parent; a; a = a->parent)
        if (a->is("form")) return a;
    return nullptr;
}

FormSubmission buildFormSubmission(Node* formElement, Node* submitter, const std::string& baseUrl) {
    FormSubmission sub;
    Document* doc = nullptr;
    Node* anchor = formElement ? formElement : submitter;
    if (anchor) {
        Node* r = rootOf(anchor);
        if (r->type == NodeType::Document) doc = static_cast<Document*>(r);
    }
    if (!formElement && submitter) formElement = findForm(submitter, doc);

    std::string docUrl = doc && !doc->url.empty() ? doc->url : baseUrl;
    std::string base = baseUrl.empty() ? docUrl : baseUrl;

    // atrybuty formularza, nadpisywane przez formaction/formmethod przycisku
    std::string action, method, enctype;
    if (formElement) {
        action = trim(formElement->attrOr("action"));
        method = formElement->attrOr("method");
        enctype = formElement->attrOr("enctype");
    }
    if (submitter) {
        if (const std::string* v = submitter->attr("formaction")) action = trim(*v);
        if (const std::string* v = submitter->attr("formmethod")) method = *v;
        if (const std::string* v = submitter->attr("formenctype")) enctype = *v;
    }
    method = toLower(trim(method));
    sub.method = (method == "post") ? "POST" : "GET";
    (void)enctype;  // multipart/text-plain: zawsze urlencoded (uproszczenie)

    std::string target;
    if (action.empty()) {
        Url u;
        if (Url::parse(docUrl, u)) {
            u.fragment.clear();
            target = u.toString(false);
        } else {
            target = docUrl;
        }
    } else {
        target = resolveUrl(base, action);
        if (target.empty()) target = docUrl;  // np. action="javascript:..."
    }

    // zbieranie par nazwa=wartość w kolejności dokumentu
    std::vector<std::pair<std::string, std::string>> pairs;
    std::vector<Node*> controls;
    if (formElement) {
        Node* scope = doc ? static_cast<Node*>(doc) : rootOf(formElement);
        std::vector<Node*> all;
        collectControls(scope, all);
        for (Node* c : all)
            if (belongsTo(c, formElement, doc)) controls.push_back(c);
    } else if (submitter) {
        controls.push_back(submitter);
    }

    for (Node* c : controls) {
        if (isDisabled(c)) continue;
        // kontrolka w <datalist> nie jest zgłaszana
        bool inDatalist = false;
        for (Node* a = c->parent; a; a = a->parent)
            if (a->is("datalist")) { inDatalist = true; break; }
        if (inDatalist) continue;

        std::string name = c->attrOr("name");
        bool dirty = c->form && c->form->dirty;

        if (c->tag == "input") {
            std::string type = inputType(c);
            if (type == "image") {
                if (c != submitter) continue;
                std::string prefix = name.empty() ? "" : name + ".";
                pairs.emplace_back(prefix + "x", "0");
                pairs.emplace_back(prefix + "y", "0");
                continue;
            }
            if (name.empty()) continue;
            if (type == "submit" || type == "button" || type == "reset") {
                if (type == "submit" && c == submitter) pairs.emplace_back(name, c->attrOr("value", "Wyślij"));
                continue;
            }
            if (type == "file") {
                pairs.emplace_back(name, "");
                continue;
            }
            if (type == "checkbox" || type == "radio") {
                bool checked = dirty ? c->form->checked : c->hasAttr("checked");
                if (checked) pairs.emplace_back(name, c->attrOr("value", "on"));
                continue;
            }
            std::string value = dirty ? c->form->value : c->attrOr("value");
            if (type != "hidden" && type != "password") {
                // usuń znaki nowej linii (sanitizacja wartości pól jednowierszowych)
                std::string v;
                v.reserve(value.size());
                for (char ch : value)
                    if (ch != '\r' && ch != '\n') v.push_back(ch);
                value.swap(v);
            }
            pairs.emplace_back(name, value);
        } else if (c->tag == "button") {
            std::string type = toLower(trim(c->attrOr("type", "submit")));
            if (type.empty()) type = "submit";
            if (c == submitter && type == "submit" && !name.empty()) pairs.emplace_back(name, c->attrOr("value"));
        } else if (c->tag == "select") {
            if (name.empty()) continue;
            for (Node* o : selectedOptions(c)) {
                if (isDisabled(o)) continue;
                pairs.emplace_back(name, optionValue(o));
            }
        } else if (c->tag == "textarea") {
            if (name.empty()) continue;
            std::string value = dirty ? c->form->value : c->textContent();
            pairs.emplace_back(name, normalizeNewlines(value));
        }
    }

    std::string encoded;
    for (auto& kv : pairs) {
        if (!encoded.empty()) encoded.push_back('&');
        encoded += urlEncode(kv.first, true);
        encoded.push_back('=');
        encoded += urlEncode(kv.second, true);
    }

    if (sub.method == "GET") {
        Url u;
        if (Url::parse(target, u)) {
            u.query = encoded;
            u.fragment.clear();
            sub.url = u.toString(false);
            // pusty formularz: "url?" jak w przeglądarkach
            if (encoded.empty()) sub.url += "?";
        } else {
            sub.url = target;
        }
    } else {
        Url u;
        if (Url::parse(target, u)) {
            u.fragment.clear();
            sub.url = u.toString(false);
        } else {
            sub.url = target;
        }
        sub.body = std::move(encoded);
    }
    return sub;
}

}  // namespace gm
