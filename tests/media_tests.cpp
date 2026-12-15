// Reading of the original media without extracting anything by hand: deflate and zip (the official patch archive,
// a zip inside a zip), ISO 9660 images as .iso and as .bin/.cue, and the way an installation's files are resolved from
// a folder, an image and the patch. Synthetic data only; nothing outside the temp folder is touched.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "core/disc_image.h"
#include "core/inflate.h"
#include "core/official_patch.h"
#include "core/paths.h"
#include "core/sha256.h"
#include "core/source_files.h"
#include "core/zip_reader.h"
#include "disc_builder.h"
#ifdef _WIN32
#include "support/windows_junction.h"
#endif

namespace fs = std::filesystem;

namespace {

int g_failures = 0;
#define CHECK(condition)                                                           \
    do {                                                                           \
        if (!(condition)) {                                                        \
            std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);     \
            ++g_failures;                                                          \
        }                                                                          \
    } while (0)

// Outer zip holding SK_V12.ZIP, which holds PATCH/SK_V12.EXE, PATCH/WAHOOKA.S02 and PATCH/DOMBUR.S10 (deflated).
const unsigned char kPatchZip[] = {
    0x50, 0x4b, 0x03, 0x04, 0x14, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x25, 0x20, 0x8b, 0x7a, 0x94, 0xd9, 0x23, 0x00, 0x00, 0x00, 0x21, 0x00,
    0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x52, 0x45, 0x41, 0x44, 0x4d, 0x45, 0xcb, 0x4f, 0x4b, 0xcb, 0x4c, 0xce, 0x4c, 0xcc, 0x51, 0x28, 0x48, 0x2c,
    0x49, 0xce, 0x50, 0x30, 0xd4, 0x33, 0x52, 0x28, 0x49, 0x2d, 0x2e, 0x51, 0x48, 0x2c, 0x4a, 0xce, 0xc8, 0x2c, 0x4b, 0xe5, 0xe5, 0x02, 0x00, 0x50,
    0x4b, 0x03, 0x04, 0x14, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x25, 0x20, 0x5a, 0x9d, 0xdc, 0x38, 0x2d, 0x02, 0x00, 0x00, 0x29, 0x03, 0x00,
    0x00, 0x0a, 0x00, 0x00, 0x00, 0x53, 0x4b, 0x5f, 0x56, 0x31, 0x32, 0x2e, 0x5a, 0x49, 0x50, 0x0b, 0xf0, 0x66, 0x66, 0x11, 0x61, 0x80, 0x00, 0x55,
    0x85, 0xf5, 0xf2, 0xfb, 0xcd, 0x44, 0x81, 0x2c, 0x10, 0x66, 0x03, 0xe2, 0x60, 0x6f, 0x3d, 0x27, 0xc7, 0x90, 0x00, 0xc7, 0x10, 0x67, 0x8f, 0x98,
    0x60, 0xef, 0xf8, 0x30, 0x43, 0x23, 0x3d, 0xd7, 0x08, 0x57, 0x05, 0x55, 0x43, 0x5e, 0xae, 0x00, 0xa8, 0x46, 0x0e, 0xb0, 0x46, 0x1f, 0xbd, 0xaf,
    0x61, 0x52, 0x40, 0x96, 0x04, 0x10, 0x0b, 0x00, 0x31, 0x58, 0x8b, 0x3e, 0x42, 0x8b, 0xb6, 0xde, 0xc9, 0xf3, 0xde, 0x67, 0xfd, 0x7c, 0x75, 0x03,
    0x0c, 0xae, 0x18, 0x07, 0x79, 0xac, 0xf5, 0xf0, 0xd5, 0xd3, 0xf5, 0xf4, 0x39, 0xe5, 0xc9, 0xca, 0x80, 0x6a, 0x4e, 0x68, 0xa9, 0xd6, 0x21, 0x59,
    0x20, 0x2b, 0x82, 0x89, 0x81, 0x41, 0x10, 0x6e, 0x4e, 0xb8, 0xa3, 0x87, 0xbf, 0xbf, 0xb7, 0xa3, 0x5e, 0xb0, 0x81, 0x91, 0xb6, 0xff, 0x99, 0x13,
    0xe7, 0xcf, 0xfb, 0x85, 0x68, 0xf8, 0xe9, 0x9d, 0xd2, 0xd1, 0x08, 0xf4, 0x38, 0xbd, 0xe6, 0x42, 0xa0, 0x86, 0xbc, 0xa8, 0xb4, 0xe8, 0xe2, 0x00,
    0x1e, 0x34, 0xb3, 0x2a, 0x8e, 0xf0, 0xd5, 0x69, 0x32, 0x32, 0x30, 0xbc, 0x61, 0x41, 0x76, 0x93, 0x8b, 0xbf, 0xaf, 0x53, 0x68, 0x90, 0x5e, 0xb0,
    0xa1, 0x41, 0xf2, 0x33, 0xa1, 0x29, 0x13, 0xc2, 0x2f, 0x9b, 0x6e, 0x2c, 0xfb, 0xc4, 0xc3, 0xd1, 0xef, 0x7d, 0x56, 0x73, 0x5d, 0xd6, 0x9b, 0x17,
    0xf3, 0xcd, 0xca, 0x4f, 0xbe, 0xf2, 0xb5, 0xe6, 0x97, 0xb1, 0x2f, 0xff, 0x7a, 0xee, 0x71, 0xb8, 0x7c, 0xfd, 0x86, 0x02, 0x6e, 0x4f, 0xad, 0x15,
    0xaf, 0x67, 0xde, 0xb2, 0xa8, 0x66, 0x75, 0x3b, 0xb2, 0xfc, 0xe9, 0xb4, 0x10, 0xf3, 0x52, 0xbf, 0x19, 0x76, 0xf9, 0x2f, 0x67, 0x9d, 0xdd, 0xcd,
    0x37, 0xcf, 0xa2, 0xfe, 0xed, 0xbb, 0xc9, 0xd7, 0xe7, 0xd7, 0x6d, 0xfa, 0xc4, 0xe1, 0xad, 0x99, 0xf5, 0x62, 0xf6, 0xcd, 0x5d, 0x15, 0xec, 0xae,
    0x6a, 0x4b, 0x9e, 0x4f, 0xbd, 0x66, 0x52, 0xee, 0x3b, 0xc7, 0xb0, 0xfe, 0xe6, 0x2d, 0xdd, 0xdd, 0xfc, 0x73, 0xf7, 0x14, 0xfc, 0xbd, 0x77, 0xd9,
    0x7c, 0x7e, 0xfd, 0xc6, 0x8f, 0x5d, 0x1e, 0xda, 0x99, 0x52, 0x33, 0x6e, 0xef, 0xfc, 0xc5, 0xe2, 0xae, 0x9a, 0xf6, 0x64, 0xfa, 0xd5, 0x6d, 0x25,
    0xfe, 0xb3, 0x76, 0x26, 0xfc, 0xdc, 0xb5, 0xb6, 0x9a, 0x6f, 0xfe, 0xae, 0x8a, 0xc7, 0xff, 0x36, 0x6f, 0x8f, 0x97, 0xb8, 0xf1, 0xd3, 0x25, 0x75,
    0xca, 0x56, 0x1e, 0xdd, 0x37, 0x77, 0x6b, 0x9c, 0x17, 0x4d, 0x36, 0xe2, 0x3e, 0xf5, 0x3a, 0xaa, 0x5a, 0xed, 0x7c, 0xd4, 0x8e, 0xa4, 0xbf, 0xdb,
    0xf6, 0xba, 0xfb, 0xc5, 0xef, 0xfa, 0xf9, 0xe0, 0xe7, 0xee, 0xf5, 0x3d, 0x32, 0x7f, 0x92, 0x36, 0x69, 0xdd, 0x72, 0x9b, 0xc6, 0xf7, 0xae, 0x6e,
    0xa1, 0xe1, 0xc9, 0xc8, 0x56, 0xd1, 0xaf, 0xb9, 0x7b, 0x83, 0xd3, 0xf4, 0xa3, 0x76, 0x26, 0xfe, 0xde, 0xb7, 0x38, 0x5d, 0xef, 0x7e, 0xd5, 0x8f,
    0x47, 0x7f, 0xcd, 0xd5, 0xfc, 0x18, 0x0b, 0x2d, 0x43, 0x65, 0x93, 0xb5, 0xdd, 0xf9, 0xff, 0x6f, 0xb8, 0x31, 0xe5, 0xcd, 0xa2, 0x53, 0x6d, 0xdf,
    0xf6, 0xad, 0x2c, 0x16, 0x5b, 0x7f, 0x6b, 0x47, 0xf2, 0xff, 0x8d, 0x9b, 0xc3, 0xf3, 0xec, 0xab, 0x7e, 0x3e, 0xb4, 0xfe, 0xbc, 0xe2, 0xba, 0xfb,
    0x5e, 0x3b, 0x89, 0x3d, 0xf3, 0x26, 0xcd, 0x9f, 0x1d, 0x12, 0xb5, 0x24, 0x60, 0x4e, 0xcc, 0x94, 0xc8, 0x80, 0x45, 0x13, 0xa6, 0x45, 0x2e, 0x34,
    0xd0, 0x72, 0xe2, 0x16, 0x04, 0x06, 0x2b, 0x23, 0x93, 0x08, 0x03, 0xee, 0x54, 0x02, 0x03, 0x4b, 0x18, 0x19, 0x10, 0x69, 0x06, 0xae, 0x07, 0x7b,
    0x02, 0x41, 0xe8, 0xb1, 0xc4, 0x92, 0x5c, 0xd0, 0x75, 0xa3, 0x27, 0x0b, 0x84, 0xee, 0x46, 0x6c, 0x89, 0x04, 0x5d, 0x3b, 0x7a, 0x4a, 0x40, 0x68,
    0x3f, 0x8b, 0x25, 0x5d, 0x04, 0x78, 0xb3, 0x82, 0x7d, 0xc5, 0x02, 0x84, 0xef, 0x81, 0xb4, 0x0a, 0x13, 0x88, 0x07, 0x00, 0x50, 0x4b, 0x01, 0x02,
    0x14, 0x00, 0x14, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x25, 0x20, 0x8b, 0x7a, 0x94, 0xd9, 0x23, 0x00, 0x00, 0x00, 0x21, 0x00, 0x00, 0x00,
    0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xa4, 0x01, 0x00, 0x00, 0x00, 0x00, 0x52, 0x45, 0x41, 0x44, 0x4d, 0x45,
    0x50, 0x4b, 0x01, 0x02, 0x14, 0x00, 0x14, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x25, 0x20, 0x5a, 0x9d, 0xdc, 0x38, 0x2d, 0x02, 0x00, 0x00,
    0x29, 0x03, 0x00, 0x00, 0x0a, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xa4, 0x01, 0x47, 0x00, 0x00, 0x00, 0x53, 0x4b,
    0x5f, 0x56, 0x31, 0x32, 0x2e, 0x5a, 0x49, 0x50, 0x50, 0x4b, 0x05, 0x06, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x02, 0x00, 0x6c, 0x00, 0x00, 0x00,
    0x9c, 0x02, 0x00, 0x00, 0x00, 0x00,
};
const char kExe[] = "stonekeep 1.2 executable";
const char kWahookaSha[] = "c0803d6ae476a952b66b2eafb0cc4cd4045069f12ad469308b922f9fdb0145a0";
const char kDomburSha[] = "b1fac9ce5381e5d03ad6fd3fb41d398aac428da78da061ae7019c81cc9a67883";

