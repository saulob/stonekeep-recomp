#include "core/import_media.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <random>
#include <set>
#include <system_error>

#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "core/game_version.h"
#include "core/inflate.h"
#include "core/paths.h"
#include "core/sha256.h"
#include "core/zip_reader.h"

namespace sk {
namespace fs = std::filesystem;
namespace {

struct Workspace {
    fs::path root;
    fs::path folder;

    ~Workspace() {
        std::error_code ec;
        if (!folder.empty() && folder.parent_path() == root && !HasLinkComponent(folder) &&
            IsSafeRemovalTarget(folder, root)) fs::remove_all(folder, ec);
    }
};

std::shared_ptr<ImportMedia> TemporaryMedia(const fs::path& source, DiscoveryResult* result) {
    result->error = "Cannot create a private temporary folder for import.";
    std::error_code ec;
    auto workspace = std::make_shared<Workspace>();
    const auto temp = fs::temp_directory_path(ec);
    if (ec || temp.empty() || !temp.is_absolute()) return {};
    workspace->root = fs::canonical(temp, ec);
    if (ec || workspace->root == workspace->root.root_path()) return {};
    std::random_device random;
    const auto folder = workspace->root / ("stonekeep-import-" + std::to_string(random()) + "-" + std::to_string(random()));
#ifdef _WIN32
    if (!fs::create_directory(folder, ec)) return {};
#else
    if (::mkdir(folder.c_str(), 0700) != 0) return {};
#endif
    workspace->folder = folder;
    if (HasLinkComponent(folder) || !IsSafeRemovalTarget(folder, workspace->root)) return {};
    auto media = std::make_shared<ImportMedia>();
    media->original = source;
    media->temporary = std::shared_ptr<const fs::path>(workspace, &workspace->folder);
    result->error.clear();
    return media;
}

bool Report(const DiscoveryOptions& options, DiscoveryResult* result, const fs::path& path, size_t done, size_t total) {
    if (options.progress)
        options.progress({result->folders, path, static_cast<long long>(done), static_cast<long long>(total)});
    if (options.cancel && options.cancel()) result->cancelled = true;
    return !result->cancelled;
}

constexpr size_t kChunk = 1u << 20;

} // namespace

std::shared_ptr<ImportMedia> ExpandGameZip(const fs::path& path, const DiscoveryOptions& options, DiscoveryResult* result) {
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    if (ec || size > (1u << 30)) {
        result->error = "Cannot read ZIP or archive exceeds 1 GiB.";
        return {};
    }
    ZipArchive zip;
    std::ifstream input(path, std::ios::binary);
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    for (size_t i = 0; i < bytes.size(); i += kChunk) {
        if (!Report(options, result, path, i, bytes.size())) return {};
        if (!input.read(reinterpret_cast<char*>(bytes.data() + i), static_cast<std::streamsize>(std::min(kChunk, bytes.size() - i)))) {
            result->error = "Cannot read ZIP file.";
            return {};
        }
    }
    if (!zip.Parse(std::move(bytes), &result->error)) return {};
    auto media = TemporaryMedia(path, result);
    if (!media) return {};
    const auto& root = *media->temporary;
    size_t total = 0, done = 0;
    for (const auto& entry : zip.entries()) total += entry.size;
    std::vector<uint8_t> data;
    for (const auto& entry : zip.entries()) {
        const auto relative = PathFromUtf8(entry.name);
        const auto target = root / relative;
        const auto progress = [&](size_t count) { return Report(options, result, relative, done + count, total); };
        if (!progress(0)) return {};
        if (relative.empty() || HasLinkComponent(target) || !IsPathInside(target, root) ||
            !EnsureDirectory(target.parent_path()) || fs::exists(target, ec) || ec) {
            result->error = "Unsafe or conflicting ZIP path.";
            return {};
        }
        if (!zip.Read(entry, &data, &result->error, progress)) return {};
        std::ofstream file(target, std::ios::binary);
        for (size_t i = 0; i < data.size(); i += kChunk) {
            if (options.cancel && options.cancel()) {
                result->cancelled = true;
                return {};
            }
            file.write(reinterpret_cast<const char*>(data.data() + i), static_cast<std::streamsize>(std::min(kChunk, data.size() - i)));
            if (!file) break;
        }
        file.close();
        if (!file) {
            result->error = "Cannot write the temporary game files. Check free disk space.";
            return {};
        }
        done += data.size();
    }
    if (!Report(options, result, path, done, total)) return {};
    return media;
}

namespace {

constexpr size_t kMaxInstallers = 16;
constexpr uint64_t kMaxInstallerBytes = 8ull << 30;

std::string Lowered(std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

bool IsExecutableName(const std::string& name) {
    const std::string lower = Lowered(name);
    return lower.size() > 4 && lower.compare(lower.size() - 4, 4, ".exe") == 0;
}

void AddInstaller(std::vector<InnoInstaller>* found, std::string name, std::unique_ptr<ByteSource> exe,
                  const InnoSetup::SliceOpener& slices, std::string* error) {
    if (!exe || found->size() >= kMaxInstallers) return;
    const std::string file = name.substr(name.find_last_of('/') + 1);
    std::string problem;
    auto setup = InnoSetup::Open(std::move(exe), file, slices, &problem);
    if (setup) found->push_back({std::move(name), std::move(setup)});
    else if (!problem.empty() && error->empty()) *error = name + ": " + problem;
}

} // namespace

std::vector<InnoInstaller> FindInstallers(const std::vector<fs::path>& files, std::string* error) {
    std::vector<InnoInstaller> found;
    for (const fs::path& file : files) {
        if (!IsExecutableName(PathToUtf8(file.filename())) || HasLinkComponent(file)) continue;
        const fs::path dir = file.parent_path();
        const InnoSetup::SliceOpener slices = [dir](const std::string& name) -> std::unique_ptr<ByteSource> {
            const fs::path slice = ResolveNoCase(dir, name);
            std::error_code ec;
            if (slice.parent_path() != dir || HasLinkComponent(slice) || !fs::is_regular_file(slice, ec)) return nullptr;
            return OpenFileSource(slice);
        };
        AddInstaller(&found, PathToUtf8(file.filename()), OpenFileSource(file), slices, error);
    }
    return found;
}

std::vector<InnoInstaller> FindInstallers(const std::shared_ptr<const DiscImage>& image, std::string* error) {
    std::vector<InnoInstaller> found;
    if (!image) return found;
    for (const DiscEntry& entry : image->entries()) {
        if (!IsExecutableName(entry.path)) continue;
        const size_t slash = entry.path.find_last_of('/');
        const std::string dir = slash == std::string::npos ? "" : entry.path.substr(0, slash + 1);
        const InnoSetup::SliceOpener slices = [image, dir](const std::string& name) -> std::unique_ptr<ByteSource> {
            std::string wanted = dir + name;
            for (char& c : wanted) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            const DiscEntry* slice = image->Find(wanted);
            return slice ? OpenDiscSource(image, *slice) : nullptr;
        };
        AddInstaller(&found, entry.path, OpenDiscSource(image, entry), slices, error);
    }
    return found;
}

std::shared_ptr<ImportMedia> ExpandInstallers(const fs::path& original, std::vector<InnoInstaller>& installers,
                                              const DiscoveryOptions& options, DiscoveryResult* result) {
    uint64_t total = 0;
    for (const InnoInstaller& installer : installers) total += installer.setup->total_size();
    if (installers.empty() || total > kMaxInstallerBytes) {
        result->error = "The installer's game files are too large to unpack.";
        return {};
    }
    auto media = TemporaryMedia(original, result);
    if (!media) return {};
    const fs::path& root = *media->temporary;
    uint64_t done = 0;
    std::set<std::string> folders;
    for (InnoInstaller& installer : installers) {
        std::string folder = installer.name;
        std::replace(folder.begin(), folder.end(), '/', '-');
        if (!SafeMediaName(folder) || !folders.insert(Lowered(folder)).second) folder = "installer-" + std::to_string(folders.size() + 1);
        folders.insert(Lowered(folder));
        const fs::path base = root / PathFromUtf8(folder);
        // One spelling per folder, so "CD\data" and "CD\DATA" stay one folder on case-sensitive file systems.
        std::map<std::string, std::string> spelling;
        std::map<const InnoFile*, fs::path> targets;
        std::map<const InnoFile*, uint64_t> written;
        std::error_code ec;
        for (const InnoFile& file : installer.setup->files()) {
            std::string path;
            size_t at = 0;
            for (;;) {
                const size_t slash = file.path.find('/', at);
                if (slash == std::string::npos) break;
                const std::string dir = (path.empty() ? "" : path + "/") + file.path.substr(at, slash - at);
                path = spelling.emplace(Lowered(dir), dir).first->second;
                at = slash + 1;
            }
            path += (path.empty() ? "" : "/") + file.path.substr(at);
            const fs::path target = base / PathFromUtf8(path);
            if (HasLinkComponent(target) || !IsPathInside(target, root) || !EnsureDirectory(target.parent_path()) ||
                fs::exists(target, ec) || ec) {
                result->error = "Unsafe or conflicting path in the installer: " + file.path;
                return {};
            }
            std::ofstream create(target, std::ios::binary);
            if (!create) {
                result->error = "Cannot write the temporary game files. Check free disk space.";
                return {};
            }
            targets[&file] = target;
        }
        std::fstream out;
        const InnoFile* current = nullptr;
        bool write_failed = false;
        const InnoSetup::Sink sink = [&](const InnoFile& file, uint64_t offset, const uint8_t* data, size_t size) {
            if (offset > file.size || size > file.size - offset) return false;
            if (current != &file) {
                out.close();
                out.clear();
                out.open(targets[&file], std::ios::binary | std::ios::in | std::ios::out);
                current = &file;
            }
            out.seekp(static_cast<std::streamoff>(offset));
            out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
            if (!out) {
                write_failed = true;
                return false;
            }
            written[&file] += size;
            done += size;
            return Report(options, result, PathFromUtf8(file.path), static_cast<size_t>(done), static_cast<size_t>(total));
        };
        std::string error;
        const bool ok = installer.setup->Extract(sink, &error);
        if (current) {
            out.close();
            write_failed = write_failed || !out;
        }
        if (result->cancelled) return {};
        if (!ok || write_failed) {
            result->error = write_failed || error.empty() ? "Cannot write the temporary game files. Check free disk space."
                                                          : installer.name + ": " + error;
            return {};
        }
        for (const InnoFile& file : installer.setup->files()) {
            if (written[&file] != file.size) {
                result->error = installer.name + ": the installer's data is damaged.";
                return {};
            }
        }
    }
    if (!Report(options, result, original, static_cast<size_t>(done), static_cast<size_t>(total))) return {};
    result->error.clear();
    return media;
}

std::shared_ptr<ImportMedia> ExpandRepack(const DiscImage& image, const DiscEntry& cabinet,
                                         const DiscoveryOptions& options, DiscoveryResult* result) {
    result->error = "Unrecognized or damaged Stonekeep installer disc.";
    if (cabinet.size != 398926068) return {};
    std::vector<uint8_t> bytes;
    bytes.reserve(static_cast<size_t>(cabinet.size));
    Sha256Stream hash;
    if (!image.Visit(cabinet, [&](const uint8_t* block, size_t size) {
            hash.Update(block, size);
            bytes.insert(bytes.end(), block, block + size);
            return Report(options, result, image.path(), bytes.size(), static_cast<size_t>(cabinet.size));
        }) || hash.Finish() != "ee317215c2e41915e4545819d78eb381acc02ceaa894b57f7766c2ddc952de84") return {};

    auto media = TemporaryMedia(image.path(), result);
    if (!media) return {};
    result->error = "Cannot unpack DATA.RES. Check the disc and free disk space.";
    std::ofstream output(*media->temporary / "data.iso", std::ios::binary);
    if (!output) return {};
    // Only the verified CAB's sixth MSZIP folder contains DATA.RES. Ignore all installer binaries.
    constexpr size_t start = 1007888, end = start + 562812928;
    size_t pos = 24324088, offset = 0;
    std::vector<uint8_t> window;
    Sha256Stream disc;
    for (size_t index = 0; index < 17207; ++index) {
        if (pos + 10 > bytes.size()) return {};
        const size_t packed = bytes[pos + 4] | (bytes[pos + 5] << 8);
        const size_t plain = bytes[pos + 6] | (bytes[pos + 7] << 8);
        pos += 8;
        if (packed < 2 || pos + packed > bytes.size() || bytes[pos] != 'C' || bytes[pos + 1] != 'K' ||
            !plain || plain > 32768 || offset + plain > end) return {};
        const size_t history = window.size();
        if (!Inflate(bytes.data() + pos + 2, packed - 2, plain, &window, {}, history)) return {};
        if (offset + plain > start) {
            const size_t skip = offset < start ? start - offset : 0;
            const uint8_t* data = window.data() + history + skip;
            disc.Update(data, plain - skip);
            if (!output.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(plain - skip))) return {};
        }
        if (window.size() > 32768) window.erase(window.begin(), window.end() - 32768);
        pos += packed;
        offset += plain;
        if ((index % 32 == 0 || offset == end) && !Report(options, result, "DATA.RES", offset, end)) return {};
    }
    output.close();
    if (!output || offset != end || pos != bytes.size() ||
        disc.Finish() != "76777576d8be8b48f006cb5fe7e90c106b1947184f1b8176306628ecbd251539") return {};
    result->error.clear();
    return media;
}

} // namespace sk
