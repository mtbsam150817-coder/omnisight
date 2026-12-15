// ReconX — Satellite view: real aerial photos of any place, inside the console.
//
// The terminal draws the picture itself (sixel; Windows Terminal 1.22+, WezTerm, mintty …), so it
// is the actual photo, not block pixels. Pan by dragging, zoom with the wheel, street and place
// names on top. Terminals without sixel get a half-block version.
//
// Imagery: Esri World Imagery (Maxar, Earthstar Geographics and others), with Esri's reference
// layers for roads and place names. Keyless, attribution shown on screen. Google Earth itself
// cannot be embedded in a console; g opens it in the browser at the same spot.
#include "platform.hpp"
#if !defined(_WIN32) && defined(OMNI_HAVE_WEBP)
#include <webp/decode.h>
#endif
#ifdef _WIN32
#include <wincodec.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <condition_variable>
#include <deque>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>

#include "modules.hpp"
#include "vendor/stb_image.h"   // the implementation is compiled in modules.cpp

using namespace ui;

namespace mod {
namespace {

constexpr double PI = 3.14159265358979323846;
constexpr int TILE = 256;
constexpr int ZMIN = 3, ZMAX = 19;

std::string fmt(double v, int prec) {
    char b[48];
    snprintf(b, sizeof b, "%.*f", prec, v);
    return b;
}

// ── images ──────────────────────────────────────────────────────────────────
struct Img {
    int w = 0, h = 0, ch = 3;
    std::vector<unsigned char> px;
    bool ok() const { return w > 0 && h > 0; }
    unsigned char* at(int x, int y) { return px.data() + ((size_t)y * w + x) * ch; }
    const unsigned char* at(int x, int y) const { return px.data() + ((size_t)y * w + x) * ch; }
};

#ifdef _WIN32
// WebP, TIFF, HEIC and anything else Windows can open: its own imaging component (WIC)
std::shared_ptr<Img> decode_wic(const std::string& data, int want) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::shared_ptr<Img> im;
    IWICImagingFactory* f = nullptr;
    IWICStream* st = nullptr;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICFormatConverter* cv = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
        SUCCEEDED(f->CreateStream(&st)) &&
        SUCCEEDED(st->InitializeFromMemory((BYTE*)data.data(), (DWORD)data.size())) &&
        SUCCEEDED(f->CreateDecoderFromStream(st, nullptr, WICDecodeMetadataCacheOnDemand, &dec)) && SUCCEEDED(dec->GetFrame(0, &fr)) &&
        SUCCEEDED(f->CreateFormatConverter(&cv)) &&
        SUCCEEDED(cv->Initialize(fr, want == 4 ? GUID_WICPixelFormat32bppRGBA : GUID_WICPixelFormat24bppRGB, WICBitmapDitherTypeNone, nullptr, 0,
                                 WICBitmapPaletteTypeCustom))) {
        UINT w = 0, h = 0;
        cv->GetSize(&w, &h);
        if (w && h && (size_t)w * h < 200'000'000) {
            im = std::make_shared<Img>();
            im->w = (int)w;
            im->h = (int)h;
            im->ch = want;
            im->px.resize((size_t)w * h * want);
            if (FAILED(cv->CopyPixels(nullptr, w * want, (UINT)im->px.size(), im->px.data()))) im.reset();
        }
    }
    for (IUnknown* u : std::initializer_list<IUnknown*>{cv, fr, dec, st, f})
        if (u) u->Release();
    if (SUCCEEDED(co)) CoUninitialize();
    return im;
}

#else
// WebP (the common one stb_image cannot read) through libwebp, when built with it (USE=webp).
std::shared_ptr<Img> decode_wic(const std::string& data, int want) {
#ifdef OMNI_HAVE_WEBP
    int w = 0, h = 0;
    if (!WebPGetInfo((const uint8_t*)data.data(), data.size(), &w, &h) || w <= 0 || h <= 0 || (size_t)w * h >= 200'000'000) return nullptr;
    uint8_t* px = want == 4 ? WebPDecodeRGBA((const uint8_t*)data.data(), data.size(), &w, &h) : WebPDecodeRGB((const uint8_t*)data.data(), data.size(), &w, &h);
    if (!px) return nullptr;
    auto im = std::make_shared<Img>();
    im->w = w;
    im->h = h;
    im->ch = want;
    im->px.assign(px, px + (size_t)w * h * want);
    WebPFree(px);
    return im;
#else
    (void)data;
    (void)want;
    return nullptr;
#endif
}

#endif

std::shared_ptr<Img> decode(const std::string& data, int want) {
    int w = 0, h = 0, comp = 0;
    unsigned char* raw = stbi_load_from_memory((const unsigned char*)data.data(), (int)data.size(), &w, &h, &comp, want);
    if (!raw) return data.size() > 16 ? decode_wic(data, want) : nullptr;
    auto im = std::make_shared<Img>();
    im->w = w;
    im->h = h;
    im->ch = want;
    im->px.assign(raw, raw + (size_t)w * h * want);
    stbi_image_free(raw);
    return im;
}

// ── Web Mercator ────────────────────────────────────────────────────────────
double world(int z) { return TILE * std::ldexp(1.0, z); }
double lon_px(double lon, int z) { return (lon + 180.0) / 360.0 * world(z); }
double lat_px(double lat, int z) {
    lat = std::max(-85.0511, std::min(85.0511, lat));
    double s = std::sin(lat * PI / 180.0);
    return (0.5 - std::log((1 + s) / (1 - s)) / (4 * PI)) * world(z);
}
double px_lon(double x, int z) { return x / world(z) * 360.0 - 180.0; }
double px_lat(double y, int z) {
    double n = PI - 2.0 * PI * y / world(z);
    return 180.0 / PI * std::atan(0.5 * (std::exp(n) - std::exp(-n)));
}
double metres_per_px(double lat, int z) { return 156543.03392 * std::cos(lat * PI / 180.0) / std::ldexp(1.0, z); }

// ── tiles: three layers, fetched by a small worker pool, cached in memory and on disk ──
enum Layer { IMAGERY = 0, ROADS = 1, PLACES = 2 };
const char* LAYER_URL[] = {
    "https://server.arcgisonline.com/ArcGIS/rest/services/World_Imagery/MapServer/tile/",
    "https://server.arcgisonline.com/ArcGIS/rest/services/Reference/World_Transportation/MapServer/tile/",
    "https://server.arcgisonline.com/ArcGIS/rest/services/Reference/World_Boundaries_and_Places/MapServer/tile/",
};

struct Key {
    int l, z, x, y;
    bool operator<(const Key& o) const { return std::tie(l, z, x, y) < std::tie(o.l, o.z, o.x, o.y); }
};

class Tiles {
  public:
    explicit Tiles(int workers) {
        dir_ = fsx::join(fsx::app_dir(), "data\\tmp\\tiles");
        fsx::mkdirs(dir_);
        for (int i = 0; i < workers; i++) pool_.emplace_back([this] { work(); });
    }
    ~Tiles() {
        {
            std::lock_guard<std::mutex> g(mx_);
            stop_ = true;
        }
        cv_.notify_all();
        for (auto& t : pool_) t.join();
    }
    // the tile if it is here; otherwise ask for it (newest requests first: the current view)
    std::shared_ptr<Img> get(const Key& k, bool request = true) {
        std::lock_guard<std::mutex> g(mx_);
        auto it = have_.find(k);
        if (it != have_.end()) return it->second;
        if (request && !asked_.count(k) && !failed_.count(k)) {
            asked_.insert(k);
            queue_.push_front(k);
            cv_.notify_one();
        }
        return nullptr;
    }
    int pending() {
        std::lock_guard<std::mutex> g(mx_);
        return (int)asked_.size();
    }
    // forget requests that are no longer on screen, so a fast pan does not queue the whole city
    void keep_only(const std::set<Key>& wanted) {
        std::lock_guard<std::mutex> g(mx_);
        std::deque<Key> q;
        for (auto& k : queue_)
            if (wanted.count(k)) q.push_back(k);
            else asked_.erase(k);
        queue_.swap(q);
        if (have_.size() > 900) {   // memory: about 200 KB a tile, keep the ones in view
            for (auto it = have_.begin(); it != have_.end();)
                it = wanted.count(it->first) ? std::next(it) : have_.erase(it);
        }
    }
    std::atomic<bool> fresh{false};   // something arrived since the last frame

  private:
    void work() {
        for (;;) {
            Key k;
            {
                std::unique_lock<std::mutex> g(mx_);
                cv_.wait(g, [this] { return stop_ || !queue_.empty(); });
                if (stop_) return;
                k = queue_.front();
                queue_.pop_front();
            }
            std::shared_ptr<Img> im = load(k);
            {
                std::lock_guard<std::mutex> g(mx_);
                asked_.erase(k);
                if (im) have_[k] = im;
                else failed_.insert(k);
            }
            fresh = true;
        }
    }
    std::shared_ptr<Img> load(const Key& k) {
        char name[96];
        snprintf(name, sizeof name, "%d_%d_%d_%d.%s", k.l, k.z, k.x, k.y, k.l == IMAGERY ? "jpg" : "png");
        std::string path = fsx::join(dir_, name);
        std::string body = fsx::read(path, 4'000'000);
        if (body.empty()) {
            http::Resp r = http::get(std::string(LAYER_URL[k.l]) + std::to_string(k.z) + "/" + std::to_string(k.y) + "/" + std::to_string(k.x), 20, 4'000'000);
            if (!r.ok() || r.body.size() < 64) return nullptr;
            body = r.body;
            fsx::write(path, body);
        }
        return decode(body, k.l == IMAGERY ? 3 : 4);
    }
    std::string dir_;
    std::mutex mx_;
    std::condition_variable cv_;
    std::deque<Key> queue_;
    std::set<Key> asked_, failed_;
    std::map<Key, std::shared_ptr<Img>> have_;
    std::vector<std::thread> pool_;
    bool stop_ = false;
};

