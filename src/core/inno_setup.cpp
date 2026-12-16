#include "core/inno_setup.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <system_error>
#include <tuple>

#include "core/disc_image.h"
#include "core/inflate.h"
#include "core/paths.h"

#include "Lzma2Dec.h"
#include "LzmaDec.h"

namespace sk {
namespace fs = std::filesystem;

struct InnoSetup::Data {
    uint32_t first_slice = 0;
    uint32_t last_slice = 0;
    uint32_t chunk_offset = 0;
    uint64_t file_offset = 0;
    uint64_t size = 0;
    uint64_t chunk_size = 0;
    std::array<uint8_t, 20> sha1{};
    uint16_t flags = 0;
};

namespace {

constexpr uint8_t kLoaderMagic[12] = {'r', 'D', 'l', 'P', 't', 'S', 0xcd, 0xe6, 0xd7, '{', 0x0b, '*'};
constexpr uint8_t kSliceMagic[8] = {'i', 'd', 's', 'k', 'a', '3', '2', 0x1a};
constexpr uint8_t kChunkMagic[4] = {'z', 'l', 'b', 0x1a};
constexpr size_t kLoaderScan = 8u << 20;
constexpr uint32_t kMaxHeaderBlock = 64u << 20;
constexpr size_t kMaxHeaderData = 256u << 20;
constexpr uint64_t kMaxPart = 256u << 20;
constexpr size_t kMaxFiles = 100000;
constexpr size_t kBuffer = 1u << 20;

enum DataFlags : uint16_t {
    kCallFilter = 1u << 4,
    kEncrypted = 1u << 6,
    kCompressed = 1u << 7,
};
enum Compression { kStored = 0, kZlib = 1, kBzip2 = 2, kLzma1 = 3, kLzma2 = 4 };

uint32_t U32(const uint8_t* p) { return static_cast<uint32_t>(p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24)); }
uint64_t U64(const uint8_t* p) { return U32(p) | (static_cast<uint64_t>(U32(p + 4)) << 32); }

void* LzmaAlloc(ISzAllocPtr, size_t size) { return std::malloc(size); }
void LzmaFree(ISzAllocPtr, void* address) { std::free(address); }
const ISzAlloc kAlloc = {LzmaAlloc, LzmaFree};

class Sha1 {
public:
    void Update(const uint8_t* data, size_t size) {
        length_ += size;
        while (size) {
            const size_t take = std::min(size, 64 - used_);
            std::memcpy(block_.data() + used_, data, take);
            used_ += take;
            data += take;
            size -= take;
            if (used_ == 64) {
                Compress();
                used_ = 0;
            }
        }
    }

    std::array<uint8_t, 20> Finish() {
        const uint64_t bits = length_ * 8;
        const uint8_t one = 0x80, zero = 0;
        Update(&one, 1);
        while (used_ != 56) Update(&zero, 1);
        uint8_t tail[8];
        for (int i = 0; i < 8; ++i) tail[i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
        Update(tail, 8);
        std::array<uint8_t, 20> out{};
        for (int i = 0; i < 20; ++i) out[i] = static_cast<uint8_t>(h_[i / 4] >> (24 - 8 * (i % 4)));
        return out;
    }

private:
    static uint32_t Rol(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }

    void Compress() {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i)
            w[i] = (static_cast<uint32_t>(block_[i * 4]) << 24) | (block_[i * 4 + 1] << 16) | (block_[i * 4 + 2] << 8) | block_[i * 4 + 3];
        for (int i = 16; i < 80; ++i) w[i] = Rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4];
        for (int i = 0; i < 80; ++i) {
            uint32_t f, k;
            if (i < 20) f = (b & c) | (~b & d), k = 0x5a827999;
            else if (i < 40) f = b ^ c ^ d, k = 0x6ed9eba1;
            else if (i < 60) f = (b & c) | (b & d) | (c & d), k = 0x8f1bbcdc;
            else f = b ^ c ^ d, k = 0xca62c1d6;
            const uint32_t t = Rol(a, 5) + f + e + k + w[i];
            e = d, d = c, c = Rol(b, 30), b = a, a = t;
        }
        h_[0] += a, h_[1] += b, h_[2] += c, h_[3] += d, h_[4] += e;
    }

    uint32_t h_[5] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
    std::array<uint8_t, 64> block_{};
    size_t used_ = 0;
    uint64_t length_ = 0;
};

