#include "core/game_version.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <system_error>

#include "core/game_versions_data.h"
#include "core/ini.h"
#include "core/paths.h"
#include "core/sha256.h"
#include "core/source_files.h"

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
        version.prepared_version = ini.Get(id, "prepared_version", version.version);
        version.official_patch = ini.GetBool(id, "official_patch", false);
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
    check->prepared_version = version.prepared_version;
    check->edition = version.edition;
    check->text_language = version.text_language;
    check->voice_language = version.voice_language;
    check->exe = version.exe;
}

bool HasPrefixNoCase(const std::string& text, const char* prefix) {
    const std::string head = Lower(text.substr(0, std::strlen(prefix)));
    return head == prefix;
}

struct FileReport {
    std::vector<std::string> missing, differs;
    int matched = 0;
    int matched_on_disk = 0;  // of `matched`, the files that are in the installation itself
    std::string error;
};

FileReport CheckFiles(const GameVersion& version, SourceSet* sources) {
    FileReport report;
    const auto add = [](std::vector<std::string>* list, const std::string& name) {
        if (std::find(list->begin(), list->end(), name) == list->end()) list->push_back(name);
    };
    for (const std::string& required : version.required) {
        if (!sources->Exists(required)) add(&report.missing, required);
    }
    for (const auto& file : version.key_files) {
        const SourceFile found = sources->Find(file.relative_path);
        if (!found.found) {
            add(&report.missing, file.relative_path);
            continue;
        }
        if ((file.size > 0 && found.size != file.size) ||
            (!file.sha256.empty() && sources->Hash(file.relative_path) != file.sha256)) {
            add(&report.differs, file.relative_path);
            continue;
        }
        ++report.matched;
        if (found.OnDisk()) ++report.matched_on_disk;
    }
    return report;
}

std::vector<std::string> Common(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    std::vector<std::string> out;
    for (const std::string& item : a)
        if (std::find(b.begin(), b.end(), item) != b.end()) out.push_back(item);
    return out;
}

std::string Join(const std::vector<std::string>& items, size_t limit) {
    std::string out;
    for (size_t i = 0; i < items.size() && i < limit; ++i) out += (i ? ", " : "") + items[i];
    if (items.size() > limit) out += " and " + std::to_string(items.size() - limit) + " more";
    return out;
}

} // namespace

std::filesystem::path ResolveNoCase(const std::filesystem::path& base, const std::string& relative) {
    std::filesystem::path current = base;
    size_t begin = 0;
    while (begin <= relative.size()) {
        size_t end = relative.find_first_of("/\\", begin);
        if (end == std::string::npos) end = relative.size();
        if (end > begin) {
            const std::string part = relative.substr(begin, end - begin);
            std::error_code ec;
            std::filesystem::path exact = current / PathFromUtf8(part);
            if (std::filesystem::exists(exact, ec)) {
                current = std::move(exact);
            } else {
                std::filesystem::path found = std::move(exact);
                for (std::filesystem::directory_iterator it(current, ec), last; !ec && it != last; it.increment(ec)) {
                    if (Lower(PathToUtf8(it->path().filename())) == Lower(part)) {
                        found = it->path();
                        break;
                    }
                }
                current = std::move(found);
            }
        }
        begin = end + 1;
    }
    return current;
}

InstallRoots RootsOf(const std::filesystem::path& game_dir) { return {game_dir, ResolveNoCase(game_dir, "CD")}; }

