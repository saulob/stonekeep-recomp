#include "core/install.h"

#include <array>
#include <cctype>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <system_error>

#include "core/ini.h"
#include "core/log.h"
#include "core/paths.h"

namespace sk {
namespace {

constexpr size_t kCopyBuffer = 1 << 16;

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

bool AddTree(const std::filesystem::path& source_root, const std::filesystem::path& relative_root,
             ImportPlan* plan, std::string* error) {
    std::error_code ec;
    std::filesystem::path root = source_root / relative_root;
    if (!std::filesystem::is_directory(root, ec)) {
        if (error) *error = "missing folder: " + PathToUtf8(relative_root);
        return false;
    }
    for (std::filesystem::recursive_directory_iterator it(root, ec), end; it != end; it.increment(ec)) {
        if (ec) {
            if (error) *error = ec.message();
            return false;
        }
        if (!it->is_regular_file(ec)) continue;
        std::filesystem::path relative = relative_root / std::filesystem::relative(it->path(), root, ec);
        if (ec) {
            if (error) *error = ec.message();
            return false;
        }
        std::string name = PathToUtf8(relative.filename());
        for (char& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (relative_root == std::filesystem::path(L"CD/DATA") && name == "SK.EXE") continue;
        ImportFile file;
        file.source = it->path();
        file.relative = relative;
        plan->total_bytes += static_cast<long long>(it->file_size(ec));
        if (ec) {
            if (error) *error = ec.message();
            return false;
        }
        plan->files.push_back(std::move(file));
    }
    return true;
}

bool CopyFile(const ImportFile& file, const std::filesystem::path& destination,
              long long* done, long long total, const ImportProgress& progress,
              const std::function<bool()>& cancel, std::string* error) {
    std::filesystem::path target = destination / file.relative;
    std::error_code ec;
    std::filesystem::create_directories(target.parent_path(), ec);
    if (ec) {
        if (error) *error = "cannot create " + PathToUtf8(target.parent_path()) + ": " + ec.message();
        return false;
    }
    std::ifstream input(file.source, std::ios::binary);
    std::ofstream output(target, std::ios::binary | std::ios::trunc);
    if (!input || !output) {
        if (error) *error = "cannot copy " + PathToUtf8(file.relative);
        return false;
    }
    std::array<char, kCopyBuffer> buffer{};
    while (input) {
        if (cancel && cancel()) {
            if (error) *error = "cancelled";
            return false;
        }
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        std::streamsize got = input.gcount();
        if (got > 0) {
            output.write(buffer.data(), got);
            if (!output) {
                if (error) *error = "cannot write " + PathToUtf8(target);
                return false;
            }
            *done += got;
            if (progress) progress(*done, total, PathToUtf8(file.relative));
        }
    }
    if (!input.eof()) {
        if (error) *error = "cannot read " + PathToUtf8(file.source);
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

bool BuildImportPlan(const std::filesystem::path& source, ImportPlan* plan, std::string* error) {
    if (!plan) return false;
    *plan = {};
    InstallCheck check = ValidateSource(source);
    if (!check.ok) {
        if (error) *error = check.error.empty() ? "the installation is incomplete" : check.error;
        return false;
    }
    plan->version_id = check.version_id;
    plan->version_name = check.version_name;
    plan->exe_sha256 = check.exe_sha256;

    const auto add_file = [&](const std::filesystem::path& relative) {
        std::filesystem::path path = source / relative;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec)) return false;
        ImportFile file;
        file.source = path;
        file.relative = relative;
        plan->total_bytes += static_cast<long long>(std::filesystem::file_size(path, ec));
        if (ec) return false;
        plan->files.push_back(std::move(file));
        return true;
    };

    const std::filesystem::path exe = PathFromUtf8(check.exe);
    if (!add_file(exe) || !add_file(L"CONFIG")) {
        if (error) *error = "the selected installation is missing " + check.exe + " or CONFIG";
        return false;
    }
    // The 1.2 executable reads its script fixes from the PATCH folder (WAHOOKA.S02, DOMBUR.S10).
    std::error_code ec;
    if (exe.has_parent_path() && std::filesystem::is_directory(source / L"PATCH", ec)) {
        ImportPlan patch;
        if (!AddTree(source, L"PATCH", &patch, error)) return false;
        for (auto& file : patch.files) {
            if (file.relative == exe) continue;
            plan->total_bytes += static_cast<long long>(std::filesystem::file_size(file.source, ec));
            plan->files.push_back(std::move(file));
        }
    }
    if (!AddTree(source, L"DATA", plan, error)) return false;
    if (!AddTree(source, std::filesystem::path(L"CD") / L"DATA", plan, error)) return false;
    if (!AddTree(source, std::filesystem::path(L"CD") / L"MOVIES", plan, error)) return false;
    return true;
}

ImportResult ImportGame(const ImportOptions& options, const ImportProgress& progress,
                        const std::function<bool()>& cancel) {
    ImportResult result;
    std::string error;
    ImportPlan plan;
    if (!BuildImportPlan(options.source, &plan, &error)) {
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
    result.files = static_cast<long long>(plan.files.size());
    result.bytes = plan.total_bytes;
    result.installed_path = destination;
    Log().Info("import: " + std::to_string(result.files) + " files, " + std::to_string(result.bytes) +
               " bytes, version " + result.version_id);
    return result;
}

}