// ── sixel, tuned for big frames: palette from a sample, a colour lookup table, light dithering ──
std::vector<std::array<int, 3>> median_cut(std::vector<std::array<unsigned char, 3>>& all, int want) {
    struct Box { size_t lo, hi; int widest = 0, span = 0; };
    auto measure = [&](Box& b) {
        int mn[3] = {255, 255, 255}, mx[3] = {0, 0, 0};
        for (size_t i = b.lo; i < b.hi; i++)
            for (int k = 0; k < 3; k++) {
                mn[k] = std::min<int>(mn[k], all[i][k]);
                mx[k] = std::max<int>(mx[k], all[i][k]);
            }
        b.span = 0;
        for (int k = 0; k < 3; k++)
            if (mx[k] - mn[k] >= b.span) { b.span = mx[k] - mn[k]; b.widest = k; }
    };
    std::vector<Box> boxes{{0, all.size()}};
    measure(boxes[0]);
    while ((int)boxes.size() < want) {
        size_t pick = 0;
        int best = 0;
        for (size_t i = 0; i < boxes.size(); i++)
            if (boxes[i].span > best && boxes[i].hi - boxes[i].lo > 1) { best = boxes[i].span; pick = i; }
        if (!best) break;
        Box& b = boxes[pick];
        int k = b.widest;
        size_t mid = b.lo + (b.hi - b.lo) / 2;
        std::nth_element(all.begin() + b.lo, all.begin() + mid, all.begin() + b.hi, [k](const auto& x, const auto& y) { return x[k] < y[k]; });
        Box right{mid, b.hi};
        b.hi = mid;
        measure(b);
        measure(right);
        boxes.push_back(right);
    }
    std::vector<std::array<int, 3>> pal;
    for (auto& b : boxes) {
        long s[3] = {0, 0, 0};
        long n = (long)(b.hi - b.lo);
        if (!n) continue;
        for (size_t i = b.lo; i < b.hi; i++)
            for (int k = 0; k < 3; k++) s[k] += all[i][k];
        pal.push_back({int(s[0] / n), int(s[1] / n), int(s[2] / n)});
    }
    if (pal.empty()) pal.push_back({0, 0, 0});
    return pal;
}

// How a frame is encoded. Moving frames trade colours and detail for speed; the frame drawn once
// the view settles is the full-quality one.
struct SixelOpt {
    int colors = 255;     // palette size
    bool dither = true;   // ordered dither: smoother, but noisier runs (more bytes)
    int vscale = 1;       // 2 = every sixel pixel twice as tall (half the rows, half the bytes)
};

// A palette for a picture: median cut over a sample, plus a lazily filled 15-bit colour lookup.
struct Palette {
    std::vector<std::array<int, 3>> rgb;
    std::vector<uint16_t> lut;   // 0xFFFF = not looked up yet
    void build(const Img& p, int colors) {
        std::vector<std::array<unsigned char, 3>> sample;
        sample.reserve((size_t)p.w * p.h / 21 + 16);
        for (int y = 0; y < p.h; y += 3)
            for (int x = (y / 3) % 7; x < p.w; x += 7) {
                const unsigned char* q = p.at(x, y);
                sample.push_back({q[0], q[1], q[2]});
            }
        rgb = median_cut(sample, colors);
        lut.assign(32768, 0xFFFF);
    }
    int nearest(int i) {
        uint16_t& v = lut[i];
        if (v != 0xFFFF) return v;
        int r = ((i >> 10) & 31) * 255 / 31, g = ((i >> 5) & 31) * 255 / 31, b = (i & 31) * 255 / 31;
        long best = -1;
        int bi = 0;
        for (int k = 0; k < (int)rgb.size(); k++) {
            long dr = r - rgb[k][0], dg = g - rgb[k][1], db = b - rgb[k][2];
            long d = dr * dr * 3 + dg * dg * 4 + db * db * 2;
            if (best < 0 || d < best) { best = d; bi = k; }
        }
        return v = (uint16_t)bi;
    }
};

// a growable byte buffer with cheap integer output
struct Out {
    std::string s;
    size_t n = 0;
    void need(size_t k) { if (n + k > s.size()) s.resize(std::max(s.size() * 2, n + k + 4096)); }
    void ch(char c) { need(1); s[n++] = c; }
    void str(const char* p) { while (*p) ch(*p++); }
    void num(int v) {
        char b[12];
        int k = 0;
        do { b[k++] = (char)('0' + v % 10); v /= 10; } while (v);
        need((size_t)k);
        while (k) s[n++] = b[--k];
    }
    void run(int count, char c) {   // count copies of a sixel character
        if (count > 3) { ch('!'); num(count); ch(c); }
        else { need((size_t)count); while (count--) s[n++] = c; }
    }
};

std::string sixel(const Img& p, const SixelOpt& o, Palette* reuse = nullptr) {
    Palette local;
    Palette& pal = reuse ? *reuse : local;
    if (pal.rgb.empty() || (int)pal.rgb.size() > o.colors) pal.build(p, o.colors);
    const int NP = (int)pal.rgb.size();
    const int vs = std::max(1, o.vscale), W = p.w, H = p.h / vs;   // H: rows of sixel pixels

    // every pixel to a palette index
    static const int BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    std::vector<unsigned char> idx((size_t)W * H);
    for (int y = 0; y < H; y++) {
        const unsigned char* q = p.at(0, y * vs);
        unsigned char* d = &idx[(size_t)y * W];
        if (o.dither) {
            for (int x = 0; x < W; x++, q += 3) {
                int t = (BAYER[y & 3][x & 3] - 8) / 2;
                int r = std::max(0, std::min(255, q[0] + t)) >> 3, g = std::max(0, std::min(255, q[1] + t)) >> 3, b = std::max(0, std::min(255, q[2] + t)) >> 3;
                d[x] = (unsigned char)pal.nearest((r << 10) | (g << 5) | b);
            }
        } else {
            for (int x = 0; x < W; x++, q += 3) d[x] = (unsigned char)pal.nearest(((q[0] >> 3) << 10) | ((q[1] >> 3) << 5) | (q[2] >> 3));
        }
    }

    Out out;
    out.s.resize((size_t)W * H / 3 + 8192);
    out.str("\x1bP0;1;0q\"");
    out.num(vs); out.ch(';'); out.num(1); out.ch(';'); out.num(W); out.ch(';'); out.num(H);
    for (int i = 0; i < NP; i++) {
        out.ch('#'); out.num(i); out.str(";2;");
        out.num(pal.rgb[i][0] * 100 / 255); out.ch(';'); out.num(pal.rgb[i][1] * 100 / 255); out.ch(';'); out.num(pal.rgb[i][2] * 100 / 255);
    }
    // one pass per band: each colour collects its six-bit columns and the span it covers
    std::vector<unsigned char> bits((size_t)NP * W, 0);
    std::vector<int> lo(NP), hi(NP);
    std::vector<char> seen(NP, 0);
    std::vector<int> used;
    used.reserve(NP);
    for (int y0 = 0; y0 < H; y0 += 6) {
        int y1 = std::min(H, y0 + 6);
        used.clear();
        for (int y = y0; y < y1; y++) {
            const unsigned char* row = &idx[(size_t)y * W];
            unsigned char bit = (unsigned char)(1 << (y - y0));
            for (int x = 0; x < W; x++) {
                int c = row[x];
                if (!seen[c]) { seen[c] = 1; used.push_back(c); lo[c] = hi[c] = x; }
                else { if (x < lo[c]) lo[c] = x; if (x > hi[c]) hi[c] = x; }
                bits[(size_t)c * W + x] |= bit;
            }
        }
        bool first = true;
        for (int c : used) {
            if (!first) out.ch('$');
            first = false;
            out.ch('#'); out.num(c);
            unsigned char* b = &bits[(size_t)c * W];
            if (lo[c] > 0) out.run(lo[c], '?');
            for (int x = lo[c]; x <= hi[c];) {
                int n = 1;
                while (x + n <= hi[c] && b[x + n] == b[x]) n++;
                out.run(n, (char)(0x3F + b[x]));
                x += n;
            }
            std::fill(b + lo[c], b + hi[c] + 1, (unsigned char)0);
            seen[c] = 0;
        }
        out.ch('-');
    }
    out.str("\x1b\\");
    out.s.resize(out.n);
    return out.s;
}
std::string sixel(const Img& p) { return sixel(p, SixelOpt{}); }

// a 24-bit BMP, for snapshots taken without a console
bool save_bmp(const std::string& path, const Img& p) {
    int row = (p.w * 3 + 3) & ~3;
    std::string f(54 + (size_t)row * p.h, '\0');
    auto u32 = [&](size_t o, uint32_t v) { for (int i = 0; i < 4; i++) f[o + i] = (char)((v >> (8 * i)) & 255); };
    f[0] = 'B'; f[1] = 'M';
    u32(2, (uint32_t)f.size()); u32(10, 54); u32(14, 40); u32(18, (uint32_t)p.w); u32(22, (uint32_t)p.h);
    f[26] = 1; f[28] = 24; u32(34, (uint32_t)row * p.h);
    for (int y = 0; y < p.h; y++)
        for (int x = 0; x < p.w; x++) {
            const unsigned char* q = p.at(x, p.h - 1 - y);
            size_t o = 54 + (size_t)y * row + (size_t)x * 3;
            f[o] = (char)q[2]; f[o + 1] = (char)q[1]; f[o + 2] = (char)q[0];
        }
    return fsx::write(path, f);
}

