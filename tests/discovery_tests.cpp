// Discovery of the original installations inside a selected folder, on synthetic installs in a temp folder: depth,
// roots, the four editions that share one executable, a localized release found by its own executable with or without
// its PATCH folder, several installs, links, limits, import and saves.
// STONEKEEP_REAL_INSTALLS=<folder> adds a read-only pass over real installs (never written to).
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "core/discovery.h"
#include "core/game_version.h"
#include "core/install.h"
#include "core/paths.h"
#include "core/sha256.h"

namespace fs = std::filesystem;

namespace {

int g_failures = 0;
#define CHECK(condition)                                                                       \
    do {                                                                                       \
        if (!(condition)) {                                                                    \
            std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);                 \
            ++g_failures;                                                                      \
        }                                                                                      \
    } while (0)

std::string Hash(const std::string& text) { return sk::Sha256Hex(reinterpret_cast<const uint8_t*>(text.data()), text.size()); }

const std::string kExe = "stonekeep 1.2 executable";
const std::string kNative = "localized native executable";
const std::string kLocal = "localized release executable";
const std::string kOld = "retail 1.0 executable";
const std::string kGroup24 = "group24";

struct Edition {
    const char* id;
    const char* master;
    bool patch;  // the executable is PATCH/SK_V12.EXE, as in the GOG localizations
};
const Edition kEn{"t-en", "master-en", false};
const Edition kFr{"t-fr", "master-fr", true};
const Edition kDe{"t-de", "master-de", true};
const Edition kPt{"t-pt", "master-pt", true};
const Edition kAll[] = {kEn, kFr, kDe, kPt};

std::string Catalog() {
    std::string out;
    for (const Edition& e : kAll) {
        const std::string exe_path = e.patch ? "PATCH/SK_V12.EXE" : "SK.EXE";
        const std::string master = e.master;
        out += std::string("[") + e.id + "]\nname = Test " + e.id + "\nversion = 1.2\ntext_language = Text " + e.id +
               "\nvoice_language = Voice " + e.id + "\nexe = " + exe_path + "\nexe_size = " + std::to_string(kExe.size()) +
               "\nexe_sha256 = " + Hash(kExe) + "\nrequired = " +
               (e.patch ? "PATCH/SK_V12.EXE" : "SK.EXE") +
               "|CONFIG|DATA|CD/DATA|CD/MOVIES|CD/DATA/MASTER|CD/DATA/VOICES|CD/MOVIES/IPLOGOH.MVE|DATA/GROUP01|DATA/GROUP24" +
               "\nkey_files = " + exe_path + "|" + std::to_string(kExe.size()) + "|" + Hash(kExe) + ";CD/DATA/MASTER|" +
               std::to_string(master.size()) + "|" + Hash(master) + ";DATA/GROUP24|" + std::to_string(kGroup24.size()) + "|" +
               Hash(kGroup24) + "\n";
    }
    out += "[t-local]\nname = Test local\nversion = 1.05\nprepared_version = 1.2\ntext_language = Text t-local\nvoice_language = "
           "Voice t-local\nexe = CD/DATA/SK.EXE\nexe_size = " + std::to_string(kLocal.size()) + "\nexe_sha256 = " + Hash(kLocal) +
           "\nalso_exe = PATCH/SK_V12.EXE|" + std::to_string(kExe.size()) + "|" + Hash(kExe) + "\ncode_sha256 = " + Hash(kExe) +
           "\nrun_as = PATCH/SK_V12.EXE\nrequired = CONFIG|DATA|CD/DATA|CD/MOVIES|CD/DATA/MASTER|CD/DATA/VOICES|CD/MOVIES/IPLOGOH.MVE|"
           "DATA/GROUP01|DATA/GROUP24\nkey_files = CD/DATA/MASTER|11|" + Hash("master-loca") + ";DATA/GROUP24|" +
           std::to_string(kGroup24.size()) + "|" + Hash(kGroup24) + "\n";
    out += "[t-native]\nname = Test native\nversion = 1.05\nexe = CD/DATA/SK.EXE\nexe_size = " + std::to_string(kNative.size()) +
           "\nexe_sha256 = " + Hash(kNative) + "\nsupported = 0\nnote = a release this port does not run\n";
    out += "[t-old]\nname = Test retail 1.0\nversion = 1.0\nexe = SK.EXE\nexe_size = " + std::to_string(kOld.size()) +
           "\nexe_sha256 = " + Hash(kOld) + "\nsupported = 0\nnote = replaced by the official 1.2 patch\n";
    return out;
}

