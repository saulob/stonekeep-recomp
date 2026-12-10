// Finds the original Stonekeep installations inside a folder the player selected: up to kDiscoveryDepth levels of
// subfolders, never outside the folder, and reports why every candidate that is not importable is not. Launcher, build
// tools and the importer use the same answer (tools/build.ps1 follows the same rules).
#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "core/game_version.h"

namespace sk {

inline constexpr int kDiscoveryDepth = 5;
inline constexpr int kDiscoveryFolders = 20000;

enum class CandidateState {
    kReady,         // supported, complete and validated
    kIncomplete,    // a supported executable whose data is missing or differs
    kPatchMissing,  // only the official 1.2 patch's files are missing
    kIncompatible,  // an executable no known release uses
    kUnsupported,   // a known release this port does not run
    kNoExecutable,  // game files without a Stonekeep executable
    kDemo,          // a demo or a sample
};

struct Candidate {
    std::filesystem::path root;     // the folder with the executable, DATA and CONFIG
    std::filesystem::path cd_root;  // the CD's folder
    std::filesystem::path disc;     // the disc image that holds the CD's files when there is no CD folder
    std::filesystem::path patch;    // Interplay's patch archive found in the selection, used only when the files lack it
    int depth = 0;                  // of `root` below the selected folder
    CandidateState state = CandidateState::kNoExecutable;
    InstallCheck check;
    std::string reason;             // one line for the player
};

struct DiscoveryProgress {
    int folders = 0;
    std::filesystem::path current;
};

struct DiscoveryOptions {
    int max_depth = kDiscoveryDepth;
    int max_folders = kDiscoveryFolders;
    std::function<bool()> cancel;
    std::function<void(const DiscoveryProgress&)> progress;
};

struct DiscoveryResult {
    std::filesystem::path selected;
    std::vector<Candidate> candidates;  // shallowest first
    int folders = 0;
    bool selected_missing = false;
    bool depth_limit = false;           // folders below the limit were not searched
    bool truncated = false;             // the folder budget ran out
    bool cancelled = false;
    int unreadable = 0;
    int links_skipped = 0;
};

DiscoveryResult DiscoverInstallations(const std::filesystem::path& selected, const DiscoveryOptions& options = {});

std::vector<const Candidate*> ReadyCandidates(const DiscoveryResult& result);
const char* StateLabel(CandidateState state);
// What to tell the player when nothing can be imported: the candidates' reasons, or what the search covered.
std::string DescribeNoInstallation(const DiscoveryResult& result);
// "GOG.com French v1.2": the edition, or what was found when there is none.
std::string CandidateTitle(const Candidate& candidate);

} // namespace sk