// ── the view ────────────────────────────────────────────────────────────────
struct View {
    double clat = 0, clon = 0;    // centre
    double tlat = 0, tlon = 0;    // the target (pin)
    std::string label;
    int z = 17;
    bool roads = true, places = true;
    bool has_pick = false;
    double plat = 0, plon = 0;    // "what's here" pin
    std::string pick_text;
    int cols = 120, rows = 30, cw = 10, ch = 20;
    int W = 0, H = 0;             // picture size in pixels
    bool use_sixel = true;
    std::string message;

    void layout() {
        term_size(cols, rows);
        int img_rows = std::max(4, rows - 2);
        if (use_sixel) {
            W = cols * cw;
            H = img_rows * ch;
            H -= H % 12;  // sixel bands are six pixels tall (twelve in fast frames); never spill into the status rows
        } else {
            W = cols * 4;
            H = img_rows * 8;   // reduced to half blocks on output
        }
    }
    double cx() const { return lon_px(clon, z); }
    double cy() const { return lat_px(clat, z); }
    void set_centre_px(double x, double y) {
        double n = world(z);
        x = std::fmod(std::fmod(x, n) + n, n);
        y = std::max(0.0, std::min(n - 1, y));
        clon = px_lon(x, z);
        clat = px_lat(y, z);
    }
    // cell → world pixel at the current zoom
    void cell_px(int mx, int my, double& x, double& y) const {
        double sx = use_sixel ? (mx + 0.5) * cw : (mx + 0.5) * 4.0;
        double sy = use_sixel ? (my + 0.5) * ch : (my + 0.5) * 8.0;
        x = cx() - W / 2.0 + sx;
        y = cy() - H / 2.0 + sy;
    }
    void zoom_at(int dz, int mx, int my) {
        int nz = std::max(ZMIN, std::min(ZMAX, z + dz));
        if (nz == z) return;
        double x, y;
        cell_px(mx, my, x, y);
        double la = px_lat(y, z), lo = px_lon(x, z);
        double ox = x - cx(), oy = y - cy();   // keep the point under the cursor in place
        z = nz;
        set_centre_px(lon_px(lo, z) - ox, lat_px(la, z) - oy);
    }

    // compose the frame from whatever tiles are here; missing ones borrow a blurrier parent
    Img compose(Tiles& T, bool request) {
        Img img;
        img.w = W;
        img.h = H;
        img.px.assign((size_t)W * H * 3, 0);
        for (size_t i = 0; i < img.px.size(); i += 3) { img.px[i] = 14; img.px[i + 1] = 16; img.px[i + 2] = 22; }
        double left = cx() - W / 2.0, top = cy() - H / 2.0;
        int n = 1 << z;
        int tx0 = (int)std::floor(left / TILE), tx1 = (int)std::floor((left + W - 1) / TILE);
        int ty0 = (int)std::floor(top / TILE), ty1 = (int)std::floor((top + H - 1) / TILE);
        std::set<Key> wanted;
        for (int ty = ty0; ty <= ty1; ty++) {
            if (ty < 0 || ty >= n) continue;
            for (int tx = tx0; tx <= tx1; tx++) {
                int wx = ((tx % n) + n) % n;
                int ox = (int)std::lround(tx * TILE - left), oy = (int)std::lround(ty * TILE - top);
                Key k{IMAGERY, z, wx, ty};
                wanted.insert(k);
                auto im = T.get(k, request);
                if (im) blit(img, *im, ox, oy, 0, 0, TILE, 1);
                else {   // a parent tile, scaled up, until the sharp one arrives
                    for (int up = 1; up <= 6 && z - up >= 0; up++) {
                        Key pk{IMAGERY, z - up, wx >> up, ty >> up};
                        auto pim = T.get(pk, false);
                        if (!pim) continue;
                        int span = TILE >> up;
                        blit(img, *pim, ox, oy, (wx & ((1 << up) - 1)) * span, (ty & ((1 << up) - 1)) * span, span, 1 << up);
                        break;
                    }
                }
                for (int l : {ROADS, PLACES}) {
                    if ((l == ROADS && !roads) || (l == PLACES && !places)) continue;
                    Key lk{l, z, wx, ty};
                    wanted.insert(lk);
                    auto ov = T.get(lk, request && im != nullptr);   // labels after the photo
                    if (ov) blit(img, *ov, ox, oy, 0, 0, TILE, 1);
                }
            }
        }
        if (request) T.keep_only(wanted);
        pin(img, tlat, tlon, {255, 59, 92});
        if (has_pick) pin(img, plat, plon, {80, 200, 255});
        return img;
    }
    // copy (or scale up by 'scale') a square of a tile; RGBA tiles are blended
    static void blit(Img& dst, const Img& src, int ox, int oy, int sx0, int sy0, int span, int scale) {
        if (src.ch == 3 && scale == 1) {   // the common case: a sharp photo tile, row by row
            int x0 = std::max(0, -ox), x1 = std::min(span, std::min(dst.w - ox, src.w - sx0));
            if (x1 <= x0) return;
            for (int y = std::max(0, -oy); y < span && oy + y < dst.h && sy0 + y < src.h; y++)
                memcpy(dst.at(ox + x0, oy + y), src.at(sx0 + x0, sy0 + y), (size_t)(x1 - x0) * 3);
            return;
        }
        for (int y = 0; y < span * scale; y++) {
            int dy = oy + y;
            if (dy < 0 || dy >= dst.h) continue;
            int sy = sy0 + y / scale;
            if (sy >= src.h) continue;
            for (int x = 0; x < span * scale; x++) {
                int dx = ox + x;
                if (dx < 0 || dx >= dst.w) continue;
                int sx = sx0 + x / scale;
                if (sx >= src.w) continue;
                const unsigned char* s = src.at(sx, sy);
                unsigned char* d = dst.at(dx, dy);
                if (src.ch == 3) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; }
                else if (s[3]) {
                    int a = s[3];
                    for (int k = 0; k < 3; k++) d[k] = (unsigned char)((s[k] * a + d[k] * (255 - a)) / 255);
                }
            }
        }
    }
    void pin(Img& img, double la, double lo, std::array<int, 3> col) const {
        double x = lon_px(lo, z) - (cx() - W / 2.0), y = lat_px(la, z) - (cy() - H / 2.0);
        double n = world(z);
        if (x < -n / 2) x += n;
        if (x > n / 2 + W) x -= n;
        double r = use_sixel ? std::max(6.0, cw * 0.8) : 7.0;
        double tipy = y, cyy = y - r * 1.9;   // a teardrop pin whose tip touches the spot
        for (int py = (int)(cyy - r - 3); py <= (int)tipy + 2; py++)
            for (int px = (int)(x - r - 3); px <= (int)(x + r + 3); px++) {
                if (px < 0 || py < 0 || px >= img.w || py >= img.h) continue;
                double dx = px - x, dy = py - cyy;
                double d = std::sqrt(dx * dx + dy * dy);
                bool body = d <= r || (py > cyy && py <= tipy && std::fabs(dx) <= r * (tipy - py) / (tipy - cyy));
                bool ring = !body && (d <= r + 2.2 || (py > cyy && py <= tipy + 2 && std::fabs(dx) <= r * (tipy - py) / (tipy - cyy) + 2.2));
                unsigned char* o = img.at(px, py);
                if (body) {
                    bool dot = d <= r * 0.38;
                    o[0] = (unsigned char)(dot ? 255 : col[0]); o[1] = (unsigned char)(dot ? 255 : col[1]); o[2] = (unsigned char)(dot ? 255 : col[2]);
                } else if (ring) { o[0] = 255; o[1] = 255; o[2] = 255; }
            }
    }

    // the picture as half blocks, for terminals without sixel
    std::vector<std::string> blocks(const Img& img) const {
        std::vector<std::string> out;
        int rws = H / 8;
        char b[48];
        for (int r = 0; r < rws; r++) {
            std::string line;
            for (int c = 0; c < cols && c * 4 < W; c++) {
                int v[2][3] = {};
                for (int half = 0; half < 2; half++) {
                    long s[3] = {0, 0, 0};
                    for (int y = 0; y < 4; y++)
                        for (int x = 0; x < 4; x++) {
                            const unsigned char* q = img.at(c * 4 + x, r * 8 + half * 4 + y);
                            for (int k = 0; k < 3; k++) s[k] += q[k];
                        }
                    for (int k = 0; k < 3; k++) v[half][k] = (int)(s[k] / 16);
                }
                snprintf(b, sizeof b, "\x1b[38;2;%d;%d;%dm\x1b[48;2;%d;%d;%dm", v[0][0], v[0][1], v[0][2], v[1][0], v[1][1], v[1][2]);
                line += b;
                line += "\xe2\x96\x80";
            }
            out.push_back(line + RESET);
        }
        return out;
    }

    void status(int loading) const {
        std::string place = has_pick ? pick_text : label;
        double la = has_pick ? plat : clat, lo = has_pick ? plon : clon;
        double m = metres_per_px(clat, z) * (use_sixel ? cw : 4);
        std::string scale = m < 1000 ? fmt(m, m < 10 ? 1 : 0) + " m" : fmt(m / 1000, 1) + " km";
        bool coords_only = !place.empty() && (isdigit((unsigned char)place[0]) || place[0] == '-');   // no name: show the numbers once
        std::string l1 = " " + acc("\xe2\x97\x89 SATELLITE", true) + "  " + (coords_only ? "" : wht(trunc(place, std::max(10, cols - 70))) + "  ") +
                         c(fmt(la, 5) + ", " + fmt(lo, 5), TEXT) + dim("  zoom " + std::to_string(z) + " \xc2\xb7 1 cell \xe2\x89\x88 " + scale) +
                         (loading ? c("  loading " + std::to_string(loading) + " tiles", WARN) : "") +
                         (message.empty() ? "" : "  " + c(message, OK));
        std::string keys = "space walk here \xc2\xb7 drag pan \xc2\xb7 wheel zoom \xc2\xb7 click: what's here \xc2\xb7 r roads \xc2\xb7 p names \xc2\xb7 / fly to \xc2\xb7 g Earth \xc2\xb7 v Street View \xc2\xb7 q back";
        std::string credit = "Imagery \xc2\xa9 Esri, Maxar, Earthstar Geographics";
        int room = cols - 2 - (int)vlen(credit);
        std::string l2 = " " + dim(trunc(keys, std::max(10, room - 2)));
        l2 += std::string((size_t)std::max(1, cols - 1 - (int)vlen(l2) - (int)vlen(credit)), ' ') + faint(credit);
        printf("\x1b[%d;1H\x1b[2K%s\x1b[%d;1H\x1b[2K%s", rows - 1, trunc_ansi(l1, cols - 1).c_str(), rows, l2.c_str());
    }
    static std::string trunc_ansi(const std::string& s, int w) { return (int)vlen(s) <= w ? s : trunc(strip_ansi(s), w); }

    // fast: a frame while the view moves (half-height pixels, 64 colours, palette kept from the
    // last still frame); otherwise the full-quality frame
    Palette fast_pal;
    void draw(Tiles& T, bool fast = false) {
        Img img = compose(T, true);
        std::string frame = "\x1b[?25l\x1b[H";
        if (use_sixel) {
            if (fast) {   // big windows: taller pixels and fewer colours keep the data per frame near 350 KB
                bool big = (long)W * H > 900'000;
                frame += sixel(img, big ? SixelOpt{40, false, 3} : SixelOpt{64, false, 2}, &fast_pal);
            }
            else {
                frame += sixel(img, SixelOpt{});
                fast_pal.rgb.clear();   // the next move takes its colours from this picture
            }
        } else {
            auto lines = blocks(img);
            for (size_t i = 0; i < lines.size(); i++) frame += "\x1b[" + std::to_string(i + 1) + ";1H" + lines[i];
        }
        fwrite(frame.data(), 1, frame.size(), stdout);
        status(T.pending());
        fflush(stdout);
    }

    // "what's here": the name arrives in the background, so a click never stalls the view
    struct Lookup {
        std::mutex m;
        std::string text;
        bool done = false;
    };
    std::shared_ptr<Lookup> lookup;
    void what_is_here(int mx, int my) {
        double x, y;
        cell_px(mx, my, x, y);
        plat = px_lat(y, z);
        plon = px_lon(std::fmod(std::fmod(x, world(z)) + world(z), world(z)), z);
        has_pick = true;
        pick_text = fmt(plat, 5) + ", " + fmt(plon, 5) + "  (looking up\xe2\x80\xa6)";
        auto L = std::make_shared<Lookup>();
        lookup = L;
        double la = plat, lo = plon;
        std::thread([L, la, lo] {
            std::string name = place_name(la, lo);
            std::lock_guard<std::mutex> g(L->m);
            L->text = name.empty() ? fmt(la, 5) + ", " + fmt(lo, 5) : name;
            L->done = true;
        }).detach();
    }
    // true once when a lookup has finished (the status line then shows the name)
    bool lookup_arrived() {
        if (!lookup) return false;
        std::lock_guard<std::mutex> g(lookup->m);
        if (!lookup->done) return false;
        pick_text = lookup->text;
        lookup.reset();
        return true;
    }
    static std::string place_name(double la, double lo) {
        json j = http::get_json("https://photon.komoot.io/reverse?lat=" + fmt(la, 6) + "&lon=" + fmt(lo, 6) + "&limit=1", 6);
        if (!j.is_object() || !j.contains("features") || !j["features"].is_array() || j["features"].empty()) return "";
        auto& p = j["features"][0]["properties"];
        std::vector<std::string> parts;
        std::string street = p.value("street", ""), num = p.value("housenumber", ""), name = p.value("name", "");
        if (!name.empty() && name != street) parts.push_back(name);
        if (!street.empty()) parts.push_back(street + (num.empty() ? "" : " " + num));
        for (const char* k : {"city", "district"}) {
            std::string v = p.value(k, "");
            if (!v.empty()) { parts.push_back(v); break; }
        }
        return str::join(parts, ", ");
    }
};

