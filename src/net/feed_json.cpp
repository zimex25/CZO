// CZO Engine — parser RSS 2.0 / Atom oraz minimalny parser JSON.
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string_view>

#include "gm/net.h"
#include "net_util.h"

namespace gm {
using namespace netutil;

// ---------------------------------------------------------------- encje i HTML
namespace {

struct NamedEntity {
    const char* name;
    uint32_t cp;
};
const NamedEntity kEntities[] = {
    {"amp", '&'},       {"lt", '<'},         {"gt", '>'},         {"quot", '"'},       {"apos", '\''},
    {"nbsp", 0xA0},     {"ndash", 0x2013},   {"mdash", 0x2014},   {"hellip", 0x2026},  {"laquo", 0xAB},
    {"raquo", 0xBB},    {"bdquo", 0x201E},   {"ldquo", 0x201C},   {"rdquo", 0x201D},   {"lsquo", 0x2018},
    {"rsquo", 0x2019},  {"sbquo", 0x201A},   {"copy", 0xA9},      {"reg", 0xAE},       {"trade", 0x2122},
    {"deg", 0xB0},      {"euro", 0x20AC},    {"middot", 0xB7},    {"bull", 0x2022},    {"times", 0xD7},
    {"oacute", 0xF3},   {"Oacute", 0xD3},    {"eacute", 0xE9},    {"aacute", 0xE1},    {"uuml", 0xFC},
    {"ouml", 0xF6},     {"auml", 0xE4},      {"Uuml", 0xDC},      {"Ouml", 0xD6},      {"Auml", 0xC4},
    {"szlig", 0xDF},    {"shy", 0xAD},       {"thinsp", 0x2009},  {"ensp", 0x2002},    {"emsp", 0x2003},
    {"frac12", 0xBD},   {"sect", 0xA7},      {"para", 0xB6},      {"plusmn", 0xB1},    {"zwnj", 0x200C},
};

// Dekoduje encje (&amp; &#123; &#x1F;). Nieznane zostają bez zmian.
std::string decodeEntities(std::string_view s) {
    if (s.find('&') == std::string_view::npos) return std::string(s);
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c != '&') {
            out += c;
            continue;
        }
        size_t semi = s.find(';', i + 1);
        if (semi == std::string_view::npos || semi - i > 12) {
            out += c;
            continue;
        }
        std::string_view ent = s.substr(i + 1, semi - i - 1);
        if (!ent.empty() && ent[0] == '#') {
            uint32_t cp = 0;
            bool hex = ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X');
            std::string_view digits = ent.substr(hex ? 2 : 1);
            bool ok = !digits.empty();
            for (char d : digits) {
                int v;
                if (d >= '0' && d <= '9') v = d - '0';
                else if (hex && d >= 'a' && d <= 'f') v = d - 'a' + 10;
                else if (hex && d >= 'A' && d <= 'F') v = d - 'A' + 10;
                else {
                    ok = false;
                    break;
                }
                cp = cp * (hex ? 16 : 10) + v;
                if (cp > 0x10FFFF) {
                    ok = false;
                    break;
                }
            }
            if (ok) {
                if (cp == 0) cp = 0xFFFD;
                appendUtf8(out, cp);
                i = semi;
                continue;
            }
        } else {
            bool found = false;
            for (auto& e : kEntities)
                if (ent == e.name) {
                    appendUtf8(out, e.cp);
                    found = true;
                    break;
                }
            if (found) {
                i = semi;
                continue;
            }
        }
        out += c;
    }
    return out;
}

void collapseSpaces(std::string& s) {
    std::string out;
    out.reserve(s.size());
    bool sp = false;
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = (unsigned char)s[i];
        bool isWs = isSpace(char(c));
        // U+00A0 (C2 A0) też traktujemy jak spację
        if (c == 0xC2 && i + 1 < s.size() && (unsigned char)s[i + 1] == 0xA0) {
            isWs = true;
            ++i;
        }
        if (isWs) {
            sp = true;
            continue;
        }
        if (sp && !out.empty()) out += ' ';
        sp = false;
        out += char(c);
    }
    s.swap(out);
}

