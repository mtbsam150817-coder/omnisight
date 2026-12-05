// OMNISIGHT v2 — logo (a sakura blossom with an eye at its heart) + boot animation (the flower film).
#pragma once
#include <functional>
#include <string>
#include <vector>

namespace anim {
extern const char* TAGLINE;
extern const int LOGO_W;                    // width of logo_lines()
std::vector<std::string> eye_lines();       // small blossom-eye: 5 rows, 13 columns wide
std::vector<std::string> logo_lines();      // big blossom-eye + block wordmark: 6 rows, LOGO_W columns
std::vector<std::string> wordmark_lines();  // logo_lines() indented, for the goodbye screen
// stats is called at the end of the intro (the lookup DB may still be loading during it)
void play(const std::function<std::string()>& stats);
}
