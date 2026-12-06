// OMNISIGHT v3 — case files: every search lands in the open case, saved on disk with its
// timeline, notes and the case board's layout, so an investigation can be picked up later.
#pragma once
#include <array>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "modules.hpp"
#include "report.hpp"

namespace cases {

struct Note {
    std::string time, node, text;   // node: a case board node id, "" = about the whole case
};

struct Case {
    std::string slug, name, created, updated;
    std::vector<ResultPtr> results;   // the timeline, oldest first
    std::vector<report::Link> links;
    std::vector<Note> notes;
    std::map<std::string, std::array<double, 2>> pos;   // board layout, by node id
    std::set<std::string> hidden, pinned;
};

struct Info {
    std::string slug, name, created, updated;
    int searches = 0, notes = 0, hits = 0;
};

std::mutex& mx();                 // hold while reading cur()
Case& cur();                      // the open case; made on first use
bool has_case();                  // a case is open (without making one)
void add(ResultPtr r, const std::string& from_node = "", const std::string& from_label = "");   // a search into the case
void add_links(const std::vector<report::Link>& links);
void note(const std::string& node, const std::string& text);
void save();

std::vector<Info> list();         // newest first
bool open(const std::string& slug);
std::string create(const std::string& name);   // makes and opens it; returns the slug
bool rename(const std::string& name);
bool remove(const std::string& slug);          // moves the file to data\cases\deleted
std::string dir();
std::string summary();            // "Case name · 6 searches · 41 hits"

// The case board: the open case as a living graph, full-screen. `run` searches a node with a
// module (the console shows the search as usual) and returns once the person is done with it.
using RunFn = std::function<void(const std::string& kind, const std::string& target, const std::string& from_node, const std::string& from_label)>;
using ReplayFn = std::function<void(const Result&)>;
void board(RunFn run, ReplayFn replay);

}  // namespace cases
