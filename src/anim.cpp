// OMNISIGHT v2 — logo + boot animation.
//
// The intro is a little film rendered entirely in text: a code editor, a command typed into
// its terminal, then a black window pops up where "omnisight" is typed, shrinks into a seed,
// and a cherry tree grows, blooms, and scatters petals — every surface drawn with the letters
// of a repeating phrase (a tiny 3D point-splat renderer with a z-buffer and lighting).
#include "anim.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <thread>
#ifdef _WIN32
#include "platform.hpp"
#endif

#include "common.hpp"

namespace anim {

using ui::RGB;
const char* TAGLINE = "Every source. One sight.";

static const std::vector<std::string> WORDMARK = {
    " ██████╗ ███╗   ███╗███╗   ██╗██╗███████╗██╗ ██████╗ ██╗  ██╗████████╗",
    "██╔═══██╗████╗ ████║████╗  ██║██║██╔════╝██║██╔════╝ ██║  ██║╚══██╔══╝",
    "██║   ██║██╔████╔██║██╔██╗ ██║██║███████╗██║██║  ███╗███████║   ██║   ",
    "██║   ██║██║╚██╔╝██║██║╚██╗██║██║╚════██║██║██║   ██║██╔══██║   ██║   ",
    "╚██████╔╝██║ ╚═╝ ██║██║ ╚████║██║███████║██║╚██████╔╝██║  ██║   ██║   ",
    " ╚═════╝ ╚═╝     ╚═╝╚═╝  ╚═══╝╚═╝╚══════╝╚═╝ ╚═════╝ ╚═╝  ╚═╝   ╚═╝   ",
};

// ── logo: a sakura blossom whose centre is an eye, drawn with half-block pixels ──
struct LogoPx { bool on = false; RGB c{0, 0, 0}; };

static std::vector<std::vector<LogoPx>> blossom_pixels(int W, int Hp) {
    std::vector<std::vector<LogoPx>> px(Hp, std::vector<LogoPx>(W));
    double cx = (W - 1) / 2.0, cy = (Hp - 1) / 2.0;
    double R = std::min(W / 2.0, Hp / 2.0) - 0.15;
    const double PI_ = 3.14159265358979323846;
    const int SS = 4;   // supersampled coverage for a smooth silhouette; colour from the pixel centre stays crisp
    for (int y = 0; y < Hp; y++)
        for (int x = 0; x < W; x++) {
            int cover = 0;
            bool centre = false;
            RGB cc{255, 205, 226};
            for (int sy = 0; sy < SS; sy++)
                for (int sx = 0; sx < SS; sx++) {
                    double dx = (x + (sx + 0.5) / SS - 0.5 - cx) / R, dy = (y + (sy + 0.5) / SS - 0.5 - cy) / R;
                    double r = std::sqrt(dx * dx + dy * dy);
                    double ph = std::fmod(std::atan2(dx, -dy) * 5 / (2 * PI_) + 100.5, 1.0) - 0.5;   // -0.5..0.5 across a petal
                    double edge = 0.36 + 0.64 * std::pow(std::cos(ph * PI_), 1.15) - 0.2 * std::exp(-(ph * ph) / 0.004);   // notched tip
                    if (r > edge) continue;
                    cover++;
                    if (sx != SS / 2 || sy != SS / 2) continue;
                    centre = true;
                    double t = r / edge;
                    if (r < 0.19) cc = {26, 10, 18};              // pupil
                    else if (r < 0.32) cc = {255, 210, 120};      // gold iris
                    else {
                        cc = t < 0.5 ? ui::lerp({205, 40, 110}, {255, 128, 182}, (t - 0.25) / 0.25)
                                     : ui::lerp({255, 128, 182}, {255, 222, 236}, (t - 0.5) / 0.5);
                        cc = ui::lerp(cc, {170, 30, 90}, std::exp(-(ph * ph) / 0.002) * (1 - t) * 0.35);   // vein
                    }
                    if (std::hypot(dx - 0.07, dy + 0.08) < 0.07) cc = {255, 255, 255};   // catch-light
                }
            if (cover >= SS * SS * 0.4) {
                if (!centre) cc = {255, 205, 226};   // edge pixel: pale petal tip
                px[y][x] = {true, cc};
            }
        }
    return px;
}

// each cell is a half block: top pixel in the foreground colour, bottom pixel in the background
static std::vector<std::string> blossom_rows(int W, int rows) {
    auto px = blossom_pixels(W, rows * 2);
    std::vector<std::string> out;
    char b[80];
    for (int r = 0; r < rows; r++) {
        std::string s;
        for (int x = 0; x < W; x++) {
            const LogoPx& t = px[r * 2][x];
            const LogoPx& u = px[r * 2 + 1][x];
            if (!t.on && !u.on) { s += " "; continue; }
            if (t.on && u.on) snprintf(b, sizeof b, "\x1b[38;2;%d;%d;%dm\x1b[48;2;%d;%d;%dm▀\x1b[0m", t.c.r, t.c.g, t.c.b, u.c.r, u.c.g, u.c.b);
            else {
                const LogoPx& p = t.on ? t : u;
                snprintf(b, sizeof b, "\x1b[38;2;%d;%d;%dm%s\x1b[0m", p.c.r, p.c.g, p.c.b, t.on ? "▀" : "▄");
            }
            s += b;
        }
        out.push_back(s);
    }
    return out;
}

std::vector<std::string> eye_lines() { return blossom_rows(13, 5); }

// the block wordmark: petal-pink faces shading to magenta, with plum shadow strokes
static std::vector<std::string> wordmark_coloured() {
    std::vector<std::string> out;
    for (size_t r = 0; r < WORDMARK.size(); r++) {
        auto v = ui::cps(WORDMARK[r]);
        std::string s;
        double vt = r / (WORDMARK.size() - 1.0);
        for (size_t j = 0; j < v.size(); j++) {
            if (v[j] == " ") { s += " "; continue; }
            double ht = double(j) / v.size();
            if (v[j] == "█") {
                RGB face = ui::lerp(ui::lerp({255, 226, 238}, {255, 121, 176}, vt * 0.9), {255, 160, 200}, 0.25 * std::sin(ht * 6.0 + vt));
                s += ui::fg(face) + v[j];
            } else
                s += ui::fg(ui::lerp({128, 52, 92}, {92, 40, 70}, vt)) + v[j];
        }
        out.push_back(s + ui::RESET);
    }
    return out;
}

const int LOGO_W = 14 + 2 + 70;
std::vector<std::string> logo_lines() {
    auto bl = blossom_rows(14, 6);
    auto wm = wordmark_coloured();
    std::vector<std::string> out;
    for (size_t i = 0; i < 6; i++) out.push_back(bl[i] + "  " + wm[i]);
    return out;
}

std::vector<std::string> wordmark_lines() {
    std::vector<std::string> out;
    for (auto& r : logo_lines()) out.push_back(" " + r);
    return out;
}

// ── frame buffer (foreground + background colour per cell) ───────────────────
static const RGB NOBG{-1, -1, -1};
static bool same(RGB a, RGB b) { return a.r == b.r && a.g == b.g && a.b == b.b; }

struct Cell {
    std::string ch = " ";
    RGB col{0, 0, 0};
    RGB bg = NOBG;
};

struct Frame {
    int w, h;
    std::vector<Cell> cells;
    Frame(int w_, int h_) : w(w_), h(h_), cells(w_ * h_) {}
    Cell* at(int x, int y) { return x >= 0 && x < w && y >= 0 && y < h ? &cells[y * w + x] : nullptr; }
    void fill(int x0, int y0, int x1, int y1, RGB bg) {
        for (int y = std::max(0, y0); y < std::min(h, y1); y++)
            for (int x = std::max(0, x0); x < std::min(w, x1); x++) cells[y * w + x] = {" ", {0, 0, 0}, bg};
    }
    // writes text keeping each cell's background
    int text(int x, int y, const std::string& s, RGB c) {
        auto v = ui::cps(s);
        for (size_t i = 0; i < v.size(); i++)
            if (Cell* k = at(x + (int)i, y)) { k->ch = v[i]; k->col = c; }
        return x + (int)v.size();
    }
    // redraws only cells that differ from `prev` (all of them when prev is null)
    void render_diff(const Frame* prev) const {
        if (!prev || prev->w != w || prev->h != h) { render(); return; }
        std::string o;
        o.reserve(w * h * 4);
        char buf[48];
        RGB cf{-2, -2, -2}, cb{-2, -2, -2};
        for (int y = 0; y < h; y++) {
            int cx = -1;   // where the terminal cursor is on this row, -1 = unknown
            for (int x = 0; x < w; x++) {
                const Cell& c = cells[y * w + x];
                const Cell& p = prev->cells[y * w + x];
                bool blank = c.ch == " ";
                if (c.ch == p.ch && same(c.bg, p.bg) && (blank || same(c.col, p.col))) continue;
                if (cx != x) {
                    snprintf(buf, sizeof buf, "\x1b[%d;%dH", y + 1, x + 1);
                    o += buf;
                }
                if (!same(c.bg, cb)) {
                    if (c.bg.r < 0) o += "\x1b[49m";
                    else {
                        snprintf(buf, sizeof buf, "\x1b[48;2;%d;%d;%dm", c.bg.r, c.bg.g, c.bg.b);
                        o += buf;
                    }
                    cb = c.bg;
                }
                if (!blank && !same(c.col, cf)) {
                    o += ui::fg(c.col);
                    cf = c.col;
                }
                o += c.ch;
                cx = x + 1;
            }
        }
        if (o.empty()) return;
        o += ui::RESET;
        std::lock_guard<std::mutex> g(ui::OUT_MX);
        fwrite(o.data(), 1, o.size(), stdout);
        fflush(stdout);
    }
    void render() const {
        std::string o = ui::HOME;
        o.reserve(w * h * 12);
        char buf[40];
        for (int y = 0; y < h; y++) {
            RGB cf{-2, -2, -2}, cb{-2, -2, -2};
            for (int x = 0; x < w; x++) {
                const Cell& c = cells[y * w + x];
                if (!same(c.bg, cb)) {
                    if (c.bg.r < 0) o += "\x1b[49m";
                    else {
                        snprintf(buf, sizeof buf, "\x1b[48;2;%d;%d;%dm", c.bg.r, c.bg.g, c.bg.b);
                        o += buf;
                    }
                    cb = c.bg;
                }
                if (c.ch != " " && !same(c.col, cf)) {
                    o += ui::fg(c.col);
                    cf = c.col;
                }
                o += c.ch;
            }
            o += ui::RESET;
            if (y + 1 < h) o += "\n";
        }
        std::lock_guard<std::mutex> g(ui::OUT_MX);
        fwrite(o.data(), 1, o.size(), stdout);
        fflush(stdout);
    }
};

struct Skip {};
using clk = std::chrono::steady_clock;
static double secs(clk::time_point a) { return std::chrono::duration<double>(clk::now() - a).count(); }

// frame limiter; Windows' default sleep has ~15 ms granularity, which would cap the intro near
// 64 fps, so it waits on a high-resolution timer and spins the last fraction of a millisecond
static void precise_wait(double s) {
    if (s <= 0) return;
    auto until = clk::now() + std::chrono::duration_cast<clk::duration>(std::chrono::duration<double>(s));
#ifdef _WIN32
    static HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
    if (timer && s > 0.0015) {
        LARGE_INTEGER due;
        due.QuadPart = -(LONGLONG)((s - 0.001) * 1e7);   // relative, 100 ns units
        if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer, 100);
    }
#else
    if (s > 0.002) std::this_thread::sleep_for(std::chrono::duration<double>(s - 0.001));
#endif
    while (clk::now() < until) std::this_thread::yield();
}

