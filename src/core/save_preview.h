#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

namespace sk {

struct SavePreview {
    uint32_t width = 0, height = 0;
    std::vector<uint32_t> pixels; // 0x00RRGGBB
};

using PreviewPtr = std::shared_ptr<const SavePreview>;
bool WriteSavePreview(const std::filesystem::path& saves, int slot, const SavePreview& image);
PreviewPtr ReadSavePreview(const std::filesystem::path& saves, int slot);

}
