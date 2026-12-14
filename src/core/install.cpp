#include "core/install.h"

#include <cctype>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>
#include <vector>
#include <system_error>

#include "core/cd_install.h"
#include "core/ini.h"
#include "core/log.h"
#include "core/paths.h"
#include "core/script_fixes.h"

namespace sk {
namespace {

std::string IsoTime() {
    auto now = std::chrono::system_clock::now();
    std::time_t time = std::chrono::system_clock::to_time_t(now);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &time);
#else
    localtime_r(&time, &local);
#endif
    std::ostringstream out;
    out << std::put_time(&local, "%Y-%m-%dT%H:%M:%S");
    return out.str();
}

std::string Lower(std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

bool StaysInside(const std::filesystem::path& relative) {
    if (relative.empty() || relative.has_root_name() || relative.has_root_directory()) return false;
    for (const std::filesystem::path& part : relative)
        if (part == ".." || part == ".") return false;
    return true;
}

bool IsWithin(const std::filesystem::path& path, const std::filesystem::path& folder) {
    std::error_code ec;
    std::filesystem::path current = std::filesystem::weakly_canonical(Absolute(path), ec);
    if (ec) current = Absolute(path);
    while (!current.empty()) {
        if (std::filesystem::equivalent(current, folder, ec)) return true;
        if (current == current.parent_path()) break;
        current = current.parent_path();
    }
    return false;
}

bool CopyFile(const ImportFile& file, const std::filesystem::path& destination,
              long long* done, long long total, const ImportProgress& progress,
              const std::function<bool()>& cancel, std::string* error) {
    if (!StaysInside(file.relative)) {
        if (error) *error = "refused a file outside the game folder: " + PathToUtf8(file.relative);
        return false;
    }
    std::filesystem::path target = destination / file.relative;
    std::error_code ec;
    std::filesystem::create_directories(target.parent_path(), ec);
    if (ec) {
        if (error) *error = "cannot create " + PathToUtf8(target.parent_path()) + ": " + ec.message();
        return false;
    }
    std::ofstream output(target, std::ios::binary | std::ios::trunc);
    if (!output) {
        if (error) *error = "cannot copy " + PathToUtf8(file.relative);
        return false;
    }
    bool cancelled = false;
    bool write_failed = false;
    const bool read = file.source.Visit([&](const uint8_t* data, size_t size) {
        if (cancel && cancel()) {
            cancelled = true;
            return false;
        }
        output.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
        if (!output) {
            write_failed = true;
            return false;
        }
        *done += static_cast<long long>(size);
        if (progress) progress(*done, total, PathToUtf8(file.relative));
        return true;
    });
    if (cancelled) {
        if (error) *error = "cancelled";
        return false;
    }
    if (write_failed) {
        if (error) *error = "cannot write " + PathToUtf8(target);
        return false;
    }
    if (!read) {
        if (error) *error = "cannot read " + PathToUtf8(file.relative);
        return false;
    }
    output.close();
    if (!output) {
        if (error) *error = "cannot finish " + PathToUtf8(target);
        return false;
    }
    return true;
}

bool CopyPreserved(const std::filesystem::path& from, const std::filesystem::path& to, std::string* error) {
    std::error_code ec;
    if (!std::filesystem::exists(from, ec)) return true;
    std::filesystem::create_directories(to.parent_path(), ec);
    if (ec) {
        if (error) *error = ec.message();
        return false;
    }
    if (std::filesystem::is_directory(from, ec)) {
        std::filesystem::copy(from, to, std::filesystem::copy_options::recursive |
                                             std::filesystem::copy_options::overwrite_existing, ec);
    } else {
        std::filesystem::copy_file(from, to, std::filesystem::copy_options::overwrite_existing, ec);
    }
    if (ec) {
        if (error) *error = "cannot preserve " + PathToUtf8(from) + ": " + ec.message();
        return false;
    }
    return true;
}

bool PreserveUserData(const std::filesystem::path& destination, const std::filesystem::path& staging,
                      std::string* error) {
    std::error_code ec;
    if (!std::filesystem::is_directory(destination, ec)) return true;
    if (!CopyPreserved(destination / L"savegame", staging / L"savegame", error)) return false;
    if (!CopyPreserved(destination / L"CONFIG", staging / L"CONFIG", error)) return false;
    for (const auto& entry : std::filesystem::directory_iterator(destination, ec)) {
        if (ec) {
            if (error) *error = ec.message();
            return false;
        }
        if (!entry.is_regular_file(ec)) continue;
        std::string name = PathToUtf8(entry.path().filename());
        std::string lower = name;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (lower.size() >= 4 && (lower.compare(lower.size() - 4, 4, ".sav") == 0 ||
                                  lower.compare(lower.size() - 4, 4, ".dat") == 0)) {
            if (!CopyPreserved(entry.path(), staging / entry.path().filename(), error)) return false;
        }
    }
    return true;
}

bool SafeRemove(const std::filesystem::path& path, const std::filesystem::path& root) {
    if (!IsSafeRemovalTarget(path, root)) return false;
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
    return !ec;
}

}

bool BuildImportPlan(const InstallRoots& roots, ImportPlan* plan, std::string* error) {
    if (!plan) return false;
    *plan = {};
    InstallCheck check = ValidateRoots(roots);
    if (!check.ok) {
        if (error) *error = check.error.empty() ? "the installation is incomplete" : check.error;
        return false;
    }
    plan->version_id = check.version_id;
    plan->version_name = check.version_name;
    plan->exe_sha256 = check.exe_sha256;
    plan->original_version = check.version_number;
    plan->prepared_version = check.prepared_version;
    plan->patch_needed = check.patch_needed;
    plan->cd_from_image = check.cd_from_image;
    plan->hd_from_cd = check.hd_from_cd;
    plan->scripts_derived = check.scripts_derived;
    const GameVersion* version = FindVersion(check.version_id);

    SourceSet sources(roots);
    std::set<std::string> planned;
    const auto add = [&](const std::filesystem::path& relative, const SourceFile& file) {
        if (!file.found || !planned.insert(Lower(relative.generic_string())).second) return false;
        plan->total_bytes += file.size;
        plan->files.push_back({file, relative});
        return true;
    };
    const auto add_tree = [&](const std::string& folder, bool required) {
        std::vector<SourceEntry> entries;
        std::string listed_error;
        if (!sources.List(folder, &entries, &listed_error)) {
            if (required && error) *error = listed_error;
            return !required;
        }
        for (const SourceEntry& entry : entries) {
            if (folder == "CD/DATA" && Lower(PathToUtf8(entry.relative.filename())) == "sk.exe") continue;
            add(entry.relative, entry.file);
        }
        return true;
    };

    SourceFile config = sources.Find("CONFIG");
    if (check.hd_from_cd && version) {
        const std::string text = InstallerConfig(version->captions);
        config.bytes = std::make_shared<const std::vector<uint8_t>>(text.begin(), text.end());
        config.size = static_cast<long long>(text.size());
    }
    const std::filesystem::path exe = PathFromUtf8(check.exe);
    if (!add(exe, sources.Find(check.exe)) || !add(L"CONFIG", config)) {
        if (error) *error = "the selected installation is missing " + check.exe + " or CONFIG";
        return false;
    }
    // The 1.2 code reads a loose PATCH\<script> before the one in its group: only the 1.2 scripts the groups lack go there.
    if (version) {
        for (const ScriptCheck& script : CheckScriptFixes(*version, &sources)) {
            if (script.state == ScriptState::kUnknown) {
                if (error) *error = script.error;
                return false;
            }
            if (script.state != ScriptState::kCurrent) add(PathFromUtf8(script.fix->patch_path()), script.file);
        }
    }
    return add_tree("DATA", true) && add_tree("CD/DATA", true) && add_tree("CD/MOVIES", true);
}

bool BuildImportPlan(const std::filesystem::path& source, ImportPlan* plan, std::string* error) {
    return BuildImportPlan(RootsOf(source), plan, error);
}

ImportResult ImportGame(const ImportOptions& options, const ImportProgress& progress,
                        const std::function<bool()>& cancel) {
    ImportResult result;
    std::string error;
    ImportPlan plan;
    InstallRoots roots{options.source, options.cd_root.empty() && !options.cd_only ? RootsOf(options.source).cd : options.cd_root};
    roots.disc = options.disc;
    roots.patch = options.patch;
    roots.cd_only = options.cd_only;
    if (!BuildImportPlan(roots, &plan, &error)) {
        result.error = error;
        return result;
    }
    std::filesystem::path destination = Absolute(options.destination);
    std::filesystem::path staging_root = options.staging_root.empty() ? StagingRoot() : options.staging_root;
    if (destination.empty() || destination == destination.root_path() ||
        staging_root.empty() || staging_root == staging_root.root_path()) {
        result.error = "invalid import destination";
        return result;
    }
    // The destination and its .old backup are replaced and deleted: an original in either would be lost.
    std::filesystem::path previous = destination;
    previous += ".old";
    for (const std::filesystem::path& input : {options.source, roots.cd, roots.disc, roots.patch}) {
        if (!input.empty() && (IsWithin(input, destination) || IsWithin(input, previous))) {
            result.error = "the folder to import is inside the folder the import replaces: " + PathToUtf8(input);
            return result;
        }
    }
    if (!EnsureDirectory(staging_root, &error)) {
        result.error = error;
        return result;
    }
    std::ostringstream staging_name;
    staging_name << "install-" << std::hex << std::chrono::steady_clock::now().time_since_epoch().count();
    std::filesystem::path staging = staging_root / staging_name.str();
    if (!EnsureDirectory(staging, &error)) {
        result.error = error;
        return result;
    }

    long long done = 0;
    bool ok = true;
    for (const auto& file : plan.files) {
        if (cancel && cancel()) {
            result.cancelled = true;
            ok = false;
            break;
        }
        if (!CopyFile(file, staging, &done, plan.total_bytes, progress, cancel, &error)) {
            ok = false;
            if (error == "cancelled") result.cancelled = true;
            break;
        }
    }
    if (!ok) {
        SafeRemove(staging, staging_root);
        result.error = error.empty() ? "import failed" : error;
        return result;
    }

    if (options.preserve_user_data && !PreserveUserData(destination, staging, &error)) {
        SafeRemove(staging, staging_root);
        result.error = error;
        return result;
    }

    IniFile manifest;
    manifest.Set("install", "version", plan.version_id);
    manifest.Set("install", "name", plan.version_name);
    manifest.Set("install", "original_version", plan.original_version);
    manifest.Set("install", "prepared_version", plan.prepared_version);
    manifest.Set("install", "official_patch_added", plan.patch_needed ? "1" : "0");
    manifest.Set("install", "cd_from_image", plan.cd_from_image ? "1" : "0");
    manifest.Set("install", "hd_from_cd", plan.hd_from_cd ? "1" : "0");
    std::string derived;
    for (const std::string& name : plan.scripts_derived) derived += (derived.empty() ? "" : "|") + name;
    manifest.Set("install", "scripts_derived", derived);
    manifest.Set("install", "exe_sha256", plan.exe_sha256);
    manifest.Set("install", "files", std::to_string(plan.files.size()));
    manifest.Set("install", "bytes", std::to_string(plan.total_bytes));
    manifest.Set("install", "installed_at", IsoTime());
    if (!manifest.Save(staging / L"install.ini", &error)) {
        SafeRemove(staging, staging_root);
        result.error = error;
        return result;
    }

    InstallCheck staged = ValidateSource(staging);
    if (!staged.ok) {
        SafeRemove(staging, staging_root);
        result.error = "the imported files failed validation: " + staged.error;
        return result;
    }

    std::error_code ec;
    std::filesystem::path backup;
    if (std::filesystem::exists(destination, ec)) {
        backup = destination;
        backup += ".old";
        if (!IsSafeRemovalTarget(backup, destination.parent_path())) {
            SafeRemove(staging, staging_root);
            result.error = "refusing to replace an unsafe backup path";
            return result;
        }
        std::filesystem::remove_all(backup, ec);
        std::filesystem::rename(destination, backup, ec);
        if (ec) {
            SafeRemove(staging, staging_root);
            result.error = "cannot replace the existing installation: " + ec.message();
            return result;
        }
    }
    std::filesystem::create_directories(destination.parent_path(), ec);
    std::filesystem::rename(staging, destination, ec);
    if (ec) {
        if (!backup.empty()) {
            std::error_code restore;
            std::filesystem::rename(backup, destination, restore);
        }
        SafeRemove(staging, staging_root);
        result.error = "cannot commit the installation: " + ec.message();
        return result;
    }
    if (!backup.empty()) std::filesystem::remove_all(backup, ec);

    result.ok = true;
    result.version_id = plan.version_id;
    result.version_name = plan.version_name;
    result.original_version = plan.original_version;
    result.prepared_version = plan.prepared_version;
    result.patch_applied = plan.patch_needed;
    result.cd_extracted = plan.cd_from_image;
    result.hd_from_cd = plan.hd_from_cd;
    result.scripts_derived = plan.scripts_derived;
    result.files = static_cast<long long>(plan.files.size());
    result.bytes = plan.total_bytes;
    result.installed_path = destination;
    Log().Info("import: " + std::to_string(result.files) + " files, " + std::to_string(result.bytes) +
               " bytes, version " + result.version_id);
    return result;
}

}
