#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

#include "core/game_version.h"
#include "core/source_files.h"

namespace sk {

struct ImportMedia;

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
    bool patch_needed = false;   // a 1.2 script is taken from the official patch archive
    bool cd_from_image = false;  // CD files are extracted from a disc image
    bool hd_from_cd = false;     // DATA and CONFIG are made from the CD (no hard-disk installation)
    bool original_cd = false;
    std::vector<std::string> scripts_derived;  // 1.2 scripts made from the release's own
};

struct ImportOptions {
    std::filesystem::path source;  // the folder with the executable, DATA and CONFIG
    std::filesystem::path cd_root; // the CD's folder (DATA, MOVIES); empty: CD under source
    std::filesystem::path disc;    // the CD as an ISO or BIN/CUE image, when there is no CD folder
    std::filesystem::path patch;   // Interplay's official 1.2 patch archive (or its extracted folder); optional
    bool cd_only = false;          // `cd_root` or `disc` is a CD alone, installed as its own installer would
    std::filesystem::path destination;
    std::filesystem::path staging_root;
    bool preserve_user_data = true;
    std::shared_ptr<const ImportMedia> media;
    // Replaces std::filesystem::rename for the two renames that swap the installation in; tests use it to fail them.
    std::function<std::error_code(const std::filesystem::path& from, const std::filesystem::path& to)> rename;
    int rename_attempts = 50;  // a rename the system refuses as busy is retried: a scanner holds new files for a moment
    int rename_pause_ms = 200;
    std::function<bool()> game_running;  // an import is refused while it says a game session is using the installations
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
    bool hd_from_cd = false;
    std::vector<std::string> scripts_derived;
    long long files = 0;
    long long bytes = 0;
    std::filesystem::path installed_path;
    bool busy = false;  // refused: another import holds the lock of the prepared folder
    std::string transaction;  // what a failed swap of the installation did, for the log; empty otherwise
};

bool BuildImportPlan(const InstallRoots& roots, ImportPlan* plan, std::string* error);
bool BuildImportPlan(const std::filesystem::path& source, ImportPlan* plan, std::string* error);
ImportResult ImportGame(const ImportOptions& options, const ImportProgress& progress, const std::function<bool()>& cancel);

}
