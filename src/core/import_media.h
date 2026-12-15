#pragma once

#include "core/discovery.h"
#include "core/disc_image.h"
#include "core/inno_setup.h"

namespace sk {

struct InnoInstaller {
    std::string name;  // "SETUP_ST.EXE", "LANGUAGE/SETUP~01.EXE"
    std::unique_ptr<InnoSetup> setup;
};

// The Inno Setup installers among `files`, or among the executables of `image`. `error` names the first installer
// that was recognised but cannot be read (a missing data file, a damaged header).
std::vector<InnoInstaller> FindInstallers(const std::vector<std::filesystem::path>& files, std::string* error);
std::vector<InnoInstaller> FindInstallers(const std::shared_ptr<const DiscImage>& image, std::string* error);
// Unpacks each installer's game files into its own folder of one private temporary folder.
std::shared_ptr<ImportMedia> ExpandInstallers(const std::filesystem::path& original, std::vector<InnoInstaller>& installers,
                                              const DiscoveryOptions& options, DiscoveryResult* result);

std::shared_ptr<ImportMedia> ExpandGameZip(const std::filesystem::path& path, const DiscoveryOptions& options,
                                           DiscoveryResult* result);
std::shared_ptr<ImportMedia> ExpandRepack(const DiscImage& image, const DiscEntry& cabinet,
                                         const DiscoveryOptions& options, DiscoveryResult* result);

}
