// ReconX — shared utilities implementation.
#include "common.hpp"

#include "platform.hpp"
#ifdef _WIN32
#include <bcrypt.h>
#include <conio.h>
#include <shellapi.h>
#else
#include <openssl/evp.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <poll.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <iostream>
#include <sstream>

namespace ui {

const RGB ACCENT{255, 121, 176};   // sakura pink (matches the intro)
const RGB WHITE{255, 242, 247};
const RGB TEXT{226, 212, 220};
const RGB DIM{150, 122, 138};
const RGB FAINT{86, 56, 72};
const RGB OK{140, 232, 110};    // leaf green
const RGB WARN{255, 210, 120};  // glow gold
const RGB BAD{255, 86, 110};
const RGB DEEP{70, 22, 46};

const char* RESET = "\x1b[0m";
const char* BOLD = "\x1b[1m";
const char* HIDE = "\x1b[?25l";
const char* SHOW = "\x1b[?25h";
const char* HOME = "\x1b[H";
const char* CLEAR = "\x1b[2J\x1b[3J\x1b[H";

std::atomic<bool> QUIET{false};
std::mutex OUT_MX;
std::function<void(const std::string&)> SINK;
std::function<void(const std::string&)> STATUS;
std::function<std::string(const std::string&)> ASKER;

// Hand printed text to the desktop app, one line at a time, without colour codes and without
// the half-block picture rows (the app shows the real photograph itself).
static void to_sink(const std::string& s) {
    if (!SINK) return;
    for (const std::string& ln : str::split(strip_ansi(s), '\n')) {
        if (ln.find("\x1bP") != std::string::npos || ln.find("\xe2\x96\x80") != std::string::npos ||   // sixel, upper half block
            ln.find("\xe2\x96\x84") != std::string::npos)                                              // lower half block
            continue;
        std::string t;
        for (char ch : ln)
            if ((unsigned char)ch >= 0x20 || ch == '\t') t += ch;
        // terminal boxes (╭─ title ─╮ │ … │ ╰──╯) mean nothing in a window: keep only their text
        size_t first = t.find_first_not_of(' ');
        auto boxch = [&](size_t i) {   // U+2500–U+257F: E2 94 80 … E2 95 BF
            return i + 2 < t.size() && (unsigned char)t[i] == 0xE2 && ((unsigned char)t[i + 1] == 0x94 || (unsigned char)t[i + 1] == 0x95);
        };
        if (first != std::string::npos && boxch(first)) {
            std::string k;
            for (size_t i = 0; i < t.size();) {
                if (boxch(i)) {
                    i += 3;
                    continue;
                }
                k += t[i++];
            }
            t = str::trim(k);
            if (t.empty()) continue;
        }
        SINK(t);
    }
}

std::string fg(RGB c) {
    char b[32];
    snprintf(b, sizeof b, "\x1b[38;2;%d;%d;%dm", c.r, c.g, c.b);
    return b;
}
std::string c(const std::string& text, RGB col, bool bold) {
    return (bold ? std::string(BOLD) : std::string()) + fg(col) + text + RESET;
}
std::string acc(const std::string& t, bool bold) { return c(t, ACCENT, bold); }
std::string wht(const std::string& t, bool bold) { return c(t, WHITE, bold); }
std::string dim(const std::string& t) { return c(t, DIM); }
std::string faint(const std::string& t) { return c(t, FAINT); }
RGB lerp(RGB a, RGB b, double t) {
    t = std::max(0.0, std::min(1.0, t));
    return {int(a.r + (b.r - a.r) * t), int(a.g + (b.g - a.g) * t), int(a.b + (b.b - a.b) * t)};
}

std::vector<std::string> cps(const std::string& s) {
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        unsigned char ch = s[i];
        size_t n = ch < 0x80 ? 1 : (ch >> 5) == 6 ? 2 : (ch >> 4) == 14 ? 3 : (ch >> 3) == 30 ? 4 : 1;
        if (i + n > s.size()) n = 1;
        out.push_back(s.substr(i, n));
        i += n;
    }
    return out;
}

static unsigned decode_cp(const std::string& g) {
    unsigned char c0 = g[0];
    if (g.size() == 1) return c0;
    if (g.size() == 2) return ((c0 & 0x1F) << 6) | (g[1] & 0x3F);
    if (g.size() == 3) return ((c0 & 0x0F) << 12) | ((g[1] & 0x3F) << 6) | (g[2] & 0x3F);
    return ((c0 & 0x07) << 18) | ((g[1] & 0x3F) << 12) | ((g[2] & 0x3F) << 6) | (g[3] & 0x3F);
}

static int cp_width(unsigned cp) {
    if (cp == 0) return 0;
    if ((cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x200B && cp <= 0x200F) || cp == 0xFE0F || cp == 0x20E3) return 0;
    if ((cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF) || (cp >= 0xAC00 && cp <= 0xD7A3) ||
        (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFE30 && cp <= 0xFE4F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
        (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x1F300 && cp <= 0x1F64F) || (cp >= 0x1F900 && cp <= 0x1F9FF) ||
        (cp >= 0x20000 && cp <= 0x3FFFD))
        return 2;
    return 1;
}

std::string strip_ansi(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\x1b' && i + 1 < s.size() && s[i + 1] == ']') {   // OSC … BEL or ESC \\ (hyperlinks, titles)
            size_t j = i + 2;
            while (j < s.size() && s[j] != '\x07' && !(s[j] == '\x1b' && j + 1 < s.size() && s[j + 1] == '\\')) j++;
            i = j < s.size() && s[j] == '\x1b' ? j + 1 : j;
            continue;
        }
        if (s[i] == '\x1b' && i + 1 < s.size() && s[i + 1] == '[') {
            size_t j = i + 2;
            while (j < s.size() && !((s[j] >= 'A' && s[j] <= 'Z') || (s[j] >= 'a' && s[j] <= 'z'))) j++;
            i = j;
            continue;
        }
        o += s[i];
    }
    return o;
}

size_t vlen(const std::string& s) {
    size_t w = 0;
    for (auto& g : cps(strip_ansi(s))) w += cp_width(decode_cp(g));
    return w;
}

