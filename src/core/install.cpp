#include "core/install.h"

#include <cctype>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>
#include <thread>
#include <vector>
#include <system_error>

#include "core/cd_install.h"
#include "core/discovery.h"
#include "core/file_lock.h"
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

bool CanReplaceTree(const std::filesystem::path& destination) {
    std::error_code ec;
    if (!std::filesystem::exists(destination, ec)) return !ec;
    if (!std::filesystem::is_directory(destination, ec)) return false;
    for (std::filesystem::recursive_directory_iterator it(destination, ec), end; !ec && it != end; it.increment(ec)) {
        const auto name = Lower(PathToUtf8(it->path().filename()));
        if (name == ".git" || name == ".claude" || HasLinkComponent(it->path())) return false;
        if (!it->is_regular_file(ec) && !it->is_directory(ec)) return false;
    }
    return !ec;
}

bool CopyPreserved(const std::filesystem::path& from, const std::filesystem::path& to, std::string* error) {
    std::error_code ec;
    if (!std::filesystem::exists(from, ec)) {
        if (ec && error) *error = ec.message();
        return !ec;
    }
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
    for (std::filesystem::directory_iterator it(destination, ec), end; !ec && it != end; it.increment(ec)) {
        const auto& entry = *it;
        if (!entry.is_regular_file(ec)) {
            if (ec) break;
            continue;
        }
        std::string name = PathToUtf8(entry.path().filename());
        std::string lower = name;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (lower.size() >= 4 && (lower.compare(lower.size() - 4, 4, ".sav") == 0 ||
                                  lower.compare(lower.size() - 4, 4, ".dat") == 0)) {
            if (!CopyPreserved(entry.path(), staging / entry.path().filename(), error)) return false;
        }
    }
    if (ec && error) *error = ec.message();
    return !ec;
}

bool SafeRemove(const std::filesystem::path& path, const std::filesystem::path& root) {
    if (HasLinkComponent(path) || !IsSafeRemovalTarget(path, root)) return false;
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
    return !ec;
}

constexpr const char* kKept = "Close any program that is using the game folder and try again. Your current installation was kept.";
constexpr const char* kInBackup =
    "Your previous installation could not be put back automatically; it was kept in the folder with the same name ending in .old.";

constexpr const char* kImportBusy = "Another import or reinstallation is running. Wait for it to finish, then try again.";
constexpr const char* kLockUnavailable = "The import cannot be started because its lock could not be taken. Check that the game folder can be written to.";
constexpr const char* kGameInUse = "The game is running. Close it before importing.";

constexpr const char* kUnverified =
    "The current installation could not be verified, so the backup of an earlier import was kept in the folder with the same name ending in .old.";

bool IsBusy(const std::error_code& ec) {
#ifdef _WIN32
    return ec.value() == 5 || ec.value() == 32 || ec.value() == 33 || ec == std::errc::permission_denied;  // Win32 access denied, sharing and lock violations
#else
    return ec == std::errc::device_or_resource_busy || ec == std::errc::text_file_busy;
#endif
}

void Pause(const ImportOptions& options) {
    if (options.rename_pause_ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(options.rename_pause_ms));
}

std::error_code Move(const ImportOptions& options, const std::filesystem::path& from, const std::filesystem::path& to, int* attempts) {
    std::error_code ec;
    for (int attempt = 1;; ++attempt) {
        ec.clear();
        if (options.rename) ec = options.rename(from, to);
        else std::filesystem::rename(from, to, ec);
        *attempts = attempt;
        if (!ec || !IsBusy(ec) || attempt >= options.rename_attempts) return ec;
        Pause(options);
    }
}

bool RemoveBackup(const ImportOptions& options, const std::filesystem::path& path, const std::filesystem::path& root) {
    if (HasLinkComponent(path) || !IsSafeRemovalTarget(path, root)) return false;
    std::error_code ec;
    for (int attempt = 1;; ++attempt) {
        if (SafeRemove(path, root) || !std::filesystem::exists(path, ec)) return true;
        if (attempt >= options.rename_attempts) return false;
        Pause(options);
    }
}