class FileSource final : public ByteSource {
public:
    explicit FileSource(const fs::path& path) : stream_(path, std::ios::binary) {
        std::error_code ec;
        size_ = fs::file_size(path, ec);
        if (ec) stream_.close();
    }
    bool ok() const { return stream_.is_open(); }
    uint64_t size() const override { return size_; }
    bool Read(uint64_t offset, uint8_t* out, size_t size) override {
        if (offset > size_ || size > size_ - offset) return false;
        stream_.clear();
        stream_.seekg(static_cast<std::streamoff>(offset));
        stream_.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(size));
        return static_cast<size_t>(stream_.gcount()) == size;
    }

private:
    std::ifstream stream_;
    uint64_t size_ = 0;
};

class DiscSource final : public ByteSource {
public:
    DiscSource(std::shared_ptr<const DiscImage> image, const DiscEntry& entry)
        : image_(std::move(image)), entry_(entry), stream_(image_->path(), std::ios::binary) {}
    bool ok() const { return stream_.is_open(); }
    uint64_t size() const override { return entry_.size; }
    bool Read(uint64_t offset, uint8_t* out, size_t size) override { return image_->Read(stream_, entry_, offset, out, size); }

private:
    std::shared_ptr<const DiscImage> image_;
    DiscEntry entry_;
    std::ifstream stream_;
};

class Reader {
public:
    explicit Reader(const std::vector<uint8_t>& data) : data_(data) {}
    bool ok() const { return ok_; }
    size_t pos() const { return pos_; }
    bool Skip(size_t n) {
        if (!ok_ || n > data_.size() - pos_) return ok_ = false;
        pos_ += n;
        return true;
    }
    uint8_t U8() { return Skip(1) ? data_[pos_ - 1] : 0; }
    uint16_t U16() { return Skip(2) ? static_cast<uint16_t>(data_[pos_ - 2] | (data_[pos_ - 1] << 8)) : 0; }
    uint32_t Get32() { return Skip(4) ? U32(&data_[pos_ - 4]) : 0; }
    uint64_t Get64() { return Skip(8) ? U64(&data_[pos_ - 8]) : 0; }
    const uint8_t* Bytes(size_t n) { return Skip(n) ? &data_[pos_ - n] : nullptr; }
    std::string Wide() {
        const uint32_t n = Get32();
        const uint8_t* p = Bytes(n);
        if (!p || n % 2) {
            ok_ = false;
            return {};
        }
        std::string out;
        for (size_t i = 0; i < n; i += 2) {
            uint32_t c = p[i] | (p[i + 1] << 8);
            if (c >= 0xd800 && c < 0xdc00 && i + 3 < n) {
                const uint32_t low = p[i + 2] | (p[i + 3] << 8);
                if (low >= 0xdc00 && low < 0xe000) {
                    c = 0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00);
                    i += 2;
                }
            }
            if (c < 0x80) {
                out += static_cast<char>(c);
            } else if (c < 0x800) {
                out += static_cast<char>(0xc0 | (c >> 6));
                out += static_cast<char>(0x80 | (c & 0x3f));
            } else if (c < 0x10000) {
                out += static_cast<char>(0xe0 | (c >> 12));
                out += static_cast<char>(0x80 | ((c >> 6) & 0x3f));
                out += static_cast<char>(0x80 | (c & 0x3f));
            } else {
                out += static_cast<char>(0xf0 | (c >> 18));
                out += static_cast<char>(0x80 | ((c >> 12) & 0x3f));
                out += static_cast<char>(0x80 | ((c >> 6) & 0x3f));
                out += static_cast<char>(0x80 | (c & 0x3f));
            }
        }
        return out;
    }
    void Strings(int n) {
        for (int i = 0; i < n && ok_; ++i) Bytes(Get32());
    }

private:
    const std::vector<uint8_t>& data_;
    size_t pos_ = 0;
    bool ok_ = true;
};

