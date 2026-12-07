// Builds small ISO 9660 images in memory for the tests: a plain .iso, or a MODE1/2352 .bin.
#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace test_disc {

struct DiscFile {
    std::string path;  // "DATA/MASTER"
    std::string content;
};

namespace detail {

inline void Both32(std::vector<uint8_t>* out, size_t at, uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        (*out)[at + static_cast<size_t>(i)] = static_cast<uint8_t>(value >> (8 * i));
        (*out)[at + 4 + static_cast<size_t>(i)] = static_cast<uint8_t>(value >> (8 * (3 - i)));
    }
}

inline std::vector<uint8_t> Record(const std::string& name, uint32_t extent, uint32_t size, bool directory) {
    const size_t length = 33 + name.size() + (name.size() % 2 == 0 ? 1 : 0);
    std::vector<uint8_t> record(length, 0);
    record[0] = static_cast<uint8_t>(length);
    Both32(&record, 2, extent);
    Both32(&record, 10, size);
    record[25] = directory ? 2 : 0;
    record[28] = 1;
    record[31] = 1;
    record[32] = static_cast<uint8_t>(name.size());
    std::copy(name.begin(), name.end(), record.begin() + 33);
    return record;
}

inline std::string Upper(std::string text) {
    for (char& c : text)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return text;
}

}

inline std::vector<uint8_t> Build(const std::vector<DiscFile>& files, bool raw, const std::string& volume = "TESTDISC") {
    using namespace detail;
    std::map<std::string, std::set<std::string>> children;  // directory -> child paths
    std::set<std::string> directories{""};
    for (const DiscFile& file : files) {
        std::string parent;
        size_t begin = 0;
        for (size_t slash; (slash = file.path.find('/', begin)) != std::string::npos; begin = slash + 1) {
            const std::string folder = file.path.substr(0, slash);
            directories.insert(folder);
            children[parent].insert(folder + "/");
            parent = folder;
        }
        children[parent].insert(file.path);
    }
    std::map<std::string, uint32_t> extent;
    uint32_t next = 18;
    for (const std::string& dir : directories) extent[dir] = next++;
    std::map<std::string, const DiscFile*> by_path;
    std::map<std::string, uint32_t> file_extent;
    for (const DiscFile& file : files) {
        by_path[file.path] = &file;
        file_extent[file.path] = next;
        next += static_cast<uint32_t>((file.content.size() + 2047) / 2048);
    }
    std::vector<uint8_t> logical(static_cast<size_t>(next) * 2048, 0);
    const auto leaf = [](const std::string& path) {
        const std::string trimmed = path.back() == '/' ? path.substr(0, path.size() - 1) : path;
        return trimmed.substr(trimmed.find_last_of('/') == std::string::npos ? 0 : trimmed.find_last_of('/') + 1);
    };
    for (const std::string& dir : directories) {
        std::vector<uint8_t> data;
        const auto append = [&](const std::vector<uint8_t>& record) { data.insert(data.end(), record.begin(), record.end()); };
        append(Record(std::string(1, '\0'), extent[dir], 2048, true));
        append(Record(std::string(1, '\1'), extent[dir], 2048, true));
        for (const std::string& child : children[dir]) {
            if (child.back() == '/') {
                const std::string folder = child.substr(0, child.size() - 1);
                append(Record(Upper(leaf(child)), extent[folder], 2048, true));
            } else {
                std::string name = Upper(leaf(child));
                if (name.find('.') == std::string::npos) name += ".";
                append(Record(name + ";1", file_extent[child], static_cast<uint32_t>(by_path[child]->content.size()), false));
            }
        }
        std::copy(data.begin(), data.end(), logical.begin() + static_cast<std::ptrdiff_t>(extent[dir]) * 2048);
    }
    for (const DiscFile& file : files)
        std::copy(file.content.begin(), file.content.end(), logical.begin() + static_cast<std::ptrdiff_t>(file_extent[file.path]) * 2048);
    uint8_t* pvd = &logical[16 * 2048];
    pvd[0] = 1;
    std::copy_n("CD001", 5, pvd + 1);
    pvd[6] = 1;
    std::fill(pvd + 40, pvd + 72, ' ');
    std::copy(volume.begin(), volume.end(), pvd + 40);
    Both32(&logical, 16 * 2048 + 80, next);
    pvd[128] = 0;
    pvd[129] = 8;
    const std::vector<uint8_t> root = Record(std::string(1, '\0'), extent[""], 2048, true);
    std::copy(root.begin(), root.end(), pvd + 156);
    logical[17 * 2048] = 255;
    std::copy_n("CD001", 5, &logical[17 * 2048 + 1]);
    logical[17 * 2048 + 6] = 1;
    if (!raw) return logical;
    std::vector<uint8_t> image(static_cast<size_t>(next) * 2352, 0);
    for (uint32_t sector = 0; sector < next; ++sector) {
        uint8_t* out = &image[static_cast<size_t>(sector) * 2352];
        std::fill(out + 1, out + 11, 0xFF);
        out[15] = 1;
        std::copy_n(&logical[static_cast<size_t>(sector) * 2048], 2048, out + 16);
    }
    return image;
}

}
