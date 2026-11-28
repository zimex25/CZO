// CZO — cache obrazków (WIC + Direct2D).
#include "app/win.h"
#include "app/images.h"

#include <wincodec.h>
#include <d2d1_3.h>
#include <shlwapi.h>
#include <cmath>
#include <cstdio>
#include <algorithm>

#include "app/shield.h"
#include "app/tasks.h"
#include "gm/html.h"

namespace app {

namespace {
constexpr size_t kBudget = 48u * 1024 * 1024;
constexpr int kMaxDim = 2048;
constexpr size_t kMaxEntries = 1500;

Com<IWICImagingFactory> wicFactory() {
    // Fabryka WIC jest wolnowątkowa; tworzymy po jednej na wątek (tani obiekt), by nie dzielić stanu.
    Com<IWICImagingFactory> f;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(f.put()));
    return f;
}
}  // namespace

// ---------------------------------------------------------------- SVG (Direct2D SVG, Windows 10 1703+)
static bool looksLikeSvg(const std::string& b) {
    size_t n = std::min<size_t>(b.size(), 4096);
    for (size_t i = 0; i + 4 <= n; ++i)
        if (b[i] == '<' && (b[i + 1] == 's' || b[i + 1] == 'S') && (b[i + 2] == 'v' || b[i + 2] == 'V') &&
            (b[i + 3] == 'g' || b[i + 3] == 'G'))
            return true;
    return false;
}

/// Rozmiar naturalny z atrybutów korzenia <svg> (width/height w px, inaczej viewBox, inaczej 300x150).
static void svgNaturalSize(const std::string& b, float& w, float& h, float vb[4], bool& hasVb) {
    w = h = -1;
    hasVb = false;
    size_t st = b.find("<svg");
    if (st == std::string::npos) st = b.find("<SVG");
    size_t en = st == std::string::npos ? std::string::npos : b.find('>', st);
    std::string tag = st == std::string::npos || en == std::string::npos ? std::string() : b.substr(st, en - st);
    auto attr = [&](const char* name) -> std::string {
        size_t p = 0;
        std::string key = std::string(" ") + name + "=";
        while ((p = tag.find(key, p)) != std::string::npos) {
            p += key.size();
            if (p < tag.size() && (tag[p] == '"' || tag[p] == '\'')) {
                char q = tag[p];
                size_t e = tag.find(q, p + 1);
                if (e != std::string::npos) return tag.substr(p + 1, e - p - 1);
            }
        }
        return std::string();
    };
    auto num = [](const std::string& v) -> float {
        if (v.empty() || v.find('%') != std::string::npos) return -1;
        char* end = nullptr;
        double d = std::strtod(v.c_str(), &end);
        if (end == v.c_str() || d <= 0) return -1;
        std::string unit(end);
        if (unit == "em") d *= 16;
        else if (unit == "pt") d *= 96.0 / 72.0;
        return (float)d;
    };
    w = num(attr("width"));
    h = num(attr("height"));
    std::string v = attr("viewBox");
    if (v.empty()) v = attr("viewbox");
    if (!v.empty()) {
        for (auto& ch : v) if (ch == ',') ch = ' ';
        if (std::sscanf(v.c_str(), "%f %f %f %f", &vb[0], &vb[1], &vb[2], &vb[3]) == 4 && vb[2] > 0 && vb[3] > 0) hasVb = true;
    }
    if (hasVb) {
        if (w < 0 && h < 0) { w = vb[2]; h = vb[3]; }
        else if (w < 0) w = h * vb[2] / vb[3];
        else if (h < 0) h = w * vb[3] / vb[2];
    }
    if (w < 0) w = 300;
    if (h < 0) h = 150;
}