// Usuwa znaczniki HTML (wartość już po dekodowaniu encji XML), potem dekoduje encje HTML.
std::string stripHtml(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c == '<') {
            size_t close = s.find('>', i);
            if (close == std::string_view::npos) break;
            std::string_view tag = s.substr(i + 1, close - i - 1);
            std::string low = toLower(tag.substr(0, 8));
            if (startsWith(low, "script") || startsWith(low, "style")) {
                std::string endTag = startsWith(low, "script") ? "</script" : "</style";
                std::string rest = toLower(s.substr(close));
                size_t e = rest.find(endTag);
                if (e == std::string::npos) break;
                size_t e2 = rest.find('>', e);
                i = close + (e2 == std::string::npos ? rest.size() : e2);
                continue;
            }
            if (startsWith(low, "br") || startsWith(low, "p") || startsWith(low, "/p") || startsWith(low, "li") ||
                startsWith(low, "div") || startsWith(low, "/div"))
                out += ' ';
            i = close;
            continue;
        }
        out += c;
    }
    std::string dec = decodeEntities(out);
    collapseSpaces(dec);
    return dec;
}

// ---------------------------------------------------------------- mini parser XML
struct XmlNode {
    std::string name;  // lokalna nazwa z prefiksem ("media:content"), małe litery
    std::vector<std::pair<std::string, std::string>> attrs;
    std::string text;  // zdekodowany tekst (z CDATA)
    std::vector<XmlNode> children;
    std::string attr(const char* n) const {
        for (auto& a : attrs)
            if (a.first == n) return a.second;
        return "";
    }
    const XmlNode* child(const char* n) const {
        for (auto& c : children)
            if (c.name == n) return &c;
        return nullptr;
    }
};