// "59.3, 18.0", "59.3,18.0|label", or a place name (Photon)
bool locate(const std::string& in, double& la, double& lo, std::string& label, int& z) {
    std::string q = str::trim(in);
    size_t bar = q.find('|');
    if (bar != std::string::npos) {
        label = str::trim(q.substr(bar + 1));
        q = str::trim(q.substr(0, bar));
    }
    if (sscanf(q.c_str(), "%lf , %lf", &la, &lo) == 2 && std::fabs(la) <= 90 && std::fabs(lo) <= 180) {
        if (label.empty()) label = fmt(la, 5) + ", " + fmt(lo, 5);
        z = 18;
        return true;
    }
    // OpenStreetMap's own search ranks famous places first ("Eiffel Tower" → Paris); Photon is the backup
    json n = http::get_json("https://nominatim.openstreetmap.org/search?format=jsonv2&limit=1&q=" + http::q(q), 8);
    if (n.is_array() && !n.empty() && n[0].is_object() && n[0].contains("lat")) {
        const json& f = n[0];
        la = std::strtod(f.value("lat", "0").c_str(), nullptr);
        lo = std::strtod(f.value("lon", "0").c_str(), nullptr);
        std::string type = f.value("addresstype", "");
        z = type == "country" ? 6 : type == "state" ? 8 : type == "city" || type == "town" || type == "municipality" ? 13 : type == "suburb" || type == "village" ? 15 : 18;
        if (label.empty()) {
            std::string d = f.value("display_name", q);
            std::vector<std::string> parts = str::split(d, ',');
            std::string out;   // "Eiffel Tower, …, Paris, …, France" → first part, a city-like part, the country
            if (!parts.empty()) out = str::trim(parts[0]);
            if (parts.size() > 3) out += ", " + str::trim(parts[parts.size() - 4 >= 1 ? parts.size() - 4 : 1]);
            if (parts.size() > 1) out += ", " + str::trim(parts.back());
            label = out.empty() ? q : out;
        }
        return true;
    }
    json j = http::get_json("https://photon.komoot.io/api/?limit=1&q=" + http::q(q), 8);
    if (!(j.is_object() && j.contains("features") && j["features"].is_array() && !j["features"].empty())) return false;
    auto& c = j["features"][0]["geometry"]["coordinates"];
    auto& p = j["features"][0]["properties"];
    lo = c[0].get<double>();
    la = c[1].get<double>();
    std::string type = p.value("type", "");
    z = type == "country" ? 6 : type == "state" ? 8 : type == "city" ? 13 : type == "district" ? 15 : 18;
    if (label.empty()) {
        std::vector<std::string> parts;
        for (const char* k : {"name", "street", "city", "country"}) {
            std::string v = p.value(k, "");
            if (!v.empty() && std::find(parts.begin(), parts.end(), v) == parts.end()) parts.push_back(v);
        }
        label = parts.empty() ? q : str::join(parts, ", ");
    }
    return true;
}

// Windows Terminal reports the cell size in pixels (CSI 16 t → ESC [ 6 ; h ; w t)
bool query_cell(int& cw, int& ch) {
    HANDLE hi = GetStdHandle(STD_INPUT_HANDLE);
    DWORD old = 0;
    if (!GetConsoleMode(hi, &old)) return false;
    SetConsoleMode(hi, (old & ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_MOUSE_INPUT)) | 0x0200);
    FlushConsoleInputBuffer(hi);
    fputs("\x1b[16t", stdout);
    fflush(stdout);
    std::string reply;
    ULONGLONG t0 = GetTickCount64();
    while (GetTickCount64() - t0 < 350 && reply.find('t') == std::string::npos) {
        if (WaitForSingleObject(hi, 50) != WAIT_OBJECT_0) continue;
        INPUT_RECORD rec[64];
        DWORD got = 0;
        if (!ReadConsoleInputA(hi, rec, 64, &got)) break;
        for (DWORD i = 0; i < got; i++)
            if (rec[i].EventType == KEY_EVENT && rec[i].Event.KeyEvent.bKeyDown && rec[i].Event.KeyEvent.uChar.AsciiChar)
                reply += rec[i].Event.KeyEvent.uChar.AsciiChar;
    }
    SetConsoleMode(hi, old);
    FlushConsoleInputBuffer(hi);
    int a = 0, h = 0, w = 0;
    size_t p = reply.find('[');
    if (p == std::string::npos || sscanf(reply.c_str() + p + 1, "%d;%d;%dt", &a, &h, &w) != 3 || a != 6) return false;
    if (w < 4 || h < 8 || w > 64 || h > 128) return false;
    cw = w;
    ch = h;
    return true;
}

// ── street level: walk through Mapillary's photos ────────────────────────────
// Each step asks Mapillary for the photos around where you stand and moves to the one that lies
// ahead. Panoramas turn smoothly; for ordinary photos a turn means switching to a nearby photo
// that faces the new way. Photos are CC BY-SA, by Mapillary's contributors.
struct Shot {
    std::string id, url, url_small, seq, date;
    double lat = 0, lon = 0, compass = 0;
    bool pano = false;
};

