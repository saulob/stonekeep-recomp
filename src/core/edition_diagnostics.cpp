#include "core/edition_diagnostics.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <exception>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include "core/cd_install.h"
#include "core/disc_image.h"
#include "core/game_version.h"
#include "core/paths.h"
#include "core/script_fixes.h"
#include "core/source_files.h"

namespace sk {
namespace fs = std::filesystem;
namespace {

using Bytes = std::vector<uint8_t>;
using Lines = std::vector<std::string>;

constexpr size_t kMostClosest = 3;
constexpr size_t kMostAnalysed = 4;
constexpr size_t kMostNotes = 8;
constexpr size_t kMostGroupText = 1600;

struct LanguageMarker {
    const char* text;
    const char* language;
};
// Messages the three released executables print; found in an executable they say which language its messages are in.
constexpr LanguageMarker kLanguageMarkers[] = {
    {"BAD MAZE VERSION", "English"},
    {"MAUVAISE VERSION MAZE", "French"},
    {"FALSCHE LABYRINTHVERSION", "German"},
};
constexpr const char* kExtenderMarkers[] = {"DOS4GPATH", "DOS4GVM", "WATCOM C/C++32 Run-Time system"};
constexpr const char* kExtraFiles[] = {"README.TXT", "README_PATCH.TXT", "CD/README.TXT"};

std::string Lower(std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

std::string Upper(std::string text) {
    for (char& c : text) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return text;
}

bool EndsWith(const std::string& text, const char* suffix) {
    const std::string tail(suffix);
    return text.size() >= tail.size() && text.compare(text.size() - tail.size(), tail.size(), tail) == 0;
}

bool StartsWith(const std::string& text, const std::string& prefix) { return text.rfind(prefix, 0) == 0; }

// A name from a disc or an archive as one printable line: nothing else is trusted to be text.
std::string Plain(const std::string& name) {
    std::string out;
    for (const char c : name.substr(0, 96)) out += (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) >= 0x7F) ? '?' : c;
    return out;
}

// A message as one printable line of any length up to a limit.
std::string Sentence(const std::string& text) {
    std::string out;
    for (const char c : text.substr(0, 600)) out += (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) >= 0x7F) ? ' ' : c;
    return out;
}

std::string FileName(const fs::path& path) { return Plain(PathToUtf8(path.filename())); }

std::string Hex(uint64_t value) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    do {
        out.insert(out.begin(), digits[value & 15]);
        value >>= 4;
    } while (value);
    return "0x" + out;
}

std::string SizeText(long long size) { return std::to_string(size) + " bytes"; }

std::string Shown(const std::string& value) { return value.empty() ? "none" : value; }

std::string Token(std::string text) {
    for (char& c : text)
        if (c == ' ') c = '_';
    return text;
}

uint32_t U16(const Bytes& b, size_t at) { return at + 2 <= b.size() ? static_cast<uint32_t>(b[at] | (b[at + 1] << 8)) : 0; }

uint32_t U32(const Bytes& b, size_t at) {
    return at + 4 <= b.size() ? static_cast<uint32_t>(b[at]) | (static_cast<uint32_t>(b[at + 1]) << 8) |
                                    (static_cast<uint32_t>(b[at + 2]) << 16) | (static_cast<uint32_t>(b[at + 3]) << 24)
                              : 0;
}

bool OnOpticalDrive(const fs::path& path) {
    if (path.empty()) return false;
#ifdef _WIN32
    const fs::path root = path.root_path();
    return !root.empty() && GetDriveTypeW(root.c_str()) == DRIVE_CDROM;
#else
    std::error_code ec;
    const std::string target = PathToUtf8(fs::weakly_canonical(path, ec));
    std::ifstream mounts("/proc/self/mounts");
    std::string point, type, line;
    size_t best = 0;
    std::string best_type;
    while (std::getline(mounts, line)) {
        const size_t a = line.find(' '), b = line.find(' ', a + 1), c = line.find(' ', b + 1);
        if (a == std::string::npos || b == std::string::npos || c == std::string::npos) continue;
        point = line.substr(a + 1, b - a - 1);
        type = line.substr(b + 1, c - b - 1);
        for (size_t at = point.find("\\040"); at != std::string::npos; at = point.find("\\040", at + 1)) point.replace(at, 4, " ");
        const bool inside = target == point || (target.size() > point.size() && target.compare(0, point.size(), point) == 0 &&
                                                (point == "/" || target[point.size()] == '/'));
        if (inside && point.size() >= best) {
            best = point.size();
            best_type = type;
        }
    }
    return best_type == "iso9660" || best_type == "udf";
#endif
}