class XmlParser {
public:
    explicit XmlParser(std::string_view s) : s_(s) {}
    void parse(XmlNode& root) {
        std::vector<XmlNode*> stack{&root};
        while (p_ < s_.size()) {
            if (s_[p_] != '<') {
                size_t lt = s_.find('<', p_);
                if (lt == std::string_view::npos) lt = s_.size();
                stack.back()->text += decodeEntities(s_.substr(p_, lt - p_));
                p_ = lt;
                continue;
            }
            if (s_.compare(p_, 9, "<![CDATA[") == 0) {
                size_t e = s_.find("]]>", p_ + 9);
                if (e == std::string_view::npos) e = s_.size();
                stack.back()->text.append(s_.data() + p_ + 9, e - p_ - 9);
                p_ = e + 3;
                continue;
            }
            if (s_.compare(p_, 4, "<!--") == 0) {
                size_t e = s_.find("-->", p_ + 4);
                p_ = e == std::string_view::npos ? s_.size() : e + 3;
                continue;
            }
            if (p_ + 1 < s_.size() && (s_[p_ + 1] == '?' || s_[p_ + 1] == '!')) {
                size_t e = s_.find('>', p_);
                p_ = e == std::string_view::npos ? s_.size() : e + 1;
                continue;
            }
            if (p_ + 1 < s_.size() && s_[p_ + 1] == '/') {
                size_t e = s_.find('>', p_);
                std::string name = toLower(trim(s_.substr(p_ + 2, (e == std::string_view::npos ? s_.size() : e) - p_ - 2)));
                p_ = e == std::string_view::npos ? s_.size() : e + 1;
                // zamknij do pasującego (tolerancja dla błędnego XML)
                for (size_t k = stack.size(); k-- > 1;) {
                    if (stack[k]->name == name) {
                        stack.resize(k);
                        break;
                    }
                }
                continue;
            }
            // znacznik otwierający
            ++p_;
            size_t ns = p_;
            while (p_ < s_.size() && !isSpace(s_[p_]) && s_[p_] != '>' && s_[p_] != '/') ++p_;
            XmlNode node;
            node.name = toLower(s_.substr(ns, p_ - ns));
            bool selfClose = false;
            while (p_ < s_.size()) {
                while (p_ < s_.size() && isSpace(s_[p_])) ++p_;
                if (p_ >= s_.size()) break;
                if (s_[p_] == '>') {
                    ++p_;
                    break;
                }
                if (s_[p_] == '/') {
                    selfClose = true;
                    ++p_;
                    continue;
                }
                size_t as = p_;
                while (p_ < s_.size() && s_[p_] != '=' && !isSpace(s_[p_]) && s_[p_] != '>' && s_[p_] != '/') ++p_;
                std::string an = toLower(s_.substr(as, p_ - as));
                while (p_ < s_.size() && isSpace(s_[p_])) ++p_;
                std::string av;
                if (p_ < s_.size() && s_[p_] == '=') {
                    ++p_;
                    while (p_ < s_.size() && isSpace(s_[p_])) ++p_;
                    if (p_ < s_.size() && (s_[p_] == '"' || s_[p_] == '\'')) {
                        char q = s_[p_++];
                        size_t e = s_.find(q, p_);
                        if (e == std::string_view::npos) e = s_.size();
                        av = decodeEntities(s_.substr(p_, e - p_));
                        p_ = e + 1;
                    } else {
                        size_t vs = p_;
                        while (p_ < s_.size() && !isSpace(s_[p_]) && s_[p_] != '>') ++p_;
                        av = decodeEntities(s_.substr(vs, p_ - vs));
                    }
                }
                if (!an.empty()) node.attrs.emplace_back(std::move(an), std::move(av));
                else if (p_ < s_.size() && s_[p_] != '>' && s_[p_] != '/') ++p_;
            }
            XmlNode* parent = stack.back();
            parent->children.push_back(std::move(node));
            if (!selfClose && stack.size() < 64) stack.push_back(&parent->children.back());
        }
    }

private:
    std::string_view s_;
    size_t p_ = 0;
};

void collectItems(const XmlNode& n, std::vector<const XmlNode*>& out, int depth) {
    if (depth > 8) return;
    for (auto& c : n.children) {
        if (c.name == "item" || c.name == "entry" || c.name == "atom:entry") out.push_back(&c);
        else collectItems(c, out, depth + 1);
    }
}

std::string cleanText(const std::string& s) {
    std::string t(trim(s));
    collapseSpaces(t);
    return t;
}

bool isImageUrl(const std::string& u, const std::string& type, const std::string& medium) {
    if (startsWith(type, "image/") || medium == "image") return true;
    if (!type.empty() || !medium.empty()) return false;
    std::string l = toLower(u.substr(0, u.find('?')));
    return endsWith(l, ".jpg") || endsWith(l, ".jpeg") || endsWith(l, ".png") || endsWith(l, ".webp") ||
           endsWith(l, ".gif");
}

}  // namespace

