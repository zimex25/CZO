// CZO — pomiar tekstu DirectWrite.
#include "app/win.h"
#include "app/text_measurer.h"

#include <algorithm>
#include <cstdio>

namespace app {

DWriteMeasurer& DWriteMeasurer::instance() {
    static DWriteMeasurer m;
    return m;
}

DWriteMeasurer::DWriteMeasurer() {
    IUnknown* unk = nullptr;
    if (SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), &unk)) && unk) {
        factory_.attach(static_cast<IDWriteFactory*>(unk));
        factory_->GetSystemFontCollection(sysFonts_.put(), FALSE);
    }
}

bool DWriteMeasurer::familyExists(const std::wstring& name) {
    if (!sysFonts_) return false;
    UINT32 idx = 0;
    BOOL exists = FALSE;
    if (FAILED(sysFonts_->FindFamilyName(name.c_str(), &idx, &exists))) return false;
    return exists != FALSE;
}

std::wstring DWriteMeasurer::resolveFamily(const std::string& css) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        auto it = familyCache_.find(css);
        if (it != familyCache_.end()) return it->second;
    }
    std::wstring result;
    for (auto& raw : split(css, ',')) {
        std::string f = raw;
        // obetnij spacje i cudzysłowy
        while (!f.empty() && (f.front() == ' ' || f.front() == '"' || f.front() == '\'' || f.front() == '\t')) f.erase(f.begin());
        while (!f.empty() && (f.back() == ' ' || f.back() == '"' || f.back() == '\'' || f.back() == '\t')) f.pop_back();
        if (f.empty()) continue;
        std::string l = lower(f);
        std::wstring cand;
        if (l == "sans-serif" || l == "system-ui" || l == "-apple-system" || l == "blinkmacsystemfont" ||
            l == "ui-sans-serif" || l == "helvetica neue" || l == "roboto" || l == "inter")
            cand = (l == "sans-serif" || l == "system-ui" || l == "-apple-system" || l == "blinkmacsystemfont" ||
                    l == "ui-sans-serif")
                       ? L"Segoe UI"
                       : widen(f);
        else if (l == "serif" || l == "ui-serif") cand = L"Georgia";
        else if (l == "monospace" || l == "ui-monospace") cand = L"Consolas";
        else if (l == "cursive") cand = L"Comic Sans MS";
        else if (l == "fantasy") cand = L"Impact";
        else if (l == "helvetica") cand = L"Arial";
        else cand = widen(f);
        if (familyExists(cand)) { result = cand; break; }
    }
    if (result.empty()) result = L"Segoe UI";
    std::lock_guard<std::mutex> lk(mu_);
    if (familyCache_.size() > 512) familyCache_.clear();
    familyCache_[css] = result;
    return result;
}

std::string DWriteMeasurer::key(const gm::FontDesc& f) {
    char b[48];
    snprintf(b, sizeof b, "|%d|%d|%d", (int)(f.size * 100 + 0.5f), f.weight, f.italic ? 1 : 0);
    return f.family + b;
}

Com<IDWriteTextFormat> DWriteMeasurer::format(const gm::FontDesc& font) {
    Com<IDWriteTextFormat> out;
    if (!factory_) return out;
    std::string k = key(font);
    {
        std::lock_guard<std::mutex> lk(mu_);
        auto it = formats_.find(k);
        if (it != formats_.end()) return it->second;
    }
    std::wstring fam = resolveFamily(font.family);
    int w = std::max(100, std::min(950, font.weight));
    float size = font.size > 0.5f ? font.size : 0.5f;
    if (FAILED(factory_->CreateTextFormat(fam.c_str(), nullptr, (DWRITE_FONT_WEIGHT)w,
                                          font.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
                                          DWRITE_FONT_STRETCH_NORMAL, size, L"pl-pl", out.put())))
        return Com<IDWriteTextFormat>();
    out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    std::lock_guard<std::mutex> lk(mu_);
    if (formats_.size() > 400) formats_.clear();   // rzadkie — strony z setkami rozmiarów
    formats_[k] = out;
    return out;
}

gm::FontMetrics DWriteMeasurer::metrics(const gm::FontDesc& font) {
    std::string k = key(font);
    {
        std::lock_guard<std::mutex> lk(mu_);
        auto it = metrics_.find(k);
        if (it != metrics_.end()) return it->second;
    }
    gm::FontMetrics m;
    m.ascent = font.size * 0.9f;
    m.descent = font.size * 0.22f;
    m.lineGap = 0;
    if (sysFonts_) {
        std::wstring fam = resolveFamily(font.family);
        UINT32 idx = 0;
        BOOL exists = FALSE;
        if (SUCCEEDED(sysFonts_->FindFamilyName(fam.c_str(), &idx, &exists)) && exists) {
            Com<IDWriteFontFamily> family;
            if (SUCCEEDED(sysFonts_->GetFontFamily(idx, family.put()))) {
                Com<IDWriteFont> f;
                int w = std::max(100, std::min(950, font.weight));
                if (SUCCEEDED(family->GetFirstMatchingFont((DWRITE_FONT_WEIGHT)w, DWRITE_FONT_STRETCH_NORMAL,
                                                           font.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
                                                           f.put()))) {
                    DWRITE_FONT_METRICS fm{};
                    f->GetMetrics(&fm);
                    if (fm.designUnitsPerEm) {
                        float s = font.size / fm.designUnitsPerEm;
                        m.ascent = fm.ascent * s;
                        m.descent = fm.descent * s;
                        m.lineGap = fm.lineGap * s;
                    }
                }
            }
        }
    }
    std::lock_guard<std::mutex> lk(mu_);
    if (metrics_.size() > 1000) metrics_.clear();
    metrics_[k] = m;
    return m;
}

float DWriteMeasurer::widthW(const gm::FontDesc& font, const wchar_t* text, size_t len) {
    if (!len || !factory_) return 0;
    Com<IDWriteTextFormat> fmt = format(font);
    if (!fmt) return font.size * 0.5f * len;
    Com<IDWriteTextLayout> lay;
    if (FAILED(factory_->CreateTextLayout(text, (UINT32)len, fmt.get(), 100000.f, 10000.f, lay.put())))
        return font.size * 0.5f * len;
    DWRITE_TEXT_METRICS tm{};
    if (FAILED(lay->GetMetrics(&tm))) return font.size * 0.5f * len;
    return tm.widthIncludingTrailingWhitespace;
}

float DWriteMeasurer::width(const gm::FontDesc& font, const std::string& utf8) {
    if (utf8.empty()) return 0;
    std::string k;
    k.reserve(font.family.size() + utf8.size() + 24);
    k = key(font);
    k += '\x1f';
    k += utf8;
    {
        std::lock_guard<std::mutex> lk(mu_);
        auto it = widths_.find(k);
        if (it != widths_.end()) return it->second;
    }
    std::wstring w = widen(utf8);
    float r = widthW(font, w.data(), w.size());
    std::lock_guard<std::mutex> lk(mu_);
    // cache ograniczony do ~2 MB
    if (widthsBytes_ > 2u * 1024 * 1024) { widths_.clear(); widthsBytes_ = 0; }
    if (widths_.emplace(std::move(k), r).second) widthsBytes_ += utf8.size() + font.family.size() + 64;
    return r;
}

void DWriteMeasurer::trim() {
    std::lock_guard<std::mutex> lk(mu_);
    std::unordered_map<std::string, float>().swap(widths_);
    widthsBytes_ = 0;
}

}  // namespace app