static void tick(clk::time_point t0, int fps = 30) {
    if (ui::key_pressed() || ui::CANCEL) throw Skip{};
    precise_wait(1.0 / fps - secs(t0));
}

// ── maths ────────────────────────────────────────────────────────────────────
static std::mt19937 rng{std::random_device{}()};
static double urand(double a, double b) { return std::uniform_real_distribution<double>(a, b)(rng); }

static const std::string PHRASE = "omnisight ";
static const double PI = 3.14159265358979323846;

struct V3 { double x = 0, y = 0, z = 0; };
static V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static V3 operator*(V3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
static double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static double vlen(V3 a) { return std::sqrt(dot(a, a)); }
static V3 norm(V3 a) {
    double l = vlen(a);
    return l > 1e-9 ? a * (1 / l) : V3{0, 1, 0};
}
static V3 rotate(V3 v, V3 axis, double ang) {   // Rodrigues
    double c = std::cos(ang), s = std::sin(ang);
    return v * c + cross(axis, v) * s + axis * (dot(axis, v) * (1 - c));
}
static double clamp01(double x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
static double ease(double x) { x = clamp01(x); return x * x * (3 - 2 * x); }
static double eout(double x) { x = clamp01(x); return 1 - (1 - x) * (1 - x) * (1 - x); }
static double ein(double x) { x = clamp01(x); return x * x * x; }
static double span(double s, double a, double b) { return clamp01((s - a) / (b - a)); }
static double mix(double a, double b, double t) { return a + (b - a) * t; }
static V3 mixv(V3 a, V3 b, double t) { return a + (b - a) * t; }

struct Col { double r = 0, g = 0, b = 0; };
static Col operator*(Col a, double s) { return {a.r * s, a.g * s, a.b * s}; }
static Col operator+(Col a, Col b) { return {a.r + b.r, a.g + b.g, a.b + b.b}; }
static Col mixc(Col a, Col b, double t) { return {mix(a.r, b.r, t), mix(a.g, b.g, t), mix(a.b, b.b, t)}; }

static double hash2(int a, int b) {
    unsigned h = (unsigned)a * 374761393u + (unsigned)b * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return ((h ^ (h >> 16)) & 0xffff) / 65535.0;
}

// ── canvas: the pop-up window's pixels ───────────────────────────────────────
struct Canvas {
    int W, H;
    double F;
    std::vector<float> z;
    std::vector<Col> c;
    std::vector<unsigned char> on;
    V3 eye, fw, rt, up;
    double gain = 1;

    Canvas(int w, int h) : W(w), H(h), F(h * 0.95), z(w * h), c(w * h), on(w * h) {}
    void clear() {
        std::fill(z.begin(), z.end(), 1e30f);
        std::fill(on.begin(), on.end(), 0);
    }
    void camera(V3 target, double dist, double yaw, double pitch) {
        eye = target + V3{std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)} * dist;
        fw = norm(target - eye);
        rt = norm(cross(fw, V3{0, 1, 0}));
        up = cross(rt, fw);
    }
    double scale_at(V3 p) const {   // horizontal cells per world unit at p
        double zz = dot(p - eye, fw);
        return zz > 0.02 ? 2 * F / zz : 0;
    }
    bool project(V3 p, int& sx, int& sy, double& zz) const {
        V3 d = p - eye;
        zz = dot(d, fw);
        if (zz < 0.03) return false;
        sx = (int)std::floor(W * 0.5 + dot(d, rt) / zz * F * 2.0);
        sy = (int)std::floor(H * 0.5 - dot(d, up) / zz * F);
        return sx >= 0 && sx < W && sy >= 0 && sy < H;
    }
    void put(int i, double zz, Col col) {
        z[i] = (float)zz;
        on[i] = 1;
        c[i] = col;
    }
    void splat(V3 p, V3 n, Col col, double emis = 0, Col ecol = {}, bool cull = true) {
        V3 d = p - eye;
        if (cull && dot(n, d) > 0) return;
        if (!cull && dot(n, d) > 0) n = n * -1;
        int sx, sy;
        double zz;
        if (!project(p, sx, sy, zz)) return;
        int i = sy * W + sx;
        if (zz >= z[i]) return;
        static const V3 L = norm({-0.55, 0.9, 0.55});
        double lam = std::max(0.0, dot(n, L));
        double head = std::max(0.0, -dot(n, fw));
        double fog = std::max(0.5, std::min(1.0, 1.25 - zz * 0.035));
        double lum = (0.16 + 0.6 * lam + 0.4 * head) * fog * gain;
        put(i, zz, col * lum + ecol * (emis * gain));
    }
    void point(V3 p, Col col) {
        int sx, sy;
        double zz;
        if (!project(p, sx, sy, zz)) return;
        int i = sy * W + sx;
        if (zz >= z[i]) return;
        put(i, zz, col * gain);
    }
    void flat(int x, int y, Col col, float depth = 1e29f) {
        if (x < 0 || x >= W || y < 0 || y >= H) return;
        int i = y * W + x;
        if (depth >= z[i]) return;
        put(i, depth, col);
    }
    // phrase letters as pixels; brightness lives in the colour
    void emit(Frame& f, int ox, int oy, double fade = 1) const {
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                Cell* cell = f.at(ox + x, oy + y);
                if (!cell) continue;
                *cell = {" ", {0, 0, 0}, {0, 0, 0}};
                int i = y * W + x;
                if (!on[i]) continue;
                Col k = c[i] * fade;
                double m = std::max(k.r, std::max(k.g, k.b));
                if (m < 16) continue;
                char ch = PHRASE[(size_t)(x + y * 5) % PHRASE.size()];
                if (ch == ' ') continue;
                auto q = [](double v) { return std::min(255, std::max(0, (int)(v / 6) * 6)); };
                cell->ch = std::string(1, ch);
                cell->col = RGB{q(k.r), q(k.g), q(k.b)};
            }
    }
};

