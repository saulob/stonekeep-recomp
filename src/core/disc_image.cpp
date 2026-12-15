#include "core/disc_image.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <iomanip>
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

fs::path ImageNamedBy(const fs::path& cue, std::string* error) {
    std::error_code ec;
    if (error) *error = "Invalid CUE file. Select the data BIN or its matching CUE.";
    if (fs::file_size(cue, ec) > 65536 || ec) return {};
    std::ifstream stream(cue);
    std::string line;
    fs::path data;
    while (std::getline(stream, line)) {
        if (line.rfind("\xef\xbb\xbf", 0) == 0) line.erase(0, 3);
        std::istringstream fields(line);
        std::string keyword, name, format;
        if (!(fields >> keyword) || Lower(keyword) != "file") continue;
        if (!(fields >> std::quoted(name, '"', '\0') >> format)) return {};
        if (name.rfind(".\\", 0) == 0 || name.rfind("./", 0) == 0) name.erase(0, 2);
        if (!SafeMediaName(name) || PathFromUtf8(name).empty()) return {};
        const auto file = ResolveNoCase(cue.parent_path(), name);
        if (HasLinkComponent(file) || !fs::is_regular_file(file, ec)) {
            if (error) *error = "Missing or unsafe CUE companion: " + name;
            return {};
        }
        if (data.empty() && Lower(format) == "binary") data = file;
    }
    if (!data.empty() && error) error->clear();
    return data;
}

struct Cached {
    long long size = 0;
    long long stamp = 0;
    std::shared_ptr<const DiscImage> image;
};

}

bool IsCueSheet(const fs::path& path) {
    const std::string ext = Lower(PathToUtf8(path.extension()));
    return ext == ".cue" || ext == ".inst";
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
    directory_bytes_ += size;
    if (depth > kMaxDepth || directory_bytes_ > (64u << 20) || ++directories_ > 20000) return false;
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
        if (!SafeMediaName(name) || PathFromUtf8(name).empty()) return false;
        const uint32_t child_extent = U32(record + 2);
        const uint32_t child_size = U32(record + 10);
        if (child_size && (static_cast<uint64_t>(child_extent) + (child_size + 2047ull) / kSector) * stride_ > file_size_) return false;
        const std::string path = prefix.empty() ? Upper(name) : prefix + "/" + Upper(name);
        if (record[25] & 2) {
            if (!ReadDirectory(stream, child_extent, child_size, path, depth + 1)) return false;
        } else {
            payload_bytes_ += child_size;
            if (entries_.size() >= kMaxEntries || payload_bytes_ > (2ull << 30)) return false;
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
    const fs::path& file = path;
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
    for (size_t i = 1; i < entries_.size(); ++i)
        if (entries_[i - 1].path == entries_[i].path) return fail("duplicate disc path");
    return true;
}

std::shared_ptr<const DiscImage> DiscImage::Open(const fs::path& path, std::string* error) {
    static std::mutex mutex;
    static std::map<std::string, Cached> cache;
    std::error_code ec;
    if (HasLinkComponent(path)) {
        if (error) *error = "Cannot import a linked disc image.";
        return nullptr;
    }
    if (IsCueSheet(path)) {
        const auto file = ImageNamedBy(path, error);
        return file.empty() || IsCueSheet(file) ? nullptr : Open(file, error);
    }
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
    if (cache.size() >= 32) cache.erase(cache.begin());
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

bool DiscImage::Read(std::istream& stream, const DiscEntry& entry, uint64_t offset, uint8_t* out, size_t size) const {
    if (offset > entry.size || size > entry.size - offset) return false;
    std::array<uint8_t, kSector> sector{};
    while (size > 0) {
        const uint32_t lba = entry.extent + static_cast<uint32_t>(offset / kSector);
        const size_t skip = static_cast<size_t>(offset % kSector);
        const size_t take = std::min(size, static_cast<size_t>(kSector) - skip);
        if (stride_ == kSector && header_ == 0) {
            const uint64_t at = static_cast<uint64_t>(lba) * kSector + skip;
            if (at + size > file_size_) return false;
            stream.clear();
            stream.seekg(static_cast<std::streamoff>(at));
            stream.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(size));
            return static_cast<size_t>(stream.gcount()) == size;
        }
        if (!ReadSector(stream, lba, sector.data())) return false;
        std::copy_n(sector.data() + skip, take, out);
        out += take;
        offset += take;
        size -= take;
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