double dist_m(double la1, double lo1, double la2, double lo2) {
    double x = (lo2 - lo1) * std::cos((la1 + la2) * PI / 360.0) * 111320.0, y = (la2 - la1) * 110540.0;
    return std::sqrt(x * x + y * y);
}
double bearing(double la1, double lo1, double la2, double lo2) {
    double x = (lo2 - lo1) * std::cos((la1 + la2) * PI / 360.0), y = la2 - la1;
    double b = std::atan2(x, y) * 180.0 / PI;
    return b < 0 ? b + 360 : b;
}
double angle_diff(double a, double b) {
    double d = std::fmod(std::fabs(a - b), 360.0);
    return d > 180 ? 360 - d : d;
}
const char* compass_name(double h) {
    static const char* N[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    return N[(int)std::lround(std::fmod(h + 360.0, 360.0) / 45.0) % 8];
}

std::vector<Shot> shots_near(double lat, double lon, double radius, std::string& err) {
    double dla = radius / 110540.0, dlo = radius / (111320.0 * std::cos(lat * PI / 180.0));
    std::string url = "https://graph.mapillary.com/images?fields=id,geometry,compass_angle,computed_compass_angle,captured_at,is_pano,thumb_1024_url,thumb_2048_url,sequence"
                      "&limit=300&bbox=" + fmt(lon - dlo, 6) + "," + fmt(lat - dla, 6) + "," + fmt(lon + dlo, 6) + "," + fmt(lat + dla, 6);
    http::Resp r = http::get(url, 15, 6'000'000, {{"Authorization", "OAuth " + CONF.mapillary_token}});
    std::vector<Shot> out;
    json j = json::parse(r.body, nullptr, false);
    if (j.is_object() && j.contains("error") && j["error"].is_object()) {   // Mapillary reports errors as JSON, often with HTTP 500
        int code = j["error"].value("code", 0);
        if (code == 190 || r.status == 401 || r.status == 403) err = "Mapillary refused the token \xe2\x80\x94 check it in Settings \xe2\x86\x92 W";
        else err = "Mapillary: " + j["error"].value("message", std::string("error ") + std::to_string(code));
        return out;
    }
    if (r.status == 401 || r.status == 403) { err = "Mapillary refused the token \xe2\x80\x94 check it in Settings \xe2\x86\x92 W"; return out; }
    if (!r.ok()) { err = "Mapillary did not answer (" + (r.status ? "HTTP " + std::to_string(r.status) : r.error) + ")"; return out; }
    if (!j.is_object() || !j.contains("data") || !j["data"].is_array()) { err = "unexpected answer from Mapillary"; return out; }
    for (auto& d : j["data"]) {
        Shot s;
        s.id = d.value("id", "");
        s.url = d.value("thumb_2048_url", "");
        s.url_small = d.value("thumb_1024_url", "");
        if (s.id.empty() || s.url.empty() || !d.contains("geometry")) continue;
        auto& c = d["geometry"]["coordinates"];
        if (!c.is_array() || c.size() < 2) continue;
        s.lon = c[0].get<double>();
        s.lat = c[1].get<double>();
        if (d.contains("computed_compass_angle") && d["computed_compass_angle"].is_number()) s.compass = d["computed_compass_angle"].get<double>();
        else if (d.contains("compass_angle") && d["compass_angle"].is_number()) s.compass = d["compass_angle"].get<double>();
        s.pano = d.value("is_pano", false);
        s.seq = d.contains("sequence") && d["sequence"].is_string() ? d["sequence"].get<std::string>() : "";
        if (d.contains("captured_at") && d["captured_at"].is_number()) {
            time_t t = (time_t)(d["captured_at"].get<double>() / 1000);
            tm g{};
            gmtime_s(&g, &t);
            char b[16];
            strftime(b, sizeof b, "%Y-%m-%d", &g);
            s.date = b;
        }
        out.push_back(s);
    }
    return out;
}

// sample src into a w×h frame: a pano window around 'heading', or the whole photo letterboxed
Img frame_from(const Img& src, const Shot& s, double heading, int w, int h) {
    Img out;
    out.w = w;
    out.h = h;
    out.px.assign((size_t)w * h * 3, 0);
    if (!src.ok()) return out;
    double sx0, sy0, sw, sh, ox = 0, oy = 0, dw = w, dh = h;
    bool wrap = false;
    if (s.pano) {   // equirectangular: a 100° window, centred on the heading
        sw = src.w * 100.0 / 360.0;
        sh = std::min((double)src.h, sw * h / w);
        double centre = (std::fmod(heading - s.compass + 540.0, 360.0) - 180.0) / 360.0 * src.w + src.w / 2.0;
        sx0 = centre - sw / 2;
        sy0 = src.h / 2.0 - sh / 2;
        wrap = true;
    } else {        // contain
        double k = std::min((double)w / src.w, (double)h / src.h);
        dw = src.w * k;
        dh = src.h * k;
        ox = (w - dw) / 2;
        oy = (h - dh) / 2;
        sx0 = 0; sy0 = 0; sw = src.w; sh = src.h;
    }
    for (int y = 0; y < h; y++) {
        double fy = (y - oy) / dh;
        if (fy < 0 || fy >= 1) continue;
        double syf = sy0 + fy * sh;
        int sy = std::max(0, std::min(src.h - 2, (int)syf));
        double ty = std::max(0.0, std::min(1.0, syf - sy));
        for (int x = 0; x < w; x++) {
            double fx = (x - ox) / dw;
            if (fx < 0 || fx >= 1) continue;
            double sxf = sx0 + fx * sw;
            int sx = (int)std::floor(sxf);
            double tx = sxf - sx;
            int sx1 = sx + 1;
            if (wrap) { sx = ((sx % src.w) + src.w) % src.w; sx1 = ((sx1 % src.w) + src.w) % src.w; }
            else { sx = std::max(0, std::min(src.w - 1, sx)); sx1 = std::min(src.w - 1, sx1); }
            const unsigned char *a = src.at(sx, sy), *b = src.at(sx1, sy), *c2 = src.at(sx, sy + 1), *d = src.at(sx1, sy + 1);
            unsigned char* o = out.at(x, y);
            for (int k = 0; k < 3; k++)
                o[k] = (unsigned char)((a[k] * (1 - tx) + b[k] * tx) * (1 - ty) + (c2[k] * (1 - tx) + d[k] * tx) * ty);
        }
    }
    return out;
}

struct Walk {
    Tiles& T;
    int cols, rows, cw, ch, W = 0, H = 0;
    Shot cur;
    double heading = 0;
    double house_lat = 0, house_lon = 0;   // the address you came to see: marked on the little map
    bool has_house = false;
    std::vector<Shot> around;
    double around_lat = 0, around_lon = 0;   // where 'around' was asked for
    using Fut = std::shared_future<std::shared_ptr<Img>>;
    std::map<std::string, Fut> photos;   // downloading or done, by photo id
    std::string message;
    bool have = false;

    Walk(Tiles& t, int c, int r, int w, int h) : T(t), cols(c), rows(r), cw(w), ch(h) { layout(); }
    void layout() {
        term_size(cols, rows);
        W = cols * cw;
        H = std::max(4, rows - 2) * ch;
        H -= H % 6;
    }
    // start (or join) the download of a photo; it decodes on its own thread
    Fut fetch(const Shot& s) {
        auto it = photos.find(s.id);
        if (it != photos.end()) return it->second;
        if (photos.size() > 40)   // forget finished ones we are not looking at
            for (auto i = photos.begin(); i != photos.end();)
                i = i->first != cur.id && i->second.wait_for(std::chrono::seconds(0)) == std::future_status::ready ? photos.erase(i) : std::next(i);
        std::string url = !s.pano && !s.url_small.empty() ? s.url_small : s.url;
        // a detached thread and a promise, not std::async: leaving mid-download must not wait for it
        auto pr = std::make_shared<std::promise<std::shared_ptr<Img>>>();
        Fut f = pr->get_future().share();
        std::thread([pr, url] {
            http::Resp r = http::get(url, 20, 12'000'000);
            pr->set_value(r.ok() ? decode(r.body, 3) : std::shared_ptr<Img>());
        }).detach();
        photos[s.id] = f;
        return f;
    }
    std::shared_ptr<Img> photo(const Shot& s) { return fetch(s).get(); }
    // the photos you are likely to want next, loading while you look at this one
    void prefetch() {
        for (double dir : {0.0, 180.0})
            if (const Shot* n = next_in(dir)) fetch(*n);
        if (!cur.pano)
            for (double by : {-45.0, 45.0})
                if (const Shot* n = facing(std::fmod(heading + by + 360.0, 360.0))) fetch(*n);
    }
    // the photos within reach: asked again only after walking away from where they were asked
    bool refresh_around(std::string& err, bool force = false) {
        if (!force && !around.empty() && dist_m(cur.lat, cur.lon, around_lat, around_lon) < 60) return true;
        auto v = shots_near(cur.lat, cur.lon, 120, err);
        if (!err.empty()) return false;
        around.swap(v);
        around_lat = cur.lat;
        around_lon = cur.lon;
        return true;
    }
    // Start at the photo nearest the address that looks at it. A panorama can look any way, so it
    // just turns to the house; an ordinary photo counts only if the house is inside its picture.
    bool start(double lat, double lon, std::string& err) {
        house_lat = lat;
        house_lon = lon;
        has_house = true;
        for (double radius : {60.0, 150.0, 400.0}) {
            auto v = shots_near(lat, lon, radius, err);
            if (!err.empty()) return false;
            const Shot* best = nullptr;
            double bs = 1e18;
            bool sees = false;
            for (auto& s : v) {
                double d = dist_m(lat, lon, s.lat, s.lon);
                double off = s.pano || d < 3 ? 0 : angle_diff(s.compass, bearing(s.lat, s.lon, lat, lon));
                bool in_view = off <= 38;   // about the half-width of a phone or dash camera picture
                double score = d + (s.pano ? -6 : 0) + (in_view ? off * 0.25 : 1000 + off);
                if (score < bs) { bs = score; best = &s; sees = in_view; }
            }
            if (best) {
                cur = *best;
                double d = dist_m(lat, lon, cur.lat, cur.lon);
                heading = cur.pano && d >= 3 ? bearing(cur.lat, cur.lon, lat, lon) : cur.compass;
                if (!sees) message = "no photo here faces the address \xe2\x80\x94 \xe2\x86\x90 \xe2\x86\x92 to look around (red pin on the map)";
                have = true;
                around = v;
                around_lat = lat;
                around_lon = lon;
                refresh_around(err, radius < 120);
                err.clear();
                return true;
            }
        }
        err = "no street-level photos within 400 m of here on Mapillary";
        return false;
    }
    // the best photo to move to in a direction (dir 0 = ahead, 180 = behind)
    const Shot* next_in(double dir) const {
        double want = std::fmod(heading + dir, 360.0);
        const Shot* best = nullptr;
        double bs = 1e18;
        for (auto& s : around) {
            if (s.id == cur.id) continue;
            double d = dist_m(cur.lat, cur.lon, s.lat, s.lon);
            if (d < 1.5 || d > 40) continue;
            double off = angle_diff(bearing(cur.lat, cur.lon, s.lat, s.lon), want);
            if (off > 50) continue;
            double score = d * (1 + off / 25) * (s.seq == cur.seq ? 0.8 : 1.0);
            if (score < bs) { bs = score; best = &s; }
        }
        return best;
    }
    // a photo close by that looks a given way (for turning when the current photo is flat)
    const Shot* facing(double h) const {
        const Shot* best = nullptr;
        double bs = 1e18;
        for (auto& s : around) {
            double d = dist_m(cur.lat, cur.lon, s.lat, s.lon);
            double off = s.pano ? 0 : angle_diff(s.compass, h);
            if (d > 15 || off > 40 || s.id == cur.id) continue;
            double score = d + off / 4;
            if (score < bs) { bs = score; best = &s; }
        }
        return best;
    }
    bool step(double dir) {
        const Shot* best = next_in(dir);
        if (!best) { message = std::string("no photos ") + (dir ? "behind" : "ahead") + " \xe2\x80\x94 turn with \xe2\x86\x90 \xe2\x86\x92"; return false; }
        Shot next = *best;
        if (!next.pano) heading = dir ? heading : next.compass;   // flat photos look where they were taken
        cur = next;
        std::string err;
        refresh_around(err);
        if (!err.empty()) message = err;
        return true;
    }
    void turn(double by) {
        heading = std::fmod(heading + by + 360.0, 360.0);
        if (cur.pano) return;
        if (const Shot* best = facing(heading)) cur = *best;
        else message = std::string("no photo facing ") + compass_name(heading) + " here \xe2\x80\x94 \xe2\x86\x91 walks that way";
    }

    bool waiting = false;   // the photo for this spot is still downloading; the last frame stays up
    bool photo_ready() { return fetch(cur).wait_for(std::chrono::seconds(0)) == std::future_status::ready; }
    void draw() {
        if (!photo_ready()) {
            waiting = true;
            prefetch();
            std::string l1 = " " + acc("\xe2\x97\x89 STREET LEVEL", true) + "  " + c("loading the photo\xe2\x80\xa6", WARN);
            printf("\x1b[%d;1H\x1b[2K%s", rows - 1, l1.c_str());
            fflush(stdout);
            return;
        }
        waiting = false;
        auto im = photo(cur);
        Img f = frame_from(im ? *im : Img(), cur, heading, W, H);
        inset(f);
        std::string out = "\x1b[?25l\x1b[H" + sixel(f);
        fwrite(out.data(), 1, out.size(), stdout);
        status(im == nullptr);
        prefetch();
    }
    // a small satellite map in the corner: where you stand and which way you look
    void inset(Img& f) {
        int side = std::max(120, std::min(260, H / 3));
        View M;
        M.W = M.H = side;
        M.clat = cur.lat;
        M.clon = cur.lon;
        M.tlat = has_house ? house_lat : cur.lat;   // the red pin: the address
        M.tlon = has_house ? house_lon : cur.lon;
        M.z = 18;
        M.cw = cw;
        M.places = false;
        Img m = M.compose(T, true);
        double a = heading * PI / 180.0, cx = side / 2.0, cy = side / 2.0 - side * 0.0;
        for (double t = 0; t < side * 0.32; t += 0.5)   // the view direction, as a yellow ray
            for (int dx = -2; dx <= 2; dx++)
                for (int dy = -2; dy <= 2; dy++) {
                    int x = (int)(cx + std::sin(a) * t) + dx, y = (int)(cy - std::cos(a) * t) + dy;
                    if (x < 0 || y < 0 || x >= side || y >= side) continue;
                    unsigned char* o = m.at(x, y);
                    o[0] = 255; o[1] = 214; o[2] = 64;
                }
        for (int y = -5; y <= 5; y++)   // you: a yellow dot ringed in black
            for (int x = -5; x <= 5; x++) {
                int r2 = x * x + y * y, px = (int)cx + x, py = (int)cy + y;
                if (r2 > 25 || px < 0 || py < 0 || px >= side || py >= side) continue;
                unsigned char* o = m.at(px, py);
                bool rim = r2 > 13;
                o[0] = rim ? 0 : 255; o[1] = rim ? 0 : 214; o[2] = rim ? 0 : 64;
            }
        int ox = f.w - side - 12, oy = 12;
        for (int y = -2; y < side + 2; y++)
            for (int x = -2; x < side + 2; x++) {
                int fx = ox + x, fy = oy + y;
                if (fx < 0 || fy < 0 || fx >= f.w || fy >= f.h) continue;
                unsigned char* o = f.at(fx, fy);
                if (x < 0 || y < 0 || x >= side || y >= side) { o[0] = o[1] = o[2] = 255; continue; }
                const unsigned char* s = m.at(x, y);
                o[0] = s[0]; o[1] = s[1]; o[2] = s[2];
            }
    }
    void status(bool failed) const {
        std::string l1 = " " + acc("\xe2\x97\x89 STREET LEVEL", true) + "  " + c(fmt(cur.lat, 5) + ", " + fmt(cur.lon, 5), TEXT) +
                         dim("  facing ") + wht(std::string(compass_name(heading)) + " " + std::to_string((int)std::lround(heading)) + "\xc2\xb0") +
                         dim(cur.date.empty() ? "" : "  photo " + cur.date) + (cur.pano ? dim("  360\xc2\xb0") : "") +
                         (failed ? c("  could not load this photo", BAD) : "") + (message.empty() ? "" : "  " + c(message, WARN));
        std::string keys = "\xe2\x86\x91 walk \xc2\xb7 \xe2\x86\x93 back \xc2\xb7 \xe2\x86\x90 \xe2\x86\x92 turn \xc2\xb7 click: walk/turn \xc2\xb7 m map \xc2\xb7 o on Mapillary \xc2\xb7 v Street View \xc2\xb7 q back";
        std::string credit = "Photos \xc2\xa9 Mapillary contributors, CC BY-SA";
        std::string l2 = " " + dim(trunc(keys, std::max(10, cols - 4 - (int)vlen(credit))));
        l2 += std::string((size_t)std::max(1, cols - 1 - (int)vlen(l2) - (int)vlen(credit)), ' ') + faint(credit);
        printf("\x1b[%d;1H\x1b[2K%s\x1b[%d;1H\x1b[2K%s", rows - 1, View::trunc_ansi(l1, cols - 1).c_str(), rows, l2.c_str());
        fflush(stdout);
    }
};

// Walk from a spot until the person goes back to the map; returns where they ended up.
void walk_run(Tiles& T, double& lat, double& lon, int cw, int ch, HANDLE hin, DWORD mode) {
    int cols, rows;
    term_size(cols, rows);
    Walk K(T, cols, rows, cw, ch);
    printf("\x1b[2J\x1b[%d;1H %s", rows - 1, (acc("\xe2\x97\x89 STREET LEVEL", true) + dim("  looking for photos near here\xe2\x80\xa6")).c_str());
    fflush(stdout);
    std::string err;
    if (!K.start(lat, lon, err)) {
        printf("\x1b[%d;1H\x1b[2K %s%s", rows - 1, acc("\xe2\x97\x89 STREET LEVEL", true).c_str(), ("  " + c(err, WARN) + dim("   (any key)")).c_str());
        fflush(stdout);
        INPUT_RECORD rec;
        DWORD got;
        for (;;) {
            if (!ReadConsoleInputW(hin, &rec, 1, &got)) break;
            if (rec.EventType == KEY_EVENT && rec.Event.KeyEvent.bKeyDown) break;
            if (rec.EventType == MOUSE_EVENT && rec.Event.MouseEvent.dwEventFlags == 0 && rec.Event.MouseEvent.dwButtonState) break;
        }
        return;
    }
    bool need = true, quit = false;
    ULONGLONG last = 0;
    while (!quit) {
        if (need || (T.fresh && GetTickCount64() - last > 400) || (K.waiting && K.photo_ready())) {
            T.fresh = false;
            K.draw();
            if (!K.waiting) K.message.clear();
            last = GetTickCount64();
            need = false;
        }
        if (WaitForSingleObject(hin, K.waiting ? 15 : 80) != WAIT_OBJECT_0) continue;
        INPUT_RECORD recs[32];
        DWORD got = 0;
        if (!ReadConsoleInputW(hin, recs, 32, &got)) break;
        for (DWORD i = 0; i < got && !quit; i++) {
            auto& r = recs[i];
            if (r.EventType == WINDOW_BUFFER_SIZE_EVENT) { fputs("\x1b[2J", stdout); K.layout(); need = true; }
            else if (r.EventType == MOUSE_EVENT) {
                auto& m = r.Event.MouseEvent;
                if (m.dwEventFlags == 0 && (m.dwButtonState & FROM_LEFT_1ST_BUTTON_PRESSED) && m.dwMousePosition.Y < K.rows - 2) {
                    int third = m.dwMousePosition.X * 3 / std::max(1, K.cols);
                    if (third == 0) K.turn(K.cur.pano ? -30 : -45);
                    else if (third == 2) K.turn(K.cur.pano ? 30 : 45);
                    else K.step(0);
                    need = true;
                } else if (m.dwEventFlags == MOUSE_WHEELED) {
                    K.step((short)HIWORD(m.dwButtonState) > 0 ? 0 : 180);
                    need = true;
                }
            } else if (r.EventType == KEY_EVENT && r.Event.KeyEvent.bKeyDown) {
                WORD vk = r.Event.KeyEvent.wVirtualKeyCode;
                wchar_t chh = r.Event.KeyEvent.uChar.UnicodeChar;
                need = true;
                if (vk == VK_UP || chh == L'w') K.step(0);
                else if (vk == VK_DOWN || chh == L's') K.step(180);
                else if (vk == VK_LEFT || chh == L'a') K.turn(K.cur.pano ? -30 : -45);
                else if (vk == VK_RIGHT || chh == L'd') K.turn(K.cur.pano ? 30 : 45);
                else if (chh == L'm' || chh == L'q' || chh == L'Q' || vk == VK_ESCAPE || chh == 3) quit = true;
                else if (chh == L'o') { fsx::open_url("https://www.mapillary.com/app/?pKey=" + K.cur.id); K.message = "opened on Mapillary"; }
                else if (chh == L'v') {
                    fsx::open_url("https://www.google.com/maps/@?api=1&map_action=pano&viewpoint=" + fmt(K.cur.lat, 6) + "," + fmt(K.cur.lon, 6) +
                                  "&heading=" + std::to_string((int)K.heading));
                    K.message = "Google Street View opened in your browser";
                } else need = false;
            }
        }
    }
    (void)mode;
    lat = K.cur.lat;
    lon = K.cur.lon;
    fputs("\x1b[2J", stdout);
}

}  // namespace

