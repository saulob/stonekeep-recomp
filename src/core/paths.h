#pragma once

#include <filesystem>
#include <string>

namespace sk {

std::filesystem::path ExecutablePath();
std::filesystem::path ExecutableDir();
std::filesystem::path UserDataDir();
std::filesystem::path LogsDir();
std::filesystem::path SettingsPath();
std::filesystem::path InstallDir();
// Each release imports into its own folder, with its own saves: English GOG keeps "install".
std::filesystem::path InstallDirFor(const std::string& version_id);
std::filesystem::path StagingRoot();

std::string PathToUtf8(const std::filesystem::path& path);
std::filesystem::path PathFromUtf8(const std::string& text);
std::filesystem::path Absolute(const std::filesystem::path& path);

bool EnsureDirectory(const std::filesystem::path& path, std::string* error = nullptr);
bool IsPathInside(const std::filesystem::path& child, const std::filesystem::path& parent);
bool IsSafeRemovalTarget(const std::filesystem::path& path, const std::filesystem::path& allowed_root);

}