void Write(const fs::path& path, const std::string& content) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << content;
}

std::string Content(const Edition& e, const std::string& rel) {
    if (rel == "SK.EXE" || rel == "PATCH/SK_V12.EXE") return kExe;
    if (rel == "CD/DATA/MASTER") return e.master;
    if (rel == "DATA/GROUP24") return kGroup24;
    return rel;
}

std::vector<std::string> Files(const Edition& e) {
    std::vector<std::string> files = e.patch ? std::vector<std::string>{"PATCH/SK_V12.EXE", "PATCH/WAHOOKA.S02", "PATCH/DOMBUR.S10"}
                                             : std::vector<std::string>{"SK.EXE"};
    for (const char* rel : {"CONFIG", "DATA/GROUP01", "DATA/GROUP24", "CD/DATA/MASTER", "CD/DATA/VOICES", "CD/MOVIES/IPLOGOH.MVE"})
        files.push_back(rel);
    return files;
}

// `cd` empty: the CD folder is inside the install.
void Build(const fs::path& root, const Edition& e, const std::set<std::string>& skip = {}, const fs::path& cd = {}) {
    for (const std::string& rel : Files(e)) {
        if (skip.count(rel)) continue;
        const bool on_cd = rel.rfind("CD/", 0) == 0;
        Write((on_cd && !cd.empty() ? cd / rel.substr(3) : root / rel), Content(e, rel));
    }
}

const sk::Candidate* Only(const sk::DiscoveryResult& found) {
    return found.candidates.size() == 1 ? &found.candidates.front() : nullptr;
}

bool Contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

bool SamePath(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    return fs::weakly_canonical(a, ec) == fs::weakly_canonical(b, ec);
}

std::map<std::string, std::string> Snapshot(const fs::path& root) {
    std::map<std::string, std::string> files;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code status;
        const std::string rel = sk::PathToUtf8(it->path().lexically_relative(root));
        files[rel] = it->is_regular_file(status) ? std::to_string(fs::file_size(it->path(), status)) + "|" +
                                                       std::to_string(static_cast<long long>(fs::last_write_time(it->path(), status).time_since_epoch().count()))
                                                 : "dir";
    }
    return files;
}

bool MakeLink(const fs::path& link, const fs::path& target) {
#ifdef _WIN32
    std::string from = link.string(), to = target.string();
    std::replace(from.begin(), from.end(), '/', '\\');
    std::replace(to.begin(), to.end(), '/', '\\');
    return std::system(("cmd /c mklink /J \"" + from + "\" \"" + to + "\" >nul 2>&1").c_str()) == 0;
#else
    std::error_code ec;
    fs::create_directory_symlink(target, link, ec);
    return !ec;
#endif
}

void RemoveLink(const fs::path& link) {
    std::error_code ec;
    fs::remove(link, ec);
}

class Temp {
public:
    Temp() {
        root_ = fs::temp_directory_path() / "stonekeep_discovery_tests";
        Clear();
        fs::create_directories(root_);
    }
    ~Temp() { Clear(); }
    fs::path Dir(const std::string& name) const {
        fs::path dir = root_ / sk::PathFromUtf8(name);
        fs::create_directories(dir);
        return dir;
    }
    const fs::path& root() const { return root_; }

private:
    // Only the folder this test owns, directly inside the temp folder, is ever removed.
    void Clear() {
        std::error_code ec;
        if (root_.empty() || root_.filename() != "stonekeep_discovery_tests" || !SamePath(root_.parent_path(), fs::temp_directory_path())) return;
        fs::remove_all(root_, ec);
    }
    fs::path root_;
};

void TestDepth(const Temp& temp) {
    for (int level = 0; level <= 6; ++level) {
        const fs::path selection = temp.Dir("depth" + std::to_string(level));
        fs::path root = selection;
        for (int i = 0; i < level; ++i) root /= "level" + std::to_string(i);
        Build(root, kEn);
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        if (level <= 5) {
            const sk::Candidate* candidate = Only(found);
            CHECK(candidate && candidate->state == sk::CandidateState::kReady && SamePath(candidate->root, root));
            CHECK(candidate && candidate->depth == level);
            CHECK(candidate && candidate->check.version_id == "t-en");
        } else {
            CHECK(found.candidates.empty());
            CHECK(found.depth_limit);
            const std::string text = sk::DescribeNoInstallation(found);
            CHECK(Contains(text, "No Stonekeep executable") && Contains(text, "5 levels"));
        }
    }
}