// A header block: CRC32-checked 4 KiB chunks, LZMA1-compressed or stored.
bool ReadBlock(ByteSource& source, uint64_t* pos, std::vector<uint8_t>* out) {
    uint8_t head[9];
    if (!source.Read(*pos, head, 9) || Crc32(head + 4, 5) != U32(head)) return false;
    const uint32_t stored = U32(head + 4);
    if (stored > kMaxHeaderBlock || head[8] > 1) return false;
    std::vector<uint8_t> raw;
    raw.reserve(stored);
    uint64_t at = *pos + 9;
    const uint64_t end = at + stored;
    std::vector<uint8_t> chunk(4096 + 4);
    while (at < end) {
        if (end - at < 5) return false;
        const size_t n = static_cast<size_t>(std::min<uint64_t>(4096, end - at - 4));
        if (!source.Read(at, chunk.data(), n + 4) || Crc32(chunk.data() + 4, n) != U32(chunk.data())) return false;
        raw.insert(raw.end(), chunk.begin() + 4, chunk.begin() + 4 + static_cast<std::ptrdiff_t>(n));
        at += n + 4;
    }
    *pos = end;
    if (!head[8]) {
        *out = std::move(raw);
        return true;
    }
    if (raw.size() < LZMA_PROPS_SIZE) return false;
    CLzmaDec dec;
    LzmaDec_Construct(&dec);
    if (LzmaDec_Allocate(&dec, raw.data(), LZMA_PROPS_SIZE, &kAlloc) != SZ_OK) return false;
    LzmaDec_Init(&dec);
    out->clear();
    size_t in = LZMA_PROPS_SIZE;
    bool ok = true;
    for (;;) {
        const size_t base = out->size();
        if (base >= kMaxHeaderData) {
            ok = false;
            break;
        }
        out->resize(base + kBuffer);
        SizeT out_len = kBuffer, in_len = raw.size() - in;
        ELzmaStatus status;
        if (LzmaDec_DecodeToBuf(&dec, out->data() + base, &out_len, raw.data() + in, &in_len, LZMA_FINISH_ANY, &status) != SZ_OK) {
            ok = false;
            break;
        }
        in += in_len;
        out->resize(base + out_len);
        if (status == LZMA_STATUS_FINISHED_WITH_MARK || (in_len == 0 && out_len == 0)) break;
    }
    LzmaDec_Free(&dec, &kAlloc);
    return ok && in == raw.size();
}

bool ParseVersion(const uint8_t* text, int* version, bool* unicode) {
    const std::string s(reinterpret_cast<const char*>(text), 64);
    const std::string prefix = "Inno Setup Setup Data (";
    if (s.compare(0, prefix.size(), prefix) != 0) return false;
    int a = 0, b = 0, c = 0;
    size_t at = prefix.size();
    for (int* part : {&a, &b, &c}) {
        if (at >= s.size() || !std::isdigit(static_cast<unsigned char>(s[at]))) return false;
        while (at < s.size() && std::isdigit(static_cast<unsigned char>(s[at]))) *part = *part * 10 + (s[at++] - '0');
        if (part != &c && (at >= s.size() || s[at++] != '.')) return false;
    }
    *version = a * 10000 + b * 100 + c;
    *unicode = s.compare(at, 5, ") (u)") == 0;
    return true;
}

std::string Lower(std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

// "{app}\DATA\GROUP01" or a Galaxy path: the folder-relative path, empty when it is not a game file or not safe.
std::string GamePath(const std::string& raw) {
    std::string path;
    size_t parts = 0, at = 0;
    for (;;) {
        const size_t end = std::min(raw.find_first_of("\\/", at), raw.size());
        const std::string part = raw.substr(at, end - at);
        if (part.empty() || part == "." || part == ".." || !SafeMediaName(part) || ++parts > 16) return {};
        if (parts == 1) {
            const std::string top = Lower(part);
            if (top == "dosbox" || top.rfind("__", 0) == 0) return {};
        }
        path += (path.empty() ? "" : "/") + part;
        if (end == raw.size()) return path;
        at = end + 1;
    }
}

// The quoted and plain arguments of "name('a','b',3)".
bool Call(const std::string& text, const char* name, std::vector<std::string>* args) {
    const size_t begin = text.find_first_not_of(" \t\r\n");
    const std::string call = std::string(name) + "(";
    if (begin == std::string::npos || text.compare(begin, call.size(), call) != 0) return false;
    const size_t close = text.rfind(')');
    if (close == std::string::npos || close < begin + call.size()) return false;
    args->clear();
    std::string current;
    bool quoted = false;
    for (size_t i = begin + call.size(); i < close; ++i) {
        const char c = text[i];
        if (c == '\'') quoted = !quoted;
        else if (c == ',' && !quoted) {
            args->push_back(current);
            current.clear();
        } else if (quoted || (c != ' ' && c != '\t')) current += c;
    }
    args->push_back(current);
    return !quoted;
}

bool Number(const std::string& text, uint64_t* value) {
    if (text.empty() || text.size() > 19) return false;
    *value = 0;
    for (char c : text) {
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
        *value = *value * 10 + static_cast<uint64_t>(c - '0');
    }
    return true;
}

// Inno Setup 5.3.9+ stores x86 CALL/JMP targets as absolute addresses with the high byte flipped.
class CallFilter {
public:
    template <typename Out>
    void Push(const uint8_t* data, size_t size, Out&& out) {
        pending_.insert(pending_.end(), data, data + size);
        size_t i = 0;
        while (i < pending_.size()) {
            const uint8_t byte = pending_[i];
            const uint64_t at = offset_ + i;
            if ((byte != 0xe8 && byte != 0xe9) || 0x10000 - (at % 0x10000) < 5) {
                ++i;
                continue;
            }
            if (pending_.size() - i < 5) break;
            uint8_t* addr = &pending_[i + 1];
            if (addr[3] == 0x00 || addr[3] == 0xff) {
                uint32_t rel = addr[0] | (addr[1] << 8) | (static_cast<uint32_t>(addr[2]) << 16);
                rel -= static_cast<uint32_t>((at + 5) & 0xffffff);
                addr[0] = static_cast<uint8_t>(rel);
                addr[1] = static_cast<uint8_t>(rel >> 8);
                addr[2] = static_cast<uint8_t>(rel >> 16);
                if (rel & 0x800000) addr[3] = static_cast<uint8_t>(~addr[3]);
            }
            i += 5;
        }
        out(pending_.data(), i);
        offset_ += i;
        pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(i));
    }
    template <typename Out>
    void Finish(Out&& out) {
        out(pending_.data(), pending_.size());
        offset_ += pending_.size();
        pending_.clear();
    }

private:
    std::vector<uint8_t> pending_;
    uint64_t offset_ = 0;
};

} // namespace