// The interactive viewer. own_screen: switch to the alternate screen here (false when another
// full-screen view, like the live map, already did and will redraw itself afterwards).
// A picture inside the console, sized to fit max_cols × max_rows cells and never enlarged.
// Returns the rows it used (0 when the terminal cannot draw images or the bytes are no picture).
int show_picture(const std::string& bytes, int max_cols, int max_rows) {
    const Gfx& g = gfx();
    if (!g.sixel || bytes.empty()) return 0;
    auto src = decode(bytes, 3);
    if (!src || !src->ok()) return 0;
    double k = std::min({1.0, (double)max_cols * g.cw / src->w, (double)max_rows * g.ch / src->h});
    int w = std::max(1, (int)(src->w * k)), h = std::max(1, (int)(src->h * k));
    Img out;   // box filter when shrinking: every source pixel counts, so text and faces stay readable
    out.w = w;
    out.h = h;
    out.px.assign((size_t)w * h * 3, 0);
    for (int y = 0; y < h; y++) {
        int y0 = (int)(y / k), y1 = std::max(y0 + 1, std::min(src->h, (int)((y + 1) / k)));
        for (int x = 0; x < w; x++) {
            int x0 = (int)(x / k), x1 = std::max(x0 + 1, std::min(src->w, (int)((x + 1) / k)));
            long s[3] = {0, 0, 0}, n = 0;
            for (int yy = y0; yy < y1; yy += std::max(1, (y1 - y0) / 4))
                for (int xx = x0; xx < x1; xx += std::max(1, (x1 - x0) / 4), n++) {
                    const unsigned char* q = src->at(xx, yy);
                    s[0] += q[0]; s[1] += q[1]; s[2] += q[2];
                }
            unsigned char* o = out.at(x, y);
            for (int c3 = 0; c3 < 3; c3++) o[c3] = (unsigned char)(s[c3] / std::max(1L, n));
        }
    }
    int rows = (h + g.ch - 1) / g.ch;
    std::string six = sixel(out, SixelOpt{});
    std::lock_guard<std::mutex> lk(OUT_MX);
    std::string pre(rows, '\n');   // make room first, so a picture at the bottom scrolls the text up, not itself
    fputs(pre.c_str(), stdout);
    fprintf(stdout, "\x1b[%dA\r    ", rows);
    fwrite(six.data(), 1, six.size(), stdout);
    fputs("\r\n", stdout);   // the terminal leaves the cursor on the picture's last row
    fflush(stdout);
    return rows;
}