std::string pad(const std::string& s, size_t w) {
    size_t v = vlen(s);
    return v >= w ? s : s + std::string(w - v, ' ');
}

std::string trunc(const std::string& s, size_t w) {
    if (vlen(s) <= w) return s;
    std::string o;
    size_t cur = 0;
    for (auto& g : cps(s)) {
        int cw = cp_width(decode_cp(g));
        if (cur + cw > (w ? w - 1 : 0)) break;
        o += g;
        cur += cw;
    }
    return w ? o + "…" : o;
}

std::string ltrunc(const std::string& s, size_t w) {
    if (vlen(s) <= w) return s;
    auto v = cps(s);
    std::string o;
    size_t cur = 0;
    for (size_t i = v.size(); i-- > 0;) {
        int cw = cp_width(decode_cp(v[i]));
        if (cur + cw > w - 1) break;
        o = v[i] + o;
        cur += cw;
    }
    return "…" + o;
}

// Truncate a coloured string to w visible columns, keeping escape codes.
static std::string ansi_trunc(const std::string& s, size_t w) {
    if (vlen(s) <= w) return s;
    std::string o;
    size_t cur = 0;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '\x1b' && i + 1 < s.size() && s[i + 1] == '[') {
            size_t j = i + 2;
            while (j < s.size() && !((s[j] >= 'A' && s[j] <= 'Z') || (s[j] >= 'a' && s[j] <= 'z'))) j++;
            o += s.substr(i, j - i + 1);
            i = j + 1;
            continue;
        }
        unsigned char ch = s[i];
        size_t n = ch < 0x80 ? 1 : (ch >> 5) == 6 ? 2 : (ch >> 4) == 14 ? 3 : (ch >> 3) == 30 ? 4 : 1;
        std::string g = s.substr(i, n);
        int cw = cp_width(decode_cp(g));
        if (cur + cw > w - 1) break;
        o += g;
        cur += cw;
        i += n;
    }
    return o + "…" + RESET;
}

std::string gradient(const std::string& text, RGB a, RGB b, bool bold) {
    auto v = cps(text);
    std::string o;
    double n = std::max<double>(1, v.size() - 1);
    for (size_t i = 0; i < v.size(); i++) o += (bold ? std::string(BOLD) : "") + fg(lerp(a, b, i / n)) + v[i];
    return o + RESET;
}

#ifdef _WIN32
static BOOL WINAPI ctrl_handler(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT) {
        CANCEL = true;
        return TRUE;
    }
    return FALSE;
}
std::atomic<bool> CANCEL{false};

static bool g_console_in = false;

void enable_vt() {
    SetConsoleOutputCP(65001);
    SetConsoleCP(65001);
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (GetConsoleMode(h, &mode)) SetConsoleMode(h, mode | 0x0004 /*VT*/ | 0x0001);
    HANDLE hi = GetStdHandle(STD_INPUT_HANDLE);
    g_console_in = GetConsoleMode(hi, &mode) != 0;
    SetConsoleTitleW(L"ReconX  ·  OSINT console");
    SetConsoleCtrlHandler(ctrl_handler, TRUE);
    static char buf[1 << 16];
    setvbuf(stdout, buf, _IOFBF, sizeof buf);
}

#else
std::atomic<bool> CANCEL{false};

static bool g_console_in = false;

static void on_sigint(int) { CANCEL = true; }

void enable_vt() {
    plat::term_init();
    g_console_in = plat::stdin_is_tty();
    struct sigaction sa{};
    sa.sa_handler = on_sigint;   // no SA_RESTART: Ctrl+C ends a line being typed, as on Windows
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, nullptr);
    if (plat::stdout_is_tty()) fputs("\x1b]0;ReconX  \xc2\xb7  OSINT console\x07", stdout);
    static char buf[1 << 16];
    setvbuf(stdout, buf, _IOFBF, sizeof buf);
}

#endif

bool console_input() { return g_console_in; }
std::function<bool(const std::vector<std::string>&)> OPEN_CONSOLE;
bool in_app() { return (bool)ASKER && !g_console_in && !QUIET; }

// ── what the terminal can draw ───────────────────────────────────────────────
// A terminal that understands sixel answers a primary-device-attributes request with
// attribute 4 in the list, e.g. ESC [ ? 62 ; 4 ; 6 c. Windows Terminal 1.22+, mintty,
// WezTerm, foot and xterm -ti vt340 all do; the old conhost does not, so it gets blocks.
static bool probe_sixel() {
    if (const char* e = getenv("OMNISIGHT_SIXEL")) return *e && *e != '0';
    if (!g_console_in) return false;
    HANDLE hi = GetStdHandle(STD_INPUT_HANDLE);
    DWORD old = 0;
    if (!GetConsoleMode(hi, &old)) return false;
    SetConsoleMode(hi, (old & ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT)) | 0x0200 /*VT input*/);
    FlushConsoleInputBuffer(hi);
    fputs("\x1b[c", stdout);
    fflush(stdout);
    std::string reply;
    ULONGLONG t0 = GetTickCount64();
    while (GetTickCount64() - t0 < 400 && reply.find('c') == std::string::npos) {
        if (WaitForSingleObject(hi, 60) != WAIT_OBJECT_0) continue;
        INPUT_RECORD rec[64];
        DWORD got = 0;
        if (!ReadConsoleInputA(hi, rec, 64, &got)) break;
        for (DWORD i = 0; i < got; i++)
            if (rec[i].EventType == KEY_EVENT && rec[i].Event.KeyEvent.bKeyDown && rec[i].Event.KeyEvent.uChar.AsciiChar)
                reply += rec[i].Event.KeyEvent.uChar.AsciiChar;
    }
    SetConsoleMode(hi, old);
    FlushConsoleInputBuffer(hi);
    size_t q = reply.find('?');
    if (q == std::string::npos) return false;
    for (const std::string& part : str::split(reply.substr(q + 1), ';'))
        if (str::trim(part) == "4") return true;
    return false;
}

