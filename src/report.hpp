// OMNISIGHT v2 — reports: interactive HTML (graph + findings), JSON, Maltego (MTGX + CSV tables) and GraphML.
#pragma once
#include <string>
#include <utility>
#include <vector>

#include "modules.hpp"

namespace report {

struct Link {
    std::string from_kind, from, to_kind, to, label;
};

struct Node {
    std::string id, type, label, url;   // type: email domain dns ip username alias phone url person location org phrase wallet file
};
struct Edge {
    std::string from, to, label;
};
struct Graph {
    std::vector<Node> nodes;
    std::vector<Edge> edges;
};

std::string type_of(const std::string& kind, const std::string& target);   // the graph node type a search target gets
Graph build_graph(const std::vector<ResultPtr>& results, const std::vector<Link>& links);
// returns {html, json}
std::pair<std::string, std::string> save(const std::vector<ResultPtr>& results, const std::vector<Link>& links, const std::string& dir);
// returns list of written files (mtgx, graphml, csv folder)
std::vector<std::string> export_maltego(const std::vector<ResultPtr>& results, const std::vector<Link>& links, const std::string& dir);

}  // namespace report
