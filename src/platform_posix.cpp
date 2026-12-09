// OMNISIGHT — POSIX implementation of the platform layer (see platform.hpp).
#ifndef _WIN32
#include "platform.hpp"

#include <dirent.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#ifdef __linux__
#include <sys/prctl.h>
#include <sys/random.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <thread>

namespace fs = std::filesystem;

// ═════════════════════════════════════════════════════════════════════════════
// time
void Sleep(DWORD ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
ULONGLONG GetTickCount64() {
    return (ULONGLONG)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

static void to_systemtime(const timespec& ts, bool local, SYSTEMTIME* st) {
    time_t t = ts.tv_sec;
    struct tm tm{};
    if (local) localtime_r(&t, &tm);
    else gmtime_r(&t, &tm);
    st->wYear = (WORD)(tm.tm_year + 1900);
    st->wMonth = (WORD)(tm.tm_mon + 1);
    st->wDayOfWeek = (WORD)tm.tm_wday;
    st->wDay = (WORD)tm.tm_mday;
    st->wHour = (WORD)tm.tm_hour;
    st->wMinute = (WORD)tm.tm_min;
    st->wSecond = (WORD)tm.tm_sec;
    st->wMilliseconds = (WORD)(ts.tv_nsec / 1000000);
}
void GetSystemTime(SYSTEMTIME* st) {
    timespec ts{};
    clock_gettime(CLOCK_REALTIME, &ts);
    to_systemtime(ts, false, st);
}
void GetLocalTime(SYSTEMTIME* st) {
    timespec ts{};
    clock_gettime(CLOCK_REALTIME, &ts);
    to_systemtime(ts, true, st);
}
static const ULONGLONG EPOCH_1601 = 116444736000000000ULL;   // 1970-01-01 in FILETIME ticks
void GetSystemTimeAsFileTime(FILETIME* ft) {
    timespec ts{};
    clock_gettime(CLOCK_REALTIME, &ts);
    ULONGLONG v = EPOCH_1601 + (ULONGLONG)ts.tv_sec * 10000000ULL + (ULONGLONG)ts.tv_nsec / 100;
    ft->dwLowDateTime = (DWORD)v;
    ft->dwHighDateTime = (DWORD)(v >> 32);
}
BOOL FileTimeToSystemTime(const FILETIME* ft, SYSTEMTIME* st) {
    ULONGLONG v = ((ULONGLONG)ft->dwHighDateTime << 32) | ft->dwLowDateTime;
    if (v < EPOCH_1601) return FALSE;
    v -= EPOCH_1601;
    timespec ts{(time_t)(v / 10000000ULL), (long)((v % 10000000ULL) * 100)};
    to_systemtime(ts, false, st);
    return TRUE;
}

// ═════════════════════════════════════════════════════════════════════════════
// the terminal
namespace {
std::mutex g_mx;                    // guards everything below
bool g_have_orig = false;
termios g_orig{};
DWORD g_mode = ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_EXTENDED_FLAGS;
bool g_mouse_on = false;
bool g_eof = false;
std::string g_bytes;                // raw input read but not parsed yet
std::deque<INPUT_RECORD> g_events;  // parsed, not handed out yet
std::atomic<bool> g_resized{false};
DWORD g_buttons = 0;                // mouse buttons held down
ULONGLONG g_last_click = 0;
int g_last_cx = -1, g_last_cy = -1;
DWORD g_last_btn = 0;

HANDLE const H_IN = (HANDLE)(intptr_t)1;
HANDLE const H_OUT = (HANDLE)(intptr_t)2;

void write_out(const char* s) {
    size_t n = strlen(s);
    while (n) {
        ssize_t w = ::write(STDOUT_FILENO, s, n);
        if (w <= 0) {
            if (w < 0 && errno == EINTR) continue;
            return;
        }
        s += w;
        n -= (size_t)w;
    }
}

void mouse_reporting(bool on) {
    if (on == g_mouse_on || !isatty(STDOUT_FILENO)) return;
    fflush(stdout);
    // 1000 clicks · 1002 drags · 1003 every move · 1006 SGR coordinates (no 223-column limit)
    write_out(on ? "\x1b[?1000h\x1b[?1002h\x1b[?1003h\x1b[?1006h" : "\x1b[?1006l\x1b[?1003l\x1b[?1002l\x1b[?1000l");
    g_mouse_on = on;
}

void apply_mode_locked(DWORD mode) {
    g_mode = mode;
    if (!g_have_orig) return;
    termios t = g_orig;
    if (mode & ENABLE_LINE_INPUT) {
        t.c_lflag |= ICANON;
        t.c_iflag |= ICRNL;
    } else {
        t.c_lflag &= ~(tcflag_t)(ICANON | IEXTEN);
        t.c_iflag &= ~(tcflag_t)(IXON | ICRNL | INLCR | IGNCR);
        t.c_cc[VMIN] = 1;
        t.c_cc[VTIME] = 0;
    }
    if (mode & ENABLE_ECHO_INPUT) t.c_lflag |= ECHO;
    else t.c_lflag &= ~(tcflag_t)ECHO;
    // Ctrl+C is a signal only with processed input; raw views read it as character 3, as on Windows
    if ((mode & ENABLE_PROCESSED_INPUT) || (mode & ENABLE_LINE_INPUT)) t.c_lflag |= ISIG;
    else t.c_lflag &= ~(tcflag_t)ISIG;
    tcsetattr(STDIN_FILENO, TCSANOW, &t);
    mouse_reporting((mode & ENABLE_MOUSE_INPUT) && !(mode & ENABLE_LINE_INPUT));
    if (mode & ENABLE_LINE_INPUT) {   // the line editor starts clean
        g_bytes.clear();
        g_events.clear();
    }
}

void on_winch(int) { g_resized = true; }

// ── parsing raw bytes into input records ─────────────────────────────────────
INPUT_RECORD key(WORD vk, wchar_t ch, DWORD ctrl = 0) {
    INPUT_RECORD r{};
    r.EventType = KEY_EVENT;
    r.Event.KeyEvent.bKeyDown = TRUE;
    r.Event.KeyEvent.wRepeatCount = 1;
    r.Event.KeyEvent.wVirtualKeyCode = vk;
    r.Event.KeyEvent.dwControlKeyState = ctrl;
    r.Event.KeyEvent.uChar.UnicodeChar = ch;
    if (ch > 0 && ch < 128) r.Event.KeyEvent.uChar.AsciiChar = (char)ch;   // the low byte, as on Windows
    return r;
}
void push_key(WORD vk, wchar_t ch, DWORD ctrl = 0) {
    g_events.push_back(key(vk, ch, ctrl));
    INPUT_RECORD up = key(vk, ch, ctrl);   // Windows sends key-up too; the views skip it
    up.Event.KeyEvent.bKeyDown = FALSE;
    g_events.push_back(up);
}
DWORD mods_from_csi(int m) {   // xterm modifier parameter: 1 + (shift 1, alt 2, ctrl 4)
    DWORD s = 0;
    if (m <= 1) return 0;
    m -= 1;
    if (m & 1) s |= SHIFT_PRESSED;
    if (m & 2) s |= LEFT_ALT_PRESSED;
    if (m & 4) s |= LEFT_CTRL_PRESSED;
    return s;
}
WORD vk_for_char(unsigned c) {
    if (c >= 'a' && c <= 'z') return (WORD)(c - 'a' + 'A');
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return (WORD)c;
    if (c == ' ') return VK_SPACE;
    return 0;
}

void push_mouse(int b, int x, int y, bool release) {
    INPUT_RECORD r{};
    r.EventType = MOUSE_EVENT;
    auto& m = r.Event.MouseEvent;
    m.dwMousePosition.X = (SHORT)std::max(0, x - 1);
    m.dwMousePosition.Y = (SHORT)std::max(0, y - 1);
    if (b & 4) m.dwControlKeyState |= SHIFT_PRESSED;
    if (b & 8) m.dwControlKeyState |= LEFT_ALT_PRESSED;
    if (b & 16) m.dwControlKeyState |= LEFT_CTRL_PRESSED;
    int btn = b & 3;
    if (b & 64) {   // wheel: 64 up, 65 down (66/67 sideways: ignored)
        if (btn > 1) return;
        m.dwEventFlags = MOUSE_WHEELED;
        m.dwButtonState = (DWORD)((uint32_t)(uint16_t)(int16_t)(btn == 0 ? 120 : -120) << 16);
        g_events.push_back(r);
        return;
    }
    DWORD bit = btn == 0 ? FROM_LEFT_1ST_BUTTON_PRESSED : btn == 1 ? FROM_LEFT_2ND_BUTTON_PRESSED : btn == 2 ? RIGHTMOST_BUTTON_PRESSED : 0;
    if (b & 32) {   // motion, with or without a button held
        m.dwEventFlags = MOUSE_MOVED;
        m.dwButtonState = g_buttons;
        g_events.push_back(r);
        return;
    }
    if (release) {
        g_buttons &= ~bit;
        m.dwEventFlags = 0;
        m.dwButtonState = g_buttons;
        g_events.push_back(r);
        return;
    }
    g_buttons |= bit;
    ULONGLONG now = GetTickCount64();
    bool dbl = bit && bit == g_last_btn && now - g_last_click < 450 && x == g_last_cx && y == g_last_cy;
    g_last_click = dbl ? 0 : now;
    g_last_btn = bit;
    g_last_cx = x;
    g_last_cy = y;
    m.dwEventFlags = dbl ? DOUBLE_CLICK : 0;
    m.dwButtonState = g_buttons;
    g_events.push_back(r);
}

// Parse as much of g_bytes as forms whole sequences. With `final`, a lone ESC at the end is the
// Escape key (no more bytes are coming).
void parse_locked(bool final) {
    size_t i = 0;
    const std::string& s = g_bytes;
    bool passthrough = !(g_mode & ENABLE_MOUSE_INPUT);   // terminal replies reach a probe as characters
    while (i < s.size()) {
        unsigned char c = (unsigned char)s[i];
        if (c == 0x1b) {
            if (i + 1 >= s.size()) {
                if (!final) break;
                push_key(VK_ESCAPE, 27);
                i++;
                continue;
            }
            unsigned char n = (unsigned char)s[i + 1];
            if (n == '[' || n == 'O') {
                size_t j = i + 2;
                if (n == '[' && j < s.size() && s[j] == '<') {   // SGR mouse: ESC [ < b ; x ; y M|m
                    size_t k = j + 1;
                    while (k < s.size() && s[k] != 'M' && s[k] != 'm') {
                        if (!isdigit((unsigned char)s[k]) && s[k] != ';') break;
                        k++;
                    }
                    if (k >= s.size()) {
                        if (!final) break;
                        i = k;
                        continue;
                    }
                    int b = 0, x = 0, y = 0;
                    if ((s[k] == 'M' || s[k] == 'm') && sscanf(s.c_str() + j + 1, "%d;%d;%d", &b, &x, &y) == 3) push_mouse(b, x, y, s[k] == 'm');
                    i = k + 1;
                    continue;
                }
                // CSI: parameters 0x30–0x3F, intermediates 0x20–0x2F, a final byte 0x40–0x7E
                size_t k = j;
                while (k < s.size() && (unsigned char)s[k] >= 0x20 && (unsigned char)s[k] <= 0x3F) k++;
                if (k >= s.size()) {
                    if (!final) break;
                    i = k;
                    continue;
                }
                char fin = s[k];
                std::string params = s.substr(j, k - j);
                int p1 = 0, p2 = 0;
                sscanf(params.c_str(), "%d;%d", &p1, &p2);
                DWORD mods = mods_from_csi(n == 'O' ? 0 : p2 ? p2 : (fin != '~' ? p1 : 0));
                WORD vk = 0;
                switch (fin) {
                    case 'A': vk = VK_UP; break;
                    case 'B': vk = VK_DOWN; break;
                    case 'C': vk = VK_RIGHT; break;
                    case 'D': vk = VK_LEFT; break;
                    case 'H': vk = VK_HOME; break;
                    case 'F': vk = VK_END; break;
                    case 'Z': vk = VK_TAB; mods |= SHIFT_PRESSED; break;
                    case 'P': case 'Q': case 'R': case 'S': if (n == 'O' || params.empty() || p1 == 1) vk = (WORD)(VK_F1 + (fin - 'P')); break;
                    case '~':
                        switch (p1) {
                            case 1: case 7: vk = VK_HOME; break;
                            case 2: vk = VK_INSERT; break;
                            case 3: vk = VK_DELETE; break;
                            case 4: case 8: vk = VK_END; break;
                            case 5: vk = VK_PRIOR; break;
                            case 6: vk = VK_NEXT; break;
                            default: break;   // 200/201 bracketed paste markers, function keys
                        }
                        break;
                    default: break;
                }
                if (vk) push_key(vk, vk == VK_TAB ? L'\t' : 0, mods);
                else if (passthrough && n == '[' && fin != '~')   // a terminal's reply (DA1, CSI 16 t …)
                    for (size_t q = i; q <= k; q++) push_key(0, (wchar_t)(unsigned char)s[q]);
                i = k + 1;
                continue;
            }
            // ESC followed by a key: Alt + that key
            if (n >= 0x20 && n < 0x7f) {
                push_key(vk_for_char(n), (wchar_t)n, LEFT_ALT_PRESSED);
                i += 2;
                continue;
            }
            push_key(VK_ESCAPE, 27);
            i++;
            continue;
        }
        if (c == '\r' || c == '\n') { push_key(VK_RETURN, L'\r'); i++; continue; }
        if (c == '\t') { push_key(VK_TAB, L'\t'); i++; continue; }
        if (c == 0x7f || c == 0x08) { push_key(VK_BACK, 8); i++; continue; }
        if (c < 0x20) {   // Ctrl + letter
            if (c) push_key((WORD)('A' + c - 1), (wchar_t)c, LEFT_CTRL_PRESSED);
            i++;
            continue;
        }
        if (c < 0x80) { push_key(vk_for_char(c), (wchar_t)c, (c >= 'A' && c <= 'Z') ? SHIFT_PRESSED : 0); i++; continue; }
        // UTF-8
        size_t len = (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        if (i + len > s.size()) {
            if (!final) break;
            len = s.size() - i;
        }
        unsigned cp = 0;
        if (len == 2) cp = ((c & 0x1F) << 6) | (s[i + 1] & 0x3F);
        else if (len == 3) cp = ((c & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F);
        else if (len == 4) cp = ((c & 0x07) << 18) | ((s[i + 1] & 0x3F) << 12) | ((s[i + 2] & 0x3F) << 6) | (s[i + 3] & 0x3F);
        else cp = 0xFFFD;
        push_key(0, (wchar_t)cp);
        i += len;
    }
    g_bytes.erase(0, i);
}

// Read whatever is available (waiting up to ms for the first byte) and parse it.
// Returns false at end of input.
bool fill_locked(int ms) {
    if (g_eof) return false;
    pollfd p{STDIN_FILENO, POLLIN, 0};
    int r = poll(&p, 1, ms);
    if (r > 0 && (p.revents & (POLLIN | POLLHUP))) {
        char buf[4096];
        ssize_t n = ::read(STDIN_FILENO, buf, sizeof buf);
        if (n == 0) {
            g_eof = true;
            return false;
        }
        if (n > 0) g_bytes.append(buf, (size_t)n);
    }
    parse_locked(false);
    if (!g_bytes.empty()) {   // a sequence cut in two: give the rest a moment to arrive
        pollfd p2{STDIN_FILENO, POLLIN, 0};
        if (poll(&p2, 1, 30) > 0) {
            char buf[4096];
            ssize_t n = ::read(STDIN_FILENO, buf, sizeof buf);
            if (n > 0) g_bytes.append(buf, (size_t)n);
        }
        parse_locked(true);
    }
    return true;
}

bool take_resize_locked() {
    if (!g_resized.exchange(false)) return false;
    if (g_mode & ENABLE_LINE_INPUT) return false;
    INPUT_RECORD r{};
    r.EventType = WINDOW_BUFFER_SIZE_EVENT;
    winsize ws{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) {
        r.Event.WindowBufferSizeEvent.dwSize.X = (SHORT)ws.ws_col;
        r.Event.WindowBufferSizeEvent.dwSize.Y = (SHORT)ws.ws_row;
    }
    g_events.push_back(r);
    return true;
}
}  // namespace

HANDLE GetStdHandle(DWORD which) { return which == STD_INPUT_HANDLE ? H_IN : which == STD_OUTPUT_HANDLE ? H_OUT : nullptr; }

BOOL GetConsoleMode(HANDLE h, DWORD* mode) {
    if (h == H_OUT) {
        if (mode) *mode = 0x0004;
        return isatty(STDOUT_FILENO) ? TRUE : FALSE;
    }
    if (h != H_IN || !isatty(STDIN_FILENO)) return FALSE;
    std::lock_guard<std::mutex> g(g_mx);
    if (mode) *mode = g_mode;
    return TRUE;
}

BOOL SetConsoleMode(HANDLE h, DWORD mode) {
    if (h != H_IN || !isatty(STDIN_FILENO)) return h == H_OUT ? TRUE : FALSE;
    std::lock_guard<std::mutex> g(g_mx);
    apply_mode_locked(mode);
    return TRUE;
}

DWORD WaitForSingleObject(HANDLE h, DWORD ms) {
    if (h != H_IN) {   // only console input can be waited on here
        if (ms != INFINITE) Sleep(ms);
        return WAIT_TIMEOUT;
    }
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms == INFINITE ? 0 : ms);
    for (;;) {
        {
            std::lock_guard<std::mutex> g(g_mx);
            take_resize_locked();
            if (!g_events.empty()) return WAIT_OBJECT_0;
            if (g_eof) return WAIT_OBJECT_0;   // so the reader sees the failure
        }
        int left = 50;
        if (ms != INFINITE) {
            auto now = std::chrono::steady_clock::now();
            if (now >= deadline) return WAIT_TIMEOUT;
            left = (int)std::min<long long>(50, std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count() + 1);
        }
        std::lock_guard<std::mutex> g(g_mx);
        fill_locked(left);
    }
}

static BOOL read_input(HANDLE h, INPUT_RECORD* buf, DWORD n, DWORD* got) {
    if (got) *got = 0;
    if (h != H_IN || !n) return FALSE;
    for (;;) {
        std::lock_guard<std::mutex> g(g_mx);
        take_resize_locked();
        if (!g_events.empty()) {
            DWORD k = 0;
            while (k < n && !g_events.empty()) {
                buf[k++] = g_events.front();
                g_events.pop_front();
            }
            if (got) *got = k;
            return TRUE;
        }
        if (!fill_locked(100) && g_events.empty()) return FALSE;
    }
}
BOOL ReadConsoleInputW(HANDLE h, INPUT_RECORD* buf, DWORD n, DWORD* got) { return read_input(h, buf, n, got); }
BOOL ReadConsoleInputA(HANDLE h, INPUT_RECORD* buf, DWORD n, DWORD* got) { return read_input(h, buf, n, got); }

BOOL GetNumberOfConsoleInputEvents(HANDLE h, DWORD* n) {
    if (h != H_IN) return FALSE;
    std::lock_guard<std::mutex> g(g_mx);
    fill_locked(0);
    take_resize_locked();
    if (n) *n = (DWORD)g_events.size();
    return TRUE;
}

BOOL FlushConsoleInputBuffer(HANDLE h) {
    if (h != H_IN) return FALSE;
    std::lock_guard<std::mutex> g(g_mx);
    g_events.clear();
    g_bytes.clear();
    if (isatty(STDIN_FILENO)) tcflush(STDIN_FILENO, TCIFLUSH);
    return TRUE;
}

// ═════════════════════════════════════════════════════════════════════════════
namespace plat {

namespace {
std::mutex g_kids_mx;
std::vector<long> g_kids;   // background process groups to stop when we exit

void stop_kids() {
    std::lock_guard<std::mutex> g(g_kids_mx);
    for (long pid : g_kids) kill(-(pid_t)pid, SIGTERM);
}

void on_fatal(int sig) {
    term_restore();
    stop_kids();
    signal(sig, SIG_DFL);
    raise(sig);
}

bool have_display() { return !env("DISPLAY").empty() || !env("WAYLAND_DISPLAY").empty(); }

std::string which(const std::string& exe) {
    if (exe.find('/') != std::string::npos) return access(exe.c_str(), X_OK) == 0 ? exe : "";
    std::string path = env("PATH");
    if (path.empty()) path = "/usr/local/bin:/usr/bin:/bin";
    size_t a = 0;
    while (a <= path.size()) {
        size_t b = path.find(':', a);
        if (b == std::string::npos) b = path.size();
        std::string d = path.substr(a, b - a);
        if (d.empty()) d = ".";
        std::string f = d + "/" + exe;
        struct stat st{};
        if (stat(f.c_str(), &st) == 0 && S_ISREG(st.st_mode) && access(f.c_str(), X_OK) == 0) return f;
        a = b + 1;
    }
    return "";
}

// Feed `in` to a command's stdin, or read its stdout. Returns the exit code, -1 when it cannot start.
int pipe_cmd(const std::vector<std::string>& argv, const std::string* in, std::string* out) {
    if (argv.empty() || which(argv[0]).empty()) return -1;
    int p[2];
    if (pipe(p) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) {
        close(p[0]);
        close(p[1]);
        return -1;
    }
    if (pid == 0) {
        int nul = open("/dev/null", O_RDWR);
        if (in) {
            dup2(p[0], 0);
            dup2(nul, 1);
        } else {
            dup2(nul, 0);
            dup2(p[1], 1);
        }
        dup2(nul, 2);
        close(p[0]);
        close(p[1]);
        std::vector<char*> a;
        for (auto& s : argv) a.push_back(const_cast<char*>(s.c_str()));
        a.push_back(nullptr);
        execvp(a[0], a.data());
        _exit(127);
    }
    if (in) {
        close(p[0]);
        size_t off = 0;
        while (off < in->size()) {
            ssize_t w = ::write(p[1], in->data() + off, in->size() - off);
            if (w <= 0) break;
            off += (size_t)w;
        }
        close(p[1]);
    } else {
        close(p[1]);
        char buf[8192];
        auto t0 = std::chrono::steady_clock::now();
        for (;;) {
            pollfd pf{p[0], POLLIN, 0};
            if (poll(&pf, 1, 200) > 0) {
                ssize_t n = ::read(p[0], buf, sizeof buf);
                if (n <= 0) break;
                out->append(buf, (size_t)n);
            }
            if (std::chrono::steady_clock::now() - t0 > std::chrono::seconds(3)) {   // a clipboard tool that hangs
                kill(pid, SIGKILL);
                break;
            }
        }
        close(p[0]);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

std::string b64(const std::string& d) {
    static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    for (size_t i = 0; i < d.size(); i += 3) {
        unsigned v = (unsigned char)d[i] << 16;
        if (i + 1 < d.size()) v |= (unsigned char)d[i + 1] << 8;
        if (i + 2 < d.size()) v |= (unsigned char)d[i + 2];
        o += T[(v >> 18) & 63];
        o += T[(v >> 12) & 63];
        o += i + 1 < d.size() ? T[(v >> 6) & 63] : '=';
        o += i + 2 < d.size() ? T[v & 63] : '=';
    }
    return o;
}
}  // namespace

// ── folders ──────────────────────────────────────────────────────────────────
std::string self_exe() {
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n > 0) return std::string(buf, (size_t)n);
    return "omnisight";
}
std::string env(const char* name) {
    const char* v = getenv(name);
    return v ? v : "";
}
std::string home() {
    std::string h = env("HOME");
    return h.empty() ? "/tmp" : h;
}
std::string data_home() {
    std::string x = env("XDG_DATA_HOME");
    return x.empty() || x[0] != '/' ? home() + "/.local/share" : x;
}
std::string config_home() {
    std::string x = env("XDG_CONFIG_HOME");
    return x.empty() || x[0] != '/' ? home() + "/.config" : x;
}
std::string system_data_dir() {
#ifdef OMNISIGHT_DATADIR
    return OMNISIGHT_DATADIR;
#else
    return "/usr/share/omnisight";
#endif
}
bool writable_dir(const std::string& dir) { return access(dir.c_str(), W_OK | X_OK) == 0; }

// ── processes ────────────────────────────────────────────────────────────────
std::vector<std::string> split_cmdline(const std::string& cmd) {
    std::vector<std::string> out;
    std::string cur;
    bool inq = false, any = false;
    for (size_t i = 0; i < cmd.size(); i++) {
        char c = cmd[i];
        if (c == '\\') {   // backslashes are literal unless they precede a quote
            size_t n = 0;
            while (i + n < cmd.size() && cmd[i + n] == '\\') n++;
            if (i + n < cmd.size() && cmd[i + n] == '"') {
                cur.append(n / 2, '\\');
                if (n % 2) cur += '"';
                else inq = !inq;
                i += n;
            } else {
                cur.append(n, '\\');
                i += n - 1;
            }
            any = true;
            continue;
        }
        if (c == '"') { inq = !inq; any = true; continue; }
        if (!inq && (c == ' ' || c == '\t' || c == '\n' || c == '\r')) {
            if (any) out.push_back(cur);
            cur.clear();
            any = false;
            continue;
        }
        cur += c;
        any = true;
    }
    if (any) out.push_back(cur);
    return out;
}

long spawn_argv(const std::vector<std::string>& argv, const std::string& cwd, int in_fd, int out_fd, int err_fd, bool kill_with_parent) {
    if (argv.empty()) return -1;
    int ep[2];   // reports a failed exec back to us (close-on-exec: stays silent when exec works)
    if (pipe(ep) != 0) return -1;
    fcntl(ep[1], F_SETFD, FD_CLOEXEC);
    pid_t pid = fork();
    if (pid < 0) {
        close(ep[0]);
        close(ep[1]);
        return -1;
    }
    if (pid == 0) {
        close(ep[0]);
        setpgid(0, 0);
#ifdef __linux__
        if (kill_with_parent) prctl(PR_SET_PDEATHSIG, SIGTERM);
#endif
        signal(SIGINT, SIG_DFL);
        signal(SIGQUIT, SIG_DFL);
        signal(SIGPIPE, SIG_DFL);
        int nul = open("/dev/null", O_RDWR);
        dup2(in_fd >= 0 ? in_fd : nul, 0);
        dup2(out_fd >= 0 ? out_fd : nul, 1);
        dup2(err_fd >= 0 ? err_fd : nul, 2);
        for (int fd = 3; fd < 1024; fd++)
            if (fd != ep[1]) close(fd);
        setenv("PYTHONIOENCODING", "utf-8", 1);
        setenv("PYTHONUTF8", "1", 1);
        int e = 0;
        if (!cwd.empty() && chdir(cwd.c_str()) != 0) {
            e = errno;
        } else {
            std::vector<char*> a;
            for (auto& s : argv) a.push_back(const_cast<char*>(s.c_str()));
            a.push_back(nullptr);
            execvp(a[0], a.data());
            e = errno;
        }
        ssize_t w = ::write(ep[1], &e, sizeof e);
        (void)w;
        _exit(127);
    }
    close(ep[1]);
    setpgid(pid, pid);
    int e = 0;
    ssize_t n;
    while ((n = ::read(ep[0], &e, sizeof e)) < 0 && errno == EINTR) {
    }
    close(ep[0]);
    if (n == (ssize_t)sizeof e) {   // it never started
        waitpid(pid, nullptr, 0);
        return -1;
    }
    return pid;
}

int run_foreground(const std::string& cmd, const std::string& cwd) {
    std::vector<std::string> argv = split_cmdline(cmd);
    if (argv.empty()) return -1;
    DWORD saved = 0;
    bool tty = GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &saved);
    if (tty) SetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT);
    fflush(stdout);
    struct sigaction ign{}, old_int{}, old_quit{}, old_ttou{};
    ign.sa_handler = SIG_IGN;
    sigaction(SIGINT, &ign, &old_int);   // Ctrl+C is for the child; we carry on when it ends
    sigaction(SIGQUIT, &ign, &old_quit);
    sigaction(SIGTTOU, &ign, &old_ttou);
    int code = -1;
    long pid = spawn_argv(argv, cwd, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO, true);
    if (pid > 0) {
        if (tty) tcsetpgrp(STDIN_FILENO, (pid_t)pid);   // hand it the keyboard (it has its own group)
        int st = 0;
        while (waitpid((pid_t)pid, &st, 0) < 0 && errno == EINTR) {
        }
        if (tty) tcsetpgrp(STDIN_FILENO, getpgrp());
        code = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
    }
    sigaction(SIGINT, &old_int, nullptr);
    sigaction(SIGQUIT, &old_quit, nullptr);
    sigaction(SIGTTOU, &old_ttou, nullptr);
    if (tty) SetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), saved);
    return code;
}

long spawn_background(const std::string& cmd, const std::string& cwd, const std::string& log, bool kill_on_exit) {
    std::vector<std::string> argv = split_cmdline(cmd);
    int out = log.empty() ? -1 : open(log.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    long pid = spawn_argv(argv, cwd, -1, out, out, kill_on_exit);
    if (out >= 0) close(out);
    if (pid > 0 && kill_on_exit) {
        std::lock_guard<std::mutex> g(g_kids_mx);
        g_kids.push_back(pid);
    }
    return pid;
}

bool running(long pid) {
    if (pid <= 0) return false;
    int st = 0;
    pid_t r = waitpid((pid_t)pid, &st, WNOHANG);
    if (r == 0) return true;
    if (r == (pid_t)pid) return false;
    return kill((pid_t)pid, 0) == 0;   // not our child: is it there at all
}

void stop(long pid, int wait_ms) {
    if (pid <= 0) return;
    kill(-(pid_t)pid, SIGTERM);
    kill((pid_t)pid, SIGTERM);
    for (int waited = 0; waited < wait_ms && running(pid); waited += 50) Sleep(50);
    if (running(pid)) {
        kill(-(pid_t)pid, SIGKILL);
        kill((pid_t)pid, SIGKILL);
        waitpid((pid_t)pid, nullptr, 0);
    }
    std::lock_guard<std::mutex> g(g_kids_mx);
    g_kids.erase(std::remove(g_kids.begin(), g_kids.end(), pid), g_kids.end());
}

bool open_terminal(const std::string& title, const std::string& cmd, const std::string& cwd) {
    std::string quoted;
    for (const std::string& a : split_cmdline(cmd)) quoted += (quoted.empty() ? "" : " ") + shell_quote(a);
    if (quoted.empty()) return false;
    std::string wrapped = quoted + "; printf '\\n[%s finished - press Enter to close] ' " + shell_quote(title) + "; read _";
    std::string term;
    std::vector<std::string> pre;   // the terminal and its "run this" arguments
    if (have_display()) {
        std::string t = env("TERMINAL");
        if (!t.empty() && !which(t).empty()) { term = t; pre = {t, "-e"}; }
        struct Cand { const char* exe; std::vector<std::string> args; };
        const Cand cands[] = {
            {"x-terminal-emulator", {"-e"}}, {"konsole", {"--workdir", cwd.empty() ? "." : cwd, "-e"}},
            {"gnome-terminal", {"--title", title, "--"}}, {"xfce4-terminal", {"--title", title, "-x"}},
            {"kitty", {"--title", title}}, {"alacritty", {"--title", title, "-e"}}, {"foot", {"--title", title}},
            {"wezterm", {"start", "--"}}, {"lxterminal", {"-t", title, "-e"}}, {"terminator", {"-T", title, "-x"}},
            {"urxvt", {"-title", title, "-e"}}, {"st", {"-t", title, "-e"}}, {"xterm", {"-T", title, "-e"}},
        };
        for (auto& c : cands) {
            if (!term.empty()) break;
            if (which(c.exe).empty()) continue;
            term = c.exe;
            pre = {c.exe};
            pre.insert(pre.end(), c.args.begin(), c.args.end());
        }
    }
    if (term.empty()) return run_foreground(cmd, cwd) != -1;   // no desktop: run it right here
    pid_t pid = fork();
    if (pid < 0) return false;
    if (pid == 0) {
        setsid();
        int nul = open("/dev/null", O_RDWR);
        dup2(nul, 0);
        dup2(nul, 1);
        dup2(nul, 2);
        if (!cwd.empty() && chdir(cwd.c_str()) != 0) _exit(127);
        std::vector<std::string> argv = pre;
        argv.push_back("sh");
        argv.push_back("-c");
        argv.push_back(wrapped);
        std::vector<char*> a;
        for (auto& s : argv) a.push_back(const_cast<char*>(s.c_str()));
        a.push_back(nullptr);
        execvp(a[0], a.data());
        _exit(127);
    }
    std::thread([pid] { waitpid(pid, nullptr, 0); }).detach();
    return true;
}

// ── clipboard ────────────────────────────────────────────────────────────────
std::string clipboard_get() {
    std::string out;
    if (!env("WAYLAND_DISPLAY").empty() && pipe_cmd({"wl-paste", "--no-newline"}, nullptr, &out) == 0) return out;
    out.clear();
    if (!env("DISPLAY").empty()) {
        if (pipe_cmd({"xclip", "-selection", "clipboard", "-o"}, nullptr, &out) == 0) return out;
        out.clear();
        if (pipe_cmd({"xsel", "--clipboard", "--output"}, nullptr, &out) == 0) return out;
        out.clear();
    }
    return out;
}
void clipboard_set(const std::string& text) {
    if (!env("WAYLAND_DISPLAY").empty() && pipe_cmd({"wl-copy"}, &text, nullptr) == 0) return;
    if (!env("DISPLAY").empty()) {
        if (pipe_cmd({"xclip", "-selection", "clipboard"}, &text, nullptr) == 0) return;
        if (pipe_cmd({"xsel", "--clipboard", "--input"}, &text, nullptr) == 0) return;
    }
    if (isatty(STDOUT_FILENO)) {   // OSC 52: most terminal emulators put it on the clipboard
        std::string s = "\x1b]52;c;" + b64(text) + "\x07";
        fflush(stdout);
        write_out(s.c_str());
    }
}

// ── files ────────────────────────────────────────────────────────────────────
std::vector<std::string> list_dir(const std::string& dir) {
    std::vector<std::string> out;
    DIR* d = opendir(dir.c_str());
    if (!d) return out;
    while (dirent* e = readdir(d)) {
        std::string n = e->d_name;
        if (n != "." && n != "..") out.push_back(n);
    }
    closedir(d);
    std::sort(out.begin(), out.end());
    return out;
}
long long file_age_seconds(const std::string& path) {
    struct stat st{};
    if (stat(path.c_str(), &st) != 0) return -1;
    return (long long)(time(nullptr) - st.st_mtime);
}
bool rename_file(const std::string& from, const std::string& to) { return ::rename(from.c_str(), to.c_str()) == 0; }
bool remove_file(const std::string& path) { return ::unlink(path.c_str()) == 0; }
void copy_tree_missing(const std::string& from, const std::string& to) {
    std::error_code ec;
    if (!fs::is_directory(from, ec)) return;
    fs::create_directories(to, ec);
    for (auto it = fs::recursive_directory_iterator(from, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        fs::path rel = fs::relative(it->path(), from, ec);
        fs::path dst = fs::path(to) / rel;
        if (it->is_directory(ec)) fs::create_directories(dst, ec);
        else if (!fs::exists(dst, ec)) fs::copy_file(it->path(), dst, ec);
    }
}

std::string random_bytes(size_t n) {
    std::string out(n, '\0');
    size_t got = 0;
#ifdef __linux__
    while (got < n) {
        ssize_t r = getrandom(&out[got], n - got, 0);
        if (r <= 0) break;
        got += (size_t)r;
    }
#endif
    if (got < n) {
        FILE* f = fopen("/dev/urandom", "rb");
        if (f) {
            got += fread(&out[got], 1, n - got, f);
            fclose(f);
        }
    }
    return out;
}

std::string pick_file(const std::string& title) {
    std::string out;
    if (!have_display()) return "";
    if (pipe_cmd({"zenity", "--file-selection", "--title=" + title}, nullptr, &out) != 0) {
        out.clear();
        if (pipe_cmd({"kdialog", "--getopenfilename", ".", "", "--title", title}, nullptr, &out) != 0) out.clear();
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
}

std::string shell_quote(const std::string& s) {
    std::string o = "'";
    for (char c : s) {
        if (c == '\'') o += "'\\''";
        else o += c;
    }
    return o + "'";
}

// ── resources linked into the binary (resources.S, generated by the Makefile) ──
extern "C" {
extern const char omni_res_worldmap[], omni_res_worldmap_end[];
extern const char omni_res_install[], omni_res_install_end[];
}
std::string resource(const std::string& name) {
    if (name == "worldmap.bin") return std::string(omni_res_worldmap, (size_t)(omni_res_worldmap_end - omni_res_worldmap));
    if (name == "install.sh") return std::string(omni_res_install, (size_t)(omni_res_install_end - omni_res_install));
    return "";
}

// ── the terminal ─────────────────────────────────────────────────────────────
void term_init() {
    static bool done = false;
    if (done) return;
    done = true;
    {
        std::lock_guard<std::mutex> g(g_mx);
        if (isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &g_orig) == 0) g_have_orig = true;
    }
    struct sigaction sa{};
    sa.sa_handler = on_winch;
    sigaction(SIGWINCH, &sa, nullptr);
    for (int s : {SIGTERM, SIGHUP}) signal(s, on_fatal);
    signal(SIGPIPE, SIG_IGN);   // a closed socket or pipe is an error to handle, not a reason to die
    atexit([] {
        term_restore();
        stop_kids();
    });
}

void term_restore() {
    std::lock_guard<std::mutex> g(g_mx);
    mouse_reporting(false);
    if (g_have_orig) tcsetattr(STDIN_FILENO, TCSANOW, &g_orig);
}

bool stdin_is_tty() { return isatty(STDIN_FILENO) != 0; }
bool stdout_is_tty() { return isatty(STDOUT_FILENO) != 0; }

bool input_ready(int ms) {
    {
        std::lock_guard<std::mutex> g(g_mx);
        if (!g_bytes.empty() || !g_events.empty()) return true;
    }
    pollfd p{STDIN_FILENO, POLLIN, 0};
    return poll(&p, 1, ms) > 0;
}

std::string read_raw(int ms, size_t max) {
    {
        std::lock_guard<std::mutex> g(g_mx);
        if (!g_bytes.empty()) {
            std::string s = g_bytes.substr(0, max);
            g_bytes.erase(0, s.size());
            return s;
        }
    }
    pollfd p{STDIN_FILENO, POLLIN, 0};
    if (poll(&p, 1, ms) <= 0) return "";
    std::string s(std::min<size_t>(max, 4096), '\0');
    ssize_t n = ::read(STDIN_FILENO, &s[0], s.size());
    if (n <= 0) return "";
    s.resize((size_t)n);
    return s;
}

void unread(const std::string& bytes) {
    std::lock_guard<std::mutex> g(g_mx);
    g_bytes.insert(0, bytes);
}

}  // namespace plat
#endif  // !_WIN32