// For the live map: can this terminal draw pictures, and how big is one cell in pixels.
bool sixel_cells(int& cw, int& ch) {
    const Gfx& g = gfx();
    if (!g.sixel) return false;
    cw = g.cw;
    ch = g.ch;
    query_cell(cw, ch);
    return true;
}

// An RGB frame as sixel. `keep` colours always get an exact palette entry (icons stay true to colour).
std::string sixel_rgb(std::vector<unsigned char>&& rgb, int w, int h, int colors, int vscale, const std::vector<std::array<int, 3>>& keep) {
    Img p;
    p.w = w;
    p.h = h;
    p.px = std::move(rgb);
    Palette pal;
    pal.build(p, std::max(2, std::min(256, colors) - (int)keep.size()));
    for (auto& k : keep)
        if (pal.rgb.size() < 256) pal.rgb.push_back(k);
    return sixel(p, SixelOpt{256, false, vscale}, &pal);
}

bool satview_run(double lat, double lon, const std::string& label, int zoom, bool own_screen) {
    if (!console_input()) return false;
    View V;
    V.clat = V.tlat = lat;
    V.clon = V.tlon = lon;
    V.label = label;
    V.z = std::max(ZMIN, std::min(ZMAX, zoom));
    const Gfx& g = gfx();
    V.use_sixel = g.sixel;
    V.cw = g.cw;
    V.ch = g.ch;
    if (V.use_sixel) query_cell(V.cw, V.ch);
    HANDLE hin = GetStdHandle(STD_INPUT_HANDLE);
    DWORD old_mode = 0;
    GetConsoleMode(hin, &old_mode);
    DWORD mode = ENABLE_EXTENDED_FLAGS | ENABLE_MOUSE_INPUT | ENABLE_WINDOW_INPUT;
    SetConsoleMode(hin, mode);
    if (own_screen) fputs("\x1b[?1049h", stdout);
    fputs("\x1b[?25l\x1b[2J", stdout);
    Tiles T(8);
    V.layout();
    bool need = true, quit = false, drag = false;
    int dx0 = 0, dy0 = 0;
    double cx0 = 0, cy0 = 0;
    ULONGLONG last = 0, moved = 0;   // the last frame; the last time the view moved
    bool still = true;                // the last frame drawn was the full-quality one
    while (!quit) {
        ULONGLONG t = GetTickCount64();
        bool moving = t - moved < 150;
        if (need || (T.fresh && t - last > (moving ? 0u : 150u)) || (!moving && !still)) {
            T.fresh = false;
            V.draw(T, moving);   // light frames while moving, the sharp one once it stops
            still = !moving;
            last = GetTickCount64();
            need = false;
            V.message.clear();
        }
        if (V.lookup_arrived()) { V.status(T.pending()); fflush(stdout); }
        if (WaitForSingleObject(hin, moving || !still ? 8 : 50) != WAIT_OBJECT_0) {
            if (!T.fresh && T.pending() == 0 && t - last > 400 && t - last < 520) { V.status(0); fflush(stdout); }   // "loading" done
            continue;
        }
        std::vector<INPUT_RECORD> recs;   // everything queued: a burst of mouse moves costs one frame
        DWORD avail = 0;
        while (GetNumberOfConsoleInputEvents(hin, &avail) && avail) {
            size_t o = recs.size();
            recs.resize(o + avail);
            DWORD n = 0;
            if (!ReadConsoleInputW(hin, &recs[o], avail, &n)) { quit = true; break; }
            recs.resize(o + n);
        }
        DWORD got = (DWORD)recs.size();
        double bx = V.cx(), by = V.cy();
        int bz = V.z;
        for (DWORD i = 0; i < got && !quit; i++) {
            auto& r = recs[i];
            if (r.EventType == WINDOW_BUFFER_SIZE_EVENT) {
                fputs("\x1b[2J", stdout);
                V.layout();
                need = true;
            } else if (r.EventType == MOUSE_EVENT) {
                auto& m = r.Event.MouseEvent;
                int mx = m.dwMousePosition.X, my = m.dwMousePosition.Y;
                if (m.dwEventFlags == MOUSE_WHEELED) {   // a fast spin arrives as one event of several notches
                    int delta = (short)HIWORD(m.dwButtonState), notches = std::max(1, std::abs(delta) / 120);
                    V.zoom_at(delta > 0 ? notches : -notches, mx, my);
                    need = true;
                } else if (m.dwEventFlags == MOUSE_MOVED && drag && (m.dwButtonState & FROM_LEFT_1ST_BUTTON_PRESSED)) {
                    double sx = V.use_sixel ? V.cw : 4, sy = V.use_sixel ? V.ch : 8;
                    V.set_centre_px(cx0 - (mx - dx0) * sx, cy0 - (my - dy0) * sy);
                    need = true;
                } else if (m.dwEventFlags == 0 && (m.dwButtonState & FROM_LEFT_1ST_BUTTON_PRESSED)) {
                    drag = my < V.rows - 2;
                    dx0 = mx; dy0 = my; cx0 = V.cx(); cy0 = V.cy();
                } else if (m.dwEventFlags == 0 && m.dwButtonState == 0 && drag) {
                    drag = false;
                    if (std::abs(mx - dx0) + std::abs(my - dy0) <= 0) {
                        V.what_is_here(mx, my);
                        need = true;
                    }
                }
            } else if (r.EventType == KEY_EVENT && r.Event.KeyEvent.bKeyDown) {
                auto& k = r.Event.KeyEvent;
                WORD vk = k.wVirtualKeyCode;
                wchar_t chh = k.uChar.UnicodeChar;
                double stepx = V.W / 8.0, stepy = V.H / 8.0;   // small steps: held arrows glide
                need = true;
                if (chh == L'q' || chh == L'Q' || chh == 3) quit = true;
                else if (vk == VK_ESCAPE) { if (V.has_pick) V.has_pick = false; else quit = true; }
                else if (vk == VK_LEFT || chh == L'a') V.set_centre_px(V.cx() - stepx, V.cy());
                else if (vk == VK_RIGHT || chh == L'd') V.set_centre_px(V.cx() + stepx, V.cy());
                else if (vk == VK_UP || chh == L'w') V.set_centre_px(V.cx(), V.cy() - stepy);
                else if (vk == VK_DOWN || chh == L's') V.set_centre_px(V.cx(), V.cy() + stepy);
                else if (chh == L'+' || chh == L'=' || vk == VK_PRIOR) V.zoom_at(1, V.cols / 2, (V.rows - 2) / 2);
                else if (chh == L'-' || chh == L'_' || vk == VK_NEXT) V.zoom_at(-1, V.cols / 2, (V.rows - 2) / 2);
                else if (chh == L'r') { V.roads = !V.roads; V.message = V.roads ? "roads on" : "roads off"; }
                else if (chh == L'p' || chh == L'l') { V.places = !V.places; V.message = V.places ? "place names on" : "place names off"; }
                else if (chh == L'c') { V.clat = V.tlat; V.clon = V.tlon; V.has_pick = false; }
                else if (chh == L'g') {
                    double la = V.has_pick ? V.plat : V.clat, lo = V.has_pick ? V.plon : V.clon;
                    fsx::open_url("https://earth.google.com/web/search/" + fmt(la, 6) + "," + fmt(lo, 6));
                    V.message = "Google Earth opened in your browser";
                } else if (chh == L'v') {
                    double la = V.has_pick ? V.plat : V.tlat, lo = V.has_pick ? V.plon : V.tlon;
                    fsx::open_url("https://www.google.com/maps/@?api=1&map_action=pano&viewpoint=" + fmt(la, 6) + "," + fmt(lo, 6));
                    V.message = "Street View opened in your browser";
                } else if (chh == L'o') {
                    double la = V.has_pick ? V.plat : V.clat, lo = V.has_pick ? V.plon : V.clon;
                    fsx::open_url("https://www.google.com/maps/search/?api=1&query=" + fmt(la, 6) + "," + fmt(lo, 6));
                    V.message = "Google Maps opened in your browser";
                } else if (chh == L'/') {
                    SetConsoleMode(hin, mode | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT);
                    printf("\x1b[%d;1H\x1b[2K\x1b[?25h", V.rows);
                    fputs((" " + acc("Fly to", true) + dim(" (place, address or lat, lon \xe2\x80\x94 Enter cancels): ")).c_str(), stdout);
                    fflush(stdout);
                    std::string q = str::trim(read_line());
                    fputs("\x1b[?25l", stdout);
                    SetConsoleMode(hin, mode);
                    double la, lo;
                    int nz = V.z;
                    std::string lbl;
                    if (!q.empty()) {
                        if (locate(q, la, lo, lbl, nz)) {
                            V.clat = V.tlat = la; V.clon = V.tlon = lo; V.label = lbl; V.z = nz; V.has_pick = false;
                        } else V.message = "could not find \"" + q + "\"";
                    }
                } else if (chh == L' ' || vk == VK_RETURN) {   // down to street level
                    if (!V.use_sixel) { V.message = "walking needs a terminal that shows images (Windows Terminal 1.22+)"; continue; }
                    if (CONF.mapillary_token.empty()) {
                        printf("\x1b[%d;1H\x1b[2K\x1b[%d;1H\x1b[2K\x1b[?25h", V.rows - 1, V.rows);
                        printf("\x1b[%d;1H %s", V.rows - 1, (acc("Street level", true) + dim(" uses Mapillary's street photos. Get a free client token at ") +
                                                             c("mapillary.com/dashboard/developers", TEXT) + dim(" (register an app, copy its Access Token)")).c_str());
                        printf("\x1b[%d;1H %s", V.rows, (acc("Token", true) + dim(" (Ctrl+V or right-click pastes; Esc cancels): ")).c_str());
                        fflush(stdout);
                        std::string tok = read_secret();
                        fputs("\x1b[?25l", stdout);
                        SetConsoleMode(hin, mode);
                        if (tok.empty()) { V.message = "street level needs a Mapillary token (Settings \xe2\x86\x92 W)"; continue; }
                        CONF.mapillary_token = tok;
                        CONF.save();
                    }
                    double la = V.clat, lo = V.clon;
                    double px = lon_px(V.tlon, V.z) - (V.cx() - V.W / 2.0), py = lat_px(V.tlat, V.z) - (V.cy() - V.H / 2.0);
                    if (V.has_pick) { la = V.plat; lo = V.plon; }
                    else if (px >= 0 && py >= 0 && px < V.W && py < V.H) { la = V.tlat; lo = V.tlon; }   // the address is in view
                    walk_run(T, la, lo, V.cw, V.ch, hin, mode);
                    V.clat = la;
                    V.clon = lo;
                    V.has_pick = true;
                    V.plat = la;
                    V.plon = lo;
                    V.pick_text = "where you stopped walking";
                    V.z = std::max(V.z, 18);
                    V.layout();
                } else if (chh == L'h' || chh == L'?') V.message = "o Google Maps \xc2\xb7 Esc clears the blue pin";
                else need = false;
            }
        }
        if (V.z != bz || std::fabs(V.cx() - bx) + std::fabs(V.cy() - by) > 0.5) moved = GetTickCount64();
    }
    fputs("\x1b[2J\x1b[H\x1b[?25h", stdout);
    if (own_screen) fputs("\x1b[?1049l", stdout);
    fflush(stdout);
    SetConsoleMode(hin, old_mode);
    return true;
}

