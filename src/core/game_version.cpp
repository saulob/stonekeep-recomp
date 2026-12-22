#include "core/game_version.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <system_error>

#include "core/game_versions_data.h"
#include "core/ini.h"
#include "core/paths.h"
#include "core/script_fixes.h"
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

bool ParseKeyFile(const std::string& entry, KeyFile* file) {
    auto fields = Split(entry, '|');
    if (fields.size() < 2) return false;
    file->relative_path = fields[0];
    try {
        file->size = std::stoll(fields[1]);
    } catch (...) {
        return false;
    }
    file->sha256 = fields.size() > 2 ? Lower(fields[2]) : std::string();
    return true;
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
        version.variant_of = ini.Get(id, "variant_of");
        if (!version.variant_of.empty() && (!ParseKeyFile(ini.Get(id, "variant_marker"), &version.variant_marker) ||
                                            version.variant_marker.sha256.empty())) continue;
        version.edition = ini.Get(id, "edition", version.source);
        version.cd_name = ini.Get(id, "cd_name");
        version.cd_edition = ini.Get(id, "cd_edition", version.edition);
        version.version = ini.Get(id, "version");
        version.prepared_version = ini.Get(id, "prepared_version", version.version);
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
        version.executables.push_back({version.exe, version.exe_size, version.exe_sha256});
        for (const std::string& entry : Split(ini.Get(id, "also_exe"), ';')) {
            KeyFile file;
            if (ParseKeyFile(entry, &file) && !file.sha256.empty()) version.executables.push_back(std::move(file));
        }
        version.code_sha256 = Lower(ini.Get(id, "code_sha256", version.exe_sha256));
        version.run_as = ini.Get(id, "run_as", version.exe);
        version.script_fixes = Split(ini.Get(id, "script_fixes"), '|');
        version.captions = ini.GetBool(id, "captions", true);
        version.required = Split(ini.Get(id, "required"), '|');
        for (const std::string& entry : Split(ini.Get(id, "key_files"), ';')) {
            KeyFile file;
            if (ParseKeyFile(entry, &file)) version.key_files.push_back(std::move(file));
        }
        versions.push_back(std::move(version));
    }
    return versions;
}

std::string ExtraCatalogText() {
    const char* extra = std::getenv("STONEKEEP_VERSIONS_FILE");
    if (!extra || !*extra) return {};
    std::ifstream stream(PathFromUtf8(extra), std::ios::binary);
    if (!stream) return {};
    std::stringstream text;
    text << stream.rdbuf();
    return text.str();
}

bool FileSize(const std::filesystem::path& path, long long* size) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return false;
    *size = static_cast<long long>(std::filesystem::file_size(path, ec));
    return !ec;
}

}

const std::string& CatalogText() {
    static const std::string text = std::string(kGameVersionsIni) + "\n" + ExtraCatalogText();
    return text;
}

const std::vector<GameVersion>& KnownVersions() {
    static std::vector<GameVersion> versions = [] {
        std::vector<GameVersion> result = ParseVersions(kGameVersionsIni);
        std::vector<GameVersion> more = ParseVersions(ExtraCatalogText());
        result.insert(result.end(), more.begin(), more.end());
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
        if (!version.variant_of.empty()) continue;
        for (const KeyFile& known : version.executables)
            if (known.size == size && known.sha256 == Lower(hash)) return &version;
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
    check->release_name = version.name;
    check->version_number = version.version;
    check->prepared_version = version.prepared_version;
    check->edition = version.edition;
    check->text_language = version.text_language;
    check->voice_language = version.voice_language;
    check->exe = version.exe;
    check->run_as = version.run_as;
    check->code_sha256 = version.code_sha256;
}

void DescribeOriginalCd(const GameVersion& version, InstallCheck* check) {
    if (version.cd_name.empty()) return;
    check->original_cd = true;
    check->release_name = version.cd_name;
    check->version_name = version.version.empty() ? version.cd_name : version.cd_name + " v" + version.version;
    check->edition = version.cd_edition;
}

// GOG.com's files stand beside the CD folder it ships.
bool IsGogFolder(const std::filesystem::path& folder) {
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, ec), last; !ec && it != last; it.increment(ec)) {
        const std::string name = Lower(PathToUtf8(it->path().filename()));
        if (name.rfind("goggame-", 0) == 0 || name == "goglog.ini" || name == "gog.ico" || name == "gog.bat") return true;
    }
    return false;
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

