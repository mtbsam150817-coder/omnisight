// OMNISIGHT v2 — tool library: cipher387/osint_stuff_tool_collection, deduplicated, similar tools combined.
#pragma once
#include <string>
#include <utility>
#include <vector>

namespace library {

extern const char* SOURCE_URL;
extern const char* REPO_URL;

struct Tool {
    std::string name, url, desc;
    std::vector<std::string> groups, sections;
    std::vector<std::pair<std::string, std::string>> where;   // (group, section)
    bool cli = false;
};
struct Group {
    std::string key, name;
};

class Library {
public:
    std::string path, built = "never";
    std::vector<Group> groups;
    std::vector<Tool> tools;

    explicit Library(std::string p);
    void load();
    std::string group_name(const std::string& key) const;
    std::vector<const Tool*> in_group(const std::string& key) const;
    std::vector<std::pair<std::string, std::vector<const Tool*>>> sections(const std::string& key) const;
    std::vector<const Tool*> search(const std::string& query, const std::string& group = "", size_t limit = 0) const;
    std::vector<const Tool*> related(const std::vector<std::string>& words, size_t limit = 12) const;
};

// Parse the collection README and write tools.json. Returns number of tools.
size_t build(const std::string& readme, const std::string& out_path);
}  // namespace library
