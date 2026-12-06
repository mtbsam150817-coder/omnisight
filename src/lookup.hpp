// OMNISIGHT v2 — username / e-mail lookup engine.
// Sherlock (MIT) is the core manifest, evaluated with Sherlock's own detection logic.
// Maigret (MIT) adds ~15,000 more sites, evaluated with Maigret's own rules.
// Consensus-OSINT (GPL-3.0-or-later) adds ~7,000 more site checks and request rules.
// Every hit is re-checked with a random control name to throw out false positives.
#pragma once
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace lookup {

enum St { FOUND, NOT_FOUND, UNKNOWN, BLOCKED, LIMITED, ERR, SKIPPED, FALSE_POS };
const char* st_name(St s);

struct Cfg {
    int threads = 64;
    int timeout = 8;
    bool nsfw = false;
    std::string scope = "fast";   // fast | full
};
extern Cfg CFG;

struct Row {
    std::string name, url, category, source;
    St status = UNKNOWN;
    bool weak = false, verified = false;
    St control = UNKNOWN;   // what the control name came back as, after retries
    std::vector<std::pair<std::string, std::string>> extra;
};

struct Stats {
    int sites = 0, sherlock = 0, maigret = 0, consensus = 0, user_rules = 0, email_rules = 0;
    std::string built = "unknown";
};

using Progress = std::function<void(int done, int total, int found, const std::string& msg)>;

void preload();                      // start loading the database in the background
Stats stats();                       // waits for the load
std::vector<std::string> update();   // pull latest Sherlock + Maigret + Consensus data
std::vector<Row> search_username(const std::string& user, const Progress& progress, const std::string& scope = "");
std::vector<Row> search_email(const std::string& email, const Progress& progress);

// regex helper shared with other modules: Python-flavoured pattern → std::regex search
bool py_search(const std::string& pattern, const std::string& text, std::string* group1 = nullptr, bool icase = false);
}  // namespace lookup