// ── primitives ───────────────────────────────────────────────────────────────
static void cylinder(Canvas& cv, V3 a, V3 b, double r0, double r1, Col col) {
    V3 u = b - a;
    double L = vlen(u);
    if (L < 1e-5) return;
    V3 ax = u * (1 / L);
    V3 t = std::fabs(ax.y) < 0.9 ? V3{0, 1, 0} : V3{1, 0, 0};
    V3 p = norm(cross(ax, t)), q = cross(ax, p);
    double sc = std::max(cv.scale_at(a), cv.scale_at(b));
    if (sc <= 0) return;
    sc = std::min(sc, 420.0);
    int nl = std::max(2, std::min(600, (int)(L * sc * 0.9) + 2));
    int nc = std::max(6, std::min(700, (int)(2 * PI * std::max(r0, r1) * sc * 0.9) + 6));
    while ((long)nl * nc > 140000) { nl = nl * 3 / 4; nc = nc * 3 / 4; }
    for (int i = 0; i < nl; i++) {
        double tt = i / (nl - 1.0);
        V3 c0 = a + u * tt;
        double r = mix(r0, r1, tt);
        for (int j = 0; j < nc; j++) {
            double ang = j * 2 * PI / nc;
            V3 n = p * std::cos(ang) + q * std::sin(ang);
            cv.splat(c0 + n * r, n, col);
        }
    }
}

// sphere stretched by `stretch` along axis ax (buds, seed)
static void blob(Canvas& cv, V3 c, double r, Col col, double emis = 0, Col ecol = {}, V3 ax = {0, 1, 0}, double stretch = 0) {
    if (r <= 0) return;
    double sc = cv.scale_at(c);
    if (sc <= 0) return;
    sc = std::min(sc, 520.0);
    int n = std::max(10, std::min(42000, (int)(4 * PI * r * r * sc * sc * 0.55 * (1 + stretch)) + 10));
    for (int k = 0; k < n; k++) {
        double y = 1 - 2 * (k + 0.5) / n, rad = std::sqrt(std::max(0.0, 1 - y * y)), th = k * 2.39996323;
        V3 nn{std::cos(th) * rad, y, std::sin(th) * rad};
        V3 p = c + nn * r + ax * (dot(nn, ax) * r * stretch);
        cv.splat(p, nn, col, emis, ecol);
    }
}

