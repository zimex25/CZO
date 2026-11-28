// CZO — karta i edycja formularzy.
#include "app/win.h"
#include "app/tab.h"

#include "gm/html.h"

namespace app {

std::string Tab::displayTitle() const {
    if (!title.empty()) return title;
    if (loading) return "Ładowanie…";
    if (url == "czo://start" || url.empty()) return "Nowa karta";
    return url;
}

void Tab::pushBack() {
    if (url.empty()) return;
    if (!back.empty() && back.back().url == url) { back.back().scroll = scrollY; return; }
    back.push_back({url, title, scrollY});
    if (back.size() > 50) back.erase(back.begin());
}

void Tab::clearPage() {
    if (page) page->shutdown();
    if (pendingPage) pendingPage->shutdown();
    page.reset();
    pendingPage.reset();
    frame.reset();
    focus = FormFocus{};
    jsActive = false;
}

gm::FormState& ensureFormState(gm::Node* n) {
    if (!n->form) {
        n->form.reset(new gm::FormState());
        if (n->is("textarea")) n->form->value = n->textContent();
        else n->form->value = n->attrOr("value");
        n->form->checked = n->hasAttr("checked");
        int idx = 0, sel = 0;
        if (n->is("select")) {
            // pierwszy <option selected>
            std::vector<gm::Node*> stack{n};
            bool found = false;
            while (!stack.empty() && !found) {
                gm::Node* c = stack.back();
                stack.pop_back();
                for (auto it = c->children.rbegin(); it != c->children.rend(); ++it) stack.push_back(it->get());
                if (c->is("option")) {
                    if (c->hasAttr("selected")) { sel = idx; found = true; }
                    idx++;
                }
            }
        }
        n->form->selected = sel;
    }
    return *n->form;
}

std::string controlValue(gm::Node* n) {
    if (!n) return {};
    if (n->form && n->form->dirty) return n->form->value;
    if (n->is("textarea")) return n->textContent();
    return n->attrOr("value");
}

void setControlValue(gm::Node* n, const std::string& v) {
    gm::FormState& f = ensureFormState(n);
    f.value = v;
    f.dirty = true;
}

bool controlChecked(gm::Node* n) {
    if (!n) return false;
    if (n->form && n->form->dirty) return n->form->checked;
    return n->hasAttr("checked");
}

int controlSelected(gm::Node* n) {
    if (!n) return 0;
    if (n->form) return n->form->selected;
    // bez tworzenia stanu (odczyt z wątku UI podczas rysowania): pierwszy <option selected>
    int idx = 0;
    std::vector<gm::Node*> stack{n};
    while (!stack.empty()) {
        gm::Node* c = stack.back();
        stack.pop_back();
        for (auto it = c->children.rbegin(); it != c->children.rend(); ++it) stack.push_back(it->get());
        if (c->is("option")) {
            if (c->hasAttr("selected")) return idx;
            idx++;
        }
    }
    return 0;
}

size_t utf8Prev(const std::string& s, size_t i) {
    if (i == 0) return 0;
    if (i > s.size()) i = s.size();
    --i;
    while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80) --i;
    return i;
}

size_t utf8Next(const std::string& s, size_t i) {
    if (i >= s.size()) return s.size();
    ++i;
    while (i < s.size() && ((unsigned char)s[i] & 0xC0) == 0x80) ++i;
    return i;
}

std::string utf8FromCodepoint(uint32_t cp) {
    std::string o;
    if (cp < 0x80) o += char(cp);
    else if (cp < 0x800) { o += char(0xC0 | (cp >> 6)); o += char(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) {
        o += char(0xE0 | (cp >> 12)); o += char(0x80 | ((cp >> 6) & 0x3F)); o += char(0x80 | (cp & 0x3F));
    } else {
        o += char(0xF0 | (cp >> 18)); o += char(0x80 | ((cp >> 12) & 0x3F));
        o += char(0x80 | ((cp >> 6) & 0x3F)); o += char(0x80 | (cp & 0x3F));
    }
    return o;
}

}  // namespace app