void TestRoots(const Temp& temp) {
    {   // the executable PATCH\SK_V12.EXE gives the root above PATCH
        const fs::path selection = temp.Dir("patch");
        Build(selection / "x" / "install", kDe);
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Only(found);
        CHECK(candidate && candidate->state == sk::CandidateState::kReady && SamePath(candidate->root, selection / "x" / "install"));
        CHECK(candidate && candidate->check.exe == "PATCH/SK_V12.EXE");
        CHECK(candidate && candidate->check.missing.empty() && candidate->reason.empty());
    }
    {   // the C and CD structure: the CD is a sibling of the installed-game folder
        const fs::path selection = temp.Dir("sibling");
        Build(selection / "C", kEn, {"CD/DATA/MASTER", "CD/DATA/VOICES", "CD/MOVIES/IPLOGOH.MVE"}, selection / "CD");
        Write(selection / "CD" / "DATA" / "MASTER", "master-en");
        Write(selection / "CD" / "DATA" / "VOICES", "CD/DATA/VOICES");
        Write(selection / "CD" / "MOVIES" / "IPLOGOH.MVE", "CD/MOVIES/IPLOGOH.MVE");
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Only(found);
        CHECK(candidate && candidate->state == sk::CandidateState::kReady);
        CHECK(candidate && SamePath(candidate->root, selection / "C") && SamePath(candidate->cd_root, selection / "CD"));
        // and it imports into the normalized layout
        sk::ImportOptions options;
        options.source = candidate->root;
        options.cd_root = candidate->cd_root;
        options.destination = temp.Dir("sibling_out") / "not_created_yet" / "t-en";  // the first import creates the game folder
        options.staging_root = temp.Dir("sibling_stage");
        const sk::ImportResult imported = sk::ImportGame(options, nullptr, nullptr);
        CHECK(imported.ok);
        CHECK(fs::exists(options.destination / "CD" / "DATA" / "MASTER"));
        CHECK(sk::ValidateInstalled(options.destination).ok);
    }
    {   // lowercase names, as the German original has them
        const fs::path selection = temp.Dir("lowercase");
        for (const std::string& rel : Files(kEn)) {
            std::string lower = rel;
            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            Write(selection / lower, Content(kEn, rel));
        }
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Only(found);
        CHECK(candidate && candidate->state == sk::CandidateState::kReady);
    }
    {   // spaces and accents
        const fs::path selection = temp.Dir("Instala\xC3\xA7\xC3\xA3o do Stonekeep");
        const fs::path root = selection / sk::PathFromUtf8("Edi\xC3\xA7\xC3\xA3o Brasileira") / sk::PathFromUtf8("com espa\xC3\xA7o");
        Build(root, kPt);
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Only(found);
        CHECK(candidate && candidate->state == sk::CandidateState::kReady && candidate->check.version_id == "t-pt");
        CHECK(candidate && SamePath(candidate->root, root));
    }
}

void TestEditions(const Temp& temp) {
    const fs::path selection = temp.Dir("editions");
    for (const Edition& e : kAll) Build(selection / e.id, e);
    const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
    CHECK(found.candidates.size() == 4);
    CHECK(sk::ReadyCandidates(found).size() == 4);
    std::set<std::string> ids, hashes;
    for (const sk::Candidate& c : found.candidates) {
        ids.insert(c.check.version_id);
        hashes.insert(c.check.exe_sha256);
        CHECK(c.reason.empty() && c.check.missing.empty());
        CHECK(sk::FindVersion(c.check.version_id) && Contains(c.check.version_name, "Test " + c.check.version_id));
    }
    CHECK(ids.size() == 4);
    CHECK(hashes.size() == 1);  // one executable, four editions: told apart by their data

    {   // the folder's name is never the identity
        const fs::path misleading = temp.Dir("misleading");
        Build(misleading / "German", kFr);
        const sk::DiscoveryResult one = sk::DiscoverInstallations(misleading);
        const sk::Candidate* candidate = Only(one);
        CHECK(candidate && candidate->check.version_id == "t-fr");
    }
    {   // a tie between editions is never resolved by guessing, and no other edition is named
        const fs::path unknown = temp.Dir("unknown_data");
        Build(unknown, kFr, {"CD/DATA/MASTER"});
        Write(unknown / "CD" / "DATA" / "MASTER", "master of a fifth edition");
        const sk::DiscoveryResult one = sk::DiscoverInstallations(unknown);
        const sk::Candidate* candidate = Only(one);
        CHECK(candidate && candidate->state != sk::CandidateState::kReady);
        CHECK(candidate && Contains(candidate->check.error, "matches none"));
    }
}