// a five-petal blossom: petals around normal n, openness k (0 = closed bud .. 1 = open)
static void flower(Canvas& cv, V3 c, V3 n, double rot, double L, double k, Col pink, double glow) {
    V3 ref = std::fabs(n.y) < 0.9 ? V3{0, 1, 0} : V3{1, 0, 0};
    V3 u = norm(cross(n, ref)), w = cross(n, u);
    double sc = std::min(500.0, cv.scale_at(c));
    if (sc <= 0) return;
    int nr = std::max(2, std::min(70, (int)(L * sc * 1.3) + 2));
    int ns = std::max(1, std::min(40, (int)(L * 0.7 * sc * 1.3) + 1));
    double tilt = mix(1.25, 0.12, k);
    Col ecol{255, 214, 120};
    for (int p = 0; p < 5; p++) {
        double a = rot + p * 2 * PI / 5;
        V3 dir = u * std::cos(a) + w * std::sin(a);
        V3 side = cross(n, dir);
        V3 d2 = dir * std::cos(tilt) + n * std::sin(tilt);
        for (int i = 0; i < nr; i++) {
            double r = (i + 0.5) / nr;
            double half = 0.42 * std::pow(std::sin(PI * std::min(1.0, r * 0.95 + 0.05)), 0.6) * (r > 0.85 ? 0.75 : 1.0);
            Col col = r < 0.25 ? mixc({214, 52, 120}, pink, r / 0.25) : mixc(pink, {255, 214, 228}, (r - 0.25) / 0.75 * 0.6);
            for (int j = 0; j < ns; j++) {
                double s = ns == 1 ? 0 : (j / (ns - 1.0)) * 2 - 1;
                if (r > 0.9 && std::fabs(s) < 0.18) continue;   // notch at the petal tip
                V3 pos = c + d2 * (r * L) + side * (s * half * L) + n * (L * 0.22 * r * r * (1 - k * 0.6));
                cv.splat(pos, n, col, glow, ecol, false);
            }
        }
    }
    if (k > 0.25) {   // stamens
        int ns2 = std::max(5, std::min(16, (int)(L * sc * 1.5)));
        for (int i = 0; i < ns2; i++) {
            double a = i * 2 * PI / ns2;
            V3 pos = c + (u * std::cos(a) + w * std::sin(a)) * (L * 0.2) + n * (L * 0.18);
            cv.splat(pos, n, {255, 222, 96}, 0.25 + glow, {255, 230, 140}, false);
        }
        cv.splat(c + n * (L * 0.1), n, {200, 230, 120}, glow, ecol, false);
    }
}

static void ground(Canvas& cv, double R, double amt, Col lo, Col hi) {
    if (amt <= 0.01) return;
    double sc = std::max(2.0, std::min(140.0, cv.scale_at({0, 0, 0})));
    int nr = std::max(6, std::min(260, (int)(R * sc * 1.1) + 4));
    for (int ri = 0; ri < nr; ri++) {
        double rr = R * (ri + 0.5) / nr;
        int na = std::max(8, std::min(2400, (int)(2 * PI * rr * sc * 1.1)));
        for (int ai = 0; ai < na; ai++) {
            double ang = ai * 2 * PI / na + ri * 0.37;
            double n = hash2(ri, ai);
            V3 p{std::cos(ang) * rr, n * 0.02, std::sin(ang) * rr};
            double fall = 1 - ease((rr - 0.6 * R) / (0.4 * R));
            cv.splat(p, {0, 1, 0}, mixc(lo, hi, n) * (fall * amt), 0, {}, false);
        }
    }
}

// ── tree ─────────────────────────────────────────────────────────────────────
struct Branch { V3 a, b; double r0, r1, t0, t1; int depth; };
struct Flower { V3 off, n; double rot, L; };
struct Bloom {
    V3 p;
    double st, ready;
    Col col;
    std::vector<Flower> fl;
    std::vector<std::pair<V3, double>> buds;
};
struct Tree {
    std::vector<Branch> br;
    std::vector<Bloom> bl;
    double tmax = 0;
    int glow = 0, hero = 0;
    V3 crown;
};

static void add_bloom(Tree& T, V3 p, double ready) {
    static const Col PINKS[] = {{255, 118, 168}, {255, 146, 190}, {242, 96, 156}, {255, 168, 204}};
    Bloom b;
    b.p = p;
    b.st = urand(0.0, 0.5);
    b.ready = ready;
    b.col = PINKS[(int)urand(0, 3.999)];
    V3 out = norm(V3{p.x, 0, p.z} * 1.0 + V3{0, 0.8, 0});
    int nf = (int)urand(2, 4.99);
    for (int i = 0; i < nf; i++) {
        V3 off = norm({urand(-1, 1), urand(-0.5, 1), urand(-1, 1)}) * urand(0.03, 0.09);
        b.fl.push_back({off, norm(out + norm({urand(-1, 1), urand(-1, 1), urand(-1, 1)}) * 0.8), urand(0, 2 * PI), urand(0.05, 0.075)});
    }
    int nb = (int)urand(1, 3.99);
    for (int i = 0; i < nb; i++) b.buds.push_back({norm({urand(-1, 1), urand(-0.3, 1), urand(-1, 1)}) * urand(0.08, 0.13), urand(0.016, 0.024)});
    T.bl.push_back(b);
}

static void spread(Tree& T, V3 at, V3 dir, double L, double r, int depth, double t0, int kids, double az0, double amin, double amax);

static void grow(Tree& T, V3 a, V3 dir, double L, double r, int depth, double t0) {
    V3 b = a + dir * L;
    double t1 = t0 + L;
    T.br.push_back({a, b, r, r * 0.74, t0, t1, depth});
    T.tmax = std::max(T.tmax, t1);
    if (depth >= 3 && urand(0, 1) < 0.45) add_bloom(T, mixv(a, b, urand(0.4, 0.8)), t1);
    if (depth >= 4 || r < 0.007) {
        add_bloom(T, b, t1);
        for (int k = 0; k < 2; k++) add_bloom(T, b + norm({urand(-1, 1), urand(-0.4, 1), urand(-1, 1)}) * urand(0.12, 0.22), t1);
        return;
    }
    spread(T, b, dir, L, r, depth, t1, urand(0, 1) < 0.3 ? 3 : 2, urand(0, 2 * PI), 0.42, 0.85);
}

// children fan out evenly around the parent direction
static void spread(Tree& T, V3 at, V3 dir, double L, double r, int depth, double t0, int kids, double az0, double amin, double amax) {
    V3 ref = std::fabs(dir.y) < 0.9 ? V3{0, 1, 0} : V3{1, 0, 0};
    V3 perp = norm(cross(dir, ref));
    for (int k = 0; k < kids; k++) {
        double az = az0 + k * 2 * PI / kids + urand(-0.45, 0.45);
        V3 axis = rotate(perp, dir, az);
        V3 nd = rotate(dir, axis, urand(amin, amax));
        nd = norm(nd + V3{0, 0.1 - 0.05 * depth, 0});
        grow(T, at, nd, L * urand(0.7, 0.84), r * urand(0.62, 0.74), depth + 1, t0 - 0.04);
    }
}

static Tree make_tree() {
    Tree T;
    V3 p{0, 0, 0}, dir = norm({urand(-0.12, 0.12), 1, urand(-0.12, 0.12)});
    double r = 0.17, t = 0;
    for (int i = 0; i < 3; i++) {   // curved trunk with a flared base
        V3 b = p + dir * 0.36;
        T.br.push_back({p, b, i == 0 ? r * 1.6 : r, r * 0.88, t, t + 0.36, 0});
        t += 0.36;
        p = b;
        r *= 0.88;
        dir = norm(dir + V3{urand(-0.35, 0.35), 0.1, urand(-0.35, 0.35)});
    }
    spread(T, p, V3{0, 1, 0}, 0.95, r * 1.15, 0, t, urand(0, 1) < 0.5 ? 3 : 4, urand(0, 2 * PI), 0.6, 1.05);
    for (auto& b : T.br) { b.t0 /= T.tmax; b.t1 /= T.tmax; }
    for (auto& b : T.bl) b.ready /= T.tmax;
    double ymax = 0;
    for (auto& b : T.bl) ymax = std::max(ymax, b.p.y);
    double best = -1e9, bh = -1e9;
    for (size_t i = 0; i < T.bl.size(); i++) {
        V3 q = T.bl[i].p;
        double hr = std::sqrt(q.x * q.x + q.z * q.z);
        double score = q.y + 0.6 * hr;
        if (score > best) { best = score; T.glow = (int)i; }
        if (q.y > ymax * 0.45 && q.y < ymax * 0.8 && hr > bh) { bh = hr; T.hero = (int)i; }
        T.crown = T.crown + q * (1.0 / T.bl.size());
    }
    if (T.hero == T.glow && T.bl.size() > 1) T.hero = (T.glow + 1) % (int)T.bl.size();
    T.bl[T.hero].st = 0;
    T.crown.y *= 0.8;
    return T;
}

