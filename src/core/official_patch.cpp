#include "core/official_patch.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <system_error>

#include "core/game_version.h"
#include "core/paths.h"
#include "core/sha256.h"
#include "core/zip_reader.h"

namespace sk {
namespace fs = std::filesystem;
namespace {

constexpr uintmax_t kMaxArchive = 64u << 20;
constexpr int kMaxNesting = 2;
const char* const kNames[] = {"SK_V12.EXE", "WAHOOKA.S02", "DOMBUR.S10"};

std::string Upper(std::string text) {
    for (char& c : text) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return text;
}

std::string Leaf(const std::string& name) {
    const size_t slash = name.find_last_of("/\\");
    return slash == std::string::npos ? name : name.substr(slash + 1);
}

bool ReadFile(const fs::path& path, std::vector<uint8_t>* out) {
    if (HasLinkComponent(path)) return false;
    std::error_code ec;
    const uintmax_t size = fs::file_size(path, ec);
    if (ec || size > kMaxArchive) return false;
    std::ifstream stream(path, std::ios::binary);
    out->resize(static_cast<size_t>(size));
    stream.read(reinterpret_cast<char*>(out->data()), static_cast<std::streamsize>(size));
    return stream && static_cast<uintmax_t>(stream.gcount()) == size;
}

using Found = std::map<std::string, std::vector<uint8_t>>;

bool FromZip(std::vector<uint8_t> bytes, int nesting, Found* found, std::string* error) {
    ZipArchive zip;
    if (!zip.Parse(std::move(bytes), error)) return false;
    uint64_t total = 0;
    for (const ZipEntry& entry : zip.entries()) {
        total += entry.size;
        if (total > kMaxArchive) return false;
        const std::string leaf = Upper(Leaf(entry.name));
        std::vector<uint8_t> data;
        if (IsPatchFileName(leaf)) {
            if (!zip.Read(entry, &data, error)) return false;
            found->try_emplace(leaf, std::move(data));
        } else if (nesting < kMaxNesting && leaf.size() > 4 && leaf.compare(leaf.size() - 4, 4, ".ZIP") == 0) {
            if (!zip.Read(entry, &data, error)) return false;
            std::string ignored;
            FromZip(std::move(data), nesting + 1, found, &ignored);
        }
    }
    return true;
}

bool FromFolder(const fs::path& folder, Found* found) {
    for (const char* name : kNames) {
        std::vector<uint8_t> data;
        if (ReadFile(ResolveNoCase(folder, name), &data)) found->try_emplace(name, std::move(data));
    }
    return !found->empty();
}

struct Cached {
    long long size = 0;
    long long stamp = 0;
    std::shared_ptr<const OfficialPatch> patch;
};

}

bool IsPatchFileName(const std::string& name) {
    const std::string upper = Upper(name);
    return std::any_of(std::begin(kNames), std::end(kNames), [&](const char* known) { return upper == known; });
}

const PatchFile* OfficialPatch::Find(const std::string& relative) const {
    const std::string wanted = Upper(relative);
    for (const PatchFile& file : files_) {
        if (Upper(file.relative) == wanted) return &file;
    }
    return nullptr;
}

std::shared_ptr<const OfficialPatch> OfficialPatch::Load(const fs::path& source, std::string* error) {
    static std::mutex mutex;
    static std::map<std::string, Cached> cache;
    std::error_code ec;
    const bool folder = fs::is_directory(source, ec);
    const long long size = folder ? 0 : static_cast<long long>(fs::file_size(source, ec));
    const long long stamp = folder ? 0 : static_cast<long long>(fs::last_write_time(source, ec).time_since_epoch().count());
    const std::string key = PathToUtf8(source);
    if (!folder) {
        std::lock_guard<std::mutex> lock(mutex);
        const auto it = cache.find(key);
        if (it != cache.end() && it->second.size == size && it->second.stamp == stamp) return it->second.patch;
    }
    Found found;
    if (folder) {
        FromFolder(source, &found);
    } else {
        std::vector<uint8_t> bytes;
        if (!ReadFile(source, &bytes)) {
            if (error) *error = "cannot read " + key;
            return nullptr;
        }
        if (!FromZip(std::move(bytes), 0, &found, error)) return nullptr;
    }
    if (found.empty()) {
        if (error) *error = key + " holds none of the official patch's files";
        return nullptr;
    }
    std::shared_ptr<OfficialPatch> patch(new OfficialPatch());
    for (auto& [name, data] : found) {
        PatchFile file;
        file.relative = "PATCH/" + name;
        file.sha256 = Sha256Hex(data.data(), data.size());
        file.bytes = std::make_shared<const std::vector<uint8_t>>(std::move(data));
        patch->files_.push_back(std::move(file));
    }
    if (!folder) {
        std::lock_guard<std::mutex> lock(mutex);
        cache[key] = {size, stamp, patch};
    }
    return patch;
}

}
