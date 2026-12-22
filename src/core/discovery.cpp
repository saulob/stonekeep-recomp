#include "core/discovery.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include "core/disc_image.h"
#include "core/edition_diagnostics.h"
#include "core/import_media.h"
#include "core/official_patch.h"
#include "core/paths.h"
#include "core/source_files.h"

namespace sk {
namespace fs = std::filesystem;
namespace {

std::string Lower(std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

std::string NameOf(const fs::path& path) { return Lower(PathToUtf8(path.filename())); }

// A link is followed only into the selected folder (a cycle or an escape leaves the search).
bool IsLink(const fs::path& path) {
    std::error_code ec;
    if (fs::is_symlink(fs::symlink_status(path, ec))) return true;
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
    return false;
#endif
}

fs::path Canonical(const fs::path& path) {
    std::error_code ec;
    fs::path canonical = fs::weakly_canonical(path, ec);
    return ec ? path : canonical;
}

std::string KeyOf(const fs::path& path) {
    const std::string text = PathToUtf8(Canonical(path).lexically_normal());
#ifdef _WIN32
    return Lower(text);
#else
    return text;
#endif
}

bool Within(const fs::path& path, const fs::path& folder) { return KeyOf(path) == KeyOf(folder) || IsPathInside(path, folder); }

int DepthOf(const fs::path& path, const fs::path& selected) {
    const fs::path relative = path.lexically_relative(selected);
    int depth = 0;
    for (const fs::path& part : relative)
        if (part != "." && !part.empty()) ++depth;
    return depth;
}

struct Finding {
    fs::path root;
    bool exe = false;       // a Stonekeep executable stands where the catalog expects it
    bool cd_exe = false;    // the CD's own CD\DATA\SK.EXE, which an extracted CD beside a hard-disk install also has
    bool cd_folder = false; // the root is a CD's own folder: DATA\SK.EXE beside DATA\MASTER
    bool marker = false;    // SK.BAT or STONKEEP.PIF
    bool demo = false;
    fs::path stray_exe;     // an executable outside the places the catalog names
};

bool IsDiscImageName(const std::string& name) {
    const size_t dot = name.find_last_of('.');
    const std::string ext = dot == std::string::npos ? "" : name.substr(dot);
    return ext == ".iso" || ext == ".cue" || ext == ".bin" || ext == ".img" || ext == ".gog" || ext == ".inst";
}

bool IsPatchFolder(const fs::path& dir) {
    std::error_code ec;
    return fs::exists(ResolveNoCase(dir, "WAHOOKA.S02"), ec) && fs::exists(ResolveNoCase(dir, "DOMBUR.S10"), ec);
}

bool IsCdDataFolder(const fs::path& dir) { return NameOf(dir) == "data" && NameOf(dir.parent_path()) == "cd"; }

class Scanner {
public:
    Scanner(const fs::path& selected, const DiscoveryOptions& options, DiscoveryResult* result)
        : selected_(selected), options_(options), result_(result) {}

    void Run() {
        std::vector<std::pair<fs::path, int>> pending{{selected_, 0}};
        visited_.insert(KeyOf(selected_));
        while (!pending.empty()) {
            if (options_.cancel && options_.cancel()) {
                result_->cancelled = true;
                return;
            }
            if (result_->folders >= options_.max_folders) {
                result_->truncated = true;
                return;
            }
            const auto [dir, depth] = pending.back();
            pending.pop_back();
            ++result_->folders;
            if (options_.progress) options_.progress({result_->folders, dir});
            Visit(dir, depth, &pending);
        }
    }

    const std::map<std::string, Finding>& findings() const { return findings_; }
    const std::vector<fs::path>& discs() const { return discs_; }
    const std::vector<fs::path>& patches() const { return patches_; }
    const std::vector<fs::path>& cd_folders() const { return cd_folders_; }
    const std::vector<fs::path>& programs() const { return programs_; }

private:
    Finding& At(const fs::path& root) {
        Finding& finding = findings_[KeyOf(root)];
        if (finding.root.empty()) finding.root = root;
        return finding;
    }

    void Visit(const fs::path& dir, int depth, std::vector<std::pair<fs::path, int>>* pending) {
        std::error_code ec;
        std::vector<fs::directory_entry> entries;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) entries.push_back(*it);
        if (ec) ++result_->unreadable;
        std::sort(entries.begin(), entries.end(), [](const fs::directory_entry& a, const fs::directory_entry& b) { return a.path() > b.path(); });
        for (const fs::directory_entry& entry : entries) {
            std::error_code status;
            if (entry.is_directory(status)) {
                Descend(entry.path(), depth, pending);
            } else if (entry.is_regular_file(status) && !IsLink(entry.path())) {
                Classify(dir, entry.path());
            }
        }
    }

    void Descend(const fs::path& child, int depth, std::vector<std::pair<fs::path, int>>* pending) {
        if (IsLink(child)) {
            if (!Within(Canonical(child), selected_)) {
                ++result_->links_skipped;
                return;
            }
        }
        if (!visited_.insert(KeyOf(child)).second) return;
        if (depth + 1 > options_.max_depth) {
            result_->depth_limit = true;
            return;
        }
        pending->emplace_back(Canonical(child), depth + 1);
    }

    void Classify(const fs::path& dir, const fs::path& file) {
        const std::string name = NameOf(file);
        if (name == "sk.exe") {
            std::error_code ec;
            if (IsCdDataFolder(dir)) {
                At(dir.parent_path().parent_path()).cd_exe = true;
                cd_folders_.push_back(dir.parent_path());
            } else if (NameOf(dir) == "data" && fs::is_regular_file(ResolveNoCase(dir, "MASTER"), ec)) At(dir.parent_path()).cd_folder = true;
            else At(dir).exe = true;
        } else if (name == "sk_v12.exe") {
            if (NameOf(dir) == "patch" && Within(dir.parent_path(), selected_)) {
                At(dir.parent_path()).exe = true;
            } else if (IsPatchFolder(dir)) {
                patches_.push_back(dir);
            } else {
                At(dir).stray_exe = file;
            }
        } else if (name.size() > 4 && name.compare(name.size() - 4, 4, ".zip") == 0 &&
                   (name.rfind("sk_p12", 0) == 0 || name.rfind("sk_v12", 0) == 0)) {
            patches_.push_back(file);
        } else if (IsDiscImageName(name)) {
            discs_.push_back(file);
        } else if (name == "sk.bat" || name == "stonkeep.pif") {
            At(dir).marker = true;
        } else if (name == "skdemo.exe" || name == "sksample.exe" || name == "preview.exe" || name == "preview.dat") {
            At(dir).demo = true;
        } else if (name.size() > 4 && name.compare(name.size() - 4, 4, ".exe") == 0 && programs_.size() < 64) {
            programs_.push_back(file);
        }
    }

    fs::path selected_;
    const DiscoveryOptions& options_;
    DiscoveryResult* result_;
    std::set<std::string> visited_;
    std::map<std::string, Finding> findings_;
    std::vector<fs::path> discs_;
    std::vector<fs::path> patches_;
    std::vector<fs::path> cd_folders_;  // the CD folders of the installations (their CD\DATA\SK.EXE)
    std::vector<fs::path> programs_;    // other executables, which may be installers
};

struct CdSearch {
    fs::path cd;
    std::vector<fs::path> folders;
};

// The CD folder beside the executable's, or in any folder above it inside the selection.
CdSearch FindCd(const fs::path& root, const fs::path& selected) {
    CdSearch search;
    for (fs::path folder = root; Within(folder, selected); folder = folder.parent_path()) {
        const fs::path cd = ResolveNoCase(folder, "CD");
        std::error_code ec;
        if (fs::is_directory(cd, ec)) search.folders.push_back(cd);
        if (folder.parent_path() == folder) break;
    }
    for (const fs::path& cd : search.folders) {
        std::error_code ec;
        if (fs::is_directory(ResolveNoCase(cd, "DATA"), ec)) {
            search.cd = cd;
            return search;
        }
    }
    search.cd = search.folders.empty() ? ResolveNoCase(root, "CD") : search.folders.front();
    return search;
}

// What the selection holds besides installations: CD images that can be read, and Interplay's official patch.
struct Media {
    std::vector<fs::path> discs;
    std::vector<fs::path> patches;
};

Media ReadableMedia(const std::vector<fs::path>& discs, const std::vector<fs::path>& patches) {
    Media media;
    std::map<std::string, size_t> seen;
    for (const fs::path& path : discs) {
        const std::shared_ptr<const DiscImage> image = DiscImage::Open(path, nullptr);
        if (!image) continue;
        const auto [it, added] = seen.emplace(KeyOf(image->path()), media.discs.size());
        if (added) media.discs.push_back(path);
        else if (IsCueSheet(path)) media.discs[it->second] = path;  // a BIN/CUE is named by its .cue
    }
    for (const fs::path& path : patches) {
        const std::shared_ptr<const OfficialPatch> patch = OfficialPatch::Load(path, nullptr);
        if (patch && patch->files().size() == 3) media.patches.push_back(path);
    }
    return media;
}

size_t SharedFolders(const fs::path& a, const fs::path& b) {
    size_t shared = 0;
    for (auto x = a.begin(), y = b.begin(); x != a.end() && y != b.end() && Lower(PathToUtf8(*x)) == Lower(PathToUtf8(*y)); ++x, ++y) ++shared;
    return shared;
}

// The images and archives standing closest to the installation first: the most folders in common, then those in a
// folder above it, which is where an installation's own CD usually is.
std::vector<fs::path> NearestFirst(std::vector<fs::path> items, const fs::path& root) {
    const auto key = [&](const fs::path& item) {
        return std::make_pair(SharedFolders(item.parent_path(), root), IsPathInside(root, item.parent_path()) ? 1 : 0);
    };
    std::stable_sort(items.begin(), items.end(), [&](const fs::path& a, const fs::path& b) { return key(a) > key(b); });
    return items;
}

size_t Gap(const InstallCheck& check) {
    return check.exe_state == ExeState::kNone ? static_cast<size_t>(-1) : check.missing.size() + check.differs.size();
}

// The CD a DOSBox configuration next to the game mounts, read as text: "imgmount d CD\Stonekeep.iso -t iso".
std::string CdMountedBy(const fs::path& root, const fs::path& selected) {
    for (fs::path folder = root; Within(folder, selected); folder = folder.parent_path()) {
        std::error_code ec;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            if (Lower(PathToUtf8(it->path().extension())) != ".conf" || !it->is_regular_file(ec)) continue;
            std::ifstream stream(it->path());
            std::string line;
            for (int n = 0; n < 600 && std::getline(stream, line); ++n) {
                const std::string lower = Lower(line);
                for (const char* command : {"imgmount d ", "mount d "}) {
                    if (lower.rfind(command, 0) != 0) continue;
                    std::string rest = line.substr(std::string(command).size());
                    const size_t begin = rest.find_first_not_of(" \t\"");
                    if (begin == std::string::npos) continue;
                    rest = rest.substr(begin);
                    return rest.substr(0, rest.find_first_of("\" \t\r\n"));
                }
            }
        }
        if (folder.parent_path() == folder) break;
    }
    return {};
}

bool AllUnder(const std::vector<std::string>& names, const char* prefix) {
    return !names.empty() && std::all_of(names.begin(), names.end(), [&](const std::string& n) { return Lower(n).rfind(prefix, 0) == 0; });
}

std::string ContentKey(const DiscImage& image) {
    std::string key = image.volume();
    for (const DiscEntry& entry : image.entries()) key += "\n" + entry.path + "|" + std::to_string(entry.size);
    return key;
}

bool HasHardDiskPart(const fs::path& root) {
    std::error_code ec;
    return fs::exists(ResolveNoCase(root, "CONFIG"), ec) || fs::is_directory(ResolveNoCase(root, "DATA"), ec);
}

// A CD with no hard-disk installation of its own: its folder, a CD folder under a folder that holds nothing else of the
// game, or a disc image.
bool IsCdAlone(const Finding& finding) {
    if (finding.exe || finding.demo || finding.marker || !finding.stray_exe.empty()) return false;
    return finding.cd_folder || (finding.cd_exe && !HasHardDiskPart(finding.root));
}

// `disc`: the finding is that image, a CD alone.
Candidate Evaluate(const Finding& finding, const fs::path& selected, const Media& media, const DiscoveryOptions& options,
                   const fs::path& disc = {}) {
    Candidate c;
    c.root = finding.root;
    c.depth = DepthOf(disc.empty() ? finding.root : finding.root.parent_path(), selected);
    c.cd_only = !disc.empty() || IsCdAlone(finding);
    if (disc.empty()) c.cd_root = finding.cd_folder ? finding.root : FindCd(finding.root, selected).cd;
    InstallRoots roots{disc.empty() ? c.root : c.root.parent_path(), c.cd_root};
    roots.cd_only = c.cd_only;
    roots.disc = c.disc = disc;
    const std::vector<fs::path> patches = NearestFirst(media.patches, c.root);
    if (!patches.empty()) roots.patch = c.patch = patches.front();
    auto sources = std::make_shared<SourceSet>(roots);
    c.check = ValidateRoots(roots, sources.get());
    if (!c.check.ok && !c.cd_only) {
        for (const fs::path& image : NearestFirst(media.discs, c.root)) {
            roots.disc = image;
            auto image_sources = std::make_shared<SourceSet>(roots);
            InstallCheck attempt = ValidateRoots(roots, image_sources.get());
            if (attempt.ok || Gap(attempt) < Gap(c.check)) {
                c.check = std::move(attempt);
                c.disc = image;
                sources = std::move(image_sources);
            }
            if (c.check.ok) break;
        }
    }
    if (options.diagnostics && !c.check.ok) c.sources = sources;
    if (c.check.ok && !c.check.patch_needed) c.patch.clear();
    const InstallCheck& check = c.check;

    if (check.ok) {
        c.state = CandidateState::kReady;
        return c;
    }
    switch (check.exe_state) {
    case ExeState::kUnsupported:
        c.state = CandidateState::kUnsupported;
        c.reason = check.error;
        return c;
    case ExeState::kUnknown:
        c.state = finding.demo ? CandidateState::kDemo : CandidateState::kIncompatible;
        c.reason = finding.demo ? "A Stonekeep demo or sample, not the full game." : "Executable found, but no supported release uses it: " + check.error + ".";
        return c;
    case ExeState::kSupported: {
        const bool patch_only = check.differs.empty() && AllUnder(check.missing, "patch/");
        c.state = patch_only ? CandidateState::kPatchMissing : CandidateState::kIncomplete;
        if (patch_only) {
            c.reason = check.error + ". Put Interplay's 1.2 patch (SK_P12.ZIP) in the selected folder and remove any other copy in PATCH.";
            c.reason[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(c.reason[0])));
            return c;
        }
        c.reason = check.error;
        c.reason[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(c.reason[0])));
        const bool no_cd = std::any_of(check.missing.begin(), check.missing.end(),
                                       [](const std::string& name) { return Lower(name).rfind("cd/", 0) == 0; });
        if (no_cd) {
            c.reason += ". The CD data was not found in " + PathToUtf8(c.cd_root);
            const std::string mounted = CdMountedBy(finding.root, selected);
            if (!media.discs.empty()) {
                c.reason += ", and none of the " + std::to_string(media.discs.size()) + " disc image(s) in the selection holds this edition's CD";
            } else if (!mounted.empty()) {
                c.reason += ": the DOSBox configuration mounts the CD as " + mounted + ", which is not in the folder";
            }
        }
        c.reason += ".";
        return c;
    }
    case ExeState::kNone: break;
    }
    if (finding.demo) {
        c.state = CandidateState::kDemo;
        c.reason = "A Stonekeep demo or sample, not the full game.";
        return c;
    }
    c.state = CandidateState::kNoExecutable;
    if (!finding.stray_exe.empty()) {
        c.reason = "Found " + PathToUtf8(finding.stray_exe) + " outside a PATCH folder inside the selection. Select the folder that holds PATCH, DATA and CD.";
        return c;
    }
    c.reason = "Game files without a Stonekeep executable (SK.EXE, CD\\DATA\\SK.EXE or PATCH\\SK_V12.EXE).";
    return c;
}

