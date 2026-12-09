// OMNISIGHT — platform layer.
//
// On Windows this pulls in <windows.h> and nothing else changes.
//
// On Linux (and other POSIX systems) it supplies the small part of the Win32 API the
// interactive views are written against, implemented on a raw-mode terminal:
//   * console input: INPUT_RECORD, ReadConsoleInputW, Get/SetConsoleMode, VK_ codes, mouse
//     events (from xterm SGR mouse reporting) and WINDOW_BUFFER_SIZE_EVENT (from SIGWINCH)
//   * Sleep, GetTickCount64, gmtime_s, localtime_s, _mkgmtime
//   * the Winsock names the port scanner and the window server use
// plus a plat:: namespace for what has no Win32 twin worth faking: processes, terminals,
// the clipboard, XDG folders and resources linked into the binary.
#pragma once

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
// Receive timeout in milliseconds (one call for both systems).
inline int set_recv_timeout(SOCKET s, DWORD ms) { return setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&ms, sizeof ms); }
#else

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

// ── basic types ──────────────────────────────────────────────────────────────
typedef uint32_t DWORD;
typedef uint16_t WORD;
typedef int16_t SHORT;
typedef int BOOL;
typedef unsigned long long ULONGLONG;
typedef void* HANDLE;
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
#define INFINITE 0xFFFFFFFFu
#define WAIT_OBJECT_0 0u
#define WAIT_TIMEOUT 258u
#define WAIT_FAILED 0xFFFFFFFFu
#define STD_INPUT_HANDLE ((DWORD)-10)
#define STD_OUTPUT_HANDLE ((DWORD)-11)
#define HIWORD(x) ((WORD)((((DWORD)(x)) >> 16) & 0xFFFF))
#define LOWORD(x) ((WORD)(((DWORD)(x)) & 0xFFFF))

// ── console modes ────────────────────────────────────────────────────────────
#define ENABLE_PROCESSED_INPUT 0x0001
#define ENABLE_LINE_INPUT 0x0002
#define ENABLE_ECHO_INPUT 0x0004
#define ENABLE_WINDOW_INPUT 0x0008
#define ENABLE_MOUSE_INPUT 0x0010
#define ENABLE_INSERT_MODE 0x0020
#define ENABLE_QUICK_EDIT_MODE 0x0040
#define ENABLE_EXTENDED_FLAGS 0x0080

// ── input records ────────────────────────────────────────────────────────────
#define KEY_EVENT 0x0001
#define MOUSE_EVENT 0x0002
#define WINDOW_BUFFER_SIZE_EVENT 0x0004
#define FOCUS_EVENT 0x0010

#define FROM_LEFT_1ST_BUTTON_PRESSED 0x0001
#define RIGHTMOST_BUTTON_PRESSED 0x0002
#define FROM_LEFT_2ND_BUTTON_PRESSED 0x0004
#define MOUSE_MOVED 0x0001
#define DOUBLE_CLICK 0x0002
#define MOUSE_WHEELED 0x0004

#define RIGHT_ALT_PRESSED 0x0001
#define LEFT_ALT_PRESSED 0x0002
#define RIGHT_CTRL_PRESSED 0x0004
#define LEFT_CTRL_PRESSED 0x0008
#define SHIFT_PRESSED 0x0010

#define VK_BACK 0x08
#define VK_TAB 0x09
#define VK_RETURN 0x0D
#define VK_ESCAPE 0x1B
#define VK_SPACE 0x20
#define VK_PRIOR 0x21
#define VK_NEXT 0x22
#define VK_END 0x23
#define VK_HOME 0x24
#define VK_LEFT 0x25
#define VK_UP 0x26
#define VK_RIGHT 0x27
#define VK_DOWN 0x28
#define VK_INSERT 0x2D
#define VK_DELETE 0x2E
#define VK_F1 0x70

struct COORD {
    SHORT X, Y;
};
struct KEY_EVENT_RECORD {
    BOOL bKeyDown;
    WORD wRepeatCount;
    WORD wVirtualKeyCode;
    WORD wVirtualScanCode;
    union {
        wchar_t UnicodeChar;
        char AsciiChar;
    } uChar;
    DWORD dwControlKeyState;
};
struct MOUSE_EVENT_RECORD {
    COORD dwMousePosition;
    DWORD dwButtonState;
    DWORD dwControlKeyState;
    DWORD dwEventFlags;
};
struct WINDOW_BUFFER_SIZE_RECORD {
    COORD dwSize;
};
struct INPUT_RECORD {
    WORD EventType;
    union {
        KEY_EVENT_RECORD KeyEvent;
        MOUSE_EVENT_RECORD MouseEvent;
        WINDOW_BUFFER_SIZE_RECORD WindowBufferSizeEvent;
    } Event;
};

// Only the standard handles exist. WaitForSingleObject works on the input handle alone.
HANDLE GetStdHandle(DWORD which);
BOOL GetConsoleMode(HANDLE h, DWORD* mode);
BOOL SetConsoleMode(HANDLE h, DWORD mode);
BOOL ReadConsoleInputW(HANDLE h, INPUT_RECORD* buf, DWORD n, DWORD* got);
BOOL ReadConsoleInputA(HANDLE h, INPUT_RECORD* buf, DWORD n, DWORD* got);
BOOL GetNumberOfConsoleInputEvents(HANDLE h, DWORD* n);
BOOL FlushConsoleInputBuffer(HANDLE h);
DWORD WaitForSingleObject(HANDLE h, DWORD ms);