std::vector<NewsItem> parseFeed(const std::string& xmlUtf8, const std::string& defaultSource) {
    std::vector<NewsItem> items;
    std::string_view xml(xmlUtf8);
    if (startsWith(xml, "\xEF\xBB\xBF")) xml.remove_prefix(3);
    XmlNode root;
    XmlParser(xml).parse(root);
    std::vector<const XmlNode*> nodes;
    collectItems(root, nodes, 0);
    for (const XmlNode* n : nodes) {
        NewsItem it;
        bool atom = n->name != "item";
        std::string descHtml;
        for (auto& c : n->children) {
            const std::string& nm = c.name;
            if (nm == "title") {
                it.title = stripHtml(c.text);
            } else if (nm == "link") {
                if (atom || !c.attr("href").empty()) {
                    std::string rel = c.attr("rel");
                    std::string href = c.attr("href");
                    if (rel == "enclosure" && isImageUrl(href, c.attr("type"), "")) {
                        if (it.imageUrl.empty()) it.imageUrl = href;
                    } else if ((rel.empty() || rel == "alternate") && (it.link.empty() || rel == "alternate")) {
                        it.link = href;
                    }
                    if (it.link.empty() && href.empty()) it.link = cleanText(c.text);
                } else {
                    it.link = cleanText(c.text);
                }
            } else if (nm == "guid" || nm == "id") {
                std::string g = cleanText(c.text);
                if (it.link.empty() && (startsWith(g, "http://") || startsWith(g, "https://")) &&
                    c.attr("ispermalink") != "false")
                    it.link = g;
            } else if (nm == "description" || nm == "summary" || nm == "content:encoded" ||
                       (nm == "content" && atom)) {
                if (descHtml.empty() || nm == "description" || nm == "summary") {
                    if (!c.text.empty()) descHtml = c.text;
                }
                // obrazek z <img src=...> w opisie
                if (it.imageUrl.empty()) {
                    std::string low = toLower(c.text);
                    size_t img = low.find("<img");
                    if (img != std::string::npos) {
                        size_t src = low.find("src=", img);
                        size_t close = low.find('>', img);
                        if (src != std::string::npos && (close == std::string::npos || src < close)) {
                            size_t q = src + 4;
                            char quote = q < low.size() ? c.text[q] : 0;
                            if (quote == '"' || quote == '\'') {
                                size_t e = c.text.find(quote, q + 1);
                                if (e != std::string::npos) it.imageUrl = decodeEntities(c.text.substr(q + 1, e - q - 1));
                            }
                        }
                    }
                }
            } else if (nm == "pubdate" || nm == "updated" || nm == "published" || nm == "dc:date") {
                if (it.published == 0 || nm == "published" || nm == "pubdate") {
                    int64_t t = parseDate(cleanText(c.text));
                    if (t > 0) it.published = t;
                }
            } else if (nm == "source") {
                std::string s = cleanText(c.text);
                if (s.empty()) {
                    if (const XmlNode* t = c.child("title")) s = cleanText(t->text);
                }
                if (!s.empty()) it.source = stripHtml(s);
            } else if (nm == "enclosure") {
                std::string u = c.attr("url");
                if (it.imageUrl.empty() && !u.empty() && isImageUrl(u, c.attr("type"), "")) it.imageUrl = u;
            } else if (nm == "media:content" || nm == "media:thumbnail") {
                std::string u = c.attr("url");
                if (!u.empty() && (nm == "media:thumbnail" || isImageUrl(u, c.attr("type"), c.attr("medium")))) {
                    if (it.imageUrl.empty() || nm == "media:content") {
                        if (it.imageUrl.empty()) it.imageUrl = u;
                    }
                }
                if (it.imageUrl.empty())
                    if (const XmlNode* th = c.child("media:thumbnail")) it.imageUrl = th->attr("url");
            } else if (nm == "media:group") {
                for (auto& g : c.children)
                    if ((g.name == "media:content" || g.name == "media:thumbnail") && it.imageUrl.empty()) {
                        std::string u = g.attr("url");
                        if (!u.empty() && (g.name == "media:thumbnail" || isImageUrl(u, g.attr("type"), g.attr("medium"))))
                            it.imageUrl = u;
                    }
            } else if (nm == "author" && atom && it.source.empty()) {
                // nie nadpisujemy źródła autorem
            }
        }
        it.description = stripHtml(descHtml);
        if (it.description.size() > 600) {
            size_t cut = 600;
            while (cut > 0 && ((unsigned char)it.description[cut] & 0xC0) == 0x80) --cut;
            it.description = it.description.substr(0, cut) + "…";
        }
        // Google News: "Nagłówek - Źródło"
        if (it.source.empty() || it.title.size() > it.source.size() + 3) {
            size_t dash = it.title.rfind(" - ");
            if (dash != std::string::npos && dash > 0) {
                std::string tail = it.title.substr(dash + 3);
                if (it.source.empty() && tail.size() <= 60) {
                    it.source = tail;
                    it.title.resize(dash);
                } else if (!it.source.empty() && tail == it.source) {
                    it.title.resize(dash);
                }
            }
        }
        // Opis Google News to zwykle sam tytuł z linkiem — usuwamy duplikat.
        if (!it.description.empty() && startsWith(it.description, it.title)) {
            std::string rest(trim(std::string_view(it.description).substr(it.title.size())));
            if (rest.empty() || rest == it.source) it.description.clear();
        }
        if (it.source.empty()) it.source = defaultSource;
        if (it.title.empty() && it.link.empty()) continue;
        items.push_back(std::move(it));
    }
    return items;
}