const Gfx& gfx() {
    static Gfx g = [] {
        Gfx v;
#ifdef _WIN32
        CONSOLE_FONT_INFOEX f{};
        f.cbSize = sizeof f;
        if (GetCurrentConsoleFontEx(GetStdHandle(STD_OUTPUT_HANDLE), FALSE, &f) && f.dwFontSize.X > 0 && f.dwFontSize.Y > 0) {
            v.cw = std::max<int>(4, std::min<int>(24, f.dwFontSize.X));
            v.ch = std::max<int>(8, std::min<int>(48, f.dwFontSize.Y));
        }
#else
        winsize ws{};   // most terminals fill in the window's pixel size too
        if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col && ws.ws_row && ws.ws_xpixel && ws.ws_ypixel) {
            v.cw = std::max<int>(4, std::min<int>(24, ws.ws_xpixel / ws.ws_col));
            v.ch = std::max<int>(8, std::min<int>(48, ws.ws_ypixel / ws.ws_row));
        }
#endif
        if (const char* e = getenv("OMNISIGHT_CELL")) {   // "8x16" to override, if a terminal lies
            int a = 0, b = 0;
            if (sscanf(e, "%dx%d", &a, &b) == 2 && a > 3 && b > 7) {
                v.cw = a;
                v.ch = b;
            }
        }
        v.sixel = probe_sixel();
        return v;
    }();
    return g;
}

void term_size(int& cols, int& rows) {
#ifdef _WIN32
    CONSOLE_SCREEN_BUFFER_INFO i;
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &i)) {
        cols = i.srWindow.Right - i.srWindow.Left + 1;
        rows = i.srWindow.Bottom - i.srWindow.Top + 1;
    } else {
#else
    winsize ws{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
        cols = ws.ws_col;
        rows = ws.ws_row;
    } else if (const char* c = getenv("COLUMNS")) {
        cols = std::max(40, atoi(c));
        const char* l = getenv("LINES");
        rows = l ? std::max(10, atoi(l)) : 34;
    } else {
#endif
        cols = 120;
        rows = 34;
    }
}

int width() {
    int c, r;
    term_size(c, r);
    return std::max(78, std::min(c - 2, 120));
}

std::vector<std::string> box(const std::vector<std::string>& lines, int w, const std::string& title, RGB color,
                             RGB title_color) {
    std::vector<std::string> out;
    int inner = w - 2;
    std::string top;
    if (!title.empty()) {
        std::string t = " " + trunc(title, inner - 6) + " ";
        top = "╭─" + c(t, title_color, true) + fg(color);
        int rest = inner - 1 - (int)vlen(t);
        for (int i = 0; i < rest; i++) top += "─";
        top += "╮";
    } else {
        top = "╭";
        for (int i = 0; i < inner; i++) top += "─";
        top += "╮";
    }
    out.push_back(" " + fg(color) + top + RESET);
    for (auto& ln : lines) {
        std::string body = ansi_trunc(" " + ln, inner - 1);
        out.push_back(" " + fg(color) + "│" + RESET + pad(body, inner) + fg(color) + "│" + RESET);
    }
    std::string bot = "╰";
    for (int i = 0; i < inner; i++) bot += "─";
    out.push_back(" " + fg(color) + bot + "╯" + RESET);
    return out;
}

std::string rule(int w, const std::string& label) {
    std::string line;
    int n = label.empty() ? w : std::max(0, w - (int)vlen(label) - 1);
    for (int i = 0; i < n; i++) line += "─";
    if (label.empty()) return " " + faint(line);
    return " " + acc(label, true) + " " + faint(line);
}

void clear() {
    if (SINK) return;
    std::lock_guard<std::mutex> g(OUT_MX);
    fputs(CLEAR, stdout);
    fflush(stdout);
}

void out(const std::string& s) {
    if (SINK) return to_sink(s);
    std::lock_guard<std::mutex> g(OUT_MX);
    fputs(s.c_str(), stdout);
    fputc('\n', stdout);
    fflush(stdout);
}

void outl(const std::vector<std::string>& lines) {
    if (SINK) {
        for (auto& l : lines) to_sink(l);
        return;
    }
    std::lock_guard<std::mutex> g(OUT_MX);
    for (auto& l : lines) {
        fputs(l.c_str(), stdout);
        fputc('\n', stdout);
    }
    fflush(stdout);
}