struct Run {
    const DiscoveryOptions& options;
    long long total = 0;
    long long done = 0;
    bool cancelled = false;

    bool Cancelled() {
        if (!cancelled && options.cancel && options.cancel()) cancelled = true;
        return cancelled;
    }
    void Report(long long bytes, const std::string& relative) const {
        if (options.progress) options.progress(DiscoveryProgress{0, PathFromUtf8(relative), bytes, total});
    }
};

struct Fact {
    std::string path;
    SourceFile file;
    std::string origin;
    std::string sha256;
    bool hashed = false;
    bool skipped = false;
};

std::string OriginOf(const SourceFile& file, const std::string& relative) {
    if (file.disc_entry) return "disc image";
    if (file.bytes) return StartsWith(Lower(relative), "patch/") ? "patch archive" : "made as the installer makes it";
    if (file.skip) return "CD group without its directory";
    return StartsWith(Lower(relative), "cd/") ? "CD folder" : "installation";
}

class Facts {
public:
    Facts(Run* run, SourceSet* sources) : run_(run), sources_(sources) {}

    Fact& Look(const std::string& relative) {
        const std::string key = Lower(relative);
        const auto found = facts_.find(key);
        if (found != facts_.end()) return found->second;
        Fact& fact = facts_[key];
        fact.path = relative;
        fact.file = sources_->Find(relative);
        if (fact.file.found) fact.origin = OriginOf(fact.file, relative);
        return fact;
    }

    // Sizes first: the progress then moves through the many small files before the long one.
    void Fingerprint(const std::vector<std::string>& paths) {
        std::vector<Fact*> pending;
        std::set<const Fact*> queued;
        for (const std::string& relative : paths) {
            Fact& fact = Look(relative);
            if (!fact.file.found || fact.hashed || fact.skipped || !queued.insert(&fact).second) continue;
            if (static_cast<unsigned long long>(fact.file.size) > kDiagnosticHashLimit) {
                fact.skipped = true;
                continue;
            }
            pending.push_back(&fact);
        }
        std::stable_sort(pending.begin(), pending.end(), [](const Fact* a, const Fact* b) { return a->file.size < b->file.size; });
        run_->total = 0;
        for (const Fact* fact : pending) run_->total += fact->file.size;
        run_->done = 0;
        for (Fact* fact : pending) {
            if (run_->Cancelled()) return;
            const long long base = run_->done;
            const std::string path = fact->path;
            fact->sha256 = sources_->Hash(path, [&](uint64_t bytes) {
                run_->Report(base + static_cast<long long>(bytes), path);
                return !run_->Cancelled();
            });
            fact->hashed = !fact->sha256.empty();
            run_->done = base + fact->file.size;
        }
    }

private:
    Run* run_;
    SourceSet* sources_;
    std::map<std::string, Fact> facts_;
};

std::vector<std::string> RelevantPaths() {
    std::vector<std::string> paths;
    std::set<std::string> seen;
    const auto add = [&](const std::string& path) {
        if (!path.empty() && seen.insert(Lower(path)).second) paths.push_back(path);
    };
    for (const GameVersion& version : KnownVersions()) {
        for (const KeyFile& exe : version.executables) add(exe.relative_path);
        for (const std::string& required : version.required) add(required);
        for (const KeyFile& key : version.key_files) add(key.relative_path);
        if (!version.variant_of.empty()) add(version.variant_marker.relative_path);
        for (const std::string& script : version.script_fixes) add("PATCH/" + script);
    }
    for (const char* extra : kExtraFiles) add(extra);
    return paths;
}

bool IsFolderPath(const std::vector<std::string>& all, const std::string& path) {
    const std::string prefix = Lower(path) + "/";
    return std::any_of(all.begin(), all.end(), [&](const std::string& other) { return StartsWith(Lower(other), prefix); });
}

bool IsExecutablePath(const std::string& path) {
    for (const GameVersion& version : KnownVersions())
        for (const KeyFile& exe : version.executables)
            if (Lower(exe.relative_path) == Lower(path)) return true;
    return false;
}

std::string MediaKind(const fs::path& file) {
    const std::string ext = Lower(PathToUtf8(file.extension()));
    if (ext == ".iso") return "ISO image";
    if (ext == ".bin" || ext == ".cue") return "BIN/CUE image";
    if (ext == ".gog" || ext == ".inst") return "GOG disc image";
    if (ext == ".zip") return "ZIP archive";
    if (ext == ".exe") return "GOG offline installer (read, never run)";
    return "file";
}

struct SelectionText {
    std::string kind;
    std::string name;
};

