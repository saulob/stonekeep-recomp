#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace sk {

class DiscImage;
struct DiscEntry;

class ByteSource {
public:
    virtual ~ByteSource() = default;
    virtual uint64_t size() const = 0;
    virtual bool Read(uint64_t offset, uint8_t* out, size_t size) = 0;
};

std::unique_ptr<ByteSource> OpenFileSource(const std::filesystem::path& path);
std::unique_ptr<ByteSource> OpenDiscSource(std::shared_ptr<const DiscImage> image, const DiscEntry& entry);

struct InnoPart {
    size_t data = 0;      // index of the installer's data entry
    uint64_t offset = 0;  // in the file
    uint64_t packed = 0;  // zlib-compressed size of a GOG Galaxy part; equal to `size` when stored
    uint64_t size = 0;
};

struct InnoFile {
    std::string path;  // relative to the installation folder, forward slashes
    uint64_t size = 0;
    std::vector<InnoPart> parts;
};

// The game files of an Inno Setup 5.5/5.6 (Unicode) installer, read without running it: plain {app} files and the
// files of GOG Galaxy installers. Installer helpers, DOSBox and redistributables are left out.
class InnoSetup {
public:
    // Opens a slice ("setup-1.bin") beside the installer; nullptr when it is not there.
    using SliceOpener = std::function<std::unique_ptr<ByteSource>(const std::string& name)>;
    using Sink = std::function<bool(const InnoFile& file, uint64_t offset, const uint8_t* data, size_t size)>;

    // nullptr with an empty error when `exe` is no Inno Setup installer; nullptr with an error when it cannot be read.
    static std::unique_ptr<InnoSetup> Open(std::unique_ptr<ByteSource> exe, const std::string& exe_name,
                                           const SliceOpener& slices, std::string* error);
    ~InnoSetup();

    const std::string& app_name() const { return app_name_; }
    const std::vector<InnoFile>& files() const { return files_; }
    uint64_t total_size() const;
    // Streams every file's bytes in storage order; each data entry is checked against its SHA-1.
    bool Extract(const Sink& sink, std::string* error);

    struct Data;

private:
    InnoSetup() = default;

    std::unique_ptr<ByteSource> exe_;
    std::string exe_stem_;
    SliceOpener slices_;
    std::string app_name_;
    std::vector<InnoFile> files_;
    std::vector<Data> data_;
    uint64_t data_offset_ = 0;
    uint32_t slices_per_disk_ = 1;
    int compression_ = 0;
};

// The installer's slice names for slice `index`: "setup-1.bin" (or "setup-1a.bin"), and for a lone slice of an
// installer whose name was shortened to 8.3, "SETUP.BIN".
std::vector<std::string> InnoSliceNames(const std::string& exe_stem, size_t index, uint32_t slices_per_disk);

// The checksum Inno Setup keeps for each stored file.
std::array<uint8_t, 20> InnoSha1(const uint8_t* data, size_t size);

}