std::unique_ptr<ByteSource> OpenFileSource(const fs::path& path) {
    auto source = std::make_unique<FileSource>(path);
    if (!source->ok()) return nullptr;
    return source;
}

std::unique_ptr<ByteSource> OpenDiscSource(std::shared_ptr<const DiscImage> image, const DiscEntry& entry) {
    if (!image) return nullptr;
    auto source = std::make_unique<DiscSource>(std::move(image), entry);
    if (!source->ok()) return nullptr;
    return source;
}

std::vector<std::string> InnoSliceNames(const std::string& exe_stem, size_t index, uint32_t slices_per_disk) {
    std::string suffix;
    if (slices_per_disk <= 1) suffix = std::to_string(index + 1);
    else suffix = std::to_string(index / slices_per_disk + 1) + static_cast<char>('a' + index % slices_per_disk);
    std::vector<std::string> names{exe_stem + "-" + suffix + ".bin"};
    if (index == 0 && slices_per_disk <= 1) names.push_back(exe_stem + ".bin");
    return names;
}

std::array<uint8_t, 20> InnoSha1(const uint8_t* data, size_t size) {
    Sha1 sha;
    sha.Update(data, size);
    return sha.Finish();
}

InnoSetup::~InnoSetup() = default;

uint64_t InnoSetup::total_size() const {
    uint64_t total = 0;
    for (const InnoFile& file : files_) total += file.size;
    return total;
}