// Names `original` where `text` names the private temporary folder it was unpacked to.
std::string WithOriginal(std::string text, const ImportMedia& media) {
    if (!media.temporary) return text;
    const std::string temporary = PathToUtf8(*media.temporary);
    const std::string original = PathToUtf8(media.original);
    for (size_t at = text.find(temporary); !temporary.empty() && at != std::string::npos; at = text.find(temporary, at + original.size()))
        text.replace(at, temporary.size(), original);
    return text;
}

// The candidates found in what an archive, image or installer was unpacked to, seen as coming from `original`.
void Adopt(DiscoveryResult* result, DiscoveryResult nested, const std::shared_ptr<ImportMedia>& media, const fs::path& original) {
    if (result->error.empty()) result->error = WithOriginal(nested.error, *media);
    result->cancelled = result->cancelled || nested.cancelled;
    result->folders += nested.folders;
    for (auto& candidate : nested.candidates) {
        if (candidate.media) {
            auto inner = std::make_shared<ImportMedia>(*candidate.media);
            inner->original = original;
            candidate.reason = WithOriginal(candidate.reason, *inner);
            candidate.media = std::move(inner);
        } else {
            candidate.media = media;
        }
        candidate.reason = WithOriginal(candidate.reason, *media);
        result->candidates.push_back(std::move(candidate));
    }
}

} // namespace

