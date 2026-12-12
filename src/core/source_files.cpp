#include "core/source_files.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <system_error>

#include "core/paths.h"
#include "core/sha256.h"

namespace sk {
namespace fs = std::filesystem;
namespace {

std::string Lower(std::string text) {
    for (char& c : text) c = c == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

bool StartsWith(const std::string& text, const char* prefix) { return Lower(text).rfind(prefix, 0) == 0; }

std::string Upper(std::string text) {
    for (char& c : text) c = c == '\\' ? '/' : static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return text;
}

}

bool SourceFile::Visit(const std::function<bool(const uint8_t*, size_t)>& sink) const {
    if (disc_entry) return disc->Visit(*disc_entry, sink);
    if (bytes) return sink(bytes->data(), bytes->size());
    std::ifstream input(path, std::ios::binary);
    if (!input) return false;
    std::array<char, 1 << 16> buffer{};
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize got = input.gcount();
        if (got > 0 && !sink(reinterpret_cast<const uint8_t*>(buffer.data()), static_cast<size_t>(got))) return false;
    }
    return input.eof();
}

bool SourceFile::Sha256(std::string* hex) const {
    if (!known_sha256.empty()) {
        *hex = known_sha256;
        return true;
    }
    if (disc_entry) return disc->Sha256(*disc_entry, hex);
    if (bytes) {
        *hex = Sha256Hex(bytes->data(), bytes->size());
        return true;
    }
    return Sha256File(path, hex, nullptr);
}

SourceSet::SourceSet(const InstallRoots& roots) : roots_(roots) {
    if (!roots.disc.empty()) disc_ = DiscImage::Open(roots.disc, nullptr);
    if (!roots.patch.empty()) patch_ = OfficialPatch::Load(roots.patch, nullptr);
}

fs::path SourceSet::Real(const std::string& relative) const {
    const bool on_cd = StartsWith(relative, "cd/");
    const fs::path& base = on_cd ? roots_.cd : roots_.game;
    if (base.empty()) return {};
    return ResolveNoCase(base, on_cd ? relative.substr(3) : relative);
}

SourceFile SourceSet::Find(const std::string& relative) const {
    SourceFile file;
    std::error_code ec;
    const fs::path real = Real(relative);
    if (fs::is_regular_file(real, ec)) {
        file.path = real;
        file.size = static_cast<long long>(fs::file_size(real, ec));
        file.found = !ec;
        return file;
    }
    if (disc_ && StartsWith(relative, "cd/")) {
        if (const DiscEntry* entry = disc_->Find(relative.substr(3))) {
            file.disc = disc_;
            file.disc_entry = entry;
            file.size = static_cast<long long>(entry->size);
            file.found = true;
        }
    } else if (patch_ && StartsWith(relative, "patch/")) {
        if (const PatchFile* entry = patch_->Find(relative)) {
            file.bytes = entry->bytes;
            file.known_sha256 = entry->sha256;
            file.size = static_cast<long long>(entry->bytes->size());
            file.found = true;
        }
    }
    return file;
}

bool SourceSet::FromImage(const std::string& relative) const {
    const SourceFile file = Find(relative);
    return file.found && file.disc_entry;
}

bool SourceSet::FromPatch(const std::string& relative) const {
    const SourceFile file = Find(relative);
    return file.found && file.bytes;
}

bool SourceSet::Exists(const std::string& relative) const {
    std::error_code ec;
    if (fs::exists(Real(relative), ec) || Find(relative).found) return true;
    if (disc_ && StartsWith(relative, "cd/")) {
        const std::string folder = Upper(relative.substr(3)) + "/";
        return std::any_of(disc_->entries().begin(), disc_->entries().end(),
                           [&](const DiscEntry& entry) { return entry.path.rfind(folder, 0) == 0; });
    }
    return patch_ && Lower(relative) == "patch" && !patch_->files().empty();
}

bool SourceSet::List(const std::string& relative, std::vector<SourceEntry>* out, std::string* error) const {
    std::error_code ec;
    const fs::path base = PathFromUtf8(relative);
    const fs::path real = Real(relative);
    if (fs::is_directory(real, ec)) {
        for (fs::recursive_directory_iterator it(real, ec), end; it != end; it.increment(ec)) {
            if (ec) {
                if (error) *error = ec.message();
                return false;
            }
            if (!it->is_regular_file(ec)) continue;
            SourceEntry entry;
            entry.relative = base / it->path().lexically_relative(real);
            entry.file.path = it->path();
            entry.file.size = static_cast<long long>(it->file_size(ec));
            entry.file.found = !ec;
            if (ec) {
                if (error) *error = ec.message();
                return false;
            }
            out->push_back(std::move(entry));
        }
        return true;
    }
    if (disc_ && StartsWith(relative, "cd/")) {
        const std::string folder = Upper(relative.substr(3)) + "/";
        bool any = false;
        for (const DiscEntry& entry : disc_->entries()) {
            if (entry.path.rfind(folder, 0) != 0) continue;
            any = true;
            SourceEntry listed;
            listed.relative = base / PathFromUtf8(entry.path.substr(folder.size()));
            listed.file.disc = disc_;
            listed.file.disc_entry = &entry;
            listed.file.size = static_cast<long long>(entry.size);
            listed.file.found = true;
            out->push_back(std::move(listed));
        }
        if (any) return true;
    }
    if (error) *error = "missing folder: " + relative;
    return false;
}

std::string SourceSet::Hash(const std::string& relative) {
    const std::string key = Lower(relative);
    for (const auto& [name, hash] : hashes_)
        if (name == key) return hash;
    std::string hex;
    const SourceFile file = Find(relative);
    if (!file.found || !file.Sha256(&hex)) hex.clear();
    for (char& c : hex) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    hashes_.emplace_back(key, hex);
    return hex;
}

}
