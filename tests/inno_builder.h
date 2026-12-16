// Builds small Inno Setup 5.5.0 (Unicode) installers in memory for the tests: stored chunks, the data inside the
// executable or in a "-1.bin" slice, plain {app} files or GOG Galaxy parts (zlib streams of stored deflate blocks).
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "core/inflate.h"
#include "core/inno_setup.h"

namespace test_inno {

struct Entry {
    std::string destination;  // "{app}\\DATA\\GROUP01"; for Galaxy installers the path relative to {app}
    std::string content;
    bool call_filter = false; // stored with x86 CALL/JMP targets made absolute, as Inno Setup 5.3.9+ does
};

struct Options {
    bool galaxy = false;      // GOG Galaxy: every file in {tmp} parts named by before_install/after_install
    size_t part_size = 0;     // Galaxy part length; 0: one part per file
    bool slices = false;      // the data in "<name>-1.bin" instead of the executable
    bool solid = false;       // all data entries in one chunk
    bool encrypted = false;
};

struct Installer {
    std::string exe;
    std::string slice;        // empty when the data is inside the executable
    size_t first_chunk = 0;   // where the first chunk's data starts in the slice or the executable
};

namespace detail {

inline void U16(std::string* out, uint16_t v) {
    out->push_back(static_cast<char>(v & 0xff));
    out->push_back(static_cast<char>(v >> 8));
}
inline void U32(std::string* out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out->push_back(static_cast<char>((v >> (8 * i)) & 0xff));
}
inline void U64(std::string* out, uint64_t v) {
    U32(out, static_cast<uint32_t>(v));
    U32(out, static_cast<uint32_t>(v >> 32));
}
inline void Wide(std::string* out, const std::string& ascii) {
    U32(out, static_cast<uint32_t>(ascii.size() * 2));
    for (char c : ascii) U16(out, static_cast<uint8_t>(c));
}
inline uint32_t Crc(const std::string& data) { return sk::Crc32(reinterpret_cast<const uint8_t*>(data.data()), data.size()); }

inline std::string Block(const std::string& data) {
    std::string chunks;
    for (size_t at = 0; at < data.size(); at += 4096) {
        const std::string piece = data.substr(at, 4096);
        U32(&chunks, Crc(piece));
        chunks += piece;
    }
    std::string head;
    U32(&head, static_cast<uint32_t>(chunks.size()));
    head.push_back(0);
    std::string out;
    U32(&out, Crc(head));
    return out + head + chunks;
}

inline std::string Zlib(const std::string& data) {
    std::string out = "\x78\x01";
    size_t at = 0;
    do {
        const size_t n = std::min<size_t>(65535, data.size() - at);
        out.push_back(at + n == data.size() ? 1 : 0);
        U16(&out, static_cast<uint16_t>(n));
        U16(&out, static_cast<uint16_t>(~n));
        out += data.substr(at, n);
        at += n;
    } while (at < data.size());
    uint32_t a = 1, b = 0;
    for (unsigned char c : data) a = (a + c) % 65521, b = (b + a) % 65521;
    const uint32_t adler = (b << 16) | a;
    for (int i = 3; i >= 0; --i) out.push_back(static_cast<char>((adler >> (8 * i)) & 0xff));
    return out;
}

inline std::string CallEncoded(std::string data) {
    for (size_t i = 0; i < data.size();) {
        const uint8_t byte = static_cast<uint8_t>(data[i]);
        if ((byte != 0xe8 && byte != 0xe9) || 0x10000 - (i % 0x10000) < 5 || data.size() - i < 5) {
            ++i;
            continue;
        }
        uint8_t* addr = reinterpret_cast<uint8_t*>(&data[i + 1]);
        if (addr[3] == 0x00 || addr[3] == 0xff) {
            const uint32_t rel = addr[0] | (addr[1] << 8) | (static_cast<uint32_t>(addr[2]) << 16);
            const uint32_t absolute = (rel + static_cast<uint32_t>(i + 5)) & 0xffffff;
            addr[0] = static_cast<uint8_t>(absolute);
            addr[1] = static_cast<uint8_t>(absolute >> 8);
            addr[2] = static_cast<uint8_t>(absolute >> 16);
            if (rel & 0x800000) addr[3] = static_cast<uint8_t>(~addr[3]);
        }
        i += 5;
    }
    return data;
}

struct Stored {
    std::string bytes;      // as the chunk holds them
    std::string checked;    // what the SHA-1 is of
    uint16_t flags = 0x02;  // UTC time
};

}  // namespace detail

inline Installer Build(const std::vector<Entry>& files, const Options& options, const std::string& app = "Stonekeep") {
    using namespace detail;
    std::vector<Stored> data;
    std::string file_entries;
    uint32_t file_count = 0;
    const auto add_file = [&](const std::string& destination, uint32_t location, const std::string& after, const std::string& before) {
        Wide(&file_entries, "");
        Wide(&file_entries, destination);
        Wide(&file_entries, "");
        Wide(&file_entries, "");
        for (const std::string& condition : {std::string(), std::string(), std::string(), std::string(), after, before})
            Wide(&file_entries, condition);
        file_entries += std::string(20, '\0');
        U32(&file_entries, location);
        U32(&file_entries, 0);
        U64(&file_entries, 0);
        U16(&file_entries, 0xffff);
        U32(&file_entries, 0);
        file_entries.push_back(0);
        ++file_count;
    };
    for (size_t index = 0; index < files.size(); ++index) {
        const Entry& file = files[index];
        if (!options.galaxy) {
            Stored stored;
            stored.checked = file.content;
            stored.bytes = file.call_filter ? CallEncoded(file.content) : file.content;
            if (file.call_filter) stored.flags |= 0x10;
            data.push_back(stored);
            add_file(file.destination, static_cast<uint32_t>(data.size() - 1), "", "");
            continue;
        }
        const size_t step = options.part_size ? options.part_size : std::max<size_t>(file.content.size(), 1);
        const size_t parts = std::max<size_t>(1, (file.content.size() + step - 1) / step);
        char md5[33];
        std::snprintf(md5, sizeof md5, "%032zx", index + 1);
        for (size_t part = 0; part < parts; ++part) {
            const std::string plain = file.content.substr(part * step, step);
            Stored stored;
            stored.bytes = stored.checked = Zlib(plain);
            data.push_back(stored);
            const std::string before = part == 0 ? "before_install('" + std::string(md5) + "', '" + file.destination + "', " +
                                                       std::to_string(parts) + ")"
                                                 : std::string();
            const std::string after = "after_install('" + std::string(md5) + "', " + std::to_string(stored.bytes.size()) + ", " +
                                      std::to_string(plain.size()) + ")";
            add_file("{tmp}\\" + std::string(md5) + "_" + std::to_string(part), static_cast<uint32_t>(data.size() - 1), after, before);
        }
    }

    std::string header;
    Wide(&header, app);
    for (int i = 1; i < 31; ++i) Wide(&header, "");
    for (int i = 0; i < 16; ++i) U32(&header, i == 7 ? file_count : i == 8 ? static_cast<uint32_t>(data.size()) : 0);
    header += std::string(20 + 8 + 4 + 20 + 8 + 8, '\0');
    U32(&header, 1);
    header += std::string(3 + 2, '\0');
    header.push_back(4);
    header += std::string(2 + 2 + 8 + 6, '\0');
    header += file_entries;

    // Chunks: "zlb\x1a" and the stored bytes; one per entry, or one for all when solid.
    std::string area = options.slices ? std::string("idska32\x1a") + std::string(4, '\0') : std::string();
    const size_t base = area.size();
    std::vector<uint32_t> chunk_offsets(data.size());
    std::vector<uint64_t> file_offsets(data.size()), chunk_sizes(data.size());
    if (options.solid) {
        std::string joined;
        for (size_t i = 0; i < data.size(); ++i) {
            file_offsets[i] = joined.size();
            joined += data[i].bytes;
        }
        for (size_t i = 0; i < data.size(); ++i) chunk_offsets[i] = static_cast<uint32_t>(area.size()), chunk_sizes[i] = joined.size();
        area += "zlb\x1a" + joined;
    } else {
        for (size_t i = 0; i < data.size(); ++i) {
            chunk_offsets[i] = static_cast<uint32_t>(area.size());
            chunk_sizes[i] = data[i].bytes.size();
            area += "zlb\x1a" + data[i].bytes;
        }
    }
    std::string entries;
    for (size_t i = 0; i < data.size(); ++i) {
        U32(&entries, 0);
        U32(&entries, 0);
        U32(&entries, chunk_offsets[i]);
        U64(&entries, file_offsets[i]);
        U64(&entries, data[i].checked.size());
        U64(&entries, chunk_sizes[i]);
        const auto sha = sk::InnoSha1(reinterpret_cast<const uint8_t*>(data[i].checked.data()), data[i].checked.size());
        entries.append(reinterpret_cast<const char*>(sha.data()), sha.size());
        entries += std::string(16, '\0');
        U16(&entries, static_cast<uint16_t>(data[i].flags | (options.encrypted ? 0x40 : 0)));
    }

    std::string exe = "MZ" + std::string(0x3e, '\0');
    const size_t table = exe.size();
    const std::string setup_data = std::string("Inno Setup Setup Data (5.5.0) (u)") + std::string(64 - 33, '\0') + Block(header) + Block(entries);
    const size_t header_offset = table + 44;
    const size_t data_offset = options.slices ? 0 : header_offset + setup_data.size();
    std::string loader = "rDlPtS\xcd\xe6\xd7{\x0b*";
    U32(&loader, 1);
    U32(&loader, 0);
    U32(&loader, 0);
    U32(&loader, 0);
    U32(&loader, 0);
    U32(&loader, static_cast<uint32_t>(header_offset));
    U32(&loader, static_cast<uint32_t>(data_offset));
    U32(&loader, Crc(loader));
    exe += loader + setup_data;
    Installer installer;
    if (options.slices) {
        for (int i = 0; i < 4; ++i) area[8 + static_cast<size_t>(i)] = static_cast<char>((area.size() >> (8 * i)) & 0xff);
        installer.slice = area;
        installer.first_chunk = base + 4;
    } else {
        installer.first_chunk = exe.size() + 4;
        exe += area;
    }
    installer.exe = exe;
    return installer;
}

}  // namespace test_inno
