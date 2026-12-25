#pragma once
#include <string>
#include <vector>

namespace hm {
class WindowManager;

// what the platform found out about this mac
struct SystemFacts {
    bool stageManager = false, edgeTiling = false;
    std::vector<std::string> managers;      // names of other window managers that run
    std::vector<int>         takenSwipes, takenVertical; // finger counts macos uses for swipes itself
    std::string              system, model;
    std::string              quickzsh;      // its config folder
};

struct Problem {
    enum Kind { Config, StageManager, EdgeTiling, OtherManager, Swipe, Clash } kind = Config;
    std::string text, file; // file is set for config errors and clashes
};
std::vector<Problem> problems(WindowManager& wm, const SystemFacts& facts);

// report for a bug without titles commands or names
std::string diagnostics(WindowManager& wm, const SystemFacts& facts, const std::string& home);

} // namespace hm