#ifdef _WIN32
static std::string w2u(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
#else
static void put_cp(std::string& o, unsigned cp);
static std::string w2u(const std::wstring& w) {   // wchar_t is a whole code point here
    std::string s;
    for (wchar_t c : w) put_cp(s, (unsigned)c);
    return s;
}
static std::wstring u2w_ui(const std::string& s) {
    std::wstring w;
    for (const std::string& g : cps(s)) w += (wchar_t)decode_cp(g);
    return w;
}
static void put_cp(std::string& o, unsigned cp) {
    if (cp < 0x80) o += (char)cp;
    else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
    else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
}
#endif

static bool g_eof = false;
bool input_eof() { return g_eof; }

std::string read_line() {
    fflush(stdout);
#ifndef _WIN32
    if (g_console_in) {   // a line from the terminal's own line editor (cooked mode)
        HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
        DWORD mode = 0;
        GetConsoleMode(h, &mode);
        SetConsoleMode(h, ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT);
        std::string line;
        bool ok = true;
        for (;;) {
            char ch;
            ssize_t n = ::read(STDIN_FILENO, &ch, 1);
            if (n == 1) {
                if (ch == '\n') break;
                line += ch;
                continue;
            }
            if (n < 0 && errno == EINTR && !CANCEL) continue;
            ok = false;   // Ctrl+C or Ctrl+D: an empty answer, as ReadConsole gives on Windows
            if (n == 0 && line.empty()) g_eof = true;
            break;
        }
        if (mode != (ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT)) SetConsoleMode(h, mode);
        if (!ok) {
            CANCEL = false;
            fputc('\n', stdout);
            return "";
        }
        while (!line.empty() && line.back() == '\r') line.pop_back();
        return line;
    }
#else
    if (g_console_in) {
        HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
        std::wstring acc;
        wchar_t buf[512];
        for (;;) {
            DWORD got = 0;
            if (!ReadConsoleW(h, buf, 511, &got, nullptr) || got == 0) {
                CANCEL = false;
                return "";
            }
            acc.append(buf, got);
            if (!acc.empty() && acc.back() == L'\n') break;
        }
        while (!acc.empty() && (acc.back() == L'\n' || acc.back() == L'\r')) acc.pop_back();
        return w2u(acc);
    }
#endif
    std::string s;
    if (!std::getline(std::cin, s)) {
        g_eof = true;
        return "";
    }
    if (!s.empty() && s.back() == '\r') s.pop_back();
    if (s.size() >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB) s = s.substr(3);
    return s;
}

std::string ask(const std::string& prompt, bool allow_q) {
    if (ASKER) {
        std::string v = str::trim(ASKER(str::trim(strip_ansi(prompt))));
        if (allow_q && (v == "q" || v == "Q")) throw Back{};
        return v;
    }
    {
        std::lock_guard<std::mutex> g(OUT_MX);
        std::string p = std::string(SHOW) + "  " + acc("›", true) + " " + prompt + " " + fg(WHITE);
        fputs(p.c_str(), stdout);
        fflush(stdout);
    }
    if (g_eof) throw Back{};
    std::string v = str::trim(read_line());
    {
        std::lock_guard<std::mutex> g(OUT_MX);
        fputs(RESET, stdout);
        if (!g_console_in) fputc('\n', stdout);
        fflush(stdout);
    }
    if (g_eof && v.empty()) throw Back{};
    if (allow_q && (v == "q" || v == "Q")) throw Back{};
    return v;
}

void pause(const std::string& msg) { ask(dim(msg)); }

std::string href(const std::string& url, const std::string& text) {
    if (url.empty() || url.find_first_of("\x1b\x07\r\n") != std::string::npos) return text;
    return "\x1b]8;;" + url + "\x1b\\" + text + "\x1b]8;;\x1b\\";
}

#ifndef _WIN32
static std::wstring clipboard_text() { return u2w_ui(plat::clipboard_get()); }
#else
static std::wstring clipboard_text() {
    std::wstring w;
    if (!OpenClipboard(nullptr)) return w;
    if (HANDLE d = GetClipboardData(CF_UNICODETEXT)) {
        if (const wchar_t* p = (const wchar_t*)GlobalLock(d)) {
            w = p;
            GlobalUnlock(d);
        }
    }
    CloseClipboard();
    return w;
}
#endif

// Reads a hidden line key by key: a dot per character, so a paste visibly lands. Ctrl+V,
// Shift+Insert and right-click paste from the clipboard themselves, because a view that has
// captured the mouse (or a console without QuickEdit) never delivers right-click pastes.
// Enter accepts; Esc or Ctrl+C gives "".
std::string read_secret() {
    fflush(stdout);
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    DWORD old = 0;
    bool got = GetConsoleMode(h, &old);
    if (!got) return str::trim(read_line());
    SetConsoleMode(h, ENABLE_EXTENDED_FLAGS | ENABLE_MOUSE_INPUT | ENABLE_WINDOW_INPUT);
    std::wstring w;
    fputs("\x1b" "7\x1b[?25h", stdout);   // remember where the dots start
    auto show = [&] {
        std::string m(std::min<size_t>(w.size(), 40) * 3, 0);
        for (size_t i = 0; i < std::min<size_t>(w.size(), 40); ++i) memcpy(&m[i * 3], "\xe2\x80\xa2", 3);
        if (!w.empty()) m += "  " + dim(std::to_string(w.size()) + " characters");
        fputs(("\x1b" "8\x1b[K" + m + fg(WHITE)).c_str(), stdout);
        fflush(stdout);
    };
    auto paste = [&] {
        for (wchar_t c : clipboard_text())
            if (c >= 32) w += c;   // drop the line break a copied token often carries
        show();
    };
    bool ok = false;
    for (;;) {
        INPUT_RECORD r;
        DWORD n = 0;
        if (!ReadConsoleInputW(h, &r, 1, &n) || !n) break;
        if (r.EventType == MOUSE_EVENT) {
            if (r.Event.MouseEvent.dwEventFlags == 0 && (r.Event.MouseEvent.dwButtonState & RIGHTMOST_BUTTON_PRESSED)) paste();
            continue;
        }
        if (r.EventType != KEY_EVENT || !r.Event.KeyEvent.bKeyDown) continue;
        const KEY_EVENT_RECORD& k = r.Event.KeyEvent;
        bool ctrl = k.dwControlKeyState & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED);
        bool shift = k.dwControlKeyState & SHIFT_PRESSED;
        wchar_t c = k.uChar.UnicodeChar;
        if (k.wVirtualKeyCode == VK_RETURN || c == L'\r' || c == L'\n') { ok = true; break; }
        if (k.wVirtualKeyCode == VK_ESCAPE || c == 3) break;
        if ((ctrl && k.wVirtualKeyCode == 'V') || c == 0x16 || (shift && k.wVirtualKeyCode == VK_INSERT)) { paste(); continue; }
        if (k.wVirtualKeyCode == VK_BACK || c == 8) {
            if (!w.empty()) w.pop_back();
            show();
            continue;
        }
        if (ctrl && k.wVirtualKeyCode == 'U') { w.clear(); show(); continue; }
        if (c >= 32) {
            for (WORD i = 0; i < std::max<WORD>(k.wRepeatCount, 1); ++i) w += c;
            show();
        }
    }
    SetConsoleMode(h, old);
    fputs(RESET, stdout);
    fflush(stdout);
    return ok ? str::trim(w2u(w)) : "";
}

std::string ask_secret(const std::string& prompt) {
    if (ASKER || !g_console_in) return ask(prompt, false);
    {
        std::lock_guard<std::mutex> g(OUT_MX);
        std::string p = std::string(SHOW) + "  " + acc("›", true) + " " + prompt + " " + fg(WHITE);
        fputs(p.c_str(), stdout);
        fflush(stdout);
    }
    std::string v = read_secret();
    fputs("\n", stdout);
    return v;
}

bool confirm(const std::string& question) {
    std::string v = str::lower(ask(question + dim(" [y/N]")));
    return v == "y" || v == "yes";
}

