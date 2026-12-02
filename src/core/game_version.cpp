#include "core/game_version.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <system_error>

#include "core/game_versions_data.h"
#include "core/ini.h"
#include "core/paths.h"
#include "core/sha256.h"

namespace sk {
namespace {

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::vector<std::string> Split(const std::string& text, char separator) {
    std::vector<std::string> out;
    std::istringstream stream(text);
    std::string item;
    while (std::getline(stream, item, separator)) {
        if (!item.empty()) out.push_back(item);
    }
    return out;
}

std::filesystem::path RelativePath(const std::string& text) {
    std::string normalized = text;
    std::replace(normalized.begin(), normalized.end(), '/', '\\');
    return PathFromUtf8(normalized);
}

std::vector<GameVersion> ParseVersions(const std::string& text) {
    std::vector<GameVersion> versions;
    IniFile ini;
    ini.LoadText(text);
    for (const std::string& id : ini.Sections()) {
        GameVersion version;
        version.id = id;
        version.name = ini.Get(id, "name");
        if (version.name.empty()) continue;
        version.source = ini.Get(id, "source");
        version.edition = ini.Get(id, "edition", version.source);
        version.version = ini.Get(id, "version");
        version.supported = ini.GetBool(id, "supported", true);
        version.note = ini.Get(id, "note");
        version.text_language = ini.Get(id, "text_language");
        version.voice_language = ini.Get(id, "voice_language");
        version.language = ini.Get(id, "language");
        version.game_id = ini.Get(id, "game_id");
        version.build_id = ini.Get(id, "build_id");
        version.exe = ini.Get(id, "exe", "SK.EXE");
        version.exe_size = std::stoll(ini.Get(id, "exe_size", "0"));
        version.exe_sha256 = Lower(ini.Get(id, "exe_sha256"));
        version.required = Split(ini.Get(id, "required"), '|');
        for (const std::string& entry : Split(ini.Get(id, "key_files"), ';')) {
            auto fields = Split(entry, '|');
            if (fields.size() < 2) continue;
            KeyFile file;
            file.relative_path = fields[0];
            try {
                file.size = std::stoll(fields[1]);
            } catch (...) {
                continue;
            }
            if (fields.size() > 2) file.sha256 = Lower(fields[2]);
            version.key_files.push_back(std::move(file));
        }
        versions.push_back(std::move(version));
    }
    return versions;
}

bool FileSize(const std::filesystem::path& path, long long* size) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return false;
    *size = static_cast<long long>(std::filesystem::file_size(path, ec));
    return !ec;
}

}

const std::vector<GameVersion>& KnownVersions() {
    static std::vector<GameVersion> versions = [] {
        std::vector<GameVersion> result = ParseVersions(kGameVersionsIni);
        if (const char* extra = std::getenv("STONEKEEP_VERSIONS_FILE")) {
            IniFile file;
            std::string error;
            if (file.Load(PathFromUtf8(extra), &error)) {
                std::ifstream stream(PathFromUtf8(extra));
                std::stringstream text;
                text << stream.rdbuf();
                std::vector<GameVersion> more = ParseVersions(text.str());
                result.insert(result.end(), more.begin(), more.end());
            }
        }
        return result;
    }();
    return versions;
}

const GameVersion* FindVersion(const std::string& id) {
    for (const auto& version : KnownVersions()) {
        if (version.id == id) return &version;
    }
    return nullptr;
}

const GameVersion* IdentifyExecutable(const std::filesystem::path& executable, std::string* actual_sha256,
                                      std::string* error) {
    long long size = 0;
    if (!FileSize(executable, &size)) {
        if (error) *error = "cannot read " + PathToUtf8(executable);
        return nullptr;
    }
    std::string hash;
    if (!Sha256File(executable, &hash, error)) return nullptr;
    if (actual_sha256) *actual_sha256 = hash;
    for (const auto& version : KnownVersions()) {
        if (version.exe_size == size && version.exe_sha256 == Lower(hash)) return &version;
    }
    if (error) {
        *error = "unsupported Stonekeep executable (SHA-256 " + hash + ", " + std::to_string(size) + " bytes)";
    }
    return nullptr;
}

std::string VersionLabel(const GameVersion& version) {
    return version.version.empty() ? version.name : version.name + " v" + version.version;
}

