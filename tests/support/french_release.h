// The original French release on this computer, read only, and what a player's original French CD showed in the port's log
// (issue 6). The CD: STONEKEEP_EDITIONS or a folder in it, a drive too, else game/prepared/gog-fr.
#pragma once

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include "core/game_version.h"
#include "core/paths.h"
#include "core/sha256.h"

namespace french_release {

constexpr long long kImportFiles = 200, kImportBytes = 606256998;
constexpr int kVoicesEntries = 1369, kItemNames = 208, kSubtitleMovies = 36, kSubtitleCues = 462, kIntroCues = 44, kIntroFirstFrame = 196;
constexpr char kIntroFirstLine[] = "Merci Madame.";
constexpr char kExeSha256[] = "61fb6be3ddcc812eb263721031658949605cd64ea36c5a11dac426a4483dcb09";
constexpr char kCodeSha256[] = "5517ddeb49c7087d6b2449182020200c58084feb4cae55e31ac8acc6cdbdddd2";
constexpr char kFirstLine[] = "1-1-1";
constexpr uint32_t kFirstLineBytes = 612072, kFirstLineFrames = 306036, kFirstLinePages = 2, kFmBankBytes = 5404;

// The folder with DATA and MOVIES; empty when this computer has no French release.
inline std::filesystem::path Cd(const std::filesystem::path& source_dir) {
    namespace fs = std::filesystem;
    const std::string sha256 = sk::FindVersion("gog-fr")->exe_sha256;
    std::vector<fs::path> folders;
    std::error_code ec;
    const char* const env = std::getenv("STONEKEEP_EDITIONS");
    if (env && *env && fs::is_directory(sk::PathFromUtf8(env), ec)) {
        folders.push_back(sk::PathFromUtf8(env));
        for (const auto& entry : fs::directory_iterator(folders[0], ec))
            if (entry.is_directory(ec)) folders.push_back(entry.path());
    }
    folders.push_back(source_dir / "game" / "prepared" / "gog-fr");
    for (const fs::path& folder : folders)
        for (const fs::path& cd : {folder, sk::ResolveNoCase(folder, "CD")}) {
            std::string digest;
            if (fs::is_directory(sk::ResolveNoCase(cd, "MOVIES"), ec) && sk::Sha256File(sk::ResolveNoCase(cd, "DATA/SK.EXE"), &digest) &&
                digest == sha256)
                return cd;
        }
    return {};
}

}  // namespace french_release
