#include "core/disc_image.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <system_error>

#include "core/game_version.h"
#include "core/paths.h"
#include "core/sha256.h"

namespace sk {
namespace fs = std::filesystem;
namespace {

constexpr uint32_t kSector = 2048;
constexpr uint32_t kDescriptorSector = 16;
constexpr size_t kMaxEntries = 100000;
constexpr int kMaxDepth = 16;
constexpr size_t kChunkSectors = 256;

uint32_t U32(const uint8_t* p) { return static_cast<uint32_t>(p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24)); }

std::string Upper(std::string text) {
    for (char& c : text) c = c == '\\' ? '/' : static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return text;
}

std::string Lower(std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

// A record name becomes a path component of the imported copy: it must not leave its folder.
bool SafeRecordName(const std::string& name) {
    if (name.empty() || name == "." || name == "..") return false;
    return std::none_of(name.begin(), name.end(), [](char c) {
        const unsigned char u = static_cast<unsigned char>(c);
        return c == '/' || c == '\\' || c == ':' || u < 0x20 || u == 0x7F;
    });
}

// The data file a .cue names (its first FILE line), beside the .cue.
fs::path ImageNamedBy(const fs::path& cue) {
    std::ifstream stream(cue);
    std::string line;
    for (int n = 0; n < 200 && std::getline(stream, line); ++n) {
        const size_t file = Lower(line).find("file");
        const size_t open = line.find('"');
        const size_t close = open == std::string::npos ? open : line.find('"', open + 1);
        if (file == std::string::npos || close == std::string::npos) continue;
        return ResolveNoCase(cue.parent_path(), line.substr(open + 1, close - open - 1));
    }
    return {};
}

struct Cached {
    long long size = 0;
    long long stamp = 0;
    std::shared_ptr<const DiscImage> image;
};

}

bool DiscImage::ReadSector(std::istream& stream, uint32_t lba, uint8_t* out) const {
    const uint64_t at = static_cast<uint64_t>(lba) * stride_ + header_;
    if (at + kSector > file_size_) return false;
    stream.clear();
    stream.seekg(static_cast<std::streamoff>(at));
    stream.read(reinterpret_cast<char*>(out), kSector);
    return static_cast<size_t>(stream.gcount()) == kSector;
}

bool DiscImage::ReadDirectory(std::istream& stream, uint32_t extent, uint32_t size, const std::string& prefix, int depth) {
    if (depth > kMaxDepth || size > (64u << 20)) return false;
    if (size == 0) return true;
    std::vector<uint8_t> data(static_cast<size_t>((size + kSector - 1) / kSector) * kSector);
    for (size_t i = 0; i < data.size() / kSector; ++i)
        if (!ReadSector(stream, extent + static_cast<uint32_t>(i), &data[i * kSector])) return false;
    size_t pos = 0;
    while (pos < size) {
        const size_t length = data[pos];
        if (length == 0) {
            pos = (pos / kSector + 1) * kSector;
            continue;
        }
        if (length < 34 || pos + length > data.size()) return false;
        const uint8_t* record = &data[pos];
        pos += length;
        const size_t name_length = record[32];
        if (33 + name_length > length) return false;
        if (name_length == 1 && (record[33] == 0 || record[33] == 1)) continue;
        std::string name(reinterpret_cast<const char*>(record + 33), name_length);
        const size_t version = name.find(';');
        if (version != std::string::npos) name.resize(version);
        if (!name.empty() && name.back() == '.') name.pop_back();
        if (!SafeRecordName(name)) return false;
        const uint32_t child_extent = U32(record + 2);
        const uint32_t child_size = U32(record + 10);
        const std::string path = prefix.empty() ? Upper(name) : prefix + "/" + Upper(name);
        if (record[25] & 2) {
            if (!ReadDirectory(stream, child_extent, child_size, path, depth + 1)) return false;
        } else {
            if (entries_.size() >= kMaxEntries) return false;
            entries_.push_back({path, child_extent, child_size});
        }
    }
    return true;
}

bool DiscImage::Load(const fs::path& path, std::string* error) {
    const auto fail = [&](const std::string& text) {
        if (error) *error = text;
        return false;
    };
    fs::path file = path;
    if (Lower(PathToUtf8(path.extension())) == ".cue") file = ImageNamedBy(path);
    std::error_code ec;
    if (file.empty() || !fs::is_regular_file(file, ec)) return fail("the disc image named by " + PathToUtf8(path) + " was not found");
    file_size_ = static_cast<uint64_t>(fs::file_size(file, ec));
    std::ifstream stream(file, std::ios::binary);
    if (ec || !stream) return fail("cannot read " + PathToUtf8(file));
    struct Layout {
        uint32_t stride, header;
    };
    std::array<uint8_t, kSector> descriptor{};
    bool found = false;
    for (const Layout layout : {Layout{2048, 0}, Layout{2352, 16}, Layout{2352, 24}}) {
        stride_ = layout.stride;
        header_ = layout.header;
        if (ReadSector(stream, kDescriptorSector, descriptor.data()) && descriptor[0] == 1 &&
            std::equal(descriptor.begin() + 1, descriptor.begin() + 6, "CD001")) {
            found = true;
            break;
        }
    }
    if (!found) return fail(PathToUtf8(file) + " is not an ISO 9660 disc image");
    data_file_ = file;
    volume_.assign(reinterpret_cast<const char*>(&descriptor[40]), 32);
    while (!volume_.empty() && (volume_.back() == ' ' || volume_.back() == '\0')) volume_.pop_back();
    if (!ReadDirectory(stream, U32(&descriptor[158]), U32(&descriptor[166]), "", 0)) {
        return fail("the directory of " + PathToUtf8(file) + " is damaged");
    }
    std::sort(entries_.begin(), entries_.end(), [](const DiscEntry& a, const DiscEntry& b) { return a.path < b.path; });
    return true;
}

std::shared_ptr<const DiscImage> DiscImage::Open(const fs::path& path, std::string* error) {
    static std::mutex mutex;
    static std::map<std::string, Cached> cache;
    std::error_code ec;
    const long long size = static_cast<long long>(fs::file_size(path, ec));
    const long long stamp = static_cast<long long>(fs::last_write_time(path, ec).time_since_epoch().count());
    if (ec) {
        if (error) *error = "cannot read " + PathToUtf8(path);
        return nullptr;
    }
    const std::string key = PathToUtf8(path);
    {
        std::lock_guard<std::mutex> lock(mutex);
        const auto it = cache.find(key);
        if (it != cache.end() && it->second.size == size && it->second.stamp == stamp) return it->second.image;
    }
    std::shared_ptr<DiscImage> image(new DiscImage());
    if (!image->Load(path, error)) return nullptr;
    std::lock_guard<std::mutex> lock(mutex);
    cache[key] = {size, stamp, image};
    return image;
}

const DiscEntry* DiscImage::Find(const std::string& path) const {
    const std::string wanted = Upper(path);
    const auto it = std::lower_bound(entries_.begin(), entries_.end(), wanted,
                                     [](const DiscEntry& entry, const std::string& key) { return entry.path < key; });
    return it != entries_.end() && it->path == wanted ? &*it : nullptr;
}

bool DiscImage::Visit(const DiscEntry& entry, const std::function<bool(const uint8_t*, size_t)>& sink) const {
    std::ifstream stream(data_file_, std::ios::binary);
    if (!stream) return false;
    std::vector<uint8_t> buffer(kChunkSectors * kSector);
    uint64_t left = entry.size;
    uint32_t lba = entry.extent;
    while (left > 0) {
        const size_t sectors = static_cast<size_t>(std::min<uint64_t>((left + kSector - 1) / kSector, kChunkSectors));
        for (size_t i = 0; i < sectors; ++i)
            if (!ReadSector(stream, lba + static_cast<uint32_t>(i), &buffer[i * kSector])) return false;
        const size_t bytes = static_cast<size_t>(std::min<uint64_t>(left, sectors * kSector));
        if (!sink(buffer.data(), bytes)) return false;
        lba += static_cast<uint32_t>(sectors);
        left -= bytes;
    }
    return true;
}

bool DiscImage::Sha256(const DiscEntry& entry, std::string* hex) const {
    Sha256Stream hash;
    if (!Visit(entry, [&](const uint8_t* data, size_t size) {
            hash.Update(data, size);
            return true;
        }))
        return false;
    *hex = hash.Finish();
    return true;
}

}
