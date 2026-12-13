// ReconX — case files: every search lands in the open case, saved on disk with its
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
    std::string status = "open", priority = "medium", category = "other", description;   // set in the desktop app
    std::vector<ResultPtr> results;   // the timeline, oldest first
    std::vector<report::Link> links;
    std::vector<Note> notes;
    std::map<std::string, std::array<double, 2>> pos;   // board layout, by node id
    std::set<std::string> hidden, pinned;
};

struct Info {
    std::string slug, name, created, updated;
    std::string status = "open", priority = "medium", category = "other", description;
    int searches = 0, notes = 0, hits = 0;
    std::vector<std::string> kinds, evidence;   // module kinds used; the first few targets
    std::string haystack;                       // lower-case name, slug, evidence and notes, for searching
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

// The desktop app works on any case by its slug ("" = the open one) without switching to it.
bool peek(const std::string& slug, Case& out);
bool edit(const std::string& slug, const std::function<void(Case&)>& fn);   // change and save it
std::string current_slug();
std::string summary();            // "Case name · 6 searches · 41 hits"

// The case board: the open case as a living graph, full-screen. `run` searches a node with a
// module (the console shows the search as usual) and returns once the person is done with it.
using RunFn = std::function<void(const std::string& kind, const std::string& target, const std::string& from_node, const std::string& from_label)>;
using ReplayFn = std::function<void(const Result&)>;
void board(RunFn run, ReplayFn replay);

}  // namespace cases