static bool svgDecode(const std::string& bytes, int maxDim, int& natW, int& natH, int& outW, int& outH,
                      std::vector<uint8_t>& pixels) {
    float w, h, vb[4];
    bool hasVb;
    svgNaturalSize(bytes, w, h, vb, hasVb);
    natW = std::max(1, (int)std::lround(w));
    natH = std::max(1, (int)std::lround(h));
    // rysujemy w 2x (ostre na ekranach HiDPI i przy powiększeniu), w granicach maxDim
    float scale = std::min(2.f, (float)maxDim / std::max(w, h));
    if (scale <= 0) scale = 1;
    UINT ow = (UINT)std::max(1L, std::lround(w * scale)), oh = (UINT)std::max(1L, std::lround(h * scale));
    Com<IWICImagingFactory> wf = wicFactory();
    if (!wf) return false;
    Com<IWICBitmap> bmp;
    if (FAILED(wf->CreateBitmap(ow, oh, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, bmp.put()))) return false;
    Com<ID2D1Factory> fac;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr, (void**)fac.put())))
        return false;
    Com<ID2D1RenderTarget> rt;
    D2D1_RENDER_TARGET_PROPERTIES rp = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.f, 96.f);
    if (FAILED(fac->CreateWicBitmapRenderTarget(bmp.get(), rp, rt.put()))) return false;
    Com<ID2D1DeviceContext5> dc;
    if (FAILED(rt->QueryInterface(__uuidof(ID2D1DeviceContext5), (void**)dc.put()))) return false;   // Windows < 1703
    // Root <svg>: drop width/height, add width/height="100%" and (when missing) a viewBox, so the drawing scales to
    // the whole bitmap. Setting these through the D2D DOM after parsing does not rescale reliably.
    std::string svg = bytes;
    {
        size_t st0 = svg.find("<svg");
        if (st0 == std::string::npos) st0 = svg.find("<SVG");
        size_t en = st0 == std::string::npos ? std::string::npos : svg.find('>', st0);
        if (en != std::string::npos) {
            std::string tag = svg.substr(st0, en - st0);
            auto dropAttr = [&](const char* name) {
                size_t p = 0;
                std::string key = std::string(" ") + name + "=";
                while ((p = tag.find(key, p)) != std::string::npos) {
                    size_t q = p + key.size();
                    if (q < tag.size() && (tag[q] == '"' || tag[q] == '\'')) {
                        size_t e = tag.find(tag[q], q + 1);
                        if (e == std::string::npos) break;
                        tag.erase(p, e + 1 - p);
                    } else {
                        p = q;
                    }
                }
            };
            dropAttr("width");
            dropAttr("height");
            if (!hasVb) {
                char vbuf[96];
                std::snprintf(vbuf, sizeof vbuf, " viewBox=\"0 0 %g %g\"", (double)w, (double)h);
                tag += vbuf;
            }
            bool selfClose = !tag.empty() && tag.back() == '/';
            if (selfClose) tag.pop_back();
            tag += " width=\"100%\" height=\"100%\"";
            if (selfClose) tag += '/';
            svg = svg.substr(0, st0) + tag + svg.substr(en);
        }
    }
    Com<IStream> st;
    st.attach(SHCreateMemStream((const BYTE*)svg.data(), (UINT)svg.size()));
    if (!st) return false;
    Com<ID2D1SvgDocument> doc;
    if (FAILED(dc->CreateSvgDocument(st.get(), D2D1::SizeF((float)ow, (float)oh), doc.put()))) return false;
    dc->BeginDraw();
    dc->Clear(D2D1::ColorF(0, 0, 0, 0));
    dc->DrawSvgDocument(doc.get());
    if (FAILED(dc->EndDraw())) return false;
    pixels.assign((size_t)ow * oh * 4, 0);
    if (FAILED(bmp->CopyPixels(nullptr, ow * 4, (UINT)pixels.size(), pixels.data()))) { pixels.clear(); return false; }
    outW = (int)ow;
    outH = (int)oh;
    return true;
}