static DiscoveryResult DiscoverFolder(const fs::path& selected_input, const DiscoveryOptions& options, bool archive);

// Unpacks the installers and searches what they hold. Installers inside installers are not followed.
// `problem`: why another installer in the selection could not be read.
static void SearchInstallers(DiscoveryResult* result, std::vector<InnoInstaller>& installers, const fs::path& original,
                             const DiscoveryOptions& options, const std::string& problem) {
    if (installers.empty()) {
        if (result->error.empty() && result->candidates.empty()) result->error = problem;
        return;
    }
    DiscoveryResult unpacked;
    auto media = ExpandInstallers(original, installers, options, &unpacked);
    result->cancelled = result->cancelled || unpacked.cancelled;
    if (!media) {
        if (result->error.empty()) result->error = unpacked.error;
        return;
    }
    DiscoveryOptions inner = options;
    inner.scan_installers = false;
    const size_t before = result->candidates.size();
    Adopt(result, DiscoverFolder(*media->temporary, inner, true), media, original);
    if (result->error.empty() && !result->cancelled && result->candidates.size() == before)
        result->error = problem.empty() ? "The installer does not contain Stonekeep." : problem;
}

static DiscoveryResult DiscoverFolder(const fs::path& selected_input, const DiscoveryOptions& options, bool archive) {
    DiscoveryResult result;
    result.selected = selected_input;
    std::error_code ec;
    if (selected_input.empty() || !fs::is_directory(selected_input, ec)) {
        result.selected_missing = true;
        return result;
    }
    const fs::path selected = Canonical(selected_input);
    Scanner scanner(selected, options, &result);
    scanner.Run();
    if (result.cancelled) return result;

    if (archive) {
        for (const auto& path : scanner.discs()) {
            if (IsCueSheet(path) && !DiscImage::Open(path, &result.error)) return result;
        }
    }
    const Media media = ReadableMedia(scanner.discs(), options.official_patch ? scanner.patches() : std::vector<fs::path>());
    std::vector<Finding> found;
    for (const auto& [key, finding] : scanner.findings()) found.push_back(finding);
    // Of two nested findings the stronger stands: an executable, then an install's own files, then a CD folder alone.
    const auto rank = [](const Finding& f) {
        return f.exe || f.demo || !f.stray_exe.empty() ? 2 : f.cd_folder || (f.cd_exe && !f.marker) ? 0 : 1;
    };
    for (const Finding& finding : found) {
        const bool outranked = std::any_of(found.begin(), found.end(), [&](const Finding& other) {
            return &other != &finding && rank(other) > rank(finding) &&
                   (IsPathInside(other.root, finding.root) || IsPathInside(finding.root, other.root));
        });
        if (outranked) continue;
        if (options.cancel && options.cancel()) {
            result.cancelled = true;
            return result;
        }
        if (options.progress) options.progress({result.folders, finding.root});
        result.candidates.push_back(Evaluate(finding, selected, media, options));
    }
    if (options.cd_alone) {
        for (const fs::path& cd : scanner.cd_folders()) {
            Finding finding;
            finding.root = cd;
            finding.cd_folder = true;
            result.candidates.push_back(Evaluate(finding, selected, media, options));
        }
    }
    // A Stonekeep CD image that no installation in the selection is ready with is a CD alone. An ISO and a BIN/CUE of
    // the same CD are one disc.
    std::set<std::string> taken;
    if (!options.cd_alone) {
        for (const Candidate& c : result.candidates) {
            if (c.state != CandidateState::kReady || c.disc.empty()) continue;
            if (const std::shared_ptr<const DiscImage> image = DiscImage::Open(c.disc, nullptr)) taken.insert(ContentKey(*image));
        }
    }
    bool unpacked = !options.scan_repack;
    for (const fs::path& disc : media.discs) {
        const std::shared_ptr<const DiscImage> image = DiscImage::Open(disc, nullptr);
        if (!unpacked && image && !image->Find("DATA/SK.EXE") && image->Find("SETUP/STONEKEEP.MSI")) {
            const auto* cab = image->Find("SETUP/DATA1.CAB");
            if (cab && cab->size == 398926068) {
                unpacked = true;
                auto source = ExpandRepack(*image, *cab, options, &result);
                if (result.cancelled) return result;
                if (source) {
                    source->original = disc;
                    Finding finding;
                    finding.root = *source->temporary / "data.iso";
                    auto candidate = Evaluate(finding, *source->temporary, {}, options, finding.root);
                    candidate.media = std::move(source);
                    result.candidates.push_back(std::move(candidate));
                }
                continue;
            }
        }
        if (!image || !image->Find("DATA/SK.EXE") || !taken.insert(ContentKey(*image)).second) continue;
        if (options.cancel && options.cancel()) {
            result.cancelled = true;
            return result;
        }
        Finding finding;
        finding.root = disc;
        result.candidates.push_back(Evaluate(finding, selected, media, options, disc));
    }
    const bool ready = std::any_of(result.candidates.begin(), result.candidates.end(),
                                   [](const Candidate& c) { return c.state == CandidateState::kReady; });
    if (options.scan_installers && !ready) {
        std::string problem;
        std::vector<InnoInstaller> installers = FindInstallers(scanner.programs(), &problem);
        for (const fs::path& disc : media.discs) {
            const std::shared_ptr<const DiscImage> image = DiscImage::Open(disc, nullptr);
            if (!image || image->Find("DATA/SK.EXE")) continue;
            for (InnoInstaller& installer : FindInstallers(image, &problem)) {
                installer.name = PathToUtf8(disc.filename()) + "/" + installer.name;
                installers.push_back(std::move(installer));
            }
        }
        SearchInstallers(&result, installers, selected, options, problem);
        if (result.cancelled) return result;
    }
    std::sort(result.candidates.begin(), result.candidates.end(), [](const Candidate& a, const Candidate& b) {
        return a.depth != b.depth ? a.depth < b.depth : PathToUtf8(a.root) < PathToUtf8(b.root);
    });
    return result;
}