#ifndef _WIN32
bool key_pressed() {
    if (!g_console_in) return false;
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    GetConsoleMode(h, &mode);
    if (mode & ENABLE_LINE_INPUT) SetConsoleMode(h, ENABLE_PROCESSED_INPUT | ENABLE_EXTENDED_FLAGS);   // keys arrive one by one
    bool hit = !plat::read_raw(0).empty();
    if (hit) while (!plat::read_raw(0).empty()) {
        }
    if (mode & ENABLE_LINE_INPUT) SetConsoleMode(h, mode);
    return hit;
}

void flush_keys() {
    if (!g_console_in) return;
    FlushConsoleInputBuffer(GetStdHandle(STD_INPUT_HANDLE));
}
#else
bool key_pressed() {
    if (!g_console_in) return false;
    if (_kbhit()) {
        while (_kbhit()) _getwch();
        return true;
    }
    return false;
}

void flush_keys() {
    if (!g_console_in) return;
    while (_kbhit()) _getwch();
    FlushConsoleInputBuffer(GetStdHandle(STD_INPUT_HANDLE));
}
#endif


Spinner::Spinner(const std::string& label) : label_(label) {
    if (STATUS) {
        STATUS(strip_ansi(label));
        silent_ = true;
        return;
    }
    silent_ = QUIET.load();
    if (silent_) return;
    {
        std::lock_guard<std::mutex> g(OUT_MX);
        fputs(HIDE, stdout);
    }
    t_ = std::thread([this] {
        int i = 0;
        auto t0 = std::chrono::steady_clock::now();
        while (!stop_) {
            std::string l;
            {
                std::lock_guard<std::mutex> g(mx_);
                l = label_;
            }
            {
                std::lock_guard<std::mutex> g(OUT_MX);
                // a radar sweep: a bright beam bouncing across a 14-cell scope, with a fading trail,
                // and the odd blip lighting up where it has passed
                const int N = 14;
                double ph = std::fmod(i * 0.09, 2.0);
                double beam = (ph < 1 ? ph : 2 - ph) * (N - 1);
                int dir = ph < 1 ? 1 : -1;
                std::string scope = c("\xe2\x96\x95", FAINT);
                for (int k = 0; k < N; k++) {
                    double behind = (beam - k) * dir;   // how far the beam has gone past this cell
                    const char* g = "\xc2\xb7";
                    RGB col = RGB{60, 38, 52};
                    if (std::fabs(beam - k) < 0.5) { g = "\xe2\x96\x88"; col = WHITE; }
                    else if (behind > 0 && behind < 5) {
                        static const char* TR[4] = {"\xe2\x96\x93", "\xe2\x96\x92", "\xe2\x96\x91", "\xe2\x96\x91"};
                        g = TR[std::min(3, (int)behind)];
                        col = lerp(ACCENT, RGB{60, 38, 52}, behind / 5.0);
                    } else if ((k * 7 + i / 25) % 11 == 0) { g = "\xe2\x80\xa2"; col = OK; }
                    scope += c(g, col);
                }
                scope += c("\xe2\x96\x8f", FAINT);
                double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                char el[16];
                snprintf(el, sizeof el, " %4.1fs ", secs);
                std::string s = "\r  " + scope + faint(el) + dim(trunc(l, std::max(10, width() - 32))) + "\x1b[K";
                fputs(s.c_str(), stdout);
                fflush(stdout);
            }
            i++;
            std::this_thread::sleep_for(std::chrono::milliseconds(45));
        }
    });
}

Spinner::~Spinner() {
    if (silent_) return;
    stop_ = true;
    if (t_.joinable()) t_.join();
    std::lock_guard<std::mutex> g(OUT_MX);
    fputs("\r\x1b[K", stdout);
    fputs(SHOW, stdout);
    fflush(stdout);
}

void Spinner::update(const std::string& label) {
    if (STATUS) STATUS(strip_ansi(label));
    std::lock_guard<std::mutex> g(mx_);
    label_ = label;
}

}  // namespace ui

