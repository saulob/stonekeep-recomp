#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "core/game_version.h"
#include "core/source_files.h"

namespace sk {

struct ImportFile {
    SourceFile source;
    std::filesystem::path relative;
};

struct ImportPlan {
    std::vector<ImportFile> files;
    long long total_bytes = 0;
    std::string version_id;
    std::string version_name;
    std::string exe_sha256;
    std::string original_version;
    std::string prepared_version;
    bool patch_needed = false;   // PATCH files that the source lacks are written from the official patch
    bool cd_from_image = false;  // CD files are extracted from a disc image
};

struct ImportOptions {
    std::filesystem::path source;  // the folder with the executable, DATA and CONFIG
    std::filesystem::path cd_root; // the CD's folder (DATA, MOVIES); empty: CD under source
    std::filesystem::path disc;    // the CD as an ISO or BIN/CUE image, when there is no CD folder
    std::filesystem::path patch;   // Interplay's official 1.2 patch archive (or its extracted folder)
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
    std::string original_version;
    std::string prepared_version;
    bool patch_applied = false;
    bool cd_extracted = false;
    long long files = 0;
    long long bytes = 0;
    std::filesystem::path installed_path;
};

bool BuildImportPlan(const InstallRoots& roots, ImportPlan* plan, std::string* error);
bool BuildImportPlan(const std::filesystem::path& source, ImportPlan* plan, std::string* error);
ImportResult ImportGame(const ImportOptions& options, const ImportProgress& progress, const std::function<bool()>& cancel);

}