std::unique_ptr<InnoSetup> InnoSetup::Open(std::unique_ptr<ByteSource> exe, const std::string& exe_name,
                                           const SliceOpener& slices, std::string* error) {
    error->clear();
    if (!exe || exe->size() < 64) return nullptr;
    std::vector<uint8_t> head(static_cast<size_t>(std::min<uint64_t>(exe->size(), kLoaderScan)));
    if (!exe->Read(0, head.data(), head.size()) || head[0] != 'M' || head[1] != 'Z') return nullptr;
    const auto found = std::search(head.begin(), head.end(), std::begin(kLoaderMagic), std::end(kLoaderMagic));
    if (found == head.end() || head.end() - found < 44) return nullptr;
    const uint8_t* table = &*found;
    if (Crc32(table, 40) != U32(table + 40)) return nullptr;

    const auto fail = [&](const std::string& text) -> std::unique_ptr<InnoSetup> {
        *error = text;
        return nullptr;
    };
    const uint64_t header_offset = U32(table + 32);
    std::unique_ptr<InnoSetup> setup(new InnoSetup());
    setup->data_offset_ = U32(table + 36);
    uint8_t version_text[64];
    int version = 0;
    bool unicode = false;
    if (!exe->Read(header_offset, version_text, 64) || !ParseVersion(version_text, &version, &unicode))
        return fail("The installer's setup data is damaged.");
    if (!unicode || version < 50500 || version >= 50700)
        return fail("This installer uses an Inno Setup version that cannot be read. Install the game with it, then import the installed folder.");

    uint64_t pos = header_offset + 64;
    std::vector<uint8_t> header, entries;
    if (!ReadBlock(*exe, &pos, &header) || !ReadBlock(*exe, &pos, &entries)) return fail("The installer's setup data is damaged.");

    Reader r(header);
    const int strings = 27 + (version >= 50506 ? 1 : 0) + (version >= 50601 ? 2 : 0) + 4;
    setup->app_name_ = r.Wide();
    r.Strings(strings - 1);
    uint32_t counts[16];
    for (uint32_t& count : counts) count = r.Get32();
    r.Skip(20 + 8 + (version < 50507 ? 4 : 1) + 20 + 8 + 8);
    setup->slices_per_disk_ = r.Get32();
    r.Skip(3 + 2);
    setup->compression_ = r.U8();
    r.Skip(2 + 2 + 8 + ((version < 50507 ? 46 : 45) + 7) / 8);
    const uint32_t files = counts[7], data = counts[8];
    if (!r.ok() || files > kMaxFiles || data > kMaxFiles || setup->slices_per_disk_ == 0 || setup->slices_per_disk_ > 26)
        return fail("The installer's setup data is damaged.");
    for (uint32_t i = 0; i < counts[0]; ++i) r.Strings(10), r.Skip(4 + 16 + 1);
    for (uint32_t i = 0; i < counts[1]; ++i) r.Strings(2), r.Skip(4);
    for (uint32_t i = 0; i < counts[2]; ++i) r.Strings(1);
    for (uint32_t i = 0; i < counts[3]; ++i) r.Strings(4), r.Skip(20 + 1 + 1 + 8);
    for (uint32_t i = 0; i < counts[4]; ++i) r.Strings(5), r.Skip(8 + 4 + 1 + 20 + 1 + 8);
    for (uint32_t i = 0; i < counts[5]; ++i) r.Strings(6), r.Skip(4 + 1 + 20 + 1);
    for (uint32_t i = 0; i < counts[6]; ++i) r.Strings(7), r.Skip(4 + 20 + 2 + 1);

    if (entries.size() != static_cast<size_t>(data) * 74) return fail("The installer's setup data is damaged.");
    Reader d(entries);
    setup->data_.resize(data);
    for (Data& entry : setup->data_) {
        entry.first_slice = d.Get32();
        entry.last_slice = d.Get32();
        entry.chunk_offset = d.Get32();
        entry.file_offset = d.Get64();
        entry.size = d.Get64();
        entry.chunk_size = d.Get64();
        std::memcpy(entry.sha1.data(), d.Bytes(20), 20);
        d.Skip(16);
        entry.flags = d.U16();
        if (entry.flags & kEncrypted) return fail("This installer is password protected and cannot be imported.");
        if (entry.last_slice < entry.first_slice || entry.size > (4ull << 30)) return fail("The installer's setup data is damaged.");
    }

    std::map<std::string, size_t> by_path;
    std::vector<std::string> keys;
    std::vector<uint64_t> expected_parts;
    long current = -1;
    uint64_t declared = 0;
    // -1: the same file again, which is skipped; -2: another file under the same name.
    const auto add = [&](const std::string& path, const std::string& key, uint64_t parts) -> long {
        const auto [it, added] = by_path.emplace(Lower(path), setup->files_.size());
        if (!added) return keys[it->second] == key ? -1 : -2;
        setup->files_.push_back({path, 0, {}});
        keys.push_back(key);
        expected_parts.push_back(parts);
        return static_cast<long>(it->second);
    };
    std::vector<std::string> args;
    for (uint32_t i = 0; i < files && r.ok(); ++i) {
        const std::string source = r.Wide(), destination = r.Wide();
        r.Strings(2);
        std::string conditions[6];
        for (std::string& condition : conditions) condition = r.Wide();
        r.Skip(20);
        const uint32_t location = r.Get32();
        r.Skip(4 + 8 + 2 + 4 + 1);
        if (!r.ok()) break;
        const std::string& after = conditions[4];
        const std::string& before = conditions[5];
        if (Call(before, "before_install_dependency", &args)) {
            current = -1;
            declared = 0;
            continue;
        }
        if (Call(before, "before_install", &args)) {
            const std::string path = args.size() >= 2 ? GamePath(args[1]) : std::string();
            declared = 1;
            if (args.size() >= 3 && (!Number(args[2], &declared) || declared == 0 || declared > 4096))
                return fail("The installer's setup data is damaged.");
            current = path.empty() ? -1 : add(path, "md5:" + Lower(args[0]), declared);
            if (current == -2) return fail("The installer holds several versions of " + path + " and cannot be imported.");
        }
        if (Call(after, "after_install_dependency", &args)) continue;
        if (Call(after, "after_install", &args)) {
            uint64_t packed = 0, size = 0;
            if (args.size() < 3 || !Number(args[1], &packed) || !Number(args[2], &size) || !source.empty() || location >= data)
                return fail("The installer's setup data is damaged.");
            if (current < 0) continue;
            InnoFile& file = setup->files_[static_cast<size_t>(current)];
            if (file.parts.size() >= declared || setup->data_[location].size != packed || packed > kMaxPart ||
                (packed != size && packed < 6))
                return fail("The installer's setup data is damaged.");
            file.parts.push_back({location, file.size, packed, size});
            file.size += size;
            continue;
        }
        if (!source.empty() || location >= data) continue;
        if (Lower(destination).rfind("{app}\\", 0) != 0) continue;
        const std::string path = GamePath(destination.substr(6));
        if (path.empty()) continue;
        const long index = add(path, "data:" + std::to_string(location), 1);
        if (index == -2) return fail("The installer holds several versions of " + path + " and cannot be imported.");
        if (index < 0) continue;
        InnoFile& file = setup->files_[static_cast<size_t>(index)];
        file.size = setup->data_[location].size;
        file.parts.push_back({location, 0, file.size, file.size});
    }
    if (!r.ok()) return fail("The installer's setup data is damaged.");
    for (size_t i = 0; i < setup->files_.size(); ++i) {
        if (setup->files_[i].parts.size() != expected_parts[i]) return fail("The installer's setup data is damaged.");
    }
    for (const Data& entry : setup->data_) {
        if ((entry.flags & kCompressed) && setup->compression_ != kLzma1 && setup->compression_ != kLzma2)
            return fail("This installer uses a compression method that cannot be read. Install the game with it, then import the installed folder.");
    }
    const size_t dot = exe_name.find_last_of('.');
    setup->exe_stem_ = dot == std::string::npos ? exe_name : exe_name.substr(0, dot);
    setup->slices_ = slices;
    setup->exe_ = std::move(exe);
    if (setup->data_offset_ == 0) {
        std::vector<uint8_t> magic(12);
        std::unique_ptr<ByteSource> first;
        std::string tried;
        for (const std::string& name : InnoSliceNames(setup->exe_stem_, 0, setup->slices_per_disk_)) {
            tried += (tried.empty() ? "" : " or ") + name;
            if (!first && slices) first = slices(name);
        }
        if (!first || !first->Read(0, magic.data(), 12) || !std::equal(magic.begin(), magic.begin() + 8, kSliceMagic))
            return fail("The installer's data file " + tried + " is missing or damaged. Keep it next to " + exe_name + ".");
    }
    return setup;
}