// ─────────────────────────────────────────────────────────────────────────────
namespace str {
std::string lower(std::string s) {
    for (auto& ch : s)
        if (ch >= 'A' && ch <= 'Z') ch = ch - 'A' + 'a';
    return s;
}
std::string upper(std::string s) {
    for (auto& ch : s)
        if (ch >= 'a' && ch <= 'z') ch = ch - 'a' + 'A';
    return s;
}
std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') a++;
    while (b > a && (unsigned char)s[b - 1] <= ' ') b--;
    return s.substr(a, b - a);
}
std::vector<std::string> split(const std::string& s, char d) {
    std::vector<std::string> out;
    std::string cur;
    for (char ch : s) {
        if (ch == d) {
            out.push_back(cur);
            cur.clear();
        } else
            cur += ch;
    }
    out.push_back(cur);
    return out;
}
bool starts(const std::string& s, const std::string& p) { return s.compare(0, p.size(), p) == 0; }
bool ends(const std::string& s, const std::string& p) {
    return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0;
}
bool contains(const std::string& s, const std::string& p) { return !p.empty() && s.find(p) != std::string::npos; }
bool icontains(const std::string& s, const std::string& p) { return contains(lower(s), lower(p)); }
std::string replace_all(std::string s, const std::string& from, const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}
std::string urlenc(const std::string& s, const std::string& safe) {
    static const char* hex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char ch : s) {
        if (isalnum(ch) || safe.find(ch) != std::string::npos)
            o += ch;
        else {
            o += '%';
            o += hex[ch >> 4];
            o += hex[ch & 15];
        }
    }
    return o;
}
std::string urldec(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) {
            o += (char)std::stoi(s.substr(i + 1, 2), nullptr, 16);
            i += 2;
        } else if (s[i] == '+')
            o += ' ';
        else
            o += s[i];
    }
    return o;
}
std::string html_esc(const std::string& s) {
    std::string o;
    for (char ch : s) {
        switch (ch) {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            case '\'': o += "&#39;"; break;
            default: o += ch;
        }
    }
    return o;
}
static void put_utf8(std::string& o, unsigned cp) {
    if (cp < 0x80) o += (char)cp;
    else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
    else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
}
std::string html_unesc(std::string s) {
    if (s.find('&') == std::string::npos) return s;
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != '&') { o += s[i]; continue; }
        size_t semi = s.find(';', i);
        if (semi == std::string::npos || semi - i > 10) { o += s[i]; continue; }
        std::string ent = s.substr(i + 1, semi - i - 1);
        if (ent == "amp") o += '&';
        else if (ent == "lt") o += '<';
        else if (ent == "gt") o += '>';
        else if (ent == "quot") o += '"';
        else if (ent == "apos" || ent == "#39") o += '\'';
        else if (ent == "nbsp") o += ' ';
        else if (!ent.empty() && ent[0] == '#') {
            unsigned cp = 0;
            try { cp = (ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X')) ? std::stoul(ent.substr(2), nullptr, 16) : std::stoul(ent.substr(1)); } catch (...) { cp = '?'; }
            put_utf8(o, cp);
        } else { o += s.substr(i, semi - i + 1); }
        i = semi;
    }
    return o;
}
std::string strip_tags(const std::string& s) {
    std::string o;
    bool in = false;
    for (char ch : s) {
        if (ch == '<') in = true;
        else if (ch == '>') in = false;
        else if (!in) o += ch;
    }
    return o;
}
std::string squash(const std::string& s) {
    std::string o;
    bool sp = false;
    for (char ch : s) {
        if ((unsigned char)ch <= ' ') { sp = true; continue; }
        if (sp && !o.empty()) o += ' ';
        sp = false;
        o += ch;
    }
    return o;
}
std::string fmt_int(long long n) {
    std::string s = std::to_string(n < 0 ? -n : n), o;
    int k = 0;
    for (size_t i = s.size(); i-- > 0;) {
        o = s[i] + o;
        if (++k % 3 == 0 && i) o = "," + o;
    }
    return n < 0 ? "-" + o : o;
}
static std::tm local_now() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &t);
    return tm;
}
std::string now_iso() {
    auto tm = local_now();
    char b[32];
    strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%S", &tm);
    return b;
}
std::string now_stamp() {
    auto tm = local_now();
    char b[32];
    strftime(b, sizeof b, "%Y%m%d-%H%M%S", &tm);
    return b;
}
std::string today() {
    auto tm = local_now();
    char b[16];
    strftime(b, sizeof b, "%Y-%m-%d", &tm);
    return b;
}
std::string human_date(const std::string& iso) {
    static const char* M[] = {"January", "February", "March", "April", "May", "June", "July",
                              "August", "September", "October", "November", "December"};
    if (iso.size() < 10) return iso;
    try {
        int y = std::stoi(iso.substr(0, 4)), m = std::stoi(iso.substr(5, 2)), d = std::stoi(iso.substr(8, 2));
        if (m < 1 || m > 12) return iso;
        return std::to_string(d) + " " + M[m - 1] + " " + std::to_string(y);
    } catch (...) {
        return iso;
    }
}
std::string host_of(const std::string& url) {
    size_t p = url.find("://");
    std::string h = p == std::string::npos ? url : url.substr(p + 3);
    size_t e = h.find_first_of("/?#");
    if (e != std::string::npos) h = h.substr(0, e);
    size_t at = h.rfind('@');
    if (at != std::string::npos) h = h.substr(at + 1);
    if (!h.empty() && h[0] != '[') {
        size_t c = h.find(':');
        if (c != std::string::npos) h = h.substr(0, c);
    }
    return lower(h);
}
std::string join(const std::vector<std::string>& v, const std::string& sep) {
    std::string o;
    for (size_t i = 0; i < v.size(); i++) {
        if (i) o += sep;
        o += v[i];
    }
    return o;
}
bool is_digits(const std::string& s) {
    if (s.empty()) return false;
    for (char ch : s)
        if (ch < '0' || ch > '9') return false;
    return true;
}
}  // namespace str

// ─────────────────────────────────────────────────────────────────────────────
namespace hashing {
#ifndef _WIN32
static std::string ohash(const EVP_MD* md, const std::string& data) {
    unsigned char dig[EVP_MAX_MD_SIZE];
    unsigned len = 0;
    std::string out;
    if (!md || !EVP_Digest(data.data(), data.size(), dig, &len, md, nullptr)) return out;
    static const char* hex = "0123456789abcdef";
    for (unsigned i = 0; i < len; i++) {
        out += hex[dig[i] >> 4];
        out += hex[dig[i] & 15];
    }
    return out;
}
std::string md5(const std::string& d) { return ohash(EVP_md5(), d); }
std::string sha1(const std::string& d) { return ohash(EVP_sha1(), d); }
std::string sha256(const std::string& d) { return ohash(EVP_sha256(), d); }
#else
static std::string bhash(LPCWSTR alg, const std::string& data) {
    BCRYPT_ALG_HANDLE h = nullptr;
    BCRYPT_HASH_HANDLE hh = nullptr;
    std::string out;
    if (BCryptOpenAlgorithmProvider(&h, alg, nullptr, 0) != 0) return out;
    DWORD len = 0, got = 0;
    BCryptGetProperty(h, BCRYPT_HASH_LENGTH, (PUCHAR)&len, sizeof len, &got, 0);
    std::vector<unsigned char> dig(len);
    if (BCryptCreateHash(h, &hh, nullptr, 0, nullptr, 0, 0) == 0) {
        BCryptHashData(hh, (PUCHAR)data.data(), (ULONG)data.size(), 0);
        BCryptFinishHash(hh, dig.data(), len, 0);
        BCryptDestroyHash(hh);
        static const char* hex = "0123456789abcdef";
        for (auto b : dig) {
            out += hex[b >> 4];
            out += hex[b & 15];
        }
    }
    BCryptCloseAlgorithmProvider(h, 0);
    return out;
}
std::string md5(const std::string& d) { return bhash(BCRYPT_MD5_ALGORITHM, d); }
std::string sha1(const std::string& d) { return bhash(BCRYPT_SHA1_ALGORITHM, d); }
std::string sha256(const std::string& d) { return bhash(BCRYPT_SHA256_ALGORITHM, d); }
#endif
std::string b64_encode(const std::string& d) {
    static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((d.size() + 2) / 3 * 4);
    for (size_t i = 0; i < d.size(); i += 3) {
        unsigned v = (unsigned char)d[i] << 16;
        if (i + 1 < d.size()) v |= (unsigned char)d[i + 1] << 8;
        if (i + 2 < d.size()) v |= (unsigned char)d[i + 2];
        out += T[(v >> 18) & 63];
        out += T[(v >> 12) & 63];
        out += i + 1 < d.size() ? T[(v >> 6) & 63] : '=';
        out += i + 2 < d.size() ? T[v & 63] : '=';
    }
    return out;
}

std::string b64url_decode(const std::string& in) {
    std::string s = in;
    for (auto& ch : s) {
        if (ch == '-') ch = '+';
        if (ch == '_') ch = '/';
    }
    static const std::string T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    int val = 0, bits = -8;
    for (char ch : s) {
        size_t p = T.find(ch);
        if (p == std::string::npos) continue;
        val = (val << 6) + (int)p;
        bits += 6;
        if (bits >= 0) {
            out += char((val >> bits) & 0xFF);
            bits -= 8;
        }
    }
    return out;
}
}  // namespace hashing