struct Look { double growth, thick, wood, bud, bloom, glow, dim; };
static double FLOWER_SCALE = 1;   // flowers read bigger in wide shots

static void draw_tree(Canvas& cv, const Tree& T, const Look& lk) {
    double base_gain = cv.gain;
    cv.gain = base_gain * lk.dim;
    double tk = 0.45 + 0.55 * lk.thick;
    for (auto& b : T.br) {
        if (lk.growth <= b.t0) continue;
        double g = clamp01((lk.growth - b.t0) / (b.t1 - b.t0));
        double young = clamp01(lk.wood * 1.25 - b.depth * 0.08);
        Col col = mixc({150, 236, 96}, {122, 76, 66}, young);
        cylinder(cv, b.a, mixv(b.a, b.b, g), b.r0 * tk, mix(b.r0, b.r1, g) * tk, col);
    }
    if (lk.bud <= 0) { cv.gain = base_gain; return; }
    for (size_t i = 0; i < T.bl.size(); i++) {
        auto& f = T.bl[i];
        if (lk.growth < f.ready) continue;
        double k = ease((lk.bloom - f.st) / 0.45);
        bool g = (int)i == T.glow && lk.glow > 0;
        if (g) cv.gain = base_gain;
        double gl = g ? lk.glow : 0;
        Col pink = g ? mixc(f.col, {255, 226, 150}, lk.glow * 0.8) : f.col;
        for (auto& fl : f.fl) flower(cv, f.p + fl.off * (0.5 + 0.5 * k), fl.n, fl.rot, fl.L * (0.4 + 0.6 * k) * lk.bud * FLOWER_SCALE, k, pink, gl);
        for (auto& bd : f.buds) blob(cv, f.p + bd.first, bd.second * lk.bud * FLOWER_SCALE, {232, 62, 124}, gl * 0.5, {255, 220, 150}, norm(bd.first), 0.6);
        if (g) cv.gain = base_gain * lk.dim;
    }
    cv.gain = base_gain;
}

// ── falling petals ───────────────────────────────────────────────────────────
struct Petal { V3 p, v; double age, life, ph; Col col; };

static void step_petals(std::vector<Petal>& ps, double dt) {
    for (auto& p : ps) {
        p.age += dt;
        p.v.y -= 0.3 * dt;
        p.v = p.v * std::pow(0.6, dt);
        p.p = p.p + p.v * dt + V3{0.35 + std::sin(p.age * 2.3 + p.ph) * 0.25, 0, std::cos(p.age * 1.7 + p.ph) * 0.18} * dt;
        if (p.p.y < 0) { p.p.y = 0; p.v = {0, 0, 0}; }
    }
    ps.erase(std::remove_if(ps.begin(), ps.end(), [](const Petal& p) { return p.age > p.life; }), ps.end());
}

// ── one giant petal (window space) ───────────────────────────────────────────
static void big_petal(Canvas& cv, double scale, double spin, double roll, double bright, double ox, double oy) {
    double cs = std::cos(spin);
    if (std::fabs(cs) < 0.1) cs = cs < 0 ? -0.1 : 0.1;
    for (int y = 0; y < cv.H; y++)
        for (int x = 0; x < cv.W; x++) {
            double X = (x + 0.5 - cv.W / 2.0) / 2.0 / (cv.H / 2.0) - ox, Y = (cv.H / 2.0 - y - 0.5) / (cv.H / 2.0) - oy;
            double xr = X * std::cos(roll) + Y * std::sin(roll), yr = -X * std::sin(roll) + Y * std::cos(roll);
            double px = xr / (scale * cs * 0.95), py = yr / (scale * 0.95) + 0.05;
            if (py < -1 || py > 1.05) continue;
            double v = (py + 1) / 2;
            double hw = 0.82 * std::pow(std::sin(std::min(1.0, v * 1.12) * PI * 0.5), 1.25) * (1 - 0.3 * std::pow(v, 8));
            if (std::fabs(px) > hw) continue;
            double notch = 0.97 - 0.34 * std::exp(-(px * px) / 0.014) - 0.2 * (px / 0.82) * (px / 0.82);
            if (py > notch) continue;
            double ang = std::atan2(px, py + 1.0);
            double vein = std::pow(std::fabs(std::cos(ang * 10.0)), 22) * (1 - v);
            Col col = v < 0.5 ? mixc({196, 26, 98}, {244, 104, 158}, v / 0.5) : mixc({244, 104, 158}, {255, 210, 228}, (v - 0.5) / 0.5);
            double edge = std::fabs(px) / hw;
            double lum = (0.7 + 0.3 * std::fabs(cs)) * (1 - vein * 0.55) * (0.85 + 0.15 * (1 - edge * edge));
            cv.flat(x, y, col * (lum * bright), 1.0f);
        }
}

// ── the window film ──────────────────────────────────────────────────────────
static const double FILM_END = 23.2;
struct Film {
    Tree T;
    double yaw_g = 0, yaw_h = 0;
    std::vector<Petal> petals;
    struct Dust { double x, y, vx, vy, b; };
    std::vector<Dust> dust;
};

static Film make_film(int W, int H) {
    Film fm;
    fm.T = make_tree();
    V3 g = fm.T.bl[fm.T.glow].p, h = fm.T.bl[fm.T.hero].p;
    fm.yaw_g = std::atan2(g.x, g.z);
    fm.yaw_h = std::atan2(h.x, h.z);
    for (int i = 0; i < 40; i++) fm.dust.push_back({urand(0, W), urand(0, H), urand(-1.2, 1.2), urand(0.3, 1.6), urand(0.12, 0.3)});
    return fm;
}

static double near_angle(double from, double to) { return to + std::round((from - to) / (2 * PI)) * 2 * PI; }

