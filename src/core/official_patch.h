#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace sk {

struct PatchFile {
    std::string relative;  // where the 1.2 executable finds it: "PATCH/WAHOOKA.S02"
    std::shared_ptr<const std::vector<uint8_t>> bytes;
    std::string sha256;
};

// Interplay's official 1.2 patch: SK_V12.EXE and the corrected scripts WAHOOKA.S02 and DOMBUR.S10, read from the patch
// archive (SK_P12.ZIP, or the SK_V12.ZIP inside it) or from a folder where they were extracted. Which files are the
// right ones is decided by the catalog's fingerprints, not here.
class OfficialPatch {
public:
    static std::shared_ptr<const OfficialPatch> Load(const std::filesystem::path& source, std::string* error);

    const std::vector<PatchFile>& files() const { return files_; }
    const PatchFile* Find(const std::string& relative) const;

private:
    std::vector<PatchFile> files_;
};

// True for the leaf names a patch consists of (compared without regard to case).
bool IsPatchFileName(const std::string& name);

}
