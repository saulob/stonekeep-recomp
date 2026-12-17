#include "save_preview.h"

#include <array>
#include <cstdio>
#include <fstream>
#include <string>

#include "game_version.h"
#include "sha256.h"

namespace sk {
namespace {
namespace fs = std::filesystem;

bool ValidSize(uint32_t w, uint32_t h) {
    return w >= 640 && w <= 2880 && h >= 480 && h <= 2160 && w * 3 == h * 4;
}

bool SlotFiles(const fs::path& saves, int slot, fs::path& file, std::string& signature) {
    if (saves.empty() || slot < 0 || slot >= 20) return false;
    char name[16];
    std::snprintf(name, sizeof name, "game%02d", slot);
    file = saves / "previews" / (std::string(name) + ".skp");
    const auto folder = ResolveNoCase(saves, std::string("savegame/") + name);
    std::error_code ec;
    if (fs::is_symlink(file.parent_path(), ec) || fs::is_symlink(file, ec)) return false;
    for (const char* leaf : {"gameinfo.dat", "gameinfo.sav"}) {
        const auto path = ResolveNoCase(folder, leaf);
        if (fs::is_symlink(path, ec) || !fs::is_regular_file(path, ec)) return false;
        const auto bytes = fs::file_size(path, ec);
        if (ec || !bytes || bytes > (4u << 20)) return false;
        std::string hash;
        if (!Sha256File(path, &hash) || hash.size() != 64) return false;
        signature += hash;
    }
    return true;
}
} // namespace

bool WriteSavePreview(const fs::path& saves, int slot, const SavePreview& image) {
    if (!ValidSize(image.width, image.height) || image.pixels.size() != image.width * image.height) return false;
    fs::path file;
    std::string signature;
    if (!SlotFiles(saves, slot, file, signature)) return false;
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    if (ec) return false;
    auto temp = file;
    temp += ".tmp";
    if (fs::is_symlink(temp, ec) || (fs::exists(temp, ec) && fs::hard_link_count(temp, ec) != 1)) return false;
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    const uint32_t header[] = {0x31504B53u, image.width, image.height};
    out.write(reinterpret_cast<const char*>(header), sizeof header);
    out.write(signature.data(), static_cast<std::streamsize>(signature.size()));
    out.write(reinterpret_cast<const char*>(image.pixels.data()), static_cast<std::streamsize>(image.pixels.size() * 4));
    out.close();
    if (!out) return false;
    fs::rename(temp, file, ec);
    return !ec;
}

PreviewPtr ReadSavePreview(const fs::path& saves, int slot) {
    fs::path file;
    std::string signature;
    if (!SlotFiles(saves, slot, file, signature)) return {};
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return {};
    std::ifstream in(file, std::ios::binary);
    uint32_t header[3]{};
    std::array<char, 128> saved{};
    if (!in.read(reinterpret_cast<char*>(header), sizeof header) || header[0] != 0x31504B53u ||
        !ValidSize(header[1], header[2]) || !in.read(saved.data(), saved.size()) ||
        signature.compare(0, signature.size(), saved.data(), saved.size()) != 0) return {};
    const uint32_t count = header[1] * header[2];
    if (fs::file_size(file, ec) != sizeof header + saved.size() + count * 4 || ec) return {};
    auto image = std::make_shared<SavePreview>();
    image->width = header[1];
    image->height = header[2];
    image->pixels.resize(count);
    if (!in.read(reinterpret_cast<char*>(image->pixels.data()), count * 4)) return {};
    return image;
}
} // namespace sk