bool IsKnownExecutable(long long size, const std::string& sha256) {
    for (const auto& version : KnownVersions())
        for (const KeyFile& known : version.executables)
            if (known.size == size && known.sha256 == sha256) return true;
    return false;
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

// A release is identified by any of its executables: its own (SK.EXE, or CD/DATA/SK.EXE for the CD and the localized
// releases) or the official 1.2 one where the release or an earlier import keeps it. Entries sharing an executable are
// told apart by their data: the first supported one whose files all match is the installation; when none does, the
// files every candidate lacks or differs in are the problem, and the edition is named only when one candidate matches
// more of its key files than the others. Every release plays the recompiled 1.2 code, and its prepared folder must hold
// the 1.2 scripts: they are in the release's groups, in PATCH, or made from the release's own older scripts.
InstallCheck ValidateRoots(const InstallRoots& roots, SourceSet* shared) {
    InstallCheck check;
    std::error_code ec;
    const bool cd_present = roots.cd_only && (!roots.disc.empty() || std::filesystem::is_directory(roots.cd, ec));
    if (!cd_present && !std::filesystem::is_directory(roots.game, ec)) {
        check.error = "the selected folder does not exist";
        return check;
    }
    std::unique_ptr<SourceSet> own;
    if (!shared) own = std::make_unique<SourceSet>(roots);
    SourceSet& sources = shared ? *shared : *own;
    const auto applies = [&](const GameVersion& version) {
        for (const auto& variant : KnownVersions()) {
            if (variant.variant_of.empty() || (variant.variant_of != version.id && variant.id != version.id)) continue;
            const auto& marker = variant.variant_marker;
            const auto file = sources.Find(marker.relative_path);
            const bool match = file.found && file.size == marker.size && sources.Hash(marker.relative_path) == marker.sha256;
            if (match || variant.id == version.id) return match && variant.id == version.id;
        }
        return true;
    };
    const auto identify = [&](const GameVersion& version) -> const KeyFile* {
        for (const KeyFile& known : version.executables) {
            const SourceFile exe = sources.Find(known.relative_path);
            if (exe.found && exe.size == known.size && sources.Hash(known.relative_path) == known.sha256) return &known;
        }
        return nullptr;
    };
    // An executable that only a disc image or the official patch supplies says nothing about the installation: its own
    // data must agree. A CD alone is the installation, image or not.
    const auto matches = [&](const GameVersion& version) -> const KeyFile* {
        const KeyFile* exe = identify(version);
        if (!exe || (roots.cd_only && !sources.FromPatch(exe->relative_path)) || sources.Find(exe->relative_path).OnDisk()) return exe;
        const FileReport report = CheckFiles(version, &sources);
        return report.differs.empty() && report.matched_on_disk >= 2 ? exe : nullptr;
    };
    const auto note_exe = [&](const KeyFile& exe) {
        const SourceFile file = sources.Find(exe.relative_path);
        if (file.OnDisk()) check.exe_path = file.path;
        check.exe = exe.relative_path;
        check.exe_sha256 = sources.Hash(exe.relative_path);
        check.cd_from_image = check.cd_from_image || file.disc_entry;
    };
    const auto note_sources = [&](const GameVersion& version) {
        for (const std::string& required : version.required) {
            check.patch_needed = check.patch_needed || sources.FromPatch(required);
            check.cd_from_image = check.cd_from_image || sources.FromImage(required);
        }
    };
    // The 1.2 scripts; false with the reason when one can be neither found nor made.
    const auto note_scripts = [&](const GameVersion& version) {
        std::vector<std::string> problems;
        for (const ScriptCheck& script : CheckScriptFixes(version, &sources)) {
            if (script.state == ScriptState::kUnknown) {
                problems.push_back(script.error);
                if (script.fix) check.missing.push_back(script.fix->patch_path());
            } else if (script.state == ScriptState::kDerived) {
                check.scripts_derived.push_back(script.fix->name);
            } else if (script.state == ScriptState::kLoose) {
                check.patch_needed = check.patch_needed || script.file.bytes != nullptr;
            }
        }
        if (problems.empty()) return true;
        check.error = "the 1.2 script fixes cannot be made from this installation: " + Join(problems, 2);
        return false;
    };
    std::vector<std::pair<const GameVersion*, const KeyFile*>> supported, identified;
    for (const auto& version : KnownVersions()) {
        const KeyFile* exe = matches(version);
        if (!exe || !applies(version)) continue;
        (version.supported ? supported : identified).push_back({&version, exe});
    }
    if (!supported.empty()) {
        check.exe_state = ExeState::kSupported;
        struct Scored {
            const GameVersion* version;
            const KeyFile* exe;
            FileReport report;
        };
        std::vector<Scored> failures;
        for (const auto& [version, exe] : supported) {
            FileReport report = CheckFiles(*version, &sources);
            if (report.missing.empty() && report.differs.empty()) {
                Describe(*version, &check);
                note_exe(*exe);
                note_sources(*version);
                check.hd_from_cd = roots.cd_only;
                if (roots.cd_only && !IsGogFolder((roots.disc.empty() ? roots.cd : roots.disc).parent_path())) DescribeOriginalCd(*version, &check);
                check.ok = note_scripts(*version);
                return check;
            }
            failures.push_back({version, exe, std::move(report)});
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
        if (top.size() == 1) Describe(*top.front()->version, &check);
        note_exe(*top.front()->exe);
        const std::string detail = Join(check.missing, 4) + (check.missing.empty() || check.differs.empty() ? "" : "; ") +
                                   (check.differs.empty() ? "" : "different from the release: " + Join(check.differs, 4));
        if (supported.size() == 1 || top.size() == 1) {
            check.error = check.missing.empty() ? "a required file does not match the release: " + Join(check.differs, 4)
                                                : "the installation is incomplete: " + detail;
        } else {
            check.error = "the " + supported.front().second->relative_path + " executable is supported, but the data matches "
                          "none of the releases that use it (" + detail + ")";
        }
        return check;
    }
    if (!identified.empty()) {
        check.exe_state = ExeState::kUnsupported;
        Describe(*identified.front().first, &check);
        note_exe(*identified.front().second);
        check.error = VersionLabel(*identified.front().first) + " identified: " + identified.front().first->note;
        return check;
    }
    // A hard-disk installation whose executable is on the CD: its own data names the release, the CD is what is missing.
    for (const auto& version : KnownVersions()) {
        if (!version.supported || !HasPrefixNoCase(version.exe, "cd/") || !applies(version)) continue;
        const FileReport report = CheckFiles(version, &sources);
        if (!report.differs.empty() || report.matched_on_disk < 2) continue;
        check.exe_state = ExeState::kSupported;
        Describe(version, &check);
        check.missing = report.missing;
        if (std::find(check.missing.begin(), check.missing.end(), version.exe) == check.missing.end())
            check.missing.insert(check.missing.begin(), version.exe);
        check.error = "the installation is incomplete: " + Join(check.missing, 4);
        return check;
    }
    std::vector<std::string> seen;
    std::string known_elsewhere;
    bool exe_on_disk = roots.cd_only;
    for (const auto& version : KnownVersions()) {
        for (const KeyFile& known : version.executables) {
            const std::string& path = known.relative_path;
            if (std::find(seen.begin(), seen.end(), Lower(path)) != seen.end()) continue;
            seen.push_back(Lower(path));
            const SourceFile exe = sources.Find(path);
            if (!exe.found) continue;
            exe_on_disk = exe_on_disk || exe.OnDisk();
            const std::string hash = sources.Hash(path);
            if (IsKnownExecutable(exe.size, hash)) {
                if (known_elsewhere.empty()) known_elsewhere = path;
                continue;
            }
            check.unknown_exes.push_back({path, exe.size, hash});
        }
    }
    // An executable only an image or an archive supplies says nothing about a folder with none of its own.
    if (!exe_on_disk) {
        check.unknown_exes.clear();
        known_elsewhere.clear();
    }
    if (!check.unknown_exes.empty()) {
        const KeyFile& first = check.unknown_exes.front();
        const SourceFile exe = sources.Find(first.relative_path);
        check.exe_state = ExeState::kUnknown;
        if (exe.OnDisk()) check.exe_path = exe.path;
        check.exe = first.relative_path;
        check.exe_sha256 = first.sha256;
        check.cd_from_image = exe.disc_entry != nullptr;
        check.error = "unsupported Stonekeep executable (SHA-256 " + first.sha256 + ", " + std::to_string(first.size) + " bytes)";
        return check;
    }
    if (!known_elsewhere.empty()) {
        check.exe_state = ExeState::kUnknown;
        check.exe = known_elsewhere;
        check.exe_sha256 = sources.Hash(known_elsewhere);
        check.error = "the executable " + known_elsewhere + " belongs to a known release, but the game data matches none of them";
        return check;
    }
    check.error = "no Stonekeep executable (SK.EXE, CD\\DATA\\SK.EXE or PATCH\\SK_V12.EXE) in " +
                  PathToUtf8(!roots.cd_only ? roots.game : roots.disc.empty() ? roots.cd : roots.disc);
    return check;
}

InstallCheck ValidateSource(const std::filesystem::path& source) { return ValidateRoots(RootsOf(source)); }

std::string ShownEdition(const InstallCheck& check) { return check.release_name.empty() ? check.edition : check.release_name; }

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
        // Folders prepared before `original_cd` was written only say that they came from a CD alone.
        const GameVersion* version = FindVersion(check.version_id);
        if (version && manifest.GetBool("install", "original_cd", manifest.GetBool("install", "hd_from_cd", false))) DescribeOriginalCd(*version, &check);
    }
    return check;
}

}