static DiscoveryResult DiscoverSelection(const fs::path& selected_input, const DiscoveryOptions& options) {
    DiscoveryResult result;
    result.selected = selected_input;
    std::error_code ec;
    if (selected_input.empty() || !fs::exists(selected_input, ec)) {
        result.selected_missing = true;
        return result;
    }
    if (HasLinkComponent(selected_input)) {
        result.error = "Select the original game files instead of a link.";
        return result;
    }
    try {
        if (fs::is_directory(selected_input, ec)) return DiscoverFolder(selected_input, options, false);
    } catch (const std::exception&) {
        result.error = "Cannot read the selected game file. Check available memory and disk space.";
        return result;
    }
    const auto path = Canonical(selected_input);
    const auto ext = NameOf(path.extension());
    const bool image_file = ext == ".cue" || ext == ".iso" || ext == ".bin" || ext == ".inst" || ext == ".gog";
    const bool installer = ext == ".exe" && options.scan_installers;
    if (!fs::is_regular_file(path, ec) || (ext != ".zip" && !installer && !image_file)) {
        result.error = "Select an ISO, BIN, CUE or ZIP file, a GOG.com installer (EXE) or the game folder.";
        return result;
    }
    if (options.cancel && options.cancel()) {
        result.cancelled = true;
        return result;
    }
    try {
        if (ext == ".zip") {
            auto media = ExpandGameZip(path, options, &result);
            if (!media) return result;
            Adopt(&result, DiscoverFolder(*media->temporary, options, true), media, path);
            if (result.error.empty() && result.candidates.empty()) result.error = "No complete Stonekeep installation or CD was found in the ZIP.";
            return result;
        }
        if (installer) {
            if (options.progress) options.progress({0, path});
            std::string problem;
            std::vector<InnoInstaller> installers = FindInstallers(std::vector<fs::path>{path}, &problem);
            if (installers.empty() && problem.empty()) {
                const fs::path cd = path.parent_path();
                if (fs::is_regular_file(ResolveNoCase(cd, "DATA/SK.EXE"), ec) && fs::is_regular_file(ResolveNoCase(cd, "DATA/MASTER"), ec)) {
                    result = DiscoverFolder(cd, options, false);
                    result.selected = selected_input;
                    return result;
                }
                result.error = "This program is not a Stonekeep installer. Select the game's GOG.com installer, a CD image, a ZIP file or the game folder.";
                return result;
            }
            SearchInstallers(&result, installers, path, options, problem);
            return result;
        }
        if (options.progress) options.progress({0, path});
        const auto image = DiscImage::Open(path, &result.error);
        if (!image) return result;
        auto media = std::make_shared<ImportMedia>();
        media->original = path;
        Finding finding;
        finding.root = path;
        if (!image->Find("DATA/SK.EXE")) {
            const auto* cabinet = image->Find("SETUP/DATA1.CAB");
            if (!cabinet || !image->Find("SETUP/STONEKEEP.MSI")) {
                std::string problem;
                std::vector<InnoInstaller> installers;
                if (options.scan_installers) installers = FindInstallers(image, &problem);
                if (installers.empty() && problem.empty()) {
                    result.error = "This image does not contain a Stonekeep CD or installer.";
                    return result;
                }
                SearchInstallers(&result, installers, path, options, problem);
                return result;
            }
            media = ExpandRepack(*image, *cabinet, options, &result);
            if (!media) return result;
            media->original = path;
            finding.root = *media->temporary / "data.iso";
        }
        auto candidate = Evaluate(finding, finding.root.parent_path(), {}, options, finding.root);
        candidate.media = std::move(media);
        result.candidates.push_back(std::move(candidate));
    } catch (const std::exception&) {
        result.candidates.clear();
        result.error = "Cannot read the selected game file. Check available memory and disk space.";
    }
    return result;
}

