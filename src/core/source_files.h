#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/disc_image.h"
#include "core/game_version.h"
#include "core/official_patch.h"

namespace sk {

// One file of an original installation, wherever it really is: on disk, inside the CD's disc image, or in the
// official patch archive.
struct SourceFile {
    std::filesystem::path path;
    std::shared_ptr<const DiscImage> disc;
    const DiscEntry* disc_entry = nullptr;
    std::shared_ptr<const std::vector<uint8_t>> bytes;
    std::string known_sha256;
    uint64_t skip = 0;  // bytes of the underlying file left out (a CD group's header, for its hard-disk copy)
    long long size = 0; // after `skip`
    bool found = false;

    bool OnDisk() const { return !disc_entry && !bytes; }
    // Streams the content to `sink` until it returns false (then this returns false too).
    bool Visit(const std::function<bool(const uint8_t*, size_t)>& sink) const;
    bool Sha256(std::string* hex) const;
    // Exactly `count` bytes from `offset`, or false.
    bool Read(uint64_t offset, size_t count, std::vector<uint8_t>* out) const;
};

struct SourceEntry {
    std::filesystem::path relative;
    SourceFile file;
};

// The files of an installation addressed by their place in the prepared layout ("DATA/GROUP01", "CD/DATA/MASTER",
// "PATCH/SK_V12.EXE"). A file that exists on disk wins over the same file inside the disc image or the patch. When the
// roots are a CD alone (InstallRoots::cd_only), DATA and CONFIG are the ones the original installer makes from it.
class SourceSet {
public:
    explicit SourceSet(const InstallRoots& roots);

    SourceFile Find(const std::string& relative) const;
    bool Exists(const std::string& relative) const;
    // Every file under the folder `relative` ("CD/DATA"), each addressed from the prepared layout's root.
    bool List(const std::string& relative, std::vector<SourceEntry>* out, std::string* error) const;
    // The hash of a file, computed once per set. `progress` gets the bytes read so far and stops the read by returning
    // false: nothing is kept then and the result is empty.
    std::string Hash(const std::string& relative, const std::function<bool(uint64_t)>& progress = {});
    bool FromImage(const std::string& relative) const;
    bool FromPatch(const std::string& relative) const;
    const InstallRoots& roots() const { return roots_; }
    const std::shared_ptr<const DiscImage>& disc() const { return disc_; }
    bool has_patch() const { return patch_ != nullptr; }

private:
    std::filesystem::path Real(const std::string& relative) const;
    SourceFile FindStored(const std::string& relative) const;
    SourceFile HardDiskGroup(const std::string& cd_group) const;

    InstallRoots roots_;
    std::shared_ptr<const DiscImage> disc_;
    std::shared_ptr<const OfficialPatch> patch_;
    std::vector<std::pair<std::string, std::string>> hashes_;
};

}