// ---------------------------------------------------------------- JSON
namespace {

const Json& nullJson() {
    static const Json n;
    return n;
}

class JsonParser {
public:
    explicit JsonParser(std::string_view s) : s_(s) {}
    bool parseRoot(Json& out) {
        skipWs();
        if (!value(out, 0)) return false;
        skipWs();
        return p_ == s_.size();
    }

private:
    std::string_view s_;
    size_t p_ = 0;

    void skipWs() {
        while (p_ < s_.size() && (s_[p_] == ' ' || s_[p_] == '\t' || s_[p_] == '\n' || s_[p_] == '\r')) ++p_;
    }
    bool lit(const char* w) {
        size_t n = std::strlen(w);
        if (s_.compare(p_, n, w) != 0) return false;
        p_ += n;
        return true;
    }
    bool hex4(uint32_t& v) {
        if (p_ + 4 > s_.size()) return false;
        v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = s_[p_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
            else return false;
        }
        return true;
    }
    bool string(std::string& out) {
        if (p_ >= s_.size() || s_[p_] != '"') return false;
        ++p_;
        while (p_ < s_.size()) {
            char c = s_[p_++];
            if (c == '"') return true;
            if (c != '\\') {
                if ((unsigned char)c < 0x20) return false;
                out += c;
                continue;
            }
            if (p_ >= s_.size()) return false;
            char e = s_[p_++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t cp;
                    if (!hex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        uint32_t lo;
                        if (p_ + 6 <= s_.size() && s_[p_] == '\\' && s_[p_ + 1] == 'u') {
                            size_t save = p_;
                            p_ += 2;
                            if (hex4(lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            } else {
                                p_ = save;
                                cp = 0xFFFD;
                            }
                        } else {
                            cp = 0xFFFD;
                        }
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        cp = 0xFFFD;
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default: return false;
            }
        }
        return false;
    }
    bool number(double& out) {
        size_t st = p_;
        if (p_ < s_.size() && s_[p_] == '-') ++p_;
        if (p_ >= s_.size() || !(s_[p_] >= '0' && s_[p_] <= '9')) return false;
        while (p_ < s_.size() && s_[p_] >= '0' && s_[p_] <= '9') ++p_;
        if (p_ < s_.size() && s_[p_] == '.') {
            ++p_;
            if (p_ >= s_.size() || !(s_[p_] >= '0' && s_[p_] <= '9')) return false;
            while (p_ < s_.size() && s_[p_] >= '0' && s_[p_] <= '9') ++p_;
        }
        if (p_ < s_.size() && (s_[p_] == 'e' || s_[p_] == 'E')) {
            ++p_;
            if (p_ < s_.size() && (s_[p_] == '+' || s_[p_] == '-')) ++p_;
            if (p_ >= s_.size() || !(s_[p_] >= '0' && s_[p_] <= '9')) return false;
            while (p_ < s_.size() && s_[p_] >= '0' && s_[p_] <= '9') ++p_;
        }
        // strtod zależy od locale ("," w pl_PL) — parsujemy ręcznie dla zwykłych liczb
        std::string_view t = s_.substr(st, p_ - st);
        bool neg = t[0] == '-';
        size_t i = neg ? 1 : 0;
        double v = 0;
        while (i < t.size() && t[i] >= '0' && t[i] <= '9') v = v * 10 + (t[i++] - '0');
        if (i < t.size() && t[i] == '.') {
            ++i;
            double scale = 0.1;
            // dokładniej: zbieramy cyfry jako całkowitą i dzielimy
            uint64_t frac = 0;
            int nd = 0;
            while (i < t.size() && t[i] >= '0' && t[i] <= '9') {
                if (nd < 18) {
                    frac = frac * 10 + uint64_t(t[i] - '0');
                    ++nd;
                }
                ++i;
            }
            (void)scale;
            v += double(frac) / std::pow(10.0, nd);
        }
        if (i < t.size() && (t[i] == 'e' || t[i] == 'E')) {
            ++i;
            bool eneg = false;
            if (t[i] == '+' || t[i] == '-') eneg = t[i++] == '-';
            int ex = 0;
            while (i < t.size() && t[i] >= '0' && t[i] <= '9') {
                if (ex < 10000) ex = ex * 10 + (t[i] - '0');
                ++i;
            }
            v *= std::pow(10.0, eneg ? -ex : ex);
        }
        out = neg ? -v : v;
        return true;
    }
    bool value(Json& out, int depth) {
        if (depth > 200) return false;
        skipWs();
        if (p_ >= s_.size()) return false;
        char c = s_[p_];
        if (c == '{') {
            ++p_;
            out.type = Json::Object;
            skipWs();
            if (p_ < s_.size() && s_[p_] == '}') {
                ++p_;
                return true;
            }
            while (true) {
                skipWs();
                std::string key;
                if (!string(key)) return false;
                skipWs();
                if (p_ >= s_.size() || s_[p_] != ':') return false;
                ++p_;
                out.obj.emplace_back(std::move(key), Json());
                if (!value(out.obj.back().second, depth + 1)) return false;
                skipWs();
                if (p_ < s_.size() && s_[p_] == ',') {
                    ++p_;
                    continue;
                }
                if (p_ < s_.size() && s_[p_] == '}') {
                    ++p_;
                    return true;
                }
                return false;
            }
        }
        if (c == '[') {
            ++p_;
            out.type = Json::Array;
            skipWs();
            if (p_ < s_.size() && s_[p_] == ']') {
                ++p_;
                return true;
            }
            while (true) {
                out.arr.emplace_back();
                if (!value(out.arr.back(), depth + 1)) return false;
                skipWs();
                if (p_ < s_.size() && s_[p_] == ',') {
                    ++p_;
                    continue;
                }
                if (p_ < s_.size() && s_[p_] == ']') {
                    ++p_;
                    return true;
                }
                return false;
            }
        }
        if (c == '"') {
            out.type = Json::String;
            return string(out.str);
        }
        if (lit("true")) {
            out.type = Json::Bool;
            out.b = true;
            return true;
        }
        if (lit("false")) {
            out.type = Json::Bool;
            out.b = false;
            return true;
        }
        if (lit("null")) {
            out.type = Json::Null;
            return true;
        }
        out.type = Json::Number;
        return number(out.num);
    }
};

}  // namespace

const Json& Json::operator[](const std::string& key) const {
    if (type != Object) return nullJson();
    for (auto& kv : obj)
        if (kv.first == key) return kv.second;
    return nullJson();
}

const Json& Json::operator[](size_t i) const {
    if (type != Array || i >= arr.size()) return nullJson();
    return arr[i];
}

Json Json::parse(const std::string& text, bool* ok) {
    Json j;
    std::string_view s(text);
    if (startsWith(s, "\xEF\xBB\xBF")) s.remove_prefix(3);
    bool good = JsonParser(s).parseRoot(j);
    if (!good) j = Json();
    if (ok) *ok = good;
    return j;
}

}  // namespace gm