static void film_frame(Canvas& cv, Film& fm, double s, double dt, Frame& f, int ox, int oy) {
    const Tree& T = fm.T;
    int W = cv.W, H = cv.H;
    cv.clear();
    cv.gain = 1;
    V3 gp = T.bl[T.glow].p, hp = T.bl[T.hero].p;

    // 0 – 1.2 s: the word, then a seed
    if (s < 1.2) {
        cv.emit(f, ox, oy);
        int cx = ox + W / 2, cy = oy + H / 2;
        const std::string word = "omnisight";
        if (s >= 0.15 && s < 0.85) {
            int n = std::min<int>((int)word.size(), (int)((s - 0.15) / 0.035) + 1);
            std::string shown = word.substr(0, n);
            if (s > 0.65) {   // collapse toward the middle
                int keep = std::max(1, (int)std::round(word.size() * (1 - span(s, 0.65, 0.85))));
                int from = ((int)word.size() - keep) / 2;
                shown = word.substr(from, keep);
            }
            int x0 = cx - (s > 0.65 ? (int)shown.size() / 2 : (int)word.size() / 2);
            f.text(x0, cy, shown, {236, 238, 242});
        } else if (s >= 0.85) {
            double pulse = 0.6 + 0.4 * std::sin(s * 18);
            RGB g{(int)(110 * pulse), (int)(240 * pulse), (int)(100 * pulse)};
            f.text(cx - 1, cy, "isi", g);
            if (s > 1.0) f.text(cx - 1, cy - 1, "gh", RGB{60, 140, 60});
        }
        return;
    }

    Look lk{0, 0, 0, 0, 0, 0, 1};
    lk.growth = s < 2.6 ? 0.2 * ease((s - 1.2) / 1.4) : s < 4.0 ? 0.2 + 0.65 * ease((s - 2.6) / 1.4) : 0.85 + 0.15 * ease((s - 4.0) / 1.0);
    lk.thick = ease((s - 1.2) / 4.0);
    lk.wood = span(s, 4.0, 5.2);
    lk.bud = span(s, 4.3, 5.2);
    lk.bloom = span(s, 5.4, 9.0);
    lk.glow = span(s, 9.4, 10.4);
    double yaw = 0.5 + s * 0.22, pitch = 0.06, dist = 1.6;
    V3 target{0, 0.25, 0};
    bool show_tree = true, show_petal = false;
    double p_scale = 0, p_spin = 0, p_roll = 0, p_bright = 1, p_ox = 0, p_oy = 0, fade = 1;
    Col glo{20, 70, 28}, ghi{90, 190, 70};

    if (s < 2.6) {   // sprout out of the ground, camera low
        double e = (s - 1.2) / 1.4;
        dist = mix(1.5, 1.9, e);
        target = {0, mix(0.2, 0.3, e), 0};
    } else if (s < 4.0) {   // green tree grows, camera pulls back
        double e = ease((s - 2.6) / 1.4);
        dist = mix(1.9, 4.6, e);
        target = {0, mix(0.3, 1.3, e), 0};
        pitch = mix(0.06, 0.14, e);
    } else if (s < 5.2) {   // turns brown, buds, camera rises
        double e = ease((s - 4.0) / 1.2);
        dist = mix(4.6, 4.2, e);
        target = mixv({0, 1.3, 0}, T.crown, e);
        pitch = mix(0.14, 0.3, e);
    } else if (s < 7.0) {   // up close under the branch tips
        double e = ease((s - 5.2) / 1.8);
        double y0 = 0.5 + 5.2 * 0.22;
        yaw = mix(y0, near_angle(y0, fm.yaw_h), e);
        target = mixv(T.crown, hp, e);
        dist = mix(4.2, 1.1, e);
        pitch = mix(0.3, -0.45, e);
    } else if (s < 9.3) {   // the flowers open in close-up
        double e = ease((s - 7.0) / 2.3);
        double yh = near_angle(0.5 + 5.2 * 0.22, fm.yaw_h);
        yaw = yh + 0.25 * e;
        target = hp;
        dist = mix(1.1, 0.42, e);
        pitch = mix(-0.45, -0.1, e);
    } else if (s < 10.6) {   // pull out: the whole tree in bloom, one flower glowing
        double e = eout((s - 9.3) / 1.3);
        double yh = near_angle(0.5 + 5.2 * 0.22, fm.yaw_h) + 0.25;
        yaw = mix(yh, near_angle(yh, fm.yaw_g) - 0.5, e);
        target = mixv(hp, T.crown, e);
        dist = mix(0.42, 4.6, e);
        pitch = mix(-0.1, 0.12, e);
        glo = {14, 52, 22};
        ghi = {50, 120, 46};
    } else if (s < 11.6) {   // push into the glowing flower, everything else fades
        double e = ein((s - 10.6) / 1.0);
        double yg = near_angle(0.5 + 5.2 * 0.22, fm.yaw_g);
        yaw = mix(yg - 0.5, yg, ease((s - 10.6) / 1.0));
        target = mixv(T.crown, gp, ease((s - 10.6) / 0.8));
        dist = mix(4.6, 0.12, e);
        pitch = mix(0.12, 0.05, e);
        lk.dim = 1 - span(s, 10.7, 11.3);
        glo = {14, 52, 22};
        ghi = {50, 120, 46};
    } else if (s < 17.5) {   // darkness, then one petal
        show_tree = false;
        show_petal = s > 11.9;
        double e = span(s, 11.9, 13.4);
        p_scale = s < 13.4 ? mix(0.04, 0.42, eout(e)) : mix(0.42, 1.0, ease((s - 13.4) / 1.4));
        p_spin = mix(1.0, -0.45, ease((s - 11.9) / 5.6));
        p_roll = mix(-0.45, 0.1, ease((s - 11.9) / 5.6));
        p_ox = s < 13.4 ? 0.18 : mix(0.18, 0.0, ease((s - 13.4) / 1.4));
        p_oy = s < 13.4 ? -0.05 : mix(-0.05, 0.0, ease((s - 13.4) / 1.4));
        p_bright = 1 + 1.4 * (1 - span(s, 11.9, 12.8));
    } else {   // pull back through the tree, petals falling, fade out
        double e = eout((s - 17.5) / 4.0);
        yaw = 1.0 + (s - 17.5) * 0.2;
        target = T.crown;
        dist = mix(1.0, 4.6, e);
        pitch = mix(0.02, 0.12, e);
        lk.growth = lk.thick = lk.wood = lk.bud = lk.bloom = 1;
        lk.glow = 1;
        lk.dim = mix(0.4, 1.0, span(s, 17.5, 18.8));
        glo = {14, 52, 22};
        ghi = {50, 120, 46};
        if (s < 18.6) {
            show_petal = true;
            double q = span(s, 17.5, 18.6);
            p_scale = mix(1.0, 0.08, eout(q));
            p_ox = mix(0.0, 0.62, q);
            p_oy = mix(0.0, 0.1, q);
            p_spin = -0.45;
            p_roll = 0.1;
            p_bright = 1 - 0.3 * q;
        }
        fade = 1 - span(s, 21.5, 22.5);
    }
    if (s >= 9.3 && s < 17.5) lk.growth = lk.thick = lk.wood = lk.bud = 1;

    // petals drift off the blossoms during the bloom and the final shot
    if ((s > 8.0 && s < 11.0) || s > 17.8) {
        int n = (int)(dt * (s > 17.8 ? 60 : 14) + urand(0, 1));
        for (int i = 0; i < n; i++) {
            auto& b = T.bl[(size_t)urand(0, T.bl.size() - 0.01)];
            fm.petals.push_back({b.p, {urand(0.0, 0.3), urand(-0.15, 0.1), urand(-0.2, 0.2)}, 0, urand(3, 5), urand(0, 6),
                                 mixc(b.col, {255, 230, 240}, urand(0, 0.4))});
        }
    }
    step_petals(fm.petals, dt);

    if (show_tree) {
        cv.camera(target, dist, yaw, pitch);
        FLOWER_SCALE = 1 + 1.4 * clamp01((dist - 0.8) / 3.0);
        double gamt = s < 2.6 ? span(s, 1.2, 1.7) : 1.0;
        ground(cv, s < 4.0 ? 2.3 : 1.7, gamt * (s < 11.6 ? lk.dim : 1.0), glo, ghi);
        draw_tree(cv, T, lk);
        if (s < 2.9) {   // the seed rides the tip of the sprout
            V3 tip{0, 0.02, 0};
            for (auto& b : T.br)
                if (b.depth == 0 && lk.growth > b.t0) tip = mixv(b.a, b.b, clamp01((lk.growth - b.t0) / (b.t1 - b.t0)));
            blob(cv, tip + V3{0, 0.07, 0}, 0.055 * (1 - span(s, 2.4, 2.9)), {130, 245, 110}, 0.7, {120, 255, 110});
        }
        for (auto& p : fm.petals) {
            double fd = std::min(1.0, std::min(p.age * 4, (p.life - p.age) * 1.5));
            cv.point(p.p, p.col * fd);
        }
    }
    if (show_petal) big_petal(cv, p_scale, p_spin, p_roll, p_bright, p_ox, p_oy);
    for (auto& d : fm.dust) {
        d.x += d.vx * dt;
        d.y += d.vy * dt;
        if (d.y >= H) { d.y = 0; d.x = urand(0, W); }
        if (d.x < 0) d.x += W;
        if (d.x >= W) d.x -= W;
        if (s > 1.2) cv.flat((int)d.x, (int)d.y, Col{170, 120, 150} * d.b, 1e27f);
    }
    cv.emit(f, ox, oy, fade);
}