bool Contains(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

std::string Hash(const std::string& text) { return sk::Sha256Hex(reinterpret_cast<const uint8_t*>(text.data()), text.size()); }

std::vector<uint8_t> PatchZipBytes() { return std::vector<uint8_t>(std::begin(kPatchZip), std::end(kPatchZip)); }

void Write(const fs::path& path, const std::vector<uint8_t>& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void Write(const fs::path& path, const std::string& text) { Write(path, std::vector<uint8_t>(text.begin(), text.end())); }

class Temp {
public:
    Temp() {
        root_ = fs::temp_directory_path() / "stonekeep_media_tests";
        Clear();
        fs::create_directories(root_);
    }
    ~Temp() { Clear(); }
    const fs::path& root() const { return root_; }

private:
    void Clear() {
        std::error_code ec;
        if (root_.filename() != "stonekeep_media_tests" || root_.parent_path() != fs::temp_directory_path()) return;
        fs::remove_all(root_, ec);
    }
    fs::path root_;
};

void TestZip() {
    sk::ZipArchive outer;
    std::string error;
    CHECK(outer.Parse(PatchZipBytes(), &error));
    CHECK(outer.entries().size() == 2);
    const sk::ZipEntry* inner_entry = outer.Find("sk_v12.zip");
    CHECK(inner_entry != nullptr && inner_entry->method == 8);
    std::vector<uint8_t> inner_bytes;
    CHECK(inner_entry && outer.Read(*inner_entry, &inner_bytes, &error));
    sk::ZipArchive inner;
    CHECK(inner.Parse(inner_bytes, &error));
    const sk::ZipEntry* exe = inner.Find("PATCH\\SK_V12.EXE");
    std::vector<uint8_t> data;
    CHECK(exe && inner.Read(*exe, &data, &error));
    CHECK(std::string(data.begin(), data.end()) == kExe);
    const sk::ZipEntry* stored = inner.Find("SK.BAT");
    CHECK(stored && stored->method == 0 && inner.Read(*stored, &data, &error));
    CHECK(inner.Find("missing.txt") == nullptr);

    std::vector<uint8_t> damaged = PatchZipBytes();
    damaged[60] ^= 0x55;  // inside README's deflate stream
    sk::ZipArchive broken;
    CHECK(broken.Parse(damaged, &error));
    const sk::ZipEntry* readme = broken.Find("README");
    CHECK(readme && !broken.Read(*readme, &data, &error));
    std::vector<uint8_t> truncated(PatchZipBytes());
    truncated.resize(truncated.size() / 2);
    sk::ZipArchive cut;
    CHECK(!cut.Parse(truncated, &error));
    sk::ZipArchive empty;
    CHECK(!empty.Parse({}, &error));
}

void TestInflate() {
    std::vector<uint8_t> out;
    const std::vector<uint8_t> stored = {0x01, 0x03, 0x00, 0xFC, 0xFF, 'a', 'b', 'c'};  // one stored block
    CHECK(sk::Inflate(stored.data(), stored.size(), 3, &out) && out == std::vector<uint8_t>({'a', 'b', 'c'}));
    CHECK(!sk::Inflate(stored.data(), stored.size(), 4, &out));
    const std::vector<uint8_t> bad_length = {0x01, 0x03, 0x00, 0xFC, 0xFE, 'a', 'b', 'c'};
    CHECK(!sk::Inflate(bad_length.data(), bad_length.size(), 3, &out));
    const std::vector<uint8_t> reserved = {0x07};
    CHECK(!sk::Inflate(reserved.data(), reserved.size(), 0, &out));
    CHECK(sk::Crc32(reinterpret_cast<const uint8_t*>("123456789"), 9) == 0xCBF43926u);
}

void TestOfficialPatch(const fs::path& root) {
    std::string error;
    const fs::path archive = root / "SK_P12.ZIP";
    Write(archive, PatchZipBytes());
    const auto patch = sk::OfficialPatch::Load(archive, &error);
    CHECK(patch && patch->files().size() == 3);
    const sk::PatchFile* exe = patch ? patch->Find("patch/sk_v12.exe") : nullptr;
    CHECK(exe && Hash(kExe) == exe->sha256);
    const sk::PatchFile* wahooka = patch ? patch->Find("PATCH/WAHOOKA.S02") : nullptr;
    const sk::PatchFile* dombur = patch ? patch->Find("PATCH/DOMBUR.S10") : nullptr;
    CHECK(wahooka && wahooka->sha256 == kWahookaSha && dombur && dombur->sha256 == kDomburSha);
    CHECK(sk::OfficialPatch::Load(archive, &error) == patch);  // cached while the file is unchanged

    const fs::path loose = root / "extracted";
    for (const sk::PatchFile& file : patch->files())
        Write(loose / fs::path(file.relative).filename(), std::vector<uint8_t>(file.bytes->begin(), file.bytes->end()));
    const auto from_folder = sk::OfficialPatch::Load(loose, &error);
    CHECK(from_folder && from_folder->files().size() == 3);

    const fs::path not_a_zip = root / "other.zip";
    Write(not_a_zip, std::string("not a zip archive at all, just text"));
    CHECK(!sk::OfficialPatch::Load(not_a_zip, &error) && !error.empty());
    CHECK(!sk::OfficialPatch::Load(root / "absent.zip", &error));
}

std::vector<test_disc::DiscFile> DiscFiles() {
    std::string big(600 * 1024 + 37, '\0');  // more sectors than one read chunk
    for (size_t i = 0; i < big.size(); ++i) big[i] = static_cast<char>((i * 31 + i / 2048) & 0xFF);
    return {{"DATA/MASTER", "master of the disc"},
            {"DATA/VOICES", big},
            {"DATA/SK.EXE", "retail executable"},
            {"MOVIES/IPLOGOH.MVE", std::string(2048, 'm')},
            {"MOVIES/EMPTY.MVE", ""},
            {"README.TXT", "readme"}};
}

void CheckDisc(const std::shared_ptr<const sk::DiscImage>& disc) {
    CHECK(disc != nullptr);
    if (!disc) return;
    CHECK(disc->volume() == "TESTDISC");
    CHECK(disc->entries().size() == 6);
    CHECK(disc->Find("DATA/MASTER") && disc->Find("data\\master") && disc->Find("data/Master") == disc->Find("DATA/MASTER"));
    CHECK(disc->Find("DATA/NOPE") == nullptr && disc->Find("DATA") == nullptr);
    const sk::DiscEntry* master = disc->Find("DATA/MASTER");
    std::string hex;
    CHECK(master && master->size == 18 && disc->Sha256(*master, &hex) && hex == Hash("master of the disc"));
    const sk::DiscEntry* voices = disc->Find("DATA/VOICES");
    std::string collected;
    CHECK(voices && disc->Visit(*voices, [&](const uint8_t* data, size_t size) {
        collected.append(reinterpret_cast<const char*>(data), size);
        return true;
    }));
    const std::vector<test_disc::DiscFile> files = DiscFiles();
    CHECK(collected == files[1].content);
    const sk::DiscEntry* empty = disc->Find("MOVIES/EMPTY.MVE");
    CHECK(empty && empty->size == 0 && disc->Sha256(*empty, &hex) && hex == Hash(""));
    int calls = 0;
    CHECK(voices && !disc->Visit(*voices, [&](const uint8_t*, size_t) { return ++calls < 2; }));
}

bool MakeDirectoryLink(const fs::path& link, const fs::path& target) {
#ifdef _WIN32
    return MakeJunction(link, target);
#else
    std::error_code ec;
    fs::create_directory_symlink(target, link, ec);
    return !ec;
#endif
}

void TestDiscImage(const fs::path& root) {
    std::string error;
    const std::vector<test_disc::DiscFile> files = DiscFiles();
    const std::vector<uint8_t> cooked = test_disc::Build(files, false);
    const std::vector<uint8_t> raw = test_disc::Build(files, true);
    Write(root / "game.iso", cooked);
    Write(root / "game.bin", raw);
    Write(root / "game.cue", std::string("FILE \"game.bin\" BINARY\r\n  TRACK 01 MODE1/2352\r\n    INDEX 01 00:00:00\r\n"));
    Write(root / "orphan.cue", std::string("FILE \"nowhere.bin\" BINARY\r\n  TRACK 01 MODE1/2352\r\n"));
    Write(root / "text.bin", std::string(40000, 'x'));
    Write(root / "tiny.iso", std::string(100, 'x'));

    CheckDisc(sk::DiscImage::Open(root / "game.iso", &error));
    CheckDisc(sk::DiscImage::Open(root / "game.bin", &error));
    const auto by_cue = sk::DiscImage::Open(root / "game.cue", &error);
    CheckDisc(by_cue);
    CHECK(by_cue && by_cue->path().filename() == "game.bin");
    CHECK(sk::DiscImage::Open(root / "game.iso", &error) == sk::DiscImage::Open(root / "game.iso", &error));

    CHECK(!sk::DiscImage::Open(root / "orphan.cue", &error) && !error.empty());
    CHECK(!sk::DiscImage::Open(root / "text.bin", &error) && Contains(error, "not an ISO 9660"));
    CHECK(!sk::DiscImage::Open(root / "tiny.iso", &error));
    CHECK(!sk::DiscImage::Open(root / "absent.iso", &error));

    std::vector<uint8_t> clipped(cooked.begin(), cooked.begin() + 20 * 2048);  // directory sectors cut off
    Write(root / "clipped.iso", clipped);
    CHECK(!sk::DiscImage::Open(root / "clipped.iso", &error));

    // A CUE written on Windows names its image in another case.
    Write(root / "upper.cue", std::string("FILE \"GAME.BIN\" BINARY\r\n  TRACK 01 MODE1/2352\r\n    INDEX 01 00:00:00\r\n"));
    CheckDisc(sk::DiscImage::Open(root / "upper.cue", &error));

    // A record name that would leave its folder makes the image unreadable instead of becoming a path.
    std::vector<test_disc::DiscFile> named = files;
    named.push_back({"DATA/ABCDEFG", "payload"});
    const std::vector<uint8_t> plain = test_disc::Build(named, false);
    const std::string record = "ABCDEFG.;1";
    const auto at = std::search(plain.begin(), plain.end(), record.begin(), record.end());
    CHECK(at != plain.end());
    int index = 0;
    for (const std::string& hostile : {std::string("../../X.;1"), std::string("..\\EVIL.;1"), std::string("C:EVILX.;1"),
                                       std::string("AB\x01" "DEFG.;1")}) {
        if (at == plain.end()) break;
        std::vector<uint8_t> image = plain;
        std::copy(hostile.begin(), hostile.end(), image.begin() + (at - plain.begin()));
        const fs::path path = root / ("hostile" + std::to_string(index++) + ".iso");
        Write(path, image);
        CHECK(!sk::DiscImage::Open(path, &error));
    }

    // The file is read through its own stream, so several threads can read one image at once.
    const auto shared = sk::DiscImage::Open(root / "game.bin", &error);
    std::vector<std::thread> readers;
    std::vector<std::string> hashes(4);
    for (size_t i = 0; i < hashes.size(); ++i)
        readers.emplace_back([&, i] { shared->Sha256(*shared->Find("DATA/VOICES"), &hashes[i]); });
    for (std::thread& reader : readers) reader.join();
    for (const std::string& hash : hashes) CHECK(hash == Hash(files[1].content));
}

void TestSourceSet(const fs::path& root) {
    const fs::path game = root / "install";
    Write(game / "CONFIG", std::string("config"));
    Write(game / "DATA" / "GROUP01", std::string("group01"));
    Write(game / "PATCH" / "WAHOOKA.S02", std::string("a script that is on disk"));
    sk::InstallRoots roots{game, root / "no cd folder"};
    roots.disc = root / "game.iso";
    roots.patch = root / "SK_P12.ZIP";
    sk::SourceSet sources(roots);

    CHECK(sources.Find("CONFIG").OnDisk() && sources.Find("config").found);
    CHECK(sources.FromImage("CD/DATA/MASTER") && !sources.FromImage("DATA/GROUP01"));
    CHECK(sources.Find("cd/data/master").found && sources.Find("CD/DATA/MASTER").size == 18);
    CHECK(sources.FromPatch("PATCH/SK_V12.EXE") && sources.FromPatch("PATCH/DOMBUR.S10"));
    CHECK(!sources.FromPatch("PATCH/WAHOOKA.S02") && sources.Find("PATCH/WAHOOKA.S02").OnDisk());  // the file on disk wins
    CHECK(sources.Hash("PATCH/SK_V12.EXE") == Hash(kExe) && sources.Hash("PATCH/DOMBUR.S10") == kDomburSha);
    CHECK(sources.Hash("CD/DATA/MASTER") == Hash("master of the disc") && sources.Hash("DATA/NOPE").empty());
    CHECK(sources.Exists("CD/DATA") && sources.Exists("CD/MOVIES") && sources.Exists("DATA") && sources.Exists("PATCH"));
    CHECK(!sources.Exists("CD/NOPE") && !sources.Exists("CD"));

    std::vector<sk::SourceEntry> listed;
    std::string error;
    CHECK(sources.List("CD/DATA", &listed, &error) && listed.size() == 3);
    bool master = false;
    for (const sk::SourceEntry& entry : listed) master = master || (entry.relative == fs::path("CD/DATA/MASTER") && entry.file.disc_entry);
    CHECK(master);
    listed.clear();
    CHECK(sources.List("DATA", &listed, &error) && listed.size() == 1 && listed[0].file.OnDisk());
    CHECK(!sources.List("CD/NOPE", &listed, &error) && !error.empty());

    // A link can lead anywhere on the disk, so no game file is read or imported through one.
    Write(root / "elsewhere" / "GROUP02", std::string("group02"));
    const fs::path folder_link = game / "DATA" / "LINKED";
    CHECK(MakeDirectoryLink(folder_link, root / "elsewhere"));
    listed.clear();
    CHECK(!sources.List("DATA", &listed, &error) && error == "Cannot import a linked game file.");
    CHECK(!sources.Find("DATA/LINKED/GROUP02").found && !sources.Exists("DATA/LINKED"));
    std::error_code link_error;
    CHECK(fs::remove(folder_link, link_error) && !link_error && fs::exists(root / "elsewhere" / "GROUP02"));

    // A file link needs a privilege on Windows that the folder link above does not.
    fs::create_symlink(root / "elsewhere" / "GROUP02", game / "DATA" / "GROUP02", link_error);
    if (!link_error) {
        listed.clear();
        CHECK(!sources.List("DATA", &listed, &error) && error == "Cannot import a linked game file.");
        CHECK(!sources.Find("DATA/GROUP02").found);
        CHECK(fs::remove(game / "DATA" / "GROUP02", link_error) && !link_error);
    }

    // Without an image or a patch, and with an empty CD root, nothing outside the game folder is looked up.
    sk::InstallRoots bare{game, {}};
    sk::SourceSet plain(bare);
    CHECK(!plain.Find("CD/DATA/MASTER").found && !plain.Exists("CD/DATA") && !plain.Find("PATCH/SK_V12.EXE").found);
    CHECK(plain.Find("DATA/GROUP01").found);
}

}

int main() {
    TestInflate();
    TestZip();
    {
        Temp temp;
        TestOfficialPatch(temp.root());
        TestDiscImage(temp.root());
        TestSourceSet(temp.root());
    }
    if (g_failures == 0) std::puts("stonekeep_media_tests: ok");
    return g_failures == 0 ? 0 : 1;
}