bool wicDecode(const std::string& bytes, int maxDim, int preferSize, int& natW, int& natH, int& outW, int& outH,
               std::vector<uint8_t>& pixels) {
    if (bytes.empty()) return false;
    if (looksLikeSvg(bytes)) return svgDecode(bytes, maxDim, natW, natH, outW, outH, pixels);
    Com<IWICImagingFactory> f = wicFactory();
    if (!f) return false;
    Com<IWICStream> stream;
    if (FAILED(f->CreateStream(stream.put()))) return false;
    if (FAILED(stream->InitializeFromMemory((BYTE*)bytes.data(), (DWORD)bytes.size()))) return false;
    Com<IWICBitmapDecoder> dec;
    if (FAILED(f->CreateDecoderFromStream(stream.get(), nullptr, WICDecodeMetadataCacheOnDemand, dec.put()))) return false;
    UINT frames = 0;
    dec->GetFrameCount(&frames);
    if (!frames) return false;
    UINT pick = 0;
    if (frames > 1 && preferSize > 0) {
        // ICO: wybierz klatkę najbliższą preferowanemu rozmiarowi (większą lub równą)
        int bestDiff = 1 << 30;
        for (UINT i = 0; i < frames && i < 32; ++i) {
            Com<IWICBitmapFrameDecode> fr;
            if (FAILED(dec->GetFrame(i, fr.put()))) continue;
            UINT w = 0, h = 0;
            fr->GetSize(&w, &h);
            int d = (int)w >= preferSize ? (int)w - preferSize : (preferSize - (int)w) * 4;
            if (d < bestDiff) { bestDiff = d; pick = i; }
        }
    }
    Com<IWICBitmapFrameDecode> frame;
    if (FAILED(dec->GetFrame(pick, frame.put()))) return false;
    UINT w = 0, h = 0;
    if (FAILED(frame->GetSize(&w, &h)) || !w || !h || w > 30000 || h > 30000) return false;
    natW = (int)w;
    natH = (int)h;
    Com<IWICBitmapSource> src;
    src.share(frame.get());
    UINT tw = w, th = h;
    if ((int)std::max(w, h) > maxDim) {
        double s = (double)maxDim / std::max(w, h);
        tw = std::max<UINT>(1, (UINT)(w * s));
        th = std::max<UINT>(1, (UINT)(h * s));
        Com<IWICBitmapScaler> sc;
        if (FAILED(f->CreateBitmapScaler(sc.put()))) return false;
        if (FAILED(sc->Initialize(src.get(), tw, th, WICBitmapInterpolationModeFant))) return false;
        src.share(sc.get());
    }
    Com<IWICFormatConverter> conv;
    if (FAILED(f->CreateFormatConverter(conv.put()))) return false;
    if (FAILED(conv->Initialize(src.get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                WICBitmapPaletteTypeMedianCut)))
        return false;
    pixels.assign((size_t)tw * th * 4, 0);
    if (FAILED(conv->CopyPixels(nullptr, tw * 4, (UINT)pixels.size(), pixels.data()))) {
        pixels.clear();
        return false;
    }
    outW = (int)tw;
    outH = (int)th;
    return true;
}

ImageCache& ImageCache::instance() {
    static ImageCache c;
    return c;
}

void ImageCache::touch(Entry& e, const std::string& url) {
    e.lastUse = tickMs();
    if (e.lru != lru_.begin()) lru_.splice(lru_.begin(), lru_, e.lru);
}

size_t ImageCache::entryBytes(const Entry& e) const {
    size_t b = e.encoded.capacity() + e.pixels.capacity();
    if (e.bmp) b += (size_t)e.pw * e.ph * 4;
    return b;
}

bool ImageCache::size(const std::string& url, const ImageRequestCtx& ctx, int& w, int& h) {
    if (url.empty()) return false;
    std::unique_lock<std::mutex> lk(mu_);
    auto it = map_.find(url);
    if (it != map_.end()) {
        Entry& e = it->second;
        if (e.state == State::Ready || (e.w > 0 && e.h > 0)) {
            w = e.w;
            h = e.h;
            touch(e, url);
            return e.w > 0;
        }
        if (e.state != State::Failed && ctx.tabId) e.waiters.insert(ctx.tabId);
        return false;
    }
    lk.unlock();
    startFetch(url, ctx);
    return false;
}

void ImageCache::request(const std::string& url, const ImageRequestCtx& ctx) {
    int w, h;
    size(url, ctx, w, h);
}

bool ImageCache::failed(const std::string& url) {
    std::lock_guard<std::mutex> lk(mu_);
    auto it = map_.find(url);
    return it != map_.end() && it->second.state == State::Failed;
}

