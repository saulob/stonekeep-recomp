// The released updater configuration, except that it asks only the loopback server named in the prepared folder.
#define MakeUpdateConfig MakeReleaseUpdateConfig
#include "../src/launcher/update_config.cpp"
#undef MakeUpdateConfig

#include <fstream>

#include "support/loopback_url.h"

namespace sk {

trg::update::UpdateConfig MakeUpdateConfig(const std::filesystem::path& install_dir) {
    trg::update::UpdateConfig config = MakeReleaseUpdateConfig(install_dir);
    config.url_filter = [](const std::string& url) { return IsLoopbackUrl(url); };
    std::ifstream marker(install_dir / "updater-ui-test.txt");
    std::string releases_url, offered;
    std::getline(marker, releases_url);
    std::getline(marker, offered);
    if (!IsLoopbackUrl(releases_url) || offered.empty()) {
        config.releases_url.clear();
        config.install_supported = false;
        config.install_unsupported_reason = "This test launcher updates only the folder prepared by its test command.";
        return config;
    }
    config.releases_url = releases_url;
    // The package adds this file, so the restarted test launcher reports the version it was updated to.
    std::error_code ec;
    if (std::filesystem::exists(install_dir / ("UPDATED-TO-" + offered + ".txt"), ec)) config.current_version = offered;
    return config;
}

}  // namespace sk
