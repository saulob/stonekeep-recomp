#include "core/zip_reader.h"

#include <algorithm>
#include <cctype>

#include "core/inflate.h"

namespace sk {
namespace {

constexpr uint32_t kEndSignature = 0x06054b50;
constexpr uint32_t kCentralSignature = 0x02014b50;
constexpr uint32_t kLocalSignature = 0x04034b50;

uint16_t U16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t U32(const uint8_t* p) { return static_cast<uint32_t>(U16(p)) | (static_cast<uint32_t>(U16(p + 2)) << 16); }

std::string Normal(std::string name) {
    for (char& c : name) {
        c = c == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return name;
}

}

bool ZipArchive::Parse(std::vector<uint8_t> bytes, std::string* error) {
    bytes_ = std::move(bytes);
    entries_.clear();
    const auto fail = [&](const char* text) {
        if (error) *error = text;
        return false;
    };
    if (bytes_.size() < 22) return fail("not a zip archive");
    size_t end = std::string::npos;
    const size_t lowest = bytes_.size() > 22 + 65535 ? bytes_.size() - 22 - 65535 : 0;
    for (size_t at = bytes_.size() - 22 + 1; at-- > lowest;) {
        if (U32(&bytes_[at]) == kEndSignature) {
            end = at;
            break;
        }
    }
    if (end == std::string::npos) return fail("not a zip archive");
    const uint16_t count = U16(&bytes_[end + 10]);
    size_t pos = U32(&bytes_[end + 16]);
    for (uint16_t i = 0; i < count; ++i) {
        if (pos + 46 > bytes_.size() || U32(&bytes_[pos]) != kCentralSignature) return fail("damaged zip directory");
        const uint8_t* p = &bytes_[pos];
        const size_t name_length = U16(p + 28), extra_length = U16(p + 30), comment_length = U16(p + 32);
        if (pos + 46 + name_length + extra_length + comment_length > bytes_.size()) return fail("damaged zip directory");
        ZipEntry entry;
        entry.method = U16(p + 10);
        entry.crc = U32(p + 16);
        entry.compressed = U32(p + 20);
        entry.size = U32(p + 24);
        entry.header_offset = U32(p + 42);
        entry.name.assign(reinterpret_cast<const char*>(p + 46), name_length);
        if (entry.compressed == 0xFFFFFFFFu || entry.size == 0xFFFFFFFFu) return fail("zip64 archives are not supported");
        if (!entry.name.empty() && entry.name.back() != '/') entries_.push_back(std::move(entry));
        pos += 46 + name_length + extra_length + comment_length;
    }
    return true;
}

const ZipEntry* ZipArchive::Find(const std::string& name) const {
    const std::string wanted = Normal(name);
    for (const ZipEntry& entry : entries_)
        if (Normal(entry.name) == wanted) return &entry;
    return nullptr;
}

bool ZipArchive::Read(const ZipEntry& entry, std::vector<uint8_t>* out, std::string* error) const {
    const auto fail = [&](const char* text) {
        if (error) *error = entry.name + ": " + text;
        return false;
    };
    const size_t at = entry.header_offset;
    if (at + 30 > bytes_.size() || U32(&bytes_[at]) != kLocalSignature) return fail("damaged zip entry");
    const size_t start = at + 30 + U16(&bytes_[at + 26]) + U16(&bytes_[at + 28]);
    if (start + entry.compressed > bytes_.size()) return fail("damaged zip entry");
    const uint8_t* data = bytes_.data() + start;
    if (entry.method == 0) {
        if (entry.compressed != entry.size) return fail("damaged zip entry");
        out->assign(data, data + entry.size);
    } else if (entry.method == 8) {
        if (!Inflate(data, entry.compressed, entry.size, out)) return fail("cannot inflate");
    } else {
        return fail("unsupported compression method");
    }
    if (Crc32(out->data(), out->size()) != entry.crc) return fail("checksum mismatch");
    return true;
}

}