// A localized release is found by its own CD\DATA\SK.EXE, with or without the PATCH folder of the official 1.2
// executable; the prepared folder keeps its executable and never needs that folder.
void BuildLocal(const fs::path& root, bool patch) {
    for (const char* rel : {"CONFIG", "DATA/GROUP01", "CD/DATA/VOICES", "CD/MOVIES/IPLOGOH.MVE"}) Write(root / rel, rel);
    Write(root / "DATA" / "GROUP24", kGroup24);
    Write(root / "CD" / "DATA" / "MASTER", "master-loca");
    Write(root / "CD" / "DATA" / "SK.EXE", kLocal);
    if (patch) Write(root / "PATCH" / "SK_V12.EXE", kExe);
}

void TestLocalizedOwnExecutable(const Temp& temp) {
    for (const bool patch : {true, false}) {
        const fs::path selection = temp.Dir(patch ? "local_patch" : "local_alone");
        BuildLocal(selection / "game", patch);
        const std::map<std::string, std::string> before = Snapshot(selection);
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Only(found);
        CHECK(candidate && candidate->state == sk::CandidateState::kReady && candidate->check.version_id == "t-local");
        if (!candidate) continue;
        CHECK(SamePath(candidate->root, selection / "game") && candidate->check.exe == "CD/DATA/SK.EXE");
        CHECK(candidate->check.exe_sha256 == Hash(kLocal) && candidate->check.code_sha256 == Hash(kExe));
        CHECK(candidate->check.run_as == "PATCH/SK_V12.EXE" && candidate->check.version_number == "1.05");
        sk::ImportOptions options;
        options.source = candidate->root;
        options.cd_root = candidate->cd_root;
        options.destination = temp.Dir(patch ? "local_patch_out" : "local_alone_out") / "t-local";
        options.staging_root = temp.Dir(patch ? "local_patch_stage" : "local_alone_stage");
        CHECK(sk::ImportGame(options, nullptr, nullptr).ok);
        CHECK(fs::exists(options.destination / "CD" / "DATA" / "SK.EXE") && !fs::exists(options.destination / "PATCH"));
        const sk::InstallCheck installed = sk::ValidateInstalled(options.destination);
        CHECK(installed.ok && installed.version_id == "t-local" && installed.code_sha256 == Hash(kExe));
        CHECK(Snapshot(selection) == before);
    }
    {   // an extracted CD folder above a hard-disk install without any executable belongs to that install
        const fs::path selection = temp.Dir("local_cd_above");
        BuildLocal(selection / "C" / "GAME", false);
        fs::rename(selection / "C" / "GAME" / "CD", selection / "CD");
        Write(selection / "C" / "GAME" / "SK.BAT", "@echo off");
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Only(found);
        CHECK(candidate && candidate->state == sk::CandidateState::kReady && SamePath(candidate->root, selection / "C" / "GAME"));
        CHECK(candidate && SamePath(candidate->cd_root, selection / "CD") && candidate->check.version_id == "t-local");
    }
}

void TestMultipleAndDuplicates(const Temp& temp) {
    const fs::path selection = temp.Dir("several");
    Build(selection / "a", kFr);
    Build(selection / "b" / "deeper", kDe);
    Build(selection / "c", kEn, {"DATA/GROUP24"});
    const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
    CHECK(found.candidates.size() == 3);
    CHECK(sk::ReadyCandidates(found).size() == 2);
    CHECK(found.candidates.front().depth <= found.candidates.back().depth);

    // the same installation reached through a link is one candidate
    const fs::path linked = temp.Dir("duplicates");
    Build(linked / "real", kPt);
    if (MakeLink(linked / "alias", linked / "real")) {
        const sk::DiscoveryResult once = sk::DiscoverInstallations(linked);
        CHECK(once.candidates.size() == 1);
        RemoveLink(linked / "alias");
    } else {
        std::puts("skipped: links cannot be created here");
    }
    {   // a copy of the same edition elsewhere stays a distinct candidate
        const fs::path twins = temp.Dir("twins");
        Build(twins / "one", kDe);
        Build(twins / "two", kDe);
        const sk::DiscoveryResult two = sk::DiscoverInstallations(twins);
        CHECK(two.candidates.size() == 2 && sk::ReadyCandidates(two).size() == 2);
    }
}

