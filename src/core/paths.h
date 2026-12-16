#pragma once

#include <filesystem>
#include <functional>
#include <string>

namespace sk {

// Where everything lives. The launcher, the game, the build script, the tools and the installer all resolve it here,
// from the executable's own folder and a few environment overrides, never from the working directory.
//
//   development  <repo>\build\stage, <repo>\build\cmake\<toolchain>[\bin]
//                game\prepared\<edition>, user and build\logs (build\logs\build for the build script) at the repository
//                root: a build clean never reaches the game files, the saves or the settings.
//   portable     the executable's folder: game\prepared\<edition>, user and logs beside it. Linux: STONEKEEP_PORTABLE_DIR,
//                else the folder of the AppImage when it can be written to, else $XDG_DATA_HOME/stonekeep-recompiled.
enum class LayoutMode { kDevelopment, kPortable, kUserData };

struct LayoutInput {
    std::filesystem::path exe_dir;
    std::string portable_dir; // STONEKEEP_PORTABLE_DIR: a folder holding game, user and logs
    std::string user_dir;     // STONEKEEP_USER_DIR
    std::string logs_dir;     // STONEKEEP_LOGS_DIR
    std::string game_dir;     // STONEKEEP_GAME_DIR: the folder holding the prepared editions
    bool linux = false;
    std::string appimage;      // $APPIMAGE
    std::string xdg_data_home; // $XDG_DATA_HOME
    std::string home;          // $HOME
    std::function<bool(const std::filesystem::path&)> writable; // Linux only; unset means true
};

struct Layout {
    LayoutMode mode = LayoutMode::kPortable;
    std::filesystem::path root;           // the repository, or the folder holding game, user and logs
    std::filesystem::path game_dir;       // game
    std::filesystem::path prepared_dir;   // game\prepared: one folder per edition
    std::filesystem::path user_dir;       // user
    std::filesystem::path settings_file;  // user\stonekeep.ini
    std::filesystem::path config_dir;     // user\config\<edition>\CONFIG: the game's own configuration
    std::filesystem::path saves_dir;      // user\saves\<edition>\savegame: slots, never mixed between editions
    std::filesystem::path cache_dir;      // user\cache: session work files per edition, staging
    std::filesystem::path logs_dir;       // logs, or build\logs in development
    std::filesystem::path build_logs_dir; // build\logs\build in development, else empty
};

// The pure rule: the same input always gives the same layout.
Layout ResolveLayout(const LayoutInput& input);
LayoutInput LayoutInputFromEnvironment();
const Layout& CurrentLayout();
// For tests: replaces the layout until it is called with nullptr.
void SetLayoutForTesting(const Layout* layout);

std::filesystem::path ExecutablePath();
std::filesystem::path ExecutableDir();

std::filesystem::path UserDataDir();
std::filesystem::path LogsDir();
std::filesystem::path SettingsPath();
std::filesystem::path PreparedDir();
std::filesystem::path InstallDir(); // the English GOG edition's prepared folder
// Each release is prepared into its own folder, with its own saves: game\prepared\<edition>.
std::filesystem::path InstallDirFor(const std::string& version_id);
std::filesystem::path StagingRoot();

std::string EditionFolder(const std::string& version_id);
std::filesystem::path GameConfigDirFor(const std::string& version_id);
std::filesystem::path SavesDirFor(const std::string& version_id);
std::filesystem::path SessionDirFor(const std::string& version_id);

std::string PathToUtf8(const std::filesystem::path& path);
std::filesystem::path PathFromUtf8(const std::string& text);
std::filesystem::path Absolute(const std::filesystem::path& path);

bool EnsureDirectory(const std::filesystem::path& path, std::string* error = nullptr);
bool IsPathInside(const std::filesystem::path& child, const std::filesystem::path& parent);
bool IsSafeRemovalTarget(const std::filesystem::path& path, const std::filesystem::path& allowed_root);
bool HasLinkComponent(const std::filesystem::path& path);
bool SafeMediaName(const std::string& name);

}