namespace {

class ChunkStream {
public:
    ChunkStream(ByteSource* exe, uint64_t data_offset, const InnoSetup::SliceOpener& opener,
                std::function<std::vector<std::string>(size_t)> names)
        : exe_(exe), data_offset_(data_offset), opener_(opener), names_(std::move(names)) {}
    ~ChunkStream() { Close(); }

    bool Start(uint32_t slice, uint32_t offset, uint64_t size, int compression, std::string* error) {
        Close();
        if (data_offset_) {
            source_ = exe_;
            pos_ = data_offset_ + offset;
            end_ = exe_->size();
        } else if (!OpenSlice(slice, error)) {
            return false;
        } else {
            pos_ = offset;
            if (pos_ > end_) return Damaged(error);
        }
        uint8_t magic[4];
        if (!Raw(magic, 4) || !std::equal(magic, magic + 4, kChunkMagic)) return Damaged(error);
        left_ = size;
        compression_ = compression;
        produced_ = 0;
        avail_ = used_ = 0;
        if (compression == kLzma1) {
            uint8_t props[LZMA_PROPS_SIZE];
            if (!Packed(props, LZMA_PROPS_SIZE)) return Damaged(error);
            LzmaDec_Construct(&lzma1_);
            if (LzmaDec_Allocate(&lzma1_, props, LZMA_PROPS_SIZE, &kAlloc) != SZ_OK) return Damaged(error);
            LzmaDec_Init(&lzma1_);
            decoder_ = 1;
        } else if (compression == kLzma2) {
            uint8_t prop = 0;
            if (!Packed(&prop, 1)) return Damaged(error);
            Lzma2Dec_Construct(&lzma2_);
            if (prop > 40 || Lzma2Dec_Allocate(&lzma2_, prop, &kAlloc) != SZ_OK) return Damaged(error);
            Lzma2Dec_Init(&lzma2_);
            decoder_ = 2;
        }
        return true;
    }