namespace {

void Describe(const GameVersion& version, InstallCheck* check) {
    check->version_id = version.id;
    check->version_name = VersionLabel(version);
    check->version_number = version.version;
    check->edition = version.edition;
    check->text_language = version.text_language;
    check->voice_language = version.voice_language;
    check->exe = version.exe;
}

// The version's required and key files, against `source`.
void CheckFiles(const GameVersion& version, const std::filesystem::path& source, InstallCheck* check) {
    std::string error;
    for (const std::string& required : version.required) {
        std::error_code ec;
        if (!std::filesystem::exists(source / RelativePath(required), ec)) check->missing.push_back(required);
    }
    for (const auto& file : version.key_files) {
        std::filesystem::path path = source / RelativePath(file.relative_path);
        long long size = 0;
        if (!FileSize(path, &size)) {
            if (std::find(check->missing.begin(), check->missing.end(), file.relative_path) == check->missing.end())
                check->missing.push_back(file.relative_path);
            continue;
        }
        if (file.size > 0 && size != file.size) {
            check->missing.push_back(file.relative_path);
            check->error = "a required file has an unexpected size: " + file.relative_path;
            continue;
        }
        if (!file.sha256.empty()) {
            std::string actual;
            if (!Sha256File(path, &actual, &error) || Lower(actual) != file.sha256) {
                check->missing.push_back(file.relative_path);
                check->error = "a required file failed its fingerprint: " + file.relative_path;
            }
        }
    }
    if (!check->missing.empty() && check->error.empty()) check->error = "the installation is incomplete";
    check->ok = check->missing.empty();
}

} // namespace

// Every catalog entry names where its executable sits (SK.EXE, or PATCH/SK_V12.EXE in the GOG releases that play the
// English 1.2 executable over their own data). Entries sharing an executable are told apart by their data: the first
// supported one whose files all match is the installation.
InstallCheck ValidateSource(const std::filesystem::path& source) {
    InstallCheck check;
    std::error_code ec;
    if (!std::filesystem::is_directory(source, ec)) {
        check.error = "the selected folder does not exist";
        return check;
    }
    std::map<std::string, std::string> hashes;
    const auto matches = [&](const GameVersion& version) {
        const std::filesystem::path exe = source / RelativePath(version.exe);
        long long size = 0;
        if (!FileSize(exe, &size) || size != version.exe_size) return false;
        auto [it, fresh] = hashes.try_emplace(version.exe);
        if (fresh && !Sha256File(exe, &it->second, nullptr)) it->second.clear();
        return Lower(it->second) == version.exe_sha256;
    };
    std::vector<const GameVersion*> supported, identified;
    for (const auto& version : KnownVersions()) {
        if (!matches(version)) continue;
        (version.supported ? supported : identified).push_back(&version);
    }
    InstallCheck first_failure;
    for (const GameVersion* version : supported) {
        InstallCheck candidate;
        Describe(*version, &candidate);
        candidate.exe_sha256 = hashes[version->exe];
        CheckFiles(*version, source, &candidate);
        if (candidate.ok) return candidate;
        if (first_failure.version_id.empty()) first_failure = candidate;
    }
    if (supported.size() == 1) return first_failure;
    if (supported.size() > 1) {
        first_failure.error = "the " + supported.front()->exe + " executable is supported, but the data matches none of "
                              "the releases that use it (" + first_failure.error + ")";
        return first_failure;
    }
    if (!identified.empty()) {
        Describe(*identified.front(), &check);
        check.exe_sha256 = hashes[identified.front()->exe];
        check.error = VersionLabel(*identified.front()) + " identified: " + identified.front()->note;
        return check;
    }
    std::string error;
    std::string hash;
    if (!IdentifyExecutable(source / L"SK.EXE", &hash, &error)) {
        check.exe_sha256 = hash;
        check.error = error;
    }
    return check;
}

InstallCheck ValidateInstalled(const std::filesystem::path& install_dir) {
    InstallCheck check = ValidateSource(install_dir);
    if (!check.ok) return check;
    IniFile manifest;
    std::string error;
    if (manifest.Load(install_dir / L"install.ini", &error)) {
        std::string expected = manifest.Get("install", "version");
        if (!expected.empty() && expected != check.version_id) {
            check.ok = false;
            check.error = "the installed version does not match its manifest";
        }
    }
    return check;
}

}
