// OMNISIGHT v2 — search-everything bot: one identifier in, every source, auto-pivot, one merged profile.
#pragma once
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "modules.hpp"

namespace report { struct Link; }

namespace bot {

struct Cfg {
    int depth = 2, max_entities = 20, parallel = 2;
    bool web = false;
};
extern Cfg CFG;

struct Entity {
    std::string kind, value, via;
    int depth = 0, id = 0, hits = 0;
    Entity* parent = nullptr;
    std::vector<ResultPtr> results;
};

class Investigation {
public:
    explicit Investigation(std::string seed);
    void run();
    void summary() const;
    std::vector<ResultPtr> all_results() const;
    std::vector<report::Link> links() const;
    std::map<std::string, std::vector<std::string>> profile() const;
    std::vector<std::unique_ptr<Entity>> entities;
    std::string seed;
    double started = 0;

private:
    Entity* add(const std::string& kind, const std::string& value, int depth, const std::string& via = "", Entity* parent = nullptr);
    void pivots(Entity* ent, const Result& res);
    std::vector<ResultPtr> run_entity(Entity* ent);
    void report_entity(Entity* ent, const std::vector<ResultPtr>& results);
    std::set<std::string> seen_;
    std::vector<Entity*> queue_;
};

}  // namespace bot