    uint64_t produced() const { return produced_; }

    bool Read(uint8_t* out, size_t size) {
        if (compression_ == kStored) {
            if (size > left_ || !Raw(out, size)) return false;
            left_ -= size;
            produced_ += size;
            return true;
        }
        size_t got = 0;
        while (got < size) {
            if (used_ == avail_ && left_ > 0) {
                avail_ = static_cast<size_t>(std::min<uint64_t>(input_.size(), left_));
                if (!Raw(input_.data(), avail_)) return false;
                left_ -= avail_;
                used_ = 0;
            }
            SizeT out_len = size - got, in_len = avail_ - used_;
            ELzmaStatus status;
            const SRes res = decoder_ == 1
                                 ? LzmaDec_DecodeToBuf(&lzma1_, out + got, &out_len, input_.data() + used_, &in_len, LZMA_FINISH_ANY, &status)
                                 : Lzma2Dec_DecodeToBuf(&lzma2_, out + got, &out_len, input_.data() + used_, &in_len, LZMA_FINISH_ANY, &status);
            if (res != SZ_OK) return false;
            used_ += in_len;
            got += out_len;
            if (out_len == 0 && in_len == 0 && (used_ < avail_ || left_ == 0 || status == LZMA_STATUS_FINISHED_WITH_MARK)) return false;
        }
        produced_ += size;
        return true;
    }

private:
    bool Damaged(std::string* error) {
        if (error->empty()) *error = "The installer's data is damaged.";
        return false;
    }

    bool OpenSlice(size_t index, std::string* error) {
        owned_.reset();
        std::string tried;
        for (const std::string& name : names_(index)) {
            tried += (tried.empty() ? "" : " or ") + name;
            if (!owned_ && opener_) owned_ = opener_(name);
        }
        uint8_t head[12];
        if (!owned_ || !owned_->Read(0, head, 12) || !std::equal(head, head + 8, kSliceMagic) || U32(head + 8) < 12 ||
            U32(head + 8) > owned_->size()) {
            *error = "The installer's data file " + tried + " is missing or damaged.";
            owned_.reset();
            return false;
        }
        source_ = owned_.get();
        slice_ = index;
        end_ = U32(head + 8);
        pos_ = 12;
        return true;
    }

    bool Raw(uint8_t* out, size_t size) {
        while (size) {
            if (pos_ >= end_) {
                std::string ignored;
                if (data_offset_ || !OpenSlice(slice_ + 1, &ignored)) return false;
            }
            const size_t take = static_cast<size_t>(std::min<uint64_t>(size, end_ - pos_));
            if (!source_->Read(pos_, out, take)) return false;
            pos_ += take;
            out += take;
            size -= take;
        }
        return true;
    }

    bool Packed(uint8_t* out, size_t size) {
        if (size > left_ || !Raw(out, size)) return false;
        left_ -= size;
        return true;
    }

    void Close() {
        if (decoder_ == 1) LzmaDec_Free(&lzma1_, &kAlloc);
        if (decoder_ == 2) Lzma2Dec_Free(&lzma2_, &kAlloc);
        decoder_ = 0;
    }

    ByteSource* exe_;
    uint64_t data_offset_;
    const InnoSetup::SliceOpener& opener_;
    std::function<std::vector<std::string>(size_t)> names_;
    std::unique_ptr<ByteSource> owned_;
    ByteSource* source_ = nullptr;
    size_t slice_ = 0;
    uint64_t pos_ = 0, end_ = 0, left_ = 0, produced_ = 0;
    int compression_ = kStored;
    int decoder_ = 0;
    CLzmaDec lzma1_{};
    CLzma2Dec lzma2_{};
    std::vector<uint8_t> input_ = std::vector<uint8_t>(1u << 16);
    size_t avail_ = 0, used_ = 0;
};

bool Adler32Matches(const uint8_t* tail, const std::vector<uint8_t>& data) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < data.size();) {
        const size_t end = std::min(data.size(), i + 5552);
        for (; i < end; ++i) a += data[i], b += a;
        a %= 65521, b %= 65521;
    }
    const uint32_t expected = (static_cast<uint32_t>(tail[0]) << 24) | (tail[1] << 16) | (tail[2] << 8) | tail[3];
    return ((b << 16) | a) == expected;
}

} // namespace