void TestStates(const Temp& temp) {
    {   // incomplete: only the identified edition is judged and named
        const fs::path selection = temp.Dir("incomplete");
        Build(selection, kEn, {"DATA/GROUP24", "CD/DATA/VOICES"});
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Only(found);
        CHECK(candidate && candidate->state == sk::CandidateState::kIncomplete);
        CHECK(candidate && Contains(candidate->reason, "GROUP24") && Contains(candidate->reason, "VOICES"));
        CHECK(candidate && !Contains(candidate->reason, "t-fr") && !Contains(candidate->reason, "PATCH"));
    }
    {   // an executable no release uses
        const fs::path selection = temp.Dir("incompatible");
        Write(selection / "SK.EXE", "some other program");
        Write(selection / "DATA" / "GROUP01", "x");
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Only(found);
        CHECK(candidate && candidate->state == sk::CandidateState::kIncompatible);
        CHECK(candidate && Contains(candidate->reason, "no supported release"));
    }
    {   // a release this port does not run
        const fs::path selection = temp.Dir("old");
        Write(selection / "SK.EXE", kOld);
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Only(found);
        CHECK(candidate && candidate->state == sk::CandidateState::kUnsupported);
        CHECK(candidate && Contains(candidate->reason, "replaced by the official 1.2 patch"));
        const fs::path native = temp.Dir("native");
        Write(native / "CD" / "DATA" / "SK.EXE", kNative);
        const sk::DiscoveryResult found_native = sk::DiscoverInstallations(native);
        const sk::Candidate* native_candidate = Only(found_native);
        CHECK(native_candidate && native_candidate->state == sk::CandidateState::kUnsupported);
        CHECK(native_candidate && SamePath(native_candidate->root, native));
    }
    {   // demos and samples are never installations
        const fs::path selection = temp.Dir("demo");
        Write(selection / "demo" / "SKDEMO.EXE", "demo");
        Write(selection / "sample" / "SKSAMPLE.EXE", "sample");
        Write(selection / "preview" / "PREVIEW.EXE", "preview");
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        CHECK(found.candidates.size() == 3);
        CHECK(sk::ReadyCandidates(found).empty());
        for (const sk::Candidate& c : found.candidates) CHECK(c.state == sk::CandidateState::kDemo);
        Write(selection / "demo2" / "SK.EXE", "the demo's own executable");
        Write(selection / "demo2" / "SKDEMO.EXE", "demo");
        const sk::DiscoveryResult with_exe = sk::DiscoverInstallations(selection / "demo2");
        CHECK(Only(with_exe) && Only(with_exe)->state == sk::CandidateState::kDemo);
    }
    {   // game files and no executable (the disc image case): no SK.EXE complaint about the root
        const fs::path selection = temp.Dir("no_exe");
        Write(selection / "SK.BAT", "@echo off");
        Write(selection / "DATA" / "GROUP01", "x");
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Only(found);
        CHECK(candidate && candidate->state == sk::CandidateState::kNoExecutable);
    }
    {   // nothing at all
        const fs::path selection = temp.Dir("empty");
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        CHECK(found.candidates.empty() && !found.depth_limit);
        CHECK(Contains(sk::DescribeNoInstallation(found), "No Stonekeep executable"));
        const sk::DiscoveryResult missing = sk::DiscoverInstallations(selection / "does_not_exist");
        CHECK(missing.selected_missing && Contains(sk::DescribeNoInstallation(missing), "does not exist"));
        const sk::DiscoveryResult none = sk::DiscoverInstallations(fs::path());
        CHECK(none.selected_missing);
    }
}