// Every catalog entry names where its executable sits (SK.EXE, or PATCH/SK_V12.EXE in the releases that play the English
// 1.2 executable over their own data). Entries sharing an executable are told apart by their data: the first supported
// one whose files all match is the installation; when none does, the files every candidate lacks or differs in are the
// problem, and the edition is named only when one candidate matches more of its key files than the others. A retail
// installation has no 1.2 executable until the official patch is added, so it is also recognised by its own data.
InstallCheck ValidateRoots(const InstallRoots& roots) {
    InstallCheck check;
    std::error_code ec;
    if (!std::filesystem::is_directory(roots.game, ec)) {
        check.error = "the selected folder does not exist";
        return check;
    }
    SourceSet sources(roots);
    const auto matches = [&](const GameVersion& version) {
        const SourceFile exe = sources.Find(version.exe);
        if (!exe.found || exe.size != version.exe_size || sources.Hash(version.exe) != version.exe_sha256) return false;
        // An executable that only the official patch supplies says nothing about the installation: its own data must agree.
        if (!sources.FromPatch(version.exe)) return true;
        const FileReport report = CheckFiles(version, &sources);
        return report.differs.empty() && report.matched_on_disk >= 2;
    };
    const auto note_exe = [&](const GameVersion& version) {
        const SourceFile exe = sources.Find(version.exe);
        if (exe.OnDisk()) check.exe_path = exe.path;
        check.exe_sha256 = sources.Hash(version.exe);
    };
    const auto note_sources = [&](const GameVersion& version) {
        for (const std::string& required : version.required) {
            check.patch_needed = check.patch_needed || sources.FromPatch(required);
            check.cd_from_image = check.cd_from_image || sources.FromImage(required);
        }
    };
    std::vector<const GameVersion*> supported, identified;
    for (const auto& version : KnownVersions()) {
        if (!matches(version)) continue;
        (version.supported ? supported : identified).push_back(&version);
    }
    if (!supported.empty()) {
        check.exe_state = ExeState::kSupported;
        struct Scored {
            const GameVersion* version;
            FileReport report;
        };
        std::vector<Scored> failures;
        for (const GameVersion* version : supported) {
            FileReport report = CheckFiles(*version, &sources);
            if (report.missing.empty() && report.differs.empty()) {
                Describe(*version, &check);
                note_exe(*version);
                note_sources(*version);
                check.ok = true;
                return check;
            }
            failures.push_back({version, std::move(report)});
        }
        int best = 0;
        for (const Scored& f : failures) best = std::max(best, f.report.matched);
        std::vector<const Scored*> top;
        for (const Scored& f : failures)
            if (f.report.matched == best) top.push_back(&f);
        check.missing = top.front()->report.missing;
        check.differs = top.front()->report.differs;
        for (const Scored* f : top) {
            check.missing = Common(check.missing, f->report.missing);
            check.differs = Common(check.differs, f->report.differs);
        }
        note_exe(*top.front()->version);
        if (top.size() == 1) Describe(*top.front()->version, &check);
        const std::string detail = Join(check.missing, 4) + (check.missing.empty() || check.differs.empty() ? "" : "; ") +
                                   (check.differs.empty() ? "" : "different from the release: " + Join(check.differs, 4));
        if (supported.size() == 1 || top.size() == 1) {
            check.error = check.missing.empty() ? "a required file does not match the release: " + Join(check.differs, 4)
                                                : "the installation is incomplete: " + detail;
        } else {
            check.error = "the " + supported.front()->exe + " executable is supported, but the data matches none of the "
                          "releases that use it (" + detail + ")";
        }
        return check;
    }
    if (!identified.empty()) {
        check.exe_state = ExeState::kUnsupported;
        Describe(*identified.front(), &check);
        note_exe(*identified.front());
        check.error = VersionLabel(*identified.front()) + " identified: " + identified.front()->note;
        return check;
    }
    for (const auto& version : KnownVersions()) {
        if (!version.supported || !version.official_patch) continue;
        const FileReport report = CheckFiles(version, &sources);
        if (!report.differs.empty() || report.matched_on_disk < 2) continue;
        check.exe_state = ExeState::kSupported;
        Describe(version, &check);
        check.missing = report.missing;
        check.error = "the installation is incomplete: " + Join(report.missing, 4);
        return check;
    }
    std::vector<std::string> seen;
    for (const auto& version : KnownVersions()) {
        if (std::find(seen.begin(), seen.end(), version.exe) != seen.end() || HasPrefixNoCase(version.exe, "cd/")) continue;
        seen.push_back(version.exe);
        const SourceFile exe = sources.Find(version.exe);
        if (!exe.found || !exe.OnDisk()) continue;
        check.exe_state = ExeState::kUnknown;
        check.exe_path = exe.path;
        check.exe_sha256 = sources.Hash(version.exe);
        check.error = "unsupported Stonekeep executable (SHA-256 " + check.exe_sha256 + ", " + std::to_string(exe.size) + " bytes)";
        return check;
    }
    check.error = "no Stonekeep executable (SK.EXE or PATCH\\SK_V12.EXE) in " + PathToUtf8(roots.game);
    return check;
}

InstallCheck ValidateSource(const std::filesystem::path& source) { return ValidateRoots(RootsOf(source)); }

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
