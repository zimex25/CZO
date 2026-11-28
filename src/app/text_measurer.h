// CZO — pomiar tekstu DirectWrite (implementacja gm::TextMeasurer). Bezpieczny wątkowo.
#pragma once
#include <windows.h>
#include <dwrite.h>
#include <mutex>
#include <string>
#include <unordered_map>

#include "app/util.h"
#include "gm/layout.h"

namespace app {

class DWriteMeasurer : public gm::TextMeasurer {
public:
    static DWriteMeasurer& instance();
    bool ok() const { return (bool)factory_; }
    IDWriteFactory* factory() const { return factory_.get(); }

    float width(const gm::FontDesc& font, const std::string& utf8) override;
    gm::FontMetrics metrics(const gm::FontDesc& font) override;
    float widthW(const gm::FontDesc& font, const wchar_t* text, size_t len);

    /// Format tekstu (bez zawijania) dla danego fontu — współdzielony, niezmienny (można używać z każdego wątku).
    Com<IDWriteTextFormat> format(const gm::FontDesc& font);
    /// Pierwsza istniejąca w systemie rodzina z listy CSS (bez cudzysłowów; generyczne zamienione).
    std::wstring resolveFamily(const std::string& cssFamily);
    /// Czyści cache szerokości (np. po zwolnieniu pamięci).
    void trim();

private:
    DWriteMeasurer();
    std::string key(const gm::FontDesc& f);
    bool familyExists(const std::wstring& name);

    Com<IDWriteFactory> factory_;
    Com<IDWriteFontCollection> sysFonts_;
    std::mutex mu_;
    std::unordered_map<std::string, std::wstring> familyCache_;
    std::unordered_map<std::string, Com<IDWriteTextFormat>> formats_;
    std::unordered_map<std::string, gm::FontMetrics> metrics_;
    std::unordered_map<std::string, float> widths_;   // klucz: font + '\x1f' + tekst
    size_t widthsBytes_ = 0;
};

}  // namespace app
