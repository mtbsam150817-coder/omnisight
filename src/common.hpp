// ReconX — shared utilities: colours, boxes, UTF-8, input, hashing, strings.
#pragma once
#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ui {

struct RGB { int r, g, b; };
extern const RGB ACCENT, WHITE, TEXT, DIM, FAINT, OK, WARN, BAD, DEEP;

std::string fg(RGB c);
extern const char* RESET;
extern const char* BOLD;
extern const char* HIDE;
extern const char* SHOW;
extern const char* HOME;
extern const char* CLEAR;

std::string c(const std::string& text, RGB col = TEXT, bool bold = false);
std::string acc(const std::string& t, bool bold = false);
std::string wht(const std::string& t, bool bold = false);
std::string dim(const std::string& t);
std::string faint(const std::string& t);
RGB lerp(RGB a, RGB b, double t);
std::string gradient(const std::string& text, RGB a = ACCENT, RGB b = WHITE, bool bold = false);

std::vector<std::string> cps(const std::string& s);   // UTF-8 code points
size_t vlen(const std::string& s);                      // visible width (ANSI stripped)
std::string strip_ansi(const std::string& s);
std::string href(const std::string& url, const std::string& text);   // clickable link (OSC 8) in Windows Terminal
std::string pad(const std::string& s, size_t w);
std::string trunc(const std::string& s, size_t w);     // plain text only
std::string ltrunc(const std::string& s, size_t w);

void enable_vt();
void term_size(int& cols, int& rows);

// What the terminal can draw, and how big one text cell is in pixels. Probed once, at startup.
struct Gfx {
    bool sixel = false;   // the terminal answered DA1 with attribute 4
    int cw = 10, ch = 20; // cell size in pixels, so an image can be sized to land on exact rows
};
const Gfx& gfx();

int width();                                            // layout width (78..120)
std::vector<std::string> box(const std::vector<std::string>& lines, int w, const std::string& title = "",
                             RGB color = FAINT, RGB title_color = ACCENT);
std::string rule(int w, const std::string& label = "");
void clear();
void out(const std::string& s = "");
void outl(const std::vector<std::string>& lines);

struct Back {};                                          // thrown when the user types q
std::string read_line();                                 // UTF-8 aware console line input
std::string ask(const std::string& prompt, bool allow_q = true);
void pause(const std::string& msg = "Enter back · q main menu");
bool confirm(const std::string& question);
std::string read_secret();                             // hidden line: dots, Ctrl+V / right-click paste, Esc = ""
std::string ask_secret(const std::string& prompt);       // like ask(), but the typing is not shown
bool key_pressed();
void flush_keys();

extern std::atomic<bool> QUIET;                          // bot mode silences module printing
extern std::atomic<bool> CANCEL;                         // set by Ctrl+C
extern std::mutex OUT_MX;

// Desktop-app hooks. Set once at startup by the windowed app, before any search runs.
//   SINK    receives every line the modules print (colour codes stripped)
//   STATUS  receives spinner labels ("checking 2,500 sites…")
//   ASKER   answers ask()/confirm()/pause() — the app shows the question in its window
extern std::function<void(const std::string&)> SINK;
extern std::function<void(const std::string&)> STATUS;
extern std::function<std::string(const std::string&)> ASKER;
bool console_input();
// Running inside the desktop app: questions go to its window and there is no terminal of our own.
bool in_app();
// Set by the app: opens ReconX itself, with these arguments, in a terminal window of its own.
extern std::function<bool(const std::vector<std::string>&)> OPEN_CONSOLE;
bool input_eof();

class Spinner {
public:
    explicit Spinner(const std::string& label);
    ~Spinner();
    void update(const std::string& label);
private:
    std::string label_;
    std::mutex mx_;
    std::atomic<bool> stop_{false};
    bool silent_ = false;
    std::thread t_;
};

}  // namespace ui

namespace str {
std::string lower(std::string s);
std::string upper(std::string s);
std::string trim(const std::string& s);
std::vector<std::string> split(const std::string& s, char d);
bool starts(const std::string& s, const std::string& p);
bool ends(const std::string& s, const std::string& p);
bool contains(const std::string& s, const std::string& p);
bool icontains(const std::string& s, const std::string& p);
std::string replace_all(std::string s, const std::string& from, const std::string& to);
std::string urlenc(const std::string& s, const std::string& safe = "-_.~");
std::string urldec(const std::string& s);
std::string html_esc(const std::string& s);
std::string html_unesc(std::string s);
std::string strip_tags(const std::string& s);
std::string squash(const std::string& s);               // collapse whitespace
std::string fmt_int(long long n);
std::string now_iso();
std::string now_stamp();
std::string today();
std::string human_date(const std::string& iso);
std::string host_of(const std::string& url);
std::string join(const std::vector<std::string>& v, const std::string& sep);
bool is_digits(const std::string& s);
}  // namespace str

namespace hashing {
std::string md5(const std::string& data);
std::string sha1(const std::string& data);
std::string sha256(const std::string& data);
std::string b64url_decode(const std::string& s);
std::string b64_encode(const std::string& data);
}

namespace fsx {
std::string exe_dir();
std::string app_dir();                                  // folder that holds data\ (exe dir or its parent)
std::string join(const std::string& a, const std::string& b);
bool exists(const std::string& p);
bool is_file(const std::string& p);
std::string read(const std::string& p, size_t max = 200'000'000);
bool write(const std::string& p, const std::string& data);
void mkdirs(const std::string& p);
std::string find_on_path(const std::string& exe);
// Run a command, capture stdout+stderr (UTF-8). Returns exit code, -1 when it could not start.
int run(const std::string& cmdline, std::string& output, int timeout_s = 600, const std::string& cwd = "");
void open_url(const std::string& url);
std::string basename(const std::string& p);
}