void TestLinksAndLimits(const Temp& temp) {
    const fs::path outside = temp.Dir("outside");
    Build(outside, kEn);
    const fs::path selection = temp.Dir("inside");
    if (MakeLink(selection / "escape", outside)) {
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        CHECK(found.candidates.empty());
        CHECK(found.links_skipped >= 1);
        RemoveLink(selection / "escape");
    } else {
        std::puts("skipped: links cannot be created here");
    }
    const fs::path cycle = temp.Dir("cycle");
    Build(cycle / "install", kFr);
    if (MakeLink(cycle / "install" / "again", cycle)) {
        const sk::DiscoveryResult found = sk::DiscoverInstallations(cycle);
        CHECK(found.candidates.size() == 1);
        RemoveLink(cycle / "install" / "again");
    }
    {   // a bounded search and a cancellable one
        const fs::path wide = temp.Dir("wide");
        for (int i = 0; i < 12; ++i) fs::create_directories(wide / ("folder" + std::to_string(i)));
        Build(wide / "zzz", kEn);
        sk::DiscoveryOptions options;
        options.max_folders = 5;
        const sk::DiscoveryResult limited = sk::DiscoverInstallations(wide, options);
        CHECK(limited.truncated && limited.folders <= 5);
        CHECK(Contains(sk::DescribeNoInstallation(limited), "stopped after"));
        int calls = 0;
        sk::DiscoveryOptions cancel;
        cancel.cancel = [&] { return ++calls > 2; };
        const sk::DiscoveryResult cancelled = sk::DiscoverInstallations(wide, cancel);
        CHECK(cancelled.cancelled && cancelled.candidates.empty());
        int reported = 0;
        sk::DiscoveryOptions watching;
        watching.progress = [&](const sk::DiscoveryProgress& progress) { reported = std::max(reported, progress.folders); };
        const sk::DiscoveryResult full = sk::DiscoverInstallations(wide, watching);
        CHECK(reported >= 13 && full.candidates.size() == 1);
    }
#ifdef _WIN32
    {   // a folder that cannot be read is counted, not fatal
        const fs::path selection2 = temp.Dir("denied");
        Build(selection2 / "ok", kPt);
        const fs::path locked = selection2 / "locked";
        fs::create_directories(locked);
        const std::string path = locked.string();
        if (std::system(("icacls \"" + path + "\" /deny *S-1-1-0:(RX) >nul 2>&1").c_str()) == 0) {
            const sk::DiscoveryResult found = sk::DiscoverInstallations(selection2);
            CHECK(found.unreadable >= 1);
            CHECK(Only(found) && Only(found)->state == sk::CandidateState::kReady);
            CHECK(Contains(sk::DescribeNoInstallation(found), "access denied"));
            std::system(("icacls \"" + path + "\" /remove:d *S-1-1-0 >nul 2>&1").c_str());
        } else {
            std::puts("skipped: access cannot be denied here");
        }
    }
#endif
}

void TestImportKeepsEverything(const Temp& temp) {
    const fs::path selection = temp.Dir("originals");
    Build(selection / "fr", kFr);
    Build(selection / "de", kDe);
    for (const char* junk : {"DOSBOX.conf", "SK.BAT", "SK_PATCH.BAT", "STONKEEP.PIF", "SETUP.EXE", "unins000.exe", "Stonekeep.lnk"})
        Write(selection / "fr" / junk, "not game data");
    const std::map<std::string, std::string> before = Snapshot(selection);

    const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
    const std::vector<const sk::Candidate*> ready = sk::ReadyCandidates(found);
    CHECK(ready.size() == 2);

    const fs::path prepared = temp.Dir("prepared");
    auto import = [&](const sk::Candidate& candidate) {
        sk::ImportOptions options;
        options.source = candidate.root;
        options.cd_root = candidate.cd_root;
        options.destination = prepared / candidate.check.version_id;
        options.staging_root = temp.Dir("staging");
        return sk::ImportGame(options, nullptr, nullptr);
    };
    for (const sk::Candidate* candidate : ready) CHECK(import(*candidate).ok);
    CHECK(Snapshot(selection) == before);  // the originals are only read

    const fs::path fr = prepared / "t-fr", de = prepared / "t-de";
    CHECK(sk::ValidateInstalled(fr).ok && sk::ValidateInstalled(de).ok);
    for (const char* junk : {"DOSBOX.conf", "SK.BAT", "SK_PATCH.BAT", "STONKEEP.PIF", "SETUP.EXE", "unins000.exe", "Stonekeep.lnk"})
        CHECK(!fs::exists(fr / junk));
    CHECK(fs::exists(fr / "PATCH" / "SK_V12.EXE") && fs::exists(fr / "CD" / "DATA" / "MASTER") && !fs::exists(fr / "CD" / "DATA" / "SK.EXE"));

    // saves are per edition and a second import changes none of them
    Write(fr / "savegame" / "keep.sav", "french save");
    Write(de / "savegame" / "keep.sav", "german save");
    for (const sk::Candidate* candidate : ready) CHECK(import(*candidate).ok);
    const auto read = [](const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        std::stringstream text;
        text << in.rdbuf();
        return text.str();
    };
    CHECK(read(fr / "savegame" / "keep.sav") == "french save");
    CHECK(read(de / "savegame" / "keep.sav") == "german save");
    CHECK(sk::ValidateInstalled(fr).ok && sk::ValidateInstalled(de).ok);

    // an edition imported later leaves the others as they were
    Build(selection / "pt", kPt);
    const std::map<std::string, std::string> fr_before = Snapshot(fr);
    const sk::DiscoveryResult again = sk::DiscoverInstallations(selection / "pt");
    CHECK(Only(again) && import(*Only(again)).ok);
    CHECK(Snapshot(fr) == fr_before);
    CHECK(sk::ValidateInstalled(prepared / "t-pt").ok);
}

