// OMNISIGHT v3 — live ticker for the home screen.
#pragma once
#include <string>
#include <vector>

#include "common.hpp"

namespace ticker {
struct Seg {
    std::string icon;
    ui::RGB col;
    std::string label, text;
};
void start();                                   // background refresh (every 5 minutes)
std::vector<Seg> segments();
std::string line(int w, const Seg& lead);       // the ticker row: `lead` (the open case) + one rotating live item
std::string item(int w);                        // just the rotating live item, at most w columns ("" when nothing has arrived)
}  // namespace ticker
