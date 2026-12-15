#include "core/zip_reader.h"

#include <algorithm>
#include <cctype>
#include <set>

#include "core/inflate.h"
#include "core/paths.h"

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
    if (count > 20000 || U32(&bytes_[end + 4]) || U16(&bytes_[end + 8]) != count ||
        end + 22 + U16(&bytes_[end + 20]) != bytes_.size() || pos + U32(&bytes_[end + 12]) != end)
        return fail("invalid or unsupported zip directory");
    const size_t directory = pos;
    std::set<std::string> names;
    uint64_t total = 0;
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
        const uint32_t attributes = U32(p + 38);
        const uint32_t type = (attributes >> 16) & 0170000u;
        if ((attributes & 0x400u) || (type && type != 0100000u && type != 0040000u)) return fail("unsafe zip link");
        if ((U16(p + 8) & 0x2041u) || U16(p + 34) || (entry.method != 0 && entry.method != 8))
            return fail("encrypted or unsupported zip entry");
        const size_t at = entry.header_offset;
        if (at + 30 > directory || U32(&bytes_[at]) != kLocalSignature ||
            U16(&bytes_[at + 6]) != U16(p + 8) || U16(&bytes_[at + 8]) != entry.method ||
            U16(&bytes_[at + 26]) != name_length ||
            at + 30 + name_length + U16(&bytes_[at + 28]) + entry.compressed > directory ||
            !std::equal(p + 46, p + 46 + name_length, bytes_.data() + at + 30))
            return fail("damaged zip entry");
        if (!(U16(p + 8) & 8) && (U32(&bytes_[at + 14]) != entry.crc || U32(&bytes_[at + 18]) != entry.compressed ||
                                 U32(&bytes_[at + 22]) != entry.size)) return fail("damaged zip entry");
        std::replace(entry.name.begin(), entry.name.end(), '\\', '/');
        if (entry.name.empty() || entry.name.size() > 1024) return fail("unsafe zip path");
        const bool folder = entry.name.back() == '/';
        if (folder) entry.name.pop_back();
        size_t start = 0;
        for (size_t depth = 0;; ++depth) {
            const size_t slash = entry.name.find('/', start);
            if (depth >= 32 || !SafeMediaName(entry.name.substr(start, slash - start))) return fail("unsafe zip path");
            if (slash == std::string::npos) break;
            start = slash + 1;
        }
        if (!names.insert(Normal(entry.name)).second) return fail("duplicate zip path");
        total += entry.size;
        if (entry.size > (1u << 30) || total > (2ull << 30)) return fail("zip contents are too large");
        if (folder && (entry.size || entry.crc)) return fail("damaged zip folder");
        if (!folder) entries_.push_back(std::move(entry));
        pos += 46 + name_length + extra_length + comment_length;
    }
    return pos == end || fail("damaged zip directory");
}

const ZipEntry* ZipArchive::Find(const std::string& name) const {
    const std::string wanted = Normal(name);
    for (const ZipEntry& entry : entries_)
        if (Normal(entry.name) == wanted) return &entry;
    return nullptr;
}

bool ZipArchive::Read(const ZipEntry& entry, std::vector<uint8_t>* out, std::string* error,
                      const std::function<bool(size_t)>& progress) const {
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
        out->clear();
        out->reserve(entry.size);
        for (size_t i = 0; i < entry.size; i += 1u << 20) {
            if (progress && !progress(i)) return fail("cancelled");
            out->insert(out->end(), data + i, data + std::min<size_t>(i + (1u << 20), entry.size));
        }
    } else if (entry.method == 8) {
        if (!Inflate(data, entry.compressed, entry.size, out, progress)) return fail("cannot inflate");
    } else {
        return fail("unsupported compression method");
    }
    if (Crc32(out->data(), out->size()) != entry.crc) return fail("checksum mismatch");
    return true;
}

}