void TestPreparedInstalls(const Temp& temp) {
    // A prepared install (the launcher's game folder, or the previous version's) is found like any other, with
    // nothing to import again.
    const fs::path root = temp.Dir("prepared_root");
    Build(root / "t-fr", kFr);
    Write(root / "t-fr" / "install.ini", "[install]\nname = Test t-fr v1.2\n");
    Build(root / "t-en", kEn);
    Write(root / "t-en" / "install.ini", "[install]\nname = Test t-en v1.2\n");
    const sk::DiscoveryResult found = sk::DiscoverInstallations(root);
    CHECK(found.candidates.size() == 2 && sk::ReadyCandidates(found).size() == 2);
    for (const sk::Candidate& c : found.candidates) CHECK(c.check.ok && c.reason.empty() && sk::ValidateInstalled(c.root).ok);

    // a copy of the folder somewhere else is as valid as the original
    const fs::path moved = temp.Dir("prepared_moved");
    std::error_code ec;
    fs::copy(root / "t-fr", moved / "t-fr", fs::copy_options::recursive, ec);
    CHECK(!ec);
    const sk::DiscoveryResult after = sk::DiscoverInstallations(moved);
    CHECK(Only(after) && Only(after)->state == sk::CandidateState::kReady && Only(after)->check.version_id == "t-fr");
}

void TestRealInstalls() {
    const char* folder = std::getenv("STONEKEEP_REAL_INSTALLS");
    if (!folder || !*folder) return;
    const fs::path root = sk::PathFromUtf8(folder);
    const std::map<std::string, std::string> before = Snapshot(root);
    const sk::DiscoveryResult found = sk::DiscoverInstallations(root);
    std::printf("real installs in %s: %d folders, %zu candidate(s)\n", folder, found.folders, found.candidates.size());
    for (const sk::Candidate& c : found.candidates)
        std::printf("  %-13s %-34s %s\n", sk::StateLabel(c.state), sk::CandidateTitle(c).c_str(), sk::PathToUtf8(c.root).c_str());
    CHECK(Snapshot(root) == before);
}

} // namespace

int main() {
    const fs::path catalog = fs::temp_directory_path() / "stonekeep_discovery_catalog.ini";
    std::ofstream(catalog, std::ios::binary) << Catalog();
    const std::string catalog_text = catalog.string();
#ifdef _WIN32
    _putenv_s("STONEKEEP_VERSIONS_FILE", catalog_text.c_str());
#else
    setenv("STONEKEEP_VERSIONS_FILE", catalog_text.c_str(), 1);
#endif
    {
        Temp temp;
        TestDepth(temp);
        TestRoots(temp);
        TestEditions(temp);
        TestLocalizedOwnExecutable(temp);
        TestMultipleAndDuplicates(temp);
        TestStates(temp);
        TestLinksAndLimits(temp);
        TestImportKeepsEverything(temp);
        TestPreparedInstalls(temp);
    }
    TestRealInstalls();
    std::error_code ec;
    fs::remove(catalog, ec);
    if (g_failures == 0) std::puts("stonekeep_discovery_tests: ok");
    return g_failures == 0 ? 0 : 1;
}
