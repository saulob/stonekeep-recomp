#pragma once

#include <filesystem>

namespace sk {

struct LauncherResult {
    bool play = false;
    bool failed = false;
    bool detailed_logging = true;
    std::filesystem::path game_dir;
};

// Runs the launcher window in this process and returns once it closes; the log session is the caller's.
LauncherResult RunLauncher();

} // namespace sk