SelectionText DescribeSelection(const fs::path& selected, const Candidate& candidate) {
    SelectionText text;
    std::error_code ec;
    if (candidate.media && !candidate.media->original.empty()) {
        text.kind = MediaKind(candidate.media->original);
        text.name = FileName(candidate.media->original);
        if (!candidate.disc.empty() && candidate.media->original != candidate.disc && text.kind != "ZIP archive") text.kind += ", repacked disc";
        return text;
    }
    if (!candidate.disc.empty() && candidate.root == candidate.disc) {
        text.kind = MediaKind(candidate.disc);
        text.name = FileName(candidate.disc);
        return text;
    }
    if (!selected.empty() && fs::is_regular_file(selected, ec)) {
        text.kind = MediaKind(selected);
        text.name = FileName(selected);
        return text;
    }
    const bool optical = OnOpticalDrive(candidate.cd_root.empty() ? candidate.root : candidate.cd_root);
    text.kind = optical ? "CD-ROM drive" : candidate.cd_only ? "folder holding a CD's files" : "game folder";
    if (!candidate.disc.empty()) text.kind += " with the CD image " + FileName(candidate.disc);
    return text;
}

// A message of the importer with every folder of the selection replaced: the log names files, never where the player keeps them.
std::string WithoutPaths(std::string text, const DiscoveryResult& result, const Candidate& candidate) {
    std::vector<std::string> paths;
    const auto add = [&](const fs::path& path) {
        if (!path.empty()) paths.push_back(PathToUtf8(path));
    };
    if (candidate.media) {
        if (candidate.media->temporary) add(*candidate.media->temporary);
        add(candidate.media->original);
    }
    add(candidate.cd_root);
    add(candidate.disc);
    add(candidate.root);
    add(result.selected);
    std::stable_sort(paths.begin(), paths.end(), [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
    for (const std::string& path : paths) {
        if (path.size() < 3) continue;
        for (size_t at = text.find(path); at != std::string::npos; at = text.find(path, at + 6)) text.replace(at, path.size(), "<path>");
    }
    return text;
}

std::string SelectionLine(const DiscoveryResult& result) {
    std::error_code ec;
    if (!result.selected.empty() && fs::is_regular_file(result.selected, ec))
        return MediaKind(result.selected) + " \"" + FileName(result.selected) + "\"";
    return OnOpticalDrive(result.selected) ? "CD-ROM drive" : "folder (name not recorded)";
}

void DescribeDosExecutable(const Bytes& b, Lines* out) {
    if (b.size() < 64 || b[0] != 'M' || b[1] != 'Z') {
        std::string head;
        for (size_t i = 0; i < std::min<size_t>(b.size(), 4); ++i) head += (i ? " " : "") + Hex(b[i]).substr(2);
        out->push_back("      format: not a DOS MZ executable" + std::string(b.size() < 64 ? " (truncated: " + SizeText(static_cast<long long>(b.size())) + ")" : "") +
                       ", first bytes " + Shown(head));
        return;
    }
    const uint32_t last = U16(b, 2), pages = U16(b, 4), header = U16(b, 8) * 16u;
    const uint64_t image = pages == 0 ? 0 : (last ? (pages - 1u) * 512u + last : pages * 512u);
    std::string line = "      format: DOS MZ, header " + std::to_string(header) + " bytes, declared image " + std::to_string(image) + " bytes";
    if (image > b.size()) line += " (more than the file holds: truncated)";
    out->push_back(line);
    const uint32_t offset = U32(b, 0x3C);
    if (offset == 0 || offset + 4 > b.size()) {
        out->push_back("      new-format header: none (offset " + Hex(offset) + ")");
        return;
    }
    const std::string signature(reinterpret_cast<const char*>(&b[offset]), 2);
    if (signature != "LE" && signature != "LX") {
        out->push_back("      new-format header: signature \"" + Plain(signature) + "\" at " + Hex(offset) + " (not LE or LX)");
        return;
    }
    if (offset + 0x48 > b.size()) {
        out->push_back("      new-format header: " + signature + " at " + Hex(offset) + ", truncated");
        return;
    }
    const uint32_t cpu = U16(b, offset + 8), os = U16(b, offset + 10);
    const char* cpu_name = cpu == 1 ? "80286" : cpu == 2 ? "80386" : cpu == 3 ? "80486" : cpu == 4 ? "80586" : "unknown";
    const char* os_name = os == 1 ? "OS/2" : os == 2 ? "Windows" : os == 3 ? "DOS 4.x" : os == 4 ? "Windows 386" : "unknown";
    out->push_back("      new-format header: " + signature + " at " + Hex(offset) + ", CPU " + cpu_name + ", OS field " + os_name +
                   ", module version " + std::to_string(U32(b, offset + 12)) + ", " + std::to_string(U32(b, offset + 0x14)) +
                   " pages of " + std::to_string(U32(b, offset + 0x28)) + " bytes, " + std::to_string(U32(b, offset + 0x44)) +
                   " objects, entry object " + std::to_string(U32(b, offset + 0x18)) + " + " + Hex(U32(b, offset + 0x1C)));
}

struct VersionPair {
    size_t offset = 0;
    std::string game;
    std::string save;
};

// "1.3\0" followed at once by "1.05\0": the two version strings the executables print as STONEKEEP VERSION and SAVE GAME VERSION.
bool VersionAt(const Bytes& b, size_t at, size_t* end, std::string* text) {
    if (at == 0 || b[at - 1] != 0 || at + 4 > b.size() || !std::isdigit(b[at]) || b[at + 1] != '.') return false;
    size_t i = at + 2;
    while (i < b.size() && i < at + 5 && std::isdigit(b[i])) ++i;
    if (i == at + 2 || i >= b.size() || b[i] != 0) return false;
    *end = i + 1;
    text->assign(reinterpret_cast<const char*>(&b[at]), i - at);
    return true;
}

std::vector<VersionPair> FindVersionPairs(const Bytes& b) {
    std::vector<VersionPair> pairs;
    for (size_t at = 1; at + 4 < b.size() && pairs.size() < 4; ++at) {
        size_t next = 0;
        VersionPair pair;
        if (!VersionAt(b, at, &next, &pair.game) || !VersionAt(b, next, &next, &pair.save)) continue;
        pair.offset = at;
        pairs.push_back(pair);
        at = next;
    }
    return pairs;
}

struct ExecutableFacts {
    std::vector<std::string> languages;
    std::vector<VersionPair> versions;
    std::vector<std::string> markers;
};

void AnalyzeExecutable(const SourceFile& file, Lines* out, ExecutableFacts* facts) {
    if (file.size <= 0 || static_cast<unsigned long long>(file.size) > kDiagnosticExecutableLimit) {
        out->push_back("      not analysed: " + SizeText(file.size) + " is outside 1 byte to 8 MiB");
        return;
    }
    Bytes b;
    if (!file.Read(0, static_cast<size_t>(file.size), &b)) {
        out->push_back("      not analysed: the file could not be read");
        return;
    }
    DescribeDosExecutable(b, out);
    const std::string_view text(reinterpret_cast<const char*>(b.data()), b.size());
    for (const char* marker : kExtenderMarkers)
        if (text.find(marker) != std::string_view::npos) facts->markers.push_back(marker);
    for (const LanguageMarker& marker : kLanguageMarkers)
        if (text.find(marker.text) != std::string_view::npos) facts->languages.push_back(marker.language);
    facts->versions = FindVersionPairs(b);
    if (!facts->markers.empty()) {
        std::string line = "      runtime strings:";
        for (const std::string& marker : facts->markers) line += " \"" + marker + "\"";
        out->push_back(line);
    }
    for (const VersionPair& pair : facts->versions)
        out->push_back("      version strings at " + Hex(pair.offset) + ": \"" + pair.game + "\" then \"" + pair.save + "\"");
    if (facts->versions.empty()) out->push_back("      version strings: none found");
    for (const std::string& language : facts->languages) out->push_back("      message language marker: " + language);
    if (facts->languages.empty()) out->push_back("      message language marker: none of the known ones");
}

std::vector<std::string> CollectExecutables(SourceSet& sources, const Candidate& candidate) {
    std::vector<std::string> paths;
    std::set<std::string> seen;
    const auto add = [&](const std::string& path) {
        if (paths.size() < kDiagnosticMaxExecutables && seen.insert(Lower(path)).second) paths.push_back(path);
    };
    for (const GameVersion& version : KnownVersions())
        for (const KeyFile& exe : version.executables)
            if (sources.Find(exe.relative_path).found) add(exe.relative_path);
    for (const KeyFile& exe : candidate.check.unknown_exes) add(exe.relative_path);
    const InstallRoots& roots = sources.roots();
    std::error_code ec;
    if (!roots.cd_only && fs::is_directory(roots.game, ec)) {
        for (fs::directory_iterator it(roots.game, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code status;
            const std::string name = PathToUtf8(it->path().filename());
            if (it->is_regular_file(status) && EndsWith(Lower(name), ".exe")) add(Upper(name));
        }
    }
    std::vector<SourceEntry> listed;
    if (sources.List("CD/DATA", &listed, nullptr)) {
        for (const SourceEntry& entry : listed) {
            const std::string name = PathToUtf8(entry.relative.filename());
            if (entry.relative.parent_path().generic_string() == "CD/DATA" && EndsWith(Lower(name), ".exe")) add("CD/DATA/" + Upper(name));
        }
    }
    if (sources.disc()) {
        for (const DiscEntry& entry : sources.disc()->entries())
            if (EndsWith(Lower(entry.path), ".exe")) add("CD/" + entry.path);
    }
    return paths;
}

std::string CatalogMatches(long long size, const std::string& sha256) {
    std::string ids;
    for (const GameVersion& version : KnownVersions())
        for (const KeyFile& exe : version.executables)
            if (!sha256.empty() && exe.size == size && exe.sha256 == sha256) {
                ids += (ids.empty() ? "" : ", ") + version.id;
                break;
            }
    return ids;
}

struct Closeness {
    const GameVersion* version = nullptr;
    int identical = 0, size_only = 0, different = 0, missing = 0;
    bool exe = false;
    Lines notes;
    int Score() const { return identical * 2 + size_only + (exe ? 4 : 0); }
};

Closeness Compare(Facts& facts, const GameVersion& version) {
    Closeness close;
    close.version = &version;
    for (const KeyFile& exe : version.executables) {
        Fact& fact = facts.Look(exe.relative_path);
        if (fact.file.found && fact.file.size == exe.size && !exe.sha256.empty() && fact.sha256 == exe.sha256) close.exe = true;
    }
    for (const KeyFile& key : version.key_files) {
        Fact& fact = facts.Look(key.relative_path);
        if (!fact.file.found) {
            ++close.missing;
            close.notes.push_back(key.relative_path + ": absent");
        } else if (fact.file.size != key.size) {
            ++close.different;
            close.notes.push_back(key.relative_path + ": size " + std::to_string(fact.file.size) + ", expected " + std::to_string(key.size));
        } else if (key.sha256.empty()) {
            ++close.size_only;
        } else if (fact.sha256 == key.sha256) {
            ++close.identical;
        } else {
            ++close.different;
            close.notes.push_back(key.relative_path + ": same size " + std::to_string(key.size) + ", SHA-256 differs (found " +
                                  Shown(fact.hashed ? fact.sha256 : "not hashed") + ", expected " + key.sha256 + ")");
        }
    }
    return close;
}

void DescribeStructure(Lines* out, SourceSet& sources, const Candidate& candidate) {
    const InstallRoots& roots = sources.roots();
    std::error_code ec;
    out->push_back("  structure:");
    const auto folder = [&](const fs::path& path, const std::string& label) {
        if (path.empty() || !fs::is_directory(path, ec)) {
            out->push_back("    " + label + ": absent");
            return;
        }
        size_t listed = 0;
        for (fs::directory_iterator it(path, ec), end; !ec && it != end && listed < kDiagnosticMaxListed; it.increment(ec), ++listed) {
            std::error_code status;
            const std::string name = Plain(PathToUtf8(it->path().filename()));
            if (it->is_directory(status)) {
                size_t files = 0;
                for (fs::recursive_directory_iterator inner(it->path(), ec), last; !ec && inner != last && files < 20000; inner.increment(ec)) {
                    std::error_code leaf;
                    if (inner->is_regular_file(leaf)) ++files;
                }
                out->push_back("    " + label + " folder " + name + "/: " + std::to_string(files) + " files");
            } else if (it->is_regular_file(status)) {
                out->push_back("    " + label + " file " + name + ": " + std::to_string(it->file_size(status)) + " bytes");
            }
        }
    };
    if (!roots.cd_only) folder(roots.game, "installation");
    if (!roots.cd.empty() && fs::is_directory(roots.cd, ec)) folder(roots.cd, "CD folder");
    if (sources.disc()) {
        std::map<std::string, size_t> folders;
        size_t listed = 0;
        for (const DiscEntry& entry : sources.disc()->entries()) {
            const size_t slash = entry.path.find('/');
            if (slash == std::string::npos) {
                if (listed++ < kDiagnosticMaxListed)
                    out->push_back("    disc root file " + Plain(entry.path) + ": " + std::to_string(entry.size) + " bytes");
            } else {
                ++folders[entry.path.substr(0, slash)];
            }
        }
        for (const auto& [name, count] : folders) out->push_back("    disc folder " + Plain(name) + "/: " + std::to_string(count) + " files");
    }
    for (const char* group_folder : {"CD/DATA", "DATA"}) {
        if (candidate.cd_only && std::string(group_folder) == "DATA") continue;
        std::vector<SourceEntry> listed;
        if (!sources.List(group_folder, &listed, nullptr)) continue;
        std::string text;
        size_t count = 0;
        for (const SourceEntry& entry : listed) {
            const std::string name = PathToUtf8(entry.relative.filename());
            if (!IsGroupFileName(name) || entry.relative.parent_path().generic_string().size() != std::string(group_folder).size()) continue;
            ++count;
            if (text.size() < kMostGroupText) text += (text.empty() ? "" : ", ") + Upper(name) + "=" + std::to_string(entry.file.size);
        }
        if (count) out->push_back(std::string("    ") + group_folder + " groups: " + std::to_string(count) + " files; " + text + (text.size() >= kMostGroupText ? ", ..." : ""));
    }
}

void DescribeScripts(Lines* out, SourceSet& sources, const GameVersion& version) {
    out->push_back("  script fixes against " + version.id + " (the files the 1.2 runtime needs):");
    try {
        for (const ScriptCheck& script : CheckScriptFixes(version, &sources)) {
            std::string line = "    " + (script.fix ? script.fix->name : std::string("script")) + ": " + ScriptStateName(script.state);
            if (!script.error.empty()) line += "; " + Sentence(script.error);
            out->push_back(line);
        }
    } catch (const std::exception&) {
        out->push_back("    could not be checked");
    }
}

Lines Describe(Run& run, const DiscoveryResult& result, Candidate& candidate, size_t index, size_t count) {
    Lines out;
    SourceSet& sources = *candidate.sources;
    Facts facts(&run, &sources);
    const SelectionText media = DescribeSelection(result.selected, candidate);
    const InstallCheck& check = candidate.check;

    std::vector<std::string> catalog_paths = RelevantPaths();
    std::vector<std::string> to_hash = catalog_paths;
    const std::vector<std::string> executables = CollectExecutables(sources, candidate);
    for (const std::string& exe : executables) to_hash.push_back(exe);
    facts.Fingerprint(to_hash);
    if (run.cancelled) return {};

    std::vector<Closeness> closest;
    for (const GameVersion& version : KnownVersions()) closest.push_back(Compare(facts, version));
    std::stable_sort(closest.begin(), closest.end(), [](const Closeness& a, const Closeness& b) { return a.Score() > b.Score(); });
    const Closeness* best = !closest.empty() && closest.front().Score() > 0 ? &closest.front() : nullptr;

    const KeyFile* first_unknown = check.unknown_exes.empty() ? nullptr : &check.unknown_exes.front();
    const std::string exe_path = first_unknown ? first_unknown->relative_path : check.exe;
    const Fact* exe_fact = exe_path.empty() ? nullptr : &facts.Look(exe_path);
    const std::string exe_sha = exe_fact && exe_fact->hashed ? exe_fact->sha256 : "";

    out.push_back("candidate " + std::to_string(index) + " of " + std::to_string(count));
    out.push_back(std::string("  ") + kEditionSummary + " candidate=" + std::to_string(index) + "/" + std::to_string(count) +
                  " state=" + Token(StateLabel(candidate.state)) + " media=" + Token(Plain(media.kind)) + " exe=" + Shown(exe_path) +
                  " exe_size=" + (exe_fact && exe_fact->file.found ? std::to_string(exe_fact->file.size) : "none") +
                  " exe_sha256=" + Shown(exe_sha) + " closest=" + (best ? best->version->id : "none"));
    out.push_back("  media: " + media.kind + (media.name.empty() ? "" : " \"" + media.name + "\"") + "; CD alone: " +
                  (candidate.cd_only ? "yes" : "no") + "; found " + std::to_string(candidate.depth) + " level(s) below the selection");
    out.push_back("  rejection: " + std::string(StateLabel(candidate.state)) + ". " +
                  Sentence(WithoutPaths(candidate.reason.empty() ? check.error : candidate.reason, result, candidate)));
    if (!check.error.empty() && check.error != candidate.reason) out.push_back("  validation error: " + Sentence(WithoutPaths(check.error, result, candidate)));
    if (!check.missing.empty()) {
        std::string text;
        for (const std::string& name : check.missing) text += (text.empty() ? "" : ", ") + Plain(name);
        out.push_back("  required files absent: " + text);
    }
    if (!check.differs.empty()) {
        std::string text;
        for (const std::string& name : check.differs) text += (text.empty() ? "" : ", ") + Plain(name);
        out.push_back("  files different from the release: " + text);
    }

    out.push_back("  confirmed (read from the files):");
    for (const std::string& path : executables) {
        const Fact& fact = facts.Look(path);
        const std::string known = CatalogMatches(fact.file.size, fact.sha256);
        out.push_back("    - executable " + path + ": " + SizeText(fact.file.size) + ", SHA-256 " + Shown(fact.hashed ? fact.sha256 : "") + "; " +
                      (known.empty() ? "no catalog entry uses it" : "catalog entries using it: " + known));
    }
    if (sources.disc() && !sources.disc()->volume().empty()) out.push_back("    - disc volume label \"" + Plain(sources.disc()->volume()) + "\"");
    if (best) {
        for (const KeyFile& key : best->version->key_files) {
            const Fact& fact = facts.Look(key.relative_path);
            if (fact.hashed && !key.sha256.empty() && fact.file.size == key.size && fact.sha256 == key.sha256)
                out.push_back("    - " + key.relative_path + " is byte-identical to the file of " + best->version->id);
        }
    }
    out.push_back("  likely (inferred, not proven):");
    if (best) {
        out.push_back("    - closest catalog entry: " + best->version->id + " (" + std::to_string(best->identical) + " of " +
                      std::to_string(best->version->key_files.size()) + " key files identical, " + std::to_string(best->size_only) +
                      " size-only; executable " + (best->exe ? "identical" : "different") + "); sharing files does not make it that edition");
    } else {
        out.push_back("    - no catalog entry shares an executable or a key file with this selection");
    }
    struct Analysis {
        std::string path;
        Lines lines;
        ExecutableFacts facts;
    };
    std::vector<Analysis> analyses;
    for (const std::string& path : executables) {
        if (analyses.size() >= kMostAnalysed) break;
        const Fact& fact = facts.Look(path);
        if (!fact.file.found || !CatalogMatches(fact.file.size, fact.sha256).empty()) continue;
        Analysis analysis;
        analysis.path = path;
        AnalyzeExecutable(fact.file, &analysis.lines, &analysis.facts);
        analyses.push_back(std::move(analysis));
    }
    for (const Analysis& analysis : analyses) {
        for (const std::string& language : analysis.facts.languages)
            out.push_back("    - " + analysis.path + ": messages in the executable are in " + language + ", from a known message found in it");
        for (const VersionPair& pair : analysis.facts.versions)
            out.push_back("    - " + analysis.path + ": the executable declares game version \"" + pair.game + "\" and save version \"" + pair.save +
                          "\" in adjacent strings");
    }
    out.push_back("  unknown (not provable from these files):");
    out.push_back("    - the release name and edition: no catalog entry identifies this selection");
    out.push_back("    - whether the data and the scripts work with the 1.2 runtime: fingerprints compare files, they do not run them");
    const Fact& voices = facts.Look("CD/DATA/VOICES");
    if (!voices.file.found) {
        out.push_back("    - the voice language: VOICES is absent");
    } else if (voices.skipped || !voices.hashed) {
        out.push_back("    - the voice language: VOICES was not fingerprinted (" + std::string(voices.skipped ? "over the size limit" : "not read") + ")");
    } else {
        bool matched = false;
        for (const GameVersion& version : KnownVersions())
            for (const KeyFile& key : version.key_files)
                if (Lower(key.relative_path) == "cd/data/voices" && !key.sha256.empty() && key.sha256 == voices.sha256) matched = true;
        out.push_back(matched ? "    - the voice language: VOICES is identical to a catalog entry's, see its entry"
                              : "    - the voice language: VOICES (" + SizeText(voices.file.size) + ") matches no catalog SHA-256; the catalog holds sizes only for most entries");
    }

    for (Analysis& analysis : analyses) {
        out.push_back("  executable analysis of " + analysis.path + ":");
        for (std::string& line : analysis.lines) out.push_back(std::move(line));
    }
    out.push_back("  executables found:");
    for (const std::string& path : executables) {
        const Fact& fact = facts.Look(path);
        out.push_back("    " + path + " | " + fact.origin + " | " + std::to_string(fact.file.size) + " | " + Shown(fact.hashed ? fact.sha256 : ""));
    }
    if (executables.empty()) out.push_back("    none at the places the catalog names");

    out.push_back("  catalog files (path | origin | size | SHA-256):");
    for (const std::string& path : catalog_paths) {
        if (IsExecutablePath(path)) continue;
        if (IsFolderPath(catalog_paths, path)) {
            out.push_back("    " + path + "/ | " + (sources.Exists(path) ? "present" : "absent"));
            continue;
        }
        const Fact& fact = facts.Look(path);
        if (!fact.file.found) {
            out.push_back("    " + path + " | absent");
        } else if (fact.skipped) {
            out.push_back("    " + path + " | " + fact.origin + " | " + std::to_string(fact.file.size) + " | not hashed (over 1 GiB)");
        } else {
            out.push_back("    " + path + " | " + fact.origin + " | " + std::to_string(fact.file.size) + " | " + Shown(fact.sha256));
        }
    }
    DescribeStructure(&out, sources, candidate);

    out.push_back("  closest known editions (a comparison of files, not a verdict):");
    size_t shown = 0;
    for (const Closeness& close : closest) {
        if (shown >= kMostClosest || (shown > 0 && close.Score() == 0)) break;
        ++shown;
        out.push_back("    " + std::to_string(shown) + ". " + close.version->id + " \"" + Plain(close.version->name) + "\" (" +
                      (close.version->supported ? "supported" : "identified only") + "): executable " + (close.exe ? "identical" : "different") +
                      "; key files identical " + std::to_string(close.identical) + ", size-only " + std::to_string(close.size_only) +
                      ", different " + std::to_string(close.different) + ", absent " + std::to_string(close.missing));
        for (size_t i = 0; i < close.notes.size() && i < kMostNotes; ++i) out.push_back("       " + close.notes[i]);
        if (close.notes.size() > kMostNotes) out.push_back("       and " + std::to_string(close.notes.size() - kMostNotes) + " more");
    }
    if (best && best->version->supported && !best->version->script_fixes.empty()) DescribeScripts(&out, sources, *best->version);
    return out;
}

} // namespace

bool NeedsDiagnostics(CandidateState state) { return state != CandidateState::kReady && state != CandidateState::kDemo; }

void DiagnoseUnimportable(DiscoveryResult* result, const DiscoveryOptions& options) {
    size_t count = 0;
    for (const Candidate& candidate : result->candidates)
        if (NeedsDiagnostics(candidate.state)) ++count;
    Run run{options};
    size_t index = 0;
    for (Candidate& candidate : result->candidates) {
        if (!NeedsDiagnostics(candidate.state)) continue;
        ++index;
        if (!candidate.sources) continue;
        try {
            candidate.diagnostics = Describe(run, *result, candidate, index, count);
        } catch (const std::exception&) {
            candidate.diagnostics = {"candidate " + std::to_string(index) + " of " + std::to_string(count),
                                     "  the files of this candidate could not be described"};
        }
        if (run.cancelled) break;
    }
    if (run.cancelled) {
        result->cancelled = true;
        for (Candidate& candidate : result->candidates) candidate.diagnostics.clear();
    }
}

std::vector<std::string> EditionDiagnosticsBlock(const DiscoveryResult& result, int attempt, const std::string& port_version) {
    size_t described = 0, ready = 0;
    for (const Candidate& candidate : result.candidates) {
        if (!candidate.diagnostics.empty()) ++described;
        if (candidate.state == CandidateState::kReady) ++ready;
    }
    if (described == 0) return {};
    const std::string number = std::to_string(attempt);
    Lines block;
    block.push_back(std::string(kEditionDiagnosticsBegin) + ": attempt " + number);
    block.push_back("  port: Stonekeep Recompiled " + port_version + "; read-only, nothing was executed, copied or sent; no result makes an edition supported");
    block.push_back("  selection: " + SelectionLine(result) + "; " + std::to_string(result.folders) + " folders searched; " +
                    std::to_string(result.candidates.size()) + " candidate(s), " + std::to_string(ready) + " ready, " +
                    std::to_string(described) + " described below");
    std::string ids;
    for (const GameVersion& version : KnownVersions()) ids += (ids.empty() ? "" : ", ") + version.id + (version.supported ? "" : " (identified only)");
    block.push_back("  catalog: " + std::to_string(KnownVersions().size()) + " entries: " + ids);
    block.push_back("  limits: files over 1 GiB are not hashed; executables over 8 MiB are not analysed; lists are capped");
    for (const Candidate& candidate : result.candidates)
        for (const std::string& line : candidate.diagnostics) block.push_back(line);
    block.push_back(std::string(kEditionDiagnosticsEnd) + ": attempt " + number);
    return block;
}

std::string SummaryValue(std::string_view line, std::string_view key) {
    const std::string needle = " " + std::string(key) + "=";
    const size_t at = line.find(needle);
    if (at == std::string_view::npos) return {};
    const size_t begin = at + needle.size();
    const size_t end = line.find(' ', begin);
    return std::string(line.substr(begin, end == std::string_view::npos ? std::string_view::npos : end - begin));
}

} // namespace sk