// a place name or address → coordinates (OpenStreetMap search), for other modules
bool place_lookup(const std::string& q, double& la, double& lo, std::string& label) {
    int z = 0;
    return locate(q, la, lo, label, z);
}

ResultPtr satview(const std::string& in, const Opt& opt) {
    std::string q = str::trim(in);
    if (q.empty() && opt.interactive && !QUIET && !ASKER) q = str::trim(ask(dim("Place, address or  lat, lon:")));
    auto res = std::make_shared<Result>("satview", q);
    if (q.empty()) return res;
    double la = 0, lo = 0;
    int z = 18;
    std::string label;
    bool found;
    {
        Spinner sp("finding " + q);
        found = locate(q, la, lo, label, z);
    }
    banner("Satellite view", label.empty() ? q : label, "real aerial imagery in the console \xc2\xb7 Esri World Imagery");
    if (!found) {
        res->note("Could not find that place. Try an address, a town, or  lat, lon.", WARN);
        return res;
    }
    std::string ll = fmt(la, 6) + "," + fmt(lo, 6);
    bool interactive = opt.interactive && console_input() && !ASKER && !QUIET;
    if (interactive) satview_run(la, lo, label, z, true);
    res->section("Place");
    res->kv("Location", label, TEXT);
    res->kv("Coordinates", fmt(la, 6) + ", " + fmt(lo, 6), TEXT, "https://www.google.com/maps/search/?api=1&query=" + ll);
    if (!interactive) {   // no console to draw in: save a picture instead
        View V;
        V.clat = V.tlat = la;
        V.clon = V.tlon = lo;
        V.z = std::min(z, 18);
        V.W = 1280;
        V.H = 720;
        V.use_sixel = true;
        Tiles T(8);
        {
            Spinner sp("downloading imagery");
            for (int round = 0; round < 3; round++) {
                V.compose(T, true);
                for (int w = 0; w < 300 && T.pending() > 0; w++) Sleep(50);
            }
        }
        Img img = V.compose(T, false);
        std::string dir = CONF.reports.empty() ? fsx::join(fsx::app_dir(), "reports") : CONF.reports;
        fsx::mkdirs(dir);
        std::string path = fsx::join(dir, "satellite_" + fmt(la, 4) + "_" + fmt(lo, 4) + ".bmp");
        if (save_bmp(path, img)) res->kv("Picture", path, OK, "file:///" + str::replace_all(path, "\\", "/"));
        res->note("Run it from the console to explore: drag to pan, scroll to zoom, click any spot.", DIM);
    }
    res->pivots({{"Google Earth", "https://earth.google.com/web/search/" + ll},
                 {"Street View", "https://www.google.com/maps/@?api=1&map_action=pano&viewpoint=" + ll}});
    res->note("Imagery \xc2\xa9 Esri, Maxar, Earthstar Geographics and the GIS user community.", DIM);
    return res;
}

}  // namespace mod
