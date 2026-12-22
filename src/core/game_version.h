#pragma once

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace sk {

class SourceSet;

struct KeyFile {
    std::string relative_path;
    long long size = 0;
    std::string sha256;
};

struct GameVersion {
    std::string id;
    std::string variant_of;
    KeyFile variant_marker;
    std::string name;
    std::string edition;   // "GOG.com", "Retail CD-ROM"
    std::string cd_name, cd_edition;  // the same release on its original CD, when its files are one's; empty when the names above cover it
    std::string version;   // the game's own release number, as the files prove it
    std::string prepared_version;  // what the prepared folder runs; `version` when it is the same
    bool supported = true; // false: identified only; `note` says why it cannot be imported
    std::string note;
    std::string text_language;
    std::string voice_language;
    std::string source;
    std::string language;
    std::string game_id;
    std::string build_id;
    std::string exe;  // the release's own executable, which identifies it
    long long exe_size = 0;
    std::string exe_sha256;
    // Every executable that identifies the release, `exe` first; the others are the official 1.2 one where the release
    // or an earlier import keeps it (PATCH/SK_V12.EXE).
    std::vector<KeyFile> executables;
    std::string code_sha256;  // the executable whose recompiled code plays the release
    std::string run_as;       // the program path that code is given, as the release's batch file starts it
    std::vector<std::string> script_fixes;  // ScriptFix names the prepared folder must hold at 1.2
    bool captions = true;  // in the CONFIG made for a CD alone, as the release's own installation sets it
    std::vector<std::string> required;
    std::vector<KeyFile> key_files;
};

// Where an installation's files are: the folder with the executable, DATA and CONFIG, and the CD's folder (DATA, MOVIES).
// A prepared or GOG folder keeps the CD under CD; an original DOS install may keep it elsewhere.
// `disc` stands in for the CD folder when the CD is only an image, and `patch` is Interplay's official patch archive or
// the folder it was extracted to; both are read, never changed. `cd_only`: there is no hard-disk installation, and its
// DATA and CONFIG are made from the CD as the original installer's full install makes them.
struct InstallRoots {
    InstallRoots() = default;
    InstallRoots(std::filesystem::path game_dir, std::filesystem::path cd_dir)
        : game(std::move(game_dir)), cd(std::move(cd_dir)) {}
    std::filesystem::path game;
    std::filesystem::path cd;
    std::filesystem::path disc;
    std::filesystem::path patch;
    bool cd_only = false;
};

enum class ExeState { kNone, kUnknown, kUnsupported, kSupported };

struct InstallCheck {
    bool ok = false;
    ExeState exe_state = ExeState::kNone;
    std::filesystem::path exe_path;      // the executable found, whatever its state
    std::vector<std::string> differs;    // present but not the release's file
    std::string version_id;
    std::string version_name;     // "GOG.com English v1.2"
    std::string release_name;     // the same without the number
    std::string version_number;   // the original release the files come from
    std::string prepared_version; // the release the prepared folder runs
    bool patch_needed = false;    // a 1.2 script comes from the official patch archive, not from the installation
    bool cd_from_image = false;   // the CD's files come from a disc image
    bool hd_from_cd = false;      // DATA and CONFIG are made from the CD, as its installer makes them
    bool original_cd = false;     // named as the original CD: a CD alone with nothing of GOG.com's beside it
    std::vector<std::string> scripts_derived;  // 1.2 scripts made from the release's own older ones
    std::string edition;
    std::string text_language;
    std::string voice_language;
    std::string exe;  // where the identifying executable sits in the installation
    std::string run_as;
    std::string error;
    std::vector<std::string> missing;
    std::string exe_sha256;
    std::string code_sha256;
    // Every executable at a place the catalog names whose bytes no release uses, wherever it is: the installation, the
    // CD folder, the disc image or the patch archive. `exe*` describe the first.
    std::vector<KeyFile> unknown_exes;
};

// The built-in catalog, followed by STONEKEEP_VERSIONS_FILE when it is set (tests): a script.* section of the same name
// there replaces the built-in one.
const std::string& CatalogText();
const std::vector<GameVersion>& KnownVersions();
const GameVersion* FindVersion(const std::string& id);
const GameVersion* IdentifyExecutable(const std::filesystem::path& executable, std::string* actual_sha256,
                                      std::string* error);
// `relative` under `base`, each component matched without regard to case; `base/relative` when nothing matches.
std::filesystem::path ResolveNoCase(const std::filesystem::path& base, const std::string& relative);
InstallRoots RootsOf(const std::filesystem::path& game_dir);
// `sources` is the set of files to read when the caller keeps it for later (its hashes are reused); null makes one.
InstallCheck ValidateRoots(const InstallRoots& roots, SourceSet* sources = nullptr);
InstallCheck ValidateSource(const std::filesystem::path& source);
// "GOG.com English v1.2"
std::string VersionLabel(const GameVersion& version);
InstallCheck ValidateInstalled(const std::filesystem::path& install_dir);

// The release the launcher names: "GOG.com French", "French CD-ROM".
std::string ShownEdition(const InstallCheck& check);

}