void ImageCache::startFetch(const std::string& url, const ImageRequestCtx& ctx) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (map_.count(url)) return;
        if (map_.size() >= kMaxEntries) {
            // usuń najstarsze bez bitmap
            for (auto it = lru_.rbegin(); it != lru_.rend() && map_.size() >= kMaxEntries;) {
                auto me = map_.find(*it);
                ++it;
                if (me != map_.end() && me->second.state != State::Loading && me->second.state != State::Decoding &&
                    !me->second.bmp) {
                    lru_.erase(me->second.lru);
                    map_.erase(me);
                }
            }
        }
        lru_.push_front(url);
        Entry& e = map_[url];
        e.lru = lru_.begin();
        e.lastUse = tickMs();
        e.preferSize = ctx.preferSize;
        if (ctx.tabId) e.waiters.insert(ctx.tabId);
    }
    std::string scheme = schemeOf(url);
    if (scheme != "http" && scheme != "https") {
        if (scheme == "czo-svg") {   // wbudowany <svg> ze strony (znaczniki zserializowane przez layout)
            seed(url, url.substr(8), ctx);
            return;
        }
        // data: obrazki obsługujemy prosto (base64)
        if (scheme == "data") {
            size_t comma = url.find(',');
            std::string meta = url.substr(0, comma == std::string::npos ? 0 : comma);
            std::string bytes;
            if (comma != std::string::npos && meta.find(";base64") != std::string::npos) {
                static const std::string tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
                int val = 0, bits = -8;
                for (size_t i = comma + 1; i < url.size(); ++i) {
                    char c = url[i];
                    if (c == '%' && i + 2 < url.size()) continue;
                    size_t p = tbl.find(c);
                    if (p == std::string::npos) continue;
                    val = (val << 6) + (int)p;
                    bits += 6;
                    if (bits >= 0) { bytes.push_back(char((val >> bits) & 0xFF)); bits -= 8; }
                }
            } else if (comma != std::string::npos) {
                // data:image/svg+xml,%3Csvg... (kodowanie procentowe)
                bytes = gm::urlDecode(url.substr(comma + 1));
            }
            ImageRequestCtx c2 = ctx;
            seed(url, std::move(bytes), c2);
            return;
        }
        std::lock_guard<std::mutex> lk(mu_);
        map_[url].state = State::Failed;
        return;
    }
    gm::Fetcher* f = fetcher_;
    runAsync(
        [this, url, ctx, f] {
            std::string body;
            bool blocked = shield().blockRequest(url, ctx.pageHost, gm::ResourceType::Image);
            if (!blocked && f) {
                gm::HttpRequest req;
                req.url = url;
                req.type = gm::ResourceType::Image;
                req.referrer = ctx.pageUrl;
                req.timeoutMs = 20000;
                req.maxBytes = 12u * 1024 * 1024;
                // bez image/avif: Windows bez dodatku AV1 nie dekoduje AVIF (serwery odsyłałyby obrazki, których nie pokażemy)
            req.headers.push_back({"Accept", "image/webp,image/png,image/jpeg,image/gif,image/svg+xml,image/*;q=0.8,*/*;q=0.5"});
                gm::HttpResponse r = f->fetch(req, ctx.jar);
                if (r.status >= 200 && r.status < 300) body = std::move(r.body);
            }
            {
                std::lock_guard<std::mutex> lk(mu_);
                auto it = map_.find(url);
                if (it == map_.end()) return;
                it->second.encoded = std::move(body);
                it->second.encoded.shrink_to_fit();
                it->second.state = State::Decoding;
            }
            decodeInto(url, true);
            finish(url);
        },
        false);
}

void ImageCache::seed(const std::string& url, std::string bytes, const ImageRequestCtx& ctx) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        auto it = map_.find(url);
        if (it == map_.end()) {
            lru_.push_front(url);
            Entry& e = map_[url];
            e.lru = lru_.begin();
            it = map_.find(url);
        }
        Entry& e = it->second;
        e.encoded = std::move(bytes);
        e.state = State::Decoding;
        e.lastUse = tickMs();
        if (ctx.tabId) e.waiters.insert(ctx.tabId);
    }
    runAsync([this, url] { decodeInto(url, true); finish(url); }, false);
}