std::string Reason(const std::error_code& ec) {
    std::string text = ec.message();
    while (!text.empty() && (text.back() == '.' || text.back() == ' ')) text.pop_back();
    return text;
}

void Fail(ImportResult* result, const char* step, const char* operation, const std::filesystem::path& from,
          const std::filesystem::path& to, const std::error_code& ec, int attempts, std::string error,
          const std::string& rollback, const std::string& previous) {
    result->error = std::move(error);
    result->transaction = std::string("step=") + step + " operation=" + operation + " native_error=" + std::to_string(ec.value()) +
                          " (" + ec.category().name() + ": " + ec.message() + ") attempts=" + std::to_string(attempts) +
                          " from=" + PathToUtf8(from) + " to=" + PathToUtf8(to) + " rollback=" + rollback + " previous=" + previous;
    Log().Error("import transaction failed: " + result->transaction);
}

// An import that stopped between its two renames left the installation in `previous`; one whose cleanup failed left an
// older copy beside the new installation.
bool SettleBackup(const ImportOptions& options, const std::filesystem::path& destination, const std::filesystem::path& previous,
                  ImportResult* result) {
    std::error_code ec;
    if (!std::filesystem::exists(previous, ec)) {
        if (ec) result->error = "cannot read " + PathToUtf8(previous) + ": " + ec.message();
        return !ec;
    }
    int attempts = 0;
    if (!std::filesystem::exists(destination, ec)) {
        ec = Move(options, previous, destination, &attempts);
        if (ec) {
            Fail(result, "recover", "rename", previous, destination, ec, attempts,
                 "cannot restore the installation of an interrupted import: " + Reason(ec) + ". " + kInBackup, "failed", "kept-in-backup");
            return false;
        }
        Log().Warn("import transaction: the installation of an interrupted import was restored from " + PathToUtf8(previous));
        return true;
    }
    if (!ValidateInstalled(destination).ok) {
        Fail(result, "cleanup", "verify", previous, destination, {}, 0,
             std::string("cannot remove the backup of an earlier import. ") + kUnverified, "none", "kept-in-backup");
        return false;
    }
    if (!RemoveBackup(options, previous, destination.parent_path())) {
        Fail(result, "cleanup", "remove", previous, {}, std::make_error_code(std::errc::device_or_resource_busy), options.rename_attempts,
             std::string("cannot remove the backup of an earlier import. ") + kKept, "none", "kept");
        return false;
    }
    Log().Warn("import transaction: removed the backup an earlier import left beside " + PathToUtf8(destination));
    return true;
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
    plan->original_cd = check.original_cd;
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
    const auto leaf = options.destination.filename();
    if (leaf.empty() || leaf == "." || leaf == ".." || destination.empty() || destination == destination.root_path() ||
        staging_root.empty() || staging_root == staging_root.root_path() ||
        IsWithin(std::filesystem::current_path(), destination) ||
        HasLinkComponent(options.destination) || HasLinkComponent(staging_root) ||
        !IsSafeRemovalTarget(destination, destination.parent_path())) {
        result.error = "invalid import destination";
        return result;
    }
    for (const auto& part : destination) {
        const auto name = Lower(PathToUtf8(part));
        if (name == ".git" || name == ".claude") {
            result.error = "invalid import destination";
            return result;
        }
    }
    std::filesystem::path previous = destination;
    previous += ".old";
    if (HasLinkComponent(previous) || Absolute(staging_root) == destination || Absolute(staging_root) == previous ||
        IsWithin(staging_root, destination) || IsWithin(staging_root, previous) ||
        IsPathInside(staging_root, destination) || IsPathInside(staging_root, previous)) {
        result.error = "invalid import destination";
        return result;
    }
    const auto image = roots.disc.empty() ? nullptr : DiscImage::Open(roots.disc, &error);
    if (!roots.disc.empty() && !image) {
        result.error = error;
        return result;
    }
    const auto original = options.media ? options.media->original : std::filesystem::path();
    const auto companion = image ? image->path() : std::filesystem::path();
    for (const std::filesystem::path& input : {options.source, roots.cd, roots.disc, roots.patch, original, companion}) {
        if (input.empty()) continue;
        if (IsWithin(input, destination) || IsWithin(input, previous)) {
            result.error = "the folder to import is inside the folder the import replaces: " + PathToUtf8(input);
            return result;
        }
        if (HasLinkComponent(input) || IsWithin(destination, input) || IsWithin(previous, input) ||
            IsWithin(staging_root, input)) {
            result.error = "Cannot replace game files inside an original installation.";
            return result;
        }
    }
    const FileLock lock(destination.parent_path() / "import.lock");
    if (!lock.held()) {
        result.busy = lock.busy();
        result.error = lock.busy() ? kImportBusy : kLockUnavailable;
        Log().Warn(std::string("import refused: ") + (lock.busy() ? "the import lock is held by another process" : "the import lock cannot be taken") +
                   " (" + PathToUtf8(destination.parent_path() / "import.lock") + ")");
        return result;
    }
    if (options.game_running && options.game_running()) {
        result.error = kGameInUse;
        return result;
    }
    if (!SettleBackup(options, destination, previous, &result)) return result;
    if (!EnsureDirectory(staging_root, &error)) {
        result.error = error;
        return result;
    }
    std::ostringstream staging_name;
    staging_name << "install-" << std::hex << std::chrono::steady_clock::now().time_since_epoch().count();
    std::filesystem::path staging = staging_root / staging_name.str();
    std::error_code ec;
    if (!std::filesystem::create_directory(staging, ec) || HasLinkComponent(staging) || !IsSafeRemovalTarget(staging, staging_root)) {
        result.error = "Cannot create a private temporary folder for import.";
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

    if (!CanReplaceTree(destination)) {
        SafeRemove(staging, staging_root);
        result.error = "invalid import destination";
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
    manifest.Set("install", "original_cd", plan.original_cd ? "1" : "0");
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
    if (!staged.ok || staged.version_id != plan.version_id || (cancel && cancel())) {
        SafeRemove(staging, staging_root);
        result.cancelled = staged.ok && staged.version_id == plan.version_id;
        result.error = result.cancelled ? "cancelled" : "the imported files failed validation: " + staged.error;
        return result;
    }

    std::filesystem::path backup;
    int attempts = 0;
    if (std::filesystem::exists(destination, ec)) {
        backup = previous;
        if (HasLinkComponent(destination) || HasLinkComponent(backup) || std::filesystem::exists(backup, ec) ||
            ec || !IsSafeRemovalTarget(backup, destination.parent_path())) {
            SafeRemove(staging, staging_root);
            result.error = "refusing to replace an unsafe backup path";
            return result;
        }
        ec = Move(options, destination, backup, &attempts);
        if (ec) {
            SafeRemove(staging, staging_root);
            Fail(&result, "backup", "rename", destination, backup, ec, attempts,
                 "cannot replace the existing installation: " + Reason(ec) + ". " + kKept, "none", "kept");
            return result;
        }
    }
    const char* failed_operation = "create_directories";
    std::filesystem::path failed_to = destination.parent_path();
    attempts = 0;
    std::filesystem::create_directories(destination.parent_path(), ec);
    if (!ec) {
        failed_operation = "rename";
        failed_to = destination;
        ec = Move(options, staging, destination, &attempts);
    }
    if (ec) {
        std::string rollback = "none";
        std::string state = "missing";
        std::string advice = ".";
        if (!backup.empty()) {
            int restore_attempts = 0;
            const std::error_code restore = Move(options, backup, destination, &restore_attempts);
            rollback = restore ? "failed (" + restore.message() + ")" : "restored";
            state = restore ? "kept-in-backup" : "kept";
            advice = std::string(". ") + (restore ? kInBackup : kKept);
        }
        SafeRemove(staging, staging_root);
        Fail(&result, "commit", failed_operation, staging, failed_to, ec, attempts,
             "cannot commit the installation: " + Reason(ec) + advice, rollback, state);
        return result;
    }
    if (!backup.empty() && !RemoveBackup(options, backup, destination.parent_path()))
        Log().Warn("import transaction: the backup " + PathToUtf8(backup) + " could not be removed; the next import removes it");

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
