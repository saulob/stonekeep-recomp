#pragma once

#include <filesystem>
#include <string>

#include "updater/update_controller.h"

namespace sk {

trg::update::UpdateConfig MakeUpdateConfig(const std::filesystem::path& install_dir);

// Stonekeep-Recompiled-v<version>-windows-x64.zip and Stonekeep-Recompiled-v<version>-x86_64.AppImage.
std::string ReleasePackageName(const std::string& core_version);
std::string ReleaseAppImageName(const std::string& core_version);

// A repository checkout or its build tree, never a release folder: it is not updated in place.
bool IsDevelopmentInstallDir(const std::filesystem::path& install_dir);

}  // namespace sk