// ─────────────────────────────────────────────────────────────────────────────
namespace fsx {
#ifdef _WIN32
static std::wstring u2w(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}
static std::string w2u(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
std::string exe_dir() {
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    std::wstring p(buf, n);
    size_t s = p.find_last_of(L"\\/");
    return w2u(s == std::wstring::npos ? L"." : p.substr(0, s));
}
std::string app_dir() {
    static std::string d;
    if (!d.empty()) return d;
    std::string e = exe_dir();
    d = e;
    if (!exists(e + "\\data")) {
        size_t s = e.find_last_of("\\/");
        if (s != std::string::npos && exists(e.substr(0, s) + "\\data")) d = e.substr(0, s);
    }
    return d;
}
std::string join(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    char last = a.back();
    return (last == '\\' || last == '/') ? a + b : a + "\\" + b;
}
bool exists(const std::string& p) { return GetFileAttributesW(u2w(p).c_str()) != INVALID_FILE_ATTRIBUTES; }
bool is_file(const std::string& p) {
    DWORD a = GetFileAttributesW(u2w(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
std::string read(const std::string& p, size_t max) {
    FILE* f = _wfopen(u2w(p).c_str(), L"rb");
    if (!f) return {};
    std::string out;
    char buf[1 << 16];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0 && out.size() < max) out.append(buf, n);
    fclose(f);
    if (out.size() > max) out.resize(max);
    return out;
}
bool write(const std::string& p, const std::string& data) {
    FILE* f = _wfopen(u2w(p).c_str(), L"wb");
    if (!f) return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    fclose(f);
    return ok;
}
void mkdirs(const std::string& p) {
    std::wstring w = u2w(p);
    for (size_t i = 3; i <= w.size(); i++) {
        if (i == w.size() || w[i] == L'\\' || w[i] == L'/') CreateDirectoryW(w.substr(0, i).c_str(), nullptr);
    }
}
std::string find_on_path(const std::string& exe) {
    wchar_t buf[MAX_PATH * 2];
    std::wstring name = u2w(exe);
    for (const wchar_t* ext : {L".exe", L".bat", L".cmd", L""}) {
        DWORD n = SearchPathW(nullptr, name.c_str(), ext, MAX_PATH * 2, buf, nullptr);
        if (n > 0 && n < MAX_PATH * 2) return w2u(std::wstring(buf, n));
    }
    return {};
}

int run(const std::string& cmdline, std::string& output, int timeout_s, const std::string& cwd) {
    output.clear();
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wr;
    si.hStdError = wr;
    si.hStdInput = nul;
    PROCESS_INFORMATION pi{};
    std::wstring cl = u2w(cmdline);
    std::wstring wd = u2w(cwd);
    // Tell Python children to talk UTF-8.
    SetEnvironmentVariableW(L"PYTHONIOENCODING", L"utf-8");
    SetEnvironmentVariableW(L"PYTHONUTF8", L"1");
    BOOL ok = CreateProcessW(nullptr, &cl[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                             wd.empty() ? nullptr : wd.c_str(), &si, &pi);
    CloseHandle(wr);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) {
        CloseHandle(rd);
        return -1;
    }
    auto start = std::chrono::steady_clock::now();
    char buf[8192];
    int code = -2;
    for (;;) {
        DWORD avail = 0;
        if (PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            DWORD got = 0;
            if (ReadFile(rd, buf, std::min<DWORD>(avail, sizeof buf), &got, nullptr) && got) output.append(buf, got);
            continue;
        }
        DWORD w = WaitForSingleObject(pi.hProcess, 50);
        if (w == WAIT_OBJECT_0) {
            // drain
            for (;;) {
                DWORD got = 0;
                if (!PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr) || avail == 0) break;
                if (!ReadFile(rd, buf, std::min<DWORD>(avail, sizeof buf), &got, nullptr) || !got) break;
                output.append(buf, got);
            }
            DWORD ec = 0;
            GetExitCodeProcess(pi.hProcess, &ec);
            code = (int)ec;
            break;
        }
        double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        if (ui::CANCEL || el > timeout_s) {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 2000);
            output += ui::CANCEL ? "\n[stopped by user]\n" : "\n[timed out]\n";
            code = -3;
            break;
        }
    }
    CloseHandle(rd);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return code;
}

void open_url(const std::string& url) {
    ShellExecuteW(nullptr, L"open", u2w(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

#else
// Paths in the modules are written Windows-style ("data\\cases"); here every backslash is a
// separator, so the same strings work unchanged.
static std::string px(std::string p) {
    for (auto& ch : p)
        if (ch == '\\') ch = '/';
    return p;
}
std::string exe_dir() {
    std::string p = plat::self_exe();
    size_t s = p.find_last_of('/');
    return s == std::string::npos ? "." : p.substr(0, s);
}
// Where data/, tools/ and reports/ live:
//   $RECONX_HOME (or the older $OMNISIGHT_HOME) when set;
//   the program's own folder (or its parent) when it holds a writable data/ (a source checkout);
//   otherwise ~/.local/share/reconx (an existing ~/.local/share/omnisight is kept), seeded from the
//   packaged copy in /usr/share/reconx.
std::string app_dir() {
    static std::string d;
    if (!d.empty()) return d;
    std::string h = plat::env("RECONX_HOME");
    if (h.empty()) h = plat::env("OMNISIGHT_HOME");
    if (!h.empty()) {
        mkdirs(h + "/data");
        return d = h;
    }
    std::string e = exe_dir();
    for (std::string c : {e, e.substr(0, std::max<size_t>(1, e.find_last_of('/')))})
        if (exists(c + "/data") && plat::writable_dir(c + "/data")) return d = c;
    d = plat::data_home() + "/reconx";
    if (!exists(d) && exists(plat::data_home() + "/omnisight/data")) d = plat::data_home() + "/omnisight";
    mkdirs(d + "/data");
    plat::copy_tree_missing(plat::system_data_dir() + "/data", d + "/data");
    return d;
}
std::string join(const std::string& a, const std::string& b) {
    if (a.empty()) return px(b);
    return a.back() == '/' || a.back() == '\\' ? px(a + b) : px(a + "/" + b);
}
bool exists(const std::string& p) {
    struct stat st{};
    return stat(px(p).c_str(), &st) == 0;
}
bool is_file(const std::string& p) {
    struct stat st{};
    return stat(px(p).c_str(), &st) == 0 && S_ISREG(st.st_mode);
}
std::string read(const std::string& p, size_t max) {
    FILE* f = fopen(px(p).c_str(), "rb");
    if (!f) return {};
    std::string out;
    char buf[1 << 16];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0 && out.size() < max) out.append(buf, n);
    fclose(f);
    if (out.size() > max) out.resize(max);
    return out;
}
bool write(const std::string& p, const std::string& data) {
    FILE* f = fopen(px(p).c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = fclose(f) == 0 && ok;
    return ok;
}
void mkdirs(const std::string& p) {
    std::string w = px(p);
    for (size_t i = 1; i <= w.size(); i++)
        if (i == w.size() || w[i] == '/') mkdir(w.substr(0, i).c_str(), 0755);
}
std::string find_on_path(const std::string& exe) {
    std::string name = exe;
    if (str::ends(str::lower(name), ".exe")) name = name.substr(0, name.size() - 4);
    if (name.find('/') != std::string::npos) return access(name.c_str(), X_OK) == 0 ? name : "";
    std::string path = plat::env("PATH");
    if (path.empty()) path = "/usr/local/bin:/usr/bin:/bin";
    for (const std::string& dir : str::split(path, ':')) {
        std::string f = (dir.empty() ? std::string(".") : dir) + "/" + name;
        struct stat st{};
        if (stat(f.c_str(), &st) == 0 && S_ISREG(st.st_mode) && access(f.c_str(), X_OK) == 0) return f;
    }
    return {};
}

// The command line is split like a Windows one and run without a shell (see plat::split_cmdline).
int run(const std::string& cmdline, std::string& output, int timeout_s, const std::string& cwd) {
    output.clear();
    int p[2];
    if (pipe2(p, O_CLOEXEC) != 0) return -1;
    long pid = plat::spawn_argv(plat::split_cmdline(cmdline), cwd.empty() ? "" : px(cwd), -1, p[1], p[1], true);
    close(p[1]);
    if (pid < 0) {
        close(p[0]);
        return -1;
    }
    auto start = std::chrono::steady_clock::now();
    char buf[8192];
    int code = -2;
    bool open_pipe = true;
    for (;;) {
        if (open_pipe) {
            pollfd pf{p[0], POLLIN, 0};
            if (poll(&pf, 1, 50) > 0) {
                ssize_t n = ::read(p[0], buf, sizeof buf);
                if (n > 0) {
                    output.append(buf, (size_t)n);
                    continue;
                }
                if (n == 0) open_pipe = false;
            }
        } else
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        int st = 0;
        pid_t r = waitpid((pid_t)pid, &st, WNOHANG);
        if (r == (pid_t)pid) {
            while (open_pipe) {   // drain
                pollfd pf{p[0], POLLIN, 0};
                if (poll(&pf, 1, 100) <= 0) break;
                ssize_t n = ::read(p[0], buf, sizeof buf);
                if (n <= 0) break;
                output.append(buf, (size_t)n);
            }
            code = WIFEXITED(st) ? WEXITSTATUS(st) : -3;
            break;
        }
        double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        if (ui::CANCEL || el > timeout_s) {
            kill(-(pid_t)pid, SIGTERM);
            for (int i = 0; i < 40 && waitpid((pid_t)pid, &st, WNOHANG) == 0; i++) std::this_thread::sleep_for(std::chrono::milliseconds(50));
            kill(-(pid_t)pid, SIGKILL);
            waitpid((pid_t)pid, &st, WNOHANG);
            output += ui::CANCEL ? "\n[stopped by user]\n" : "\n[timed out]\n";
            code = -3;
            break;
        }
    }
    close(p[0]);
    return code;
}

void open_url(const std::string& url) {
    if (url.empty() || url[0] == '-') return;
    std::string u = url;
    if (str::starts(u, "file:///") && u.size() > 9 && u[9] == ':') u = "file://" + px(u.substr(8));   // file:///C:/… never here
    for (const char* opener : {"xdg-open", "gio", "kde-open", "sensible-browser", "firefox"}) {
        if (find_on_path(opener).empty()) continue;
        std::vector<std::string> argv = {opener};
        if (std::string(opener) == "gio") argv.push_back("open");
        argv.push_back(u);
        long pid = plat::spawn_argv(argv, "", -1, -1, -1, false);
        if (pid > 0) {
            std::thread([pid] { waitpid((pid_t)pid, nullptr, 0); }).detach();
            return;
        }
    }
    if (plat::stdout_is_tty()) {   // no desktop: at least show it, clickable in most terminals
        std::lock_guard<std::mutex> g(ui::OUT_MX);
        fprintf(stdout, "\n  %s\n", ui::href(u, u).c_str());
        fflush(stdout);
    }
}

#endif

std::string basename(const std::string& p) {
    size_t s = p.find_last_of("\\/");
    return s == std::string::npos ? p : p.substr(s + 1);
}
}  // namespace fsx
