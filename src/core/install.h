#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "core/game_version.h"

namespace sk {

struct ImportFile {
    std::filesystem::path source;
    std::filesystem::path relative;
};

struct ImportPlan {
    std::vector<ImportFile> files;
    long long total_bytes = 0;
    std::string version_id;
    std::string version_name;
    std::string exe_sha256;
};

struct ImportOptions {
    std::filesystem::path source;
    std::filesystem::path destination;
    std::filesystem::path staging_root;
    bool preserve_user_data = true;
};

using ImportProgress = std::function<void(long long done, long long total, const std::string& current)>;

struct ImportResult {
    bool ok = false;
    bool cancelled = false;
    std::string error;
    std::string version_id;
    std::string version_name;
    long long files = 0;
    long long bytes = 0;
    std::filesystem::path installed_path;
};

bool BuildImportPlan(const std::filesystem::path& source, ImportPlan* plan, std::string* error);
ImportResult ImportGame(const ImportOptions& options, const ImportProgress& progress, const std::function<bool()>& cancel);

}