// ── the code editor around it ────────────────────────────────────────────────
static const char* CODE = R"CODE(        // growth timeline
        double growth = s < 2 ? 0.22 * ease(s / 2) : 0.22 + 0.78 * ease((s - 2) / 3.4);
        double thick = ease(s / 5.5);
        double wood = span(s, 4.0, 5.2);
        double bud = span(s, 4.3, 5.2);
        double bloom = span(s, 5.4, 9.0);

        V3 target = mixv(tree.crown, hero.p, e);
        cv.camera(target, dist, yaw, pitch);
        ground(cv, 1.7, amt, lo, hi);

        for (auto& b : tree.branches) {
            if (growth <= b.t0) continue;
            double g = clamp01((growth - b.t0) / (b.t1 - b.t0));
            Col col = mixc(GREEN, BARK, clamp01(wood * 1.25 - b.depth * 0.08));
            cylinder(cv, b.a, mixv(b.a, b.b, g), b.r0 * tk, mix(b.r0, b.r1, g) * tk, col);
        }

        for (auto& f : tree.blooms) {
            double k = ease((bloom - f.st) / 0.45);
            for (auto& fl : f.flowers)
                flower(cv, f.p + fl.off * k, fl.n, fl.rot, fl.L * (0.4 + 0.6 * k), k, f.col);
            for (auto& bd : f.buds)
                blob(cv, f.p + bd.first, bd.second, BUD, 0, {}, norm(bd.first), 0.6);
        }

    static void flower(Canvas& cv, V3 c, V3 n, double rot, double L, double k, Col pink) {
        V3 u = norm(cross(n, ref)), w = cross(n, u);
        double tilt = mix(1.25, 0.12, k);
        for (int p = 0; p < 5; p++) {
            double a = rot + p * 2 * PI / 5;
            V3 dir = u * std::cos(a) + w * std::sin(a);
            V3 d2 = dir * std::cos(tilt) + n * std::sin(tilt);
            for (int i = 0; i < nr; i++) {
                double r = (i + 0.5) / nr;
                double half = 0.42 * std::pow(std::sin(PI * r), 0.6);
                for (int j = 0; j < ns; j++) {
                    double s = (j / (ns - 1.0)) * 2 - 1;
                    V3 pos = c + d2 * (r * L) + side * (s * half * L);
                    cv.splat(pos, n, petal_colour(r, pink));
                }
            }
        }
    }

    void emit(Frame& f, int ox, int oy, double fade = 1) const {
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                if (!on[y * W + x]) continue;
                char ch = PHRASE[(x + y * 5) % PHRASE.size()];
                f.put(ox + x, oy + y, ch, c[y * W + x] * fade);
            }
    }

    static void big_petal(Canvas& cv, double scale, double spin, double roll) {
        for (int y = 0; y < cv.H; y++)
            for (int x = 0; x < cv.W; x++) {
                double v = (py + 1) / 2;
                double hw = 0.82 * std::pow(std::sin(v * PI * 0.5), 1.25);
                if (std::fabs(px) > hw) continue;
                double vein = std::pow(std::fabs(std::cos(ang * 10.0)), 22);
                cv.flat(x, y, petal_colour(v) * (1 - vein * 0.55));
            }
    }

    void play() {
        Film film = make_film(ww, wh);
        while ((t = secs(start)) < END) {
            editor(frame, t);
            if (t > OPEN && t < CLOSE) film_frame(cv, film, t - OPEN, dt, frame, wx, wy);
            frame.render();
            tick(t0);
        }
    }
)CODE";

struct Tok { std::string s; RGB c; };

static std::vector<Tok> highlight(const std::string& line) {
    static const char* CTRL[] = {"for", "if", "else", "return", "while", "continue", "break"};
    static const char* TYPES[] = {"double", "int", "auto", "void", "bool", "const", "static", "char", "struct"};
    const RGB DEF{212, 212, 212}, KW{197, 134, 192}, TY{86, 156, 214}, FN{220, 220, 170}, CL{78, 201, 176}, ID{156, 220, 254},
        NUM{181, 206, 168}, STR{206, 145, 120}, COM{106, 153, 85};
    std::vector<Tok> out;
    size_t i = 0;
    while (i < line.size()) {
        char ch = line[i];
        if (ch == '/' && i + 1 < line.size() && line[i + 1] == '/') { out.push_back({line.substr(i), COM}); break; }
        if (ch == '"') {
            size_t j = line.find('"', i + 1);
            j = j == std::string::npos ? line.size() : j + 1;
            out.push_back({line.substr(i, j - i), STR});
            i = j;
        } else if (isdigit((unsigned char)ch)) {
            size_t j = i;
            while (j < line.size() && (isdigit((unsigned char)line[j]) || line[j] == '.')) j++;
            out.push_back({line.substr(i, j - i), NUM});
            i = j;
        } else if (isalpha((unsigned char)ch) || ch == '_') {
            size_t j = i;
            while (j < line.size() && (isalnum((unsigned char)line[j]) || line[j] == '_')) j++;
            std::string w = line.substr(i, j - i);
            RGB c = ID;
            for (auto k : CTRL) if (w == k) c = KW;
            for (auto k : TYPES) if (w == k) c = TY;
            if (c.r == ID.r && j < line.size() && line[j] == '(') c = FN;
            else if (c.r == ID.r && isupper((unsigned char)w[0])) c = CL;
            out.push_back({w, c});
            i = j;
        } else {
            out.push_back({std::string(1, ch), DEF});
            i++;
        }
    }
    return out;
}

