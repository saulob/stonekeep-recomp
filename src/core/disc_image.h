#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <memory>
#include <string>
#include <vector>

namespace sk {

struct DiscEntry {
    std::string path;   // "DATA/MASTER": upper case, forward slashes, no version suffix
    uint32_t extent = 0;
    uint64_t size = 0;
};

// A CUE sheet: ".cue", or the ".inst" GOG.com ships beside a ".gog" image.
bool IsCueSheet(const std::filesystem::path& path);

// The files of an ISO 9660 disc image: a plain .iso, or a .bin (with or without its .cue) of 2352-byte sectors.
// Read-only and safe to share between threads; nothing is mounted or written.
class DiscImage {
public:
    // Opens `path` (an image, or the .cue naming it); the listing is read once and cached while the file is unchanged.
    static std::shared_ptr<const DiscImage> Open(const std::filesystem::path& path, std::string* error);

    const std::filesystem::path& path() const { return data_file_; }
    const std::string& volume() const { return volume_; }
    const std::vector<DiscEntry>& entries() const { return entries_; }
    const DiscEntry* Find(const std::string& path) const;
    // Streams the file's bytes to `sink` until it returns false (then this returns false too).
    bool Visit(const DiscEntry& entry, const std::function<bool(const uint8_t*, size_t)>& sink) const;
    bool Sha256(const DiscEntry& entry, std::string* hex) const;
    // Reads `size` bytes of the file at `offset` through `stream`, an open binary stream of path().
    bool Read(std::istream& stream, const DiscEntry& entry, uint64_t offset, uint8_t* out, size_t size) const;

private:
    bool Load(const std::filesystem::path& path, std::string* error);
    bool ReadSector(std::istream& stream, uint32_t lba, uint8_t* out) const;
    bool ReadDirectory(std::istream& stream, uint32_t extent, uint32_t size, const std::string& prefix, int depth);

    std::filesystem::path data_file_;
    std::string volume_;
    std::vector<DiscEntry> entries_;
    uint32_t stride_ = 2048;
    uint32_t header_ = 0;
    uint64_t file_size_ = 0;
    uint64_t directory_bytes_ = 0;
    uint64_t payload_bytes_ = 0;
    size_t directories_ = 0;
};

}