// ── time ─────────────────────────────────────────────────────────────────────
void Sleep(DWORD ms);
ULONGLONG GetTickCount64();
inline int gmtime_s(struct tm* out, const time_t* t) { return gmtime_r(t, out) ? 0 : 1; }
inline int localtime_s(struct tm* out, const time_t* t) { return localtime_r(t, out) ? 0 : 1; }
inline time_t _mkgmtime(struct tm* t) { return timegm(t); }
struct SYSTEMTIME {
    WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds;
};
struct FILETIME {   // 100 ns ticks since 1601-01-01 UTC
    DWORD dwLowDateTime, dwHighDateTime;
};
union ULARGE_INTEGER {
    struct {
        DWORD LowPart, HighPart;
    };
    ULONGLONG QuadPart;
};
void GetSystemTime(SYSTEMTIME* st);
void GetLocalTime(SYSTEMTIME* st);
void GetSystemTimeAsFileTime(FILETIME* ft);
BOOL FileTimeToSystemTime(const FILETIME* ft, SYSTEMTIME* st);
#define InetPtonA inet_pton

// ── sockets ──────────────────────────────────────────────────────────────────
typedef int SOCKET;
typedef unsigned long u_long;
typedef unsigned short u_short;
#define INVALID_SOCKET (-1)
#define SOCKET_ERROR (-1)
#define SD_SEND SHUT_WR
inline int closesocket(SOCKET s) { return close(s); }
inline int ioctlsocket(SOCKET s, long cmd, u_long* arg) {
    if (cmd != (long)FIONBIO) return -1;
    int fl = fcntl(s, F_GETFL, 0);
    return fcntl(s, F_SETFL, *arg ? (fl | O_NONBLOCK) : (fl & ~O_NONBLOCK));
}
// Receive timeout in milliseconds (Winsock takes a DWORD, POSIX a timeval).
inline int set_recv_timeout(SOCKET s, DWORD ms) {
    timeval tv{(time_t)(ms / 1000), (suseconds_t)((ms % 1000) * 1000)};
    return setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
}

#endif  // !_WIN32

// ─────────────────────────────────────────────────────────────────────────────
#ifndef _WIN32
#include <string>
#include <vector>

namespace plat {

std::string self_exe();                       // absolute path of this program
std::string env(const char* name);            // "" when unset
std::string home();                           // $HOME
std::string data_home();                      // $XDG_DATA_HOME or ~/.local/share
std::string config_home();                    // $XDG_CONFIG_HOME or ~/.config
std::string system_data_dir();                // where a packaged build keeps its read-only data
bool writable_dir(const std::string& dir);

// Run a command line (split by split_cmdline, no shell) attached to this terminal and wait for it (the terminal is put back in
// line mode for it, and restored afterwards). Returns the exit code, -1 when it cannot start.
int run_foreground(const std::string& cmd, const std::string& cwd = "");
// Start a command line (no shell) in the background with its output in `log` (or /dev/null when empty).
// With kill_on_exit, it and everything it starts are stopped when OMNISIGHT exits.
// Returns the process id, or -1.
long spawn_background(const std::string& cmd, const std::string& cwd, const std::string& log, bool kill_on_exit);
bool running(long pid);                       // still alive (reaps it when it has ended)
void stop(long pid, int wait_ms = 3000);      // SIGTERM its process group, then SIGKILL
// Open a new terminal window running the command line `cmd` (kept open when it ends). Falls back to running it
// right here when no terminal emulator is found. Returns false only when nothing could start.
bool open_terminal(const std::string& title, const std::string& cmd, const std::string& cwd);

std::string clipboard_get();                  // wl-paste / xclip / xsel; "" when none works
void clipboard_set(const std::string& text);  // the same tools, else the terminal's OSC 52

std::vector<std::string> list_dir(const std::string& dir);   // names, no . or ..
long long file_age_seconds(const std::string& path);          // -1 when missing
bool rename_file(const std::string& from, const std::string& to);
bool remove_file(const std::string& path);
void copy_tree_missing(const std::string& from, const std::string& to);   // copy what is not there yet

std::string random_bytes(size_t n);
std::string pick_file(const std::string& title);   // zenity / kdialog; "" when cancelled or missing
std::string shell_quote(const std::string& s);      // '…' for /bin/sh
// Split a command line the way Windows programs do ("…" groups, \" is a quote), so the command
// strings the modules build run without a shell: nothing in them is ever expanded.
std::vector<std::string> split_cmdline(const std::string& cmd);
// Start argv (no shell). Child gets stdin/stdout/stderr as given (-1 = /dev/null), cwd, its own
// process group, and PYTHONUTF8=1. Returns the pid or -1.
long spawn_argv(const std::vector<std::string>& argv, const std::string& cwd, int in_fd, int out_fd, int err_fd, bool kill_with_parent);

// Files linked into the binary at build time (see resources.S): "worldmap.bin", "install.sh".
std::string resource(const std::string& name);

// The terminal: raw mode, mouse reporting, window size. Used by common.cpp and the console API.
void term_init();                              // once, at startup: signals, saved termios
void term_restore();                           // put the terminal back as we found it
bool stdin_is_tty();
bool stdout_is_tty();
// Wait up to ms for input bytes; returns true when some are readable.
bool input_ready(int ms);
// Read whatever bytes are waiting (raw), up to max, waiting at most ms for the first one.
std::string read_raw(int ms, size_t max = 4096);
// Put back bytes that were read but not consumed (the console reader keeps them).
void unread(const std::string& bytes);
}  // namespace plat
#endif
