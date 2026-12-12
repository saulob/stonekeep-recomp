#include "update_config.h"

#include <string_view>
#include <system_error>

#include "core/log.h"
#include "core/paths.h"
#include "core/version.h"
#include "updater/update_platform.h"

namespace sk {
namespace {

constexpr const char* kReleasesUrl = "https://api.github.com/repos/saulob/stonekeep-recomp/releases/latest";
constexpr const char* kDownloadUrlPrefix = "https://github.com/saulob/stonekeep-recomp/releases/download/";
#if defined(_WIN32)
constexpr const char* kReleaseExecutable = "stonekeep.exe";
#endif

}  // namespace

std::string ReleasePackageName(const std::string& core_version) {
    return "Stonekeep-Recompiled-v" + core_version + "-windows-x64";
}

std::string ReleaseAppImageName(const std::string& core_version) {
    return "Stonekeep-Recompiled-v" + core_version + "-x86_64.AppImage";
}

bool IsDevelopmentInstallDir(const std::filesystem::path& install_dir) {
    LayoutInput input;
    input.exe_dir = install_dir;
    std::error_code ec;
    // build\stage-release is not a development layout, but it belongs to the checkout all the same.
    const bool staged_in_checkout = install_dir.parent_path().filename() == "build" &&
                                    std::filesystem::exists(install_dir.parent_path().parent_path() / "CMakeLists.txt", ec);
    return ResolveLayout(input).mode == LayoutMode::kDevelopment || staged_in_checkout ||
           std::filesystem::exists(install_dir / ".git", ec) ||
           std::filesystem::exists(install_dir / "CMakeLists.txt", ec);
}

trg::update::UpdateConfig MakeUpdateConfig(const std::filesystem::path& install_dir) {
    using trg::update::SemanticVersion;
    using trg::update::UpdatePackageKind;

    trg::update::UpdateConfig config;
    config.current_version = STONEKEEP_VERSION;
    config.releases_url = kReleasesUrl;
    config.download_url_prefix = kDownloadUrlPrefix;
    config.user_agent = std::string("StonekeepRecompiled-Updater/") + STONEKEEP_VERSION;
    config.install_dir = install_dir;
    config.restart_arguments = trg::update::CurrentProcessArguments();

#if defined(_WIN32)
    config.package_kind = UpdatePackageKind::kZip;
    config.asset_name = [](const SemanticVersion& version) { return ReleasePackageName(version.CoreString()) + ".zip"; };
    config.checksum_asset_name = [](const SemanticVersion& version) {
        return ReleasePackageName(version.CoreString()) + ".zip.sha256";
    };
    config.restart_executable = install_dir / kReleaseExecutable;
    config.required_staged_files = {kReleaseExecutable,
                                    "trg-updater.exe",
                                    "SDL3.dll",
                                    "libc++.dll",
                                    "libunwind.dll",
                                    "libwinpthread-1.dll",
                                    "libfluidsynth-3.dll",
                                    "README.txt",
                                    "soundfonts/GeneralUser-GS.sf2"};
    std::error_code ec;
    if (IsDevelopmentInstallDir(install_dir)) {
        config.install_unsupported_reason = "This development build is not updated automatically. Use a release package.";
    } else if (!std::filesystem::exists(install_dir / "trg-updater.exe", ec)) {
        config.install_unsupported_reason =
            "The update helper is missing from this installation. Reinstall this release to enable automatic updates.";
    } else {
        config.install_supported = true;
    }
#else
    config.package_kind = UpdatePackageKind::kAppImage;
    config.asset_name = [](const SemanticVersion& version) { return ReleaseAppImageName(version.CoreString()); };
    config.checksum_asset_name = [](const SemanticVersion& version) {
        return ReleaseAppImageName(version.CoreString()) + ".sha256";
    };
    std::filesystem::path appimage;
    std::string reason;
    if (!trg::update::HasOriginalAppImage(appimage)) {
        config.install_unsupported_reason =
            "This build is not updated automatically: automatic updates replace the release AppImage.";
    } else if (!trg::update::AppImageReplaceable(appimage, reason)) {
        config.install_unsupported_reason = reason;
    } else {
        config.appimage_path = appimage;
        config.restart_executable = appimage;
        config.install_supported = true;
    }
#endif

    config.log = [](std::string_view text) { Log().Info("updater: " + std::string(text)); };
    return config;
}

}  // namespace sk