bool InnoSetup::Extract(const Sink& sink, std::string* error) {
    error->clear();
    struct Use {
        const InnoFile* file;
        const InnoPart* part;
    };
    std::map<size_t, std::vector<Use>> uses;
    for (const InnoFile& file : files_)
        for (const InnoPart& part : file.parts) uses[part.data].push_back({&file, &part});
    std::vector<size_t> order;
    for (const auto& item : uses) order.push_back(item.first);
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        const Data& x = data_[a];
        const Data& y = data_[b];
        return std::tie(x.first_slice, x.chunk_offset, x.file_offset) < std::tie(y.first_slice, y.chunk_offset, y.file_offset);
    });
    const std::string stem = exe_stem_;
    const uint32_t per_disk = slices_per_disk_;
    ChunkStream chunk(exe_.get(), data_offset_, slices_, [stem, per_disk](size_t index) { return InnoSliceNames(stem, index, per_disk); });
    const auto damaged = [&]() {
        if (error->empty()) *error = "The installer's data is damaged.";
        return false;
    };
    bool open = false;
    uint32_t open_slice = 0, open_offset = 0;
    std::vector<uint8_t> buffer(kBuffer), packed;
    for (size_t index : order) {
        const Data& entry = data_[index];
        if (!open || entry.first_slice != open_slice || entry.chunk_offset != open_offset || entry.file_offset < chunk.produced()) {
            const int compression = (entry.flags & kCompressed) ? compression_ : kStored;
            if (!chunk.Start(entry.first_slice, entry.chunk_offset, entry.chunk_size, compression, error)) return damaged();
            open = true;
            open_slice = entry.first_slice;
            open_offset = entry.chunk_offset;
        }
        while (chunk.produced() < entry.file_offset) {
            const size_t skip = static_cast<size_t>(std::min<uint64_t>(buffer.size(), entry.file_offset - chunk.produced()));
            if (!chunk.Read(buffer.data(), skip)) return damaged();
        }
        const std::vector<Use>& users = uses[index];
        const bool zipped = users.front().part->packed != users.front().part->size;
        packed.clear();
        if (zipped) packed.reserve(static_cast<size_t>(entry.size));
        Sha1 sha;
        uint64_t written = 0;
        bool ok = true;
        const auto deliver = [&](const uint8_t* bytes, size_t size) {
            if (!ok || !size) return;
            sha.Update(bytes, size);
            if (zipped) packed.insert(packed.end(), bytes, bytes + size);
            else
                for (const Use& use : users) ok = ok && sink(*use.file, use.part->offset + written, bytes, size);
            written += size;
        };
        CallFilter filter;
        for (uint64_t left = entry.size; left > 0;) {
            const size_t take = static_cast<size_t>(std::min<uint64_t>(buffer.size(), left));
            if (!chunk.Read(buffer.data(), take)) return damaged();
            if (entry.flags & kCallFilter) filter.Push(buffer.data(), take, deliver);
            else deliver(buffer.data(), take);
            left -= take;
            if (!ok) return false;
        }
        if (entry.flags & kCallFilter) filter.Finish(deliver);
        if (!ok) return false;
        if (written != entry.size || sha.Finish() != entry.sha1) return damaged();
        if (!zipped) continue;
        std::vector<uint8_t> plain;
        const InnoPart& part = *users.front().part;
        if (packed.size() < 6 || (packed[0] & 0x0f) != 8 || ((packed[0] << 8) | packed[1]) % 31 != 0 || (packed[1] & 0x20) ||
            !Inflate(packed.data() + 2, packed.size() - 6, static_cast<size_t>(part.size), &plain) ||
            !Adler32Matches(packed.data() + packed.size() - 4, plain))
            return damaged();
        for (const Use& use : users) {
            if (use.part->size != plain.size()) return damaged();
            for (size_t i = 0; i < plain.size(); i += kBuffer) {
                const size_t take = std::min(kBuffer, plain.size() - i);
                if (!sink(*use.file, use.part->offset + i, plain.data() + i, take)) return false;
            }
        }
    }
    return true;
}

} // namespace sk