DiscoveryResult DiscoverInstallations(const fs::path& selected_input, const DiscoveryOptions& options) {
    DiscoveryResult result = DiscoverSelection(selected_input, options);
    if (options.diagnostics && !result.cancelled) DiagnoseUnimportable(&result, options);
    for (Candidate& candidate : result.candidates) candidate.sources.reset();
    return result;
}

std::vector<const Candidate*> ReadyCandidates(const DiscoveryResult& result) {
    std::vector<const Candidate*> ready;
    if (result.cancelled) return ready;
    for (const Candidate& candidate : result.candidates)
        if (candidate.state == CandidateState::kReady) ready.push_back(&candidate);
    return ready;
}

const char* StateLabel(CandidateState state) {
    switch (state) {
    case CandidateState::kReady: return "Ready";
    case CandidateState::kIncomplete: return "Incomplete";
    case CandidateState::kPatchMissing: return "Patch missing";
    case CandidateState::kIncompatible: return "Incompatible";
    case CandidateState::kUnsupported: return "Not supported";
    case CandidateState::kNoExecutable: return "No executable";
    case CandidateState::kDemo: return "Demo";
    }
    return "";
}

std::string CandidateLocation(const Candidate& candidate) {
    if (!candidate.media || !candidate.media->temporary) return PathToUtf8(candidate.root);
    std::string location = PathToUtf8(candidate.media->original);
    const fs::path& temporary = *candidate.media->temporary;
    const fs::path inside = candidate.root.lexically_relative(temporary);
    std::string relative = PathToUtf8(inside);
    std::replace(relative.begin(), relative.end(), '\\', '/');
    if (!relative.empty() && relative != "." && relative.rfind("..", 0) != 0 && relative != "data.iso") location += " > " + relative;
    return location;
}