void ImageCache::decodeInto(const std::string& url, bool keepPixels) {
    std::string enc;
    int prefer = 0;
    {
        std::lock_guard<std::mutex> lk(mu_);
        auto it = map_.find(url);
        if (it == map_.end()) return;
        enc = it->second.encoded;   // kopia — dekodowanie poza blokadą
        prefer = it->second.preferSize;
    }
    int nw = 0, nh = 0, ow = 0, oh = 0;
    std::vector<uint8_t> px;
    bool ok = !enc.empty() && wicDecode(enc, kMaxDim, prefer, nw, nh, ow, oh, px);
    std::lock_guard<std::mutex> lk(mu_);
    auto it = map_.find(url);
    if (it == map_.end()) return;
    Entry& e = it->second;
    e.redecodeQueued = false;
    if (!ok) {
        e.state = State::Failed;
        e.encoded.clear();
        e.encoded.shrink_to_fit();
        return;
    }
    e.w = nw;
    e.h = nh;
    e.pw = ow;
    e.ph = oh;
    e.pixels = std::move(px);
    e.state = State::Ready;
    enforceBudgetLocked(false);
}

void ImageCache::finish(const std::string& url) {
    std::set<int> waiters;
    {
        std::lock_guard<std::mutex> lk(mu_);
        auto it = map_.find(url);
        if (it == map_.end()) return;
        waiters.swap(it->second.waiters);
    }
    if (waiters.empty()) return;
    postUi([this, url, waiters] {
        if (!onReady) return;
        for (int t : waiters) onReady(t, url);
    });
}

ID2D1Bitmap* ImageCache::bitmap(const std::string& url, ID2D1RenderTarget* rt, uint64_t gen, int* natW, int* natH) {
    std::lock_guard<std::mutex> lk(mu_);
    auto it = map_.find(url);
    if (it == map_.end()) return nullptr;
    Entry& e = it->second;
    if (natW) *natW = e.w;
    if (natH) *natH = e.h;
    if (e.state != State::Ready) return nullptr;
    touch(e, url);
    if (e.bmp && e.bmpGen == gen) return e.bmp.get();
    e.bmp.reset();
    if (e.pixels.empty()) {
        // piksele zwolnione — zdekoduj ponownie w tle z zachowanych bajtów
        if (!e.redecodeQueued && !e.encoded.empty()) {
            e.redecodeQueued = true;
            e.waiters.insert(-1);   // -1 = "przerysuj aktywną kartę"
            runAsync([this, url] { decodeInto(url, true); finish(url); }, false);
        }
        return nullptr;
    }
    D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(rt->CreateBitmap(D2D1::SizeU(e.pw, e.ph), e.pixels.data(), e.pw * 4, bp, e.bmp.put()))) return nullptr;
    e.bmpGen = gen;
    // Bitmapa ma własną kopię — piksele w RAM zbędne.
    std::vector<uint8_t>().swap(e.pixels);
    return e.bmp.get();
}

void ImageCache::enforceBudgetLocked(bool uiThread) {
    size_t total = 0;
    for (auto& kv : map_) total += entryBytes(kv.second);
    if (total <= kBudget) return;
    // Od najdawniej używanych: najpierw piksele i bitmapy, potem zakodowane bajty.
    for (int pass = 0; pass < 2 && total > kBudget; ++pass) {
        for (auto it = lru_.rbegin(); it != lru_.rend() && total > kBudget; ++it) {
            auto me = map_.find(*it);
            if (me == map_.end()) continue;
            Entry& e = me->second;
            if (e.state != State::Ready) continue;
            size_t before = entryBytes(e);
            if (pass == 0) {
                std::vector<uint8_t>().swap(e.pixels);
                // Zasoby D2D zwalniamy tylko na wątku UI (fabryka jednowątkowa).
                if (uiThread) e.bmp.reset();
            } else {
                std::string().swap(e.encoded);
            }
            total -= before - entryBytes(e);
        }
    }
}

void ImageCache::housekeeping(uint64_t maxIdleMs) {
    std::lock_guard<std::mutex> lk(mu_);
    uint64_t now = tickMs();
    for (auto& kv : map_) {
        Entry& e = kv.second;
        if (e.bmp && now - e.lastUse > maxIdleMs) {
            e.bmp.reset();
            std::vector<uint8_t>().swap(e.pixels);
        }
    }
    enforceBudgetLocked(true);
}

void ImageCache::dropAllBitmaps() {
    std::lock_guard<std::mutex> lk(mu_);
    for (auto& kv : map_) kv.second.bmp.reset();
}

size_t ImageCache::memoryBytes() {
    std::lock_guard<std::mutex> lk(mu_);
    size_t total = 0;
    for (auto& kv : map_) total += entryBytes(kv.second);
    return total;
}

}  // namespace app
