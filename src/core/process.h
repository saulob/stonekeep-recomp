#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace sk {

struct ProcessResult {
    bool started = false;
    int exit_code = -1;
    std::string error;
};

ProcessResult RunProcess(const std::filesystem::path& executable, const std::vector<std::string>& arguments,
                         const std::filesystem::path& working_directory);

}
