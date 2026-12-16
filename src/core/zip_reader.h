#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace sk {

struct ZipEntry {
    std::string name;
    uint16_t method = 0;
    uint32_t crc = 0;
    uint32_t compressed = 0;
    uint32_t size = 0;
    uint32_t header_offset = 0;
};

// A zip held in memory: stored and deflated entries, every one checked against its CRC-32.
class ZipArchive {
public:
    bool Parse(std::vector<uint8_t> bytes, std::string* error);
    const std::vector<ZipEntry>& entries() const { return entries_; }
    // `name` without regard to case, with either kind of slash.
    const ZipEntry* Find(const std::string& name) const;
    bool Read(const ZipEntry& entry, std::vector<uint8_t>* out, std::string* error,
              const std::function<bool(size_t)>& progress = {}) const;

private:
    std::vector<uint8_t> bytes_;
    std::vector<ZipEntry> entries_;
};

}