struct Editor {
    std::vector<std::vector<Tok>> lines;
    std::vector<int> lens;
    std::string prompt;
    Editor() {
        std::string all = CODE, cur;
        for (char ch : all) {
            if (ch == '\n') { lines.push_back(highlight(cur)); lens.push_back((int)cur.size()); cur.clear(); }
            else cur += ch;
        }
        if (!cur.empty()) { lines.push_back(highlight(cur)); lens.push_back((int)cur.size()); }
        std::string dir = fsx::app_dir();
        if (dir.size() > 44) {
            size_t a = dir.find('\\'), b = dir.rfind('\\', dir.size() - 2);
            if (a != std::string::npos && b != std::string::npos && b > a) dir = dir.substr(0, a + 1) + "...\\" + dir.substr(b + 1);
        }
        prompt = "PS " + dir + "> ";
    }

    void draw(Frame& f, double t, int typed, bool entered) const {
        const RGB BAR{24, 24, 24}, ED{31, 31, 31}, TXT{204, 204, 204}, DIMT{140, 140, 140}, LN{110, 118, 129};
        int W = f.w, H = f.h;
        f.fill(0, 0, W, H, ED);
        // title bar
        f.fill(0, 0, W, 1, BAR);
        f.text(1, 0, "Terminal", TXT);
        f.text(11, 0, "Help", TXT);
        int sw = std::max(16, W * 32 / 100), sx = (W - sw) / 2;
        f.fill(sx, 0, sx + sw, 1, {49, 49, 49});
        f.text(sx + (sw - 9) / 2, 0, "omnisight", {170, 170, 170});
        f.text(W - 9, 0, "─", TXT);
        f.text(W - 6, 0, "□", TXT);
        f.text(W - 3, 0, "✕", TXT);
        // tab bar + breadcrumb
        f.fill(0, 1, W, 2, BAR);
        f.fill(0, 1, 16, 2, ED);
        f.text(1, 1, "C++", {86, 156, 214});
        f.text(5, 1, "anim.cpp", TXT);
        f.text(W - 4, 1, "▷", TXT);
        f.text(1, 2, "anim.cpp", DIMT);
        f.text(10, 2, "› ...", DIMT);
        // code
        int top = 3, bottom = H - 5;   // [top, bottom)
        int first = (int)(t * 1.15);
        int n = (int)lines.size();
        for (int r = top; r < bottom; r++) {
            int li = (first + r - top) % n;
            char num[12];
            snprintf(num, sizeof num, "%5d", 560 + first + r - top);
            f.text(0, r, num, LN);
            int x = 9;
            for (auto& tk : lines[li]) x = f.text(x, r, tk.s, tk.c);
            // minimap
            int mi = (first * 3 + (r - top) * 3) % n;
            int ml = std::min(6, lens[mi] / 12);
            for (int k = 0; k < ml; k++) f.text(W - 10 + k, r, "─", {96, 104, 112});
        }
        int sl = top + (int)((bottom - top - 4) * std::fmod(t / 40.0, 1.0));
        f.fill(W - 2, top, W - 1, bottom, {37, 37, 37});
        f.fill(W - 2, sl, W - 1, sl + 4, {74, 74, 74});
        // terminal panel
        f.fill(0, H - 5, W, H, BAR);
        int x = f.text(2, H - 5, "PROBLEMS", DIMT) + 3;
        x = f.text(x, H - 5, "OUTPUT", DIMT) + 3;
        x = f.text(x, H - 5, "DEBUG CONSOLE", DIMT) + 3;
        int tx = x;
        x = f.text(x, H - 5, "TERMINAL", {231, 231, 231}) + 3;
        f.text(x, H - 5, "PORTS", DIMT);
        for (int k = 0; k < 8; k++) f.text(tx + k, H - 4, "─", {200, 200, 200});
        const std::string cmd = ".\\omnisight.exe";
        int px = f.text(1, H - 3, prompt, TXT);
        px = f.text(px, H - 3, cmd.substr(0, std::min<size_t>(cmd.size(), typed)), TXT);
        bool blink = std::fmod(t, 1.0) < 0.55;
        if (!entered && blink)
            if (Cell* c = f.at(px, H - 3)) c->bg = {204, 204, 204};
        if (entered && blink)
            if (Cell* c = f.at(1, H - 2)) c->bg = {204, 204, 204};
    }
};

void play(const std::function<std::string()>& stats) {
    (void)stats;
    int W, H;
    ui::term_size(W, H);
    W = std::max(80, W);
    H = std::max(24, H - 1);
    {
        std::lock_guard<std::mutex> g(ui::OUT_MX);
        fputs(ui::CLEAR, stdout);
        fputs(ui::HIDE, stdout);
        fflush(stdout);
    }
    ui::flush_keys();
    ui::CANCEL = false;
    long frames = 0;
    double ran = 0;
    try {
        // the flower film, full screen; time-based, so it plays at the same speed at any frame rate
        Canvas cv(W, H);
        Film film = make_film(W, H);
        Frame prev(W, H);
        bool first = true;
        auto start = clk::now();
        const double SPEED = 1.5;   // the film plays at 1.5x: film time runs ahead of the clock
        double last = 0, t;
        while ((t = secs(start) * SPEED) < FILM_END) {
            auto t0 = clk::now();
            double dt = std::min(0.05 * SPEED, t - last);
            last = t;
            Frame f(W, H);
            film_frame(cv, film, t, dt, f, 0, 0);
            f.render_diff(first ? nullptr : &prev);   // only the cells that changed
            first = false;
            prev = std::move(f);
            frames++;
            ran = t;
            tick(t0, 120);
        }
    } catch (Skip&) {
    }
    if (const char* p = getenv("OMNISIGHT_FPS")) {   // optional measurement: OMNISIGHT_FPS=<file>
        if (FILE* fp = fopen(p, "w")) {
            double real = ran / 1.5;   // ran is film time
            fprintf(fp, "%ld frames in %.2fs = %.1f fps (%dx%d)\n", frames, real, real > 0 ? frames / real : 0.0, W, H);
            fclose(fp);
        }
    }
    ui::CANCEL = false;
    {
        std::lock_guard<std::mutex> g(ui::OUT_MX);
        fputs(ui::RESET, stdout);
        fputs(ui::CLEAR, stdout);
        fputs(ui::SHOW, stdout);
        fflush(stdout);
    }
    ui::flush_keys();
}

}  // namespace anim
