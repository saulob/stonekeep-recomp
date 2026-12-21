#include "core/source_files.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <fstream>
#include <system_error>

#include "core/cd_install.h"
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
    if (bytes) return skip <= bytes->size() && sink(bytes->data() + skip, bytes->size() - static_cast<size_t>(skip));
    if (disc_entry) {
        uint64_t left = skip;
        return disc->Visit(*disc_entry, [&](const uint8_t* data, size_t n) {
            if (left >= n) {
                left -= n;
                return true;
            }
            const size_t from = static_cast<size_t>(left);
            left = 0;
            return sink(data + from, n - from);
        });
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) return false;
    if (skip) input.seekg(static_cast<std::streamoff>(skip));
    std::array<char, 1 << 16> buffer{};
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize got = input.gcount();
        if (got > 0 && !sink(reinterpret_cast<const uint8_t*>(buffer.data()), static_cast<size_t>(got))) return false;
    }
    return input.eof();
}

bool SourceFile::Read(uint64_t offset, size_t count, std::vector<uint8_t>* out) const {
    out->clear();
    if (!found || size < 0 || offset > static_cast<uint64_t>(size) || count > static_cast<uint64_t>(size) - offset) return false;
    offset += skip;
    if (bytes) {
        if (offset + count > bytes->size()) return false;
        out->assign(bytes->begin() + static_cast<std::ptrdiff_t>(offset), bytes->begin() + static_cast<std::ptrdiff_t>(offset + count));
        return true;
    }
    if (!disc_entry) {
        std::ifstream input(path, std::ios::binary);
        out->resize(count);
        input.seekg(static_cast<std::streamoff>(offset));
        input.read(reinterpret_cast<char*>(out->data()), static_cast<std::streamsize>(count));
        if (input && static_cast<size_t>(input.gcount()) == count) return true;
        out->clear();
        return false;
    }
    out->reserve(count);
    uint64_t at = 0;
    const uint64_t end = offset + count;
    disc->Visit(*disc_entry, [&](const uint8_t* data, size_t n) {
        const uint64_t from = std::max(at, offset), to = std::min(at + n, end);
        if (from < to) out->insert(out->end(), data + (from - at), data + (to - at));
        at += n;
        return at < end;
    });
    if (out->size() == count) return true;
    out->clear();
    return false;
}

bool SourceFile::Sha256(std::string* hex) const {
    if (!known_sha256.empty()) {
        *hex = known_sha256;
        return true;
    }
    if (skip) {
        Sha256Stream stream;
        if (!Visit([&](const uint8_t* data, size_t n) {
                stream.Update(data, n);
                return true;
            }))
            return false;
        *hex = stream.Finish();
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
    if (!on_cd && roots_.cd_only) return {};
    const fs::path& base = on_cd ? roots_.cd : roots_.game;
    if (base.empty()) return {};
    const auto path = ResolveNoCase(base, on_cd ? relative.substr(3) : relative);
    return HasLinkComponent(path) ? fs::path() : path;
}

SourceFile SourceSet::HardDiskGroup(const std::string& cd_group) const {
    SourceFile file = FindStored(cd_group);
    std::vector<uint8_t> head;
    uint64_t header = 0;
    if (!file.found || !file.Read(0, 2, &head) || !GroupHeaderSize(head, file.size, &header)) return {};
    file.skip = header;
    file.size -= static_cast<long long>(header);
    return file;
}

SourceFile SourceSet::Find(const std::string& relative) const {
    if (roots_.cd_only) {
        const std::string lower = Lower(relative);
        if (lower == "config") {
            static const auto config = [] {
                const std::string text = InstallerConfig(true);
                return std::make_shared<const std::vector<uint8_t>>(text.begin(), text.end());
            }();
            SourceFile file;
            file.bytes = config;
            file.size = static_cast<long long>(config->size());
            file.found = true;
            return file;
        }
        if (lower.rfind("data/", 0) == 0 && IsGroupFileName(lower.substr(5))) return HardDiskGroup("CD/" + Upper(relative));
    }
    return FindStored(relative);
}

SourceFile SourceSet::FindStored(const std::string& relative) const {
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
    // The installer-made CONFIG is held in memory too, so bytes alone do not mean the patch archive.
    return StartsWith(relative, "patch/") && Find(relative).bytes;
}

bool SourceSet::Exists(const std::string& relative) const {
    std::error_code ec;
    if (fs::exists(Real(relative), ec) || Find(relative).found) return true;
    if (roots_.cd_only && Lower(relative) == "data") {
        std::vector<SourceEntry> groups;
        return List("DATA", &groups, nullptr) && !groups.empty();
    }
    if (disc_ && StartsWith(relative, "cd/")) {
        const std::string folder = Upper(relative.substr(3)) + "/";
        return std::any_of(disc_->entries().begin(), disc_->entries().end(),
                           [&](const DiscEntry& entry) { return entry.path.rfind(folder, 0) == 0; });
    }
    return patch_ && Lower(relative) == "patch" && !patch_->files().empty();
}

bool SourceSet::List(const std::string& relative, std::vector<SourceEntry>* out, std::string* error) const {
    std::error_code ec;
    if (roots_.cd_only && Lower(relative) == "data") {
        std::vector<SourceEntry> cd;
        if (!List("CD/DATA", &cd, error)) return false;
        for (const SourceEntry& entry : cd) {
            const std::string name = PathToUtf8(entry.relative.filename());
            if (Lower(PathToUtf8(entry.relative.parent_path().generic_string())) != "cd/data" || !IsGroupFileName(name)) continue;
            SourceEntry group;
            group.relative = fs::path("DATA") / PathFromUtf8(Upper(name));
            group.file = HardDiskGroup("CD/DATA/" + Upper(name));
            if (!group.file.found) {
                if (error) *error = "the CD's " + name + " is not a group file";
                return false;
            }
            out->push_back(std::move(group));
        }
        return true;
    }
    const fs::path base = PathFromUtf8(relative);
    const fs::path real = Real(relative);
    if (fs::is_directory(real, ec)) {
        for (fs::recursive_directory_iterator it(real, ec), end; !ec && it != end; it.increment(ec)) {
            if (HasLinkComponent(it->path())) {
                if (error) *error = "Cannot import a linked game file.";
                return false;
            }
            if (!it->is_regular_file(ec)) {
                if (ec) break;
                continue;
            }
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
        if (ec) {
            if (error) *error = ec.message();
            return false;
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

std::string SourceSet::Hash(const std::string& relative, const std::function<bool(uint64_t)>& progress) {
    const std::string key = Lower(relative);
    for (const auto& [name, hash] : hashes_)
        if (name == key) return hash;
    std::string hex;
    const SourceFile file = Find(relative);
    if (progress && file.found && file.known_sha256.empty()) {
        Sha256Stream stream;
        uint64_t done = 0;
        const bool finished = file.Visit([&](const uint8_t* data, size_t n) {
            stream.Update(data, n);
            done += n;
            return progress(done);
        });
        if (!finished) return {};
        hex = stream.Finish();
    } else if (!file.found || !file.Sha256(&hex)) {
        hex.clear();
    }
    for (char& c : hex) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    hashes_.emplace_back(key, hex);
    return hex;
}

}
