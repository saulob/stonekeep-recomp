#pragma once

#include <filesystem>
#include <string>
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

struct InstallCheck {
    bool ok = false;
    std::string version_id;
    std::string version_name;
    std::string version_number;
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
InstallCheck ValidateSource(const std::filesystem::path& source);
// "GOG.com English v1.2"
std::string VersionLabel(const GameVersion& version);
InstallCheck ValidateInstalled(const std::filesystem::path& install_dir);

}
