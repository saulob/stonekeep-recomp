#pragma once

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace sk {

struct KeyFile {
    std::string relative_path;
    long long size = 0;
    std::string sha256;
};

struct GameVersion {
    std::string id;
    std::string name;
    std::string edition;   // "GOG.com", "Retail CD-ROM"
    std::string version;   // the game's own release number, as the files prove it
    std::string prepared_version;  // what the prepared folder runs; `version` when it is the same
    bool official_patch = false;   // the import adds Interplay's 1.2 patch files that the source lacks
    bool supported = true; // false: identified only; `note` says why it cannot be imported
    std::string note;
    std::string text_language;
    std::string voice_language;
    std::string source;
    std::string language;
    std::string game_id;
    std::string build_id;
    std::string exe;
    long long exe_size = 0;
    std::string exe_sha256;
    std::vector<std::string> required;
    std::vector<KeyFile> key_files;
};

// Where an installation's files are: the folder with the executable, DATA and CONFIG, and the CD's folder (DATA, MOVIES).
// A prepared or GOG folder keeps the CD under CD; an original DOS install may keep it elsewhere.
// `disc` stands in for the CD folder when the CD is only an image, and `patch` is Interplay's official patch archive or
// the folder it was extracted to; both are read, never changed.
struct InstallRoots {
    InstallRoots() = default;
    InstallRoots(std::filesystem::path game_dir, std::filesystem::path cd_dir)
        : game(std::move(game_dir)), cd(std::move(cd_dir)) {}
    std::filesystem::path game;
    std::filesystem::path cd;
    std::filesystem::path disc;
    std::filesystem::path patch;
};

enum class ExeState { kNone, kUnknown, kUnsupported, kSupported };

struct InstallCheck {
    bool ok = false;
    ExeState exe_state = ExeState::kNone;
    std::filesystem::path exe_path;      // the executable found, whatever its state
    std::vector<std::string> differs;    // present but not the release's file
    std::string version_id;
    std::string version_name;
    std::string version_number;   // the original release the files come from
    std::string prepared_version; // the release the prepared folder runs
    bool patch_needed = false;    // the official patch's files come from the patch, not from the installation
    bool cd_from_image = false;   // the CD's files come from a disc image
    std::string edition;
    std::string text_language;
    std::string voice_language;
    std::string exe;  // where the executable sits in the installation
    std::string error;
    std::vector<std::string> missing;
    std::string exe_sha256;
};

const std::vector<GameVersion>& KnownVersions();
const GameVersion* FindVersion(const std::string& id);
const GameVersion* IdentifyExecutable(const std::filesystem::path& executable, std::string* actual_sha256,
                                      std::string* error);
// `relative` under `base`, each component matched without regard to case; `base/relative` when nothing matches.
std::filesystem::path ResolveNoCase(const std::filesystem::path& base, const std::string& relative);
InstallRoots RootsOf(const std::filesystem::path& game_dir);
InstallCheck ValidateRoots(const InstallRoots& roots);
InstallCheck ValidateSource(const std::filesystem::path& source);
// "GOG.com English v1.2"
std::string VersionLabel(const GameVersion& version);
InstallCheck ValidateInstalled(const std::filesystem::path& install_dir);

}