std::string CandidateTitle(const Candidate& candidate) {
    if (!candidate.check.version_name.empty()) return candidate.check.version_name;
    switch (candidate.state) {
    case CandidateState::kDemo: return "Stonekeep demo or sample";
    case CandidateState::kNoExecutable: return "Stonekeep files without an executable";
    case CandidateState::kIncompatible: return "Unrecognised Stonekeep executable";
    default: return "Unidentified Stonekeep installation";
    }
}

std::string DescribeNoInstallation(const DiscoveryResult& result) {
    std::string text;
    const auto add = [&](const std::string& line) { text += (text.empty() ? "" : "\n") + line; };
    if (result.selected_missing) return "The selected folder does not exist.";
    if (result.cancelled) return "The search was cancelled.";
    if (!result.error.empty()) return result.error;
    if (result.candidates.empty()) {
        add("No Stonekeep executable (SK.EXE or SK_V12.EXE) was found in " + PathToUtf8(result.selected) + " or its subfolders (" +
            std::to_string(result.folders) + " folders searched, up to " + std::to_string(kDiscoveryDepth) + " levels deep).");
    } else {
        size_t shown = 0;
        for (const Candidate& candidate : result.candidates) {
            if (shown++ == 6) {
                add("and " + std::to_string(result.candidates.size() - 6) + " more folders with Stonekeep files.");
                break;
            }
            add(CandidateLocation(candidate) + ": " + StateLabel(candidate.state) + ". " + candidate.reason);
        }
    }
    if (result.unreadable) add(std::to_string(result.unreadable) + " folder(s) could not be read (access denied), so they were not searched.");
    if (result.depth_limit) add("The search stops " + std::to_string(kDiscoveryDepth) + " levels below the selected folder; deeper folders were not searched.");
    if (result.truncated) add("The search stopped after " + std::to_string(kDiscoveryFolders) + " folders. Select a folder closer to the game.");
    if (result.links_skipped) add(std::to_string(result.links_skipped) + " link(s) leaving the selected folder were not followed.");
    return text;
}

} // namespace sk
