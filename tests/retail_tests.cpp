// Retail installations that need an image for their CD and the official patch for their 1.2 files: discovery pairs
// them, the import extracts and writes only what the source lacks, and nothing in the sources changes. Synthetic
// data in a temp folder; the catalog is a test catalog (STONEKEEP_VERSIONS_FILE).
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "core/discovery.h"
#include "core/game_version.h"
#include "core/ini.h"
#include "core/install.h"
#include "core/official_patch.h"
#include "core/paths.h"
#include "core/sha256.h"
#include "disc_builder.h"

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

// The official patch archive of media_tests.cpp.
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
const std::string kExe = "stonekeep 1.2 executable";
const std::string kWahookaSha = "c0803d6ae476a952b66b2eafb0cc4cd4045069f12ad469308b922f9fdb0145a0";
const std::string kDomburSha = "b1fac9ce5381e5d03ad6fd3fb41d398aac428da78da061ae7019c81cc9a67883";
const std::string kRetailMaster = "master-retail";
const std::string kRetailGroup24 = "group24-retail";
const std::string kFrenchMaster = "master-fr";
const std::string kFrenchGroup24 = "group24-fr";
const std::string kGogMaster = "master-gog";
const std::string kGogGroup24 = "group24-gog";

std::string Hash(const std::string& text) { return sk::Sha256Hex(reinterpret_cast<const uint8_t*>(text.data()), text.size()); }

std::string Catalog() {
    const std::string trio = "PATCH/SK_V12.EXE|PATCH/WAHOOKA.S02|PATCH/DOMBUR.S10|";
    const std::string common = "CONFIG|DATA|CD/DATA|CD/MOVIES|CD/DATA/MASTER|CD/DATA/VOICES|CD/MOVIES/IPLOGOH.MVE|DATA/GROUP01|DATA/GROUP24";
    const std::string exe_key = "PATCH/SK_V12.EXE|" + std::to_string(kExe.size()) + "|" + Hash(kExe);
    const std::string head = "\nexe = PATCH/SK_V12.EXE\nexe_size = " + std::to_string(kExe.size()) + "\nexe_sha256 = " + Hash(kExe) + "\n";
    std::string out;
    out += "[t-retail]\nname = Test retail\nversion = 1.0\nprepared_version = 1.2\nofficial_patch = 1\ntext_language = English\n"
           "voice_language = English" + head + "required = " + trio + common + "\nkey_files = " + exe_key +
           ";PATCH/WAHOOKA.S02|600|" + kWahookaSha + ";PATCH/DOMBUR.S10|1260|" + kDomburSha + ";DATA/GROUP01|7|" + Hash("group01") + ";CD/DATA/MASTER|" +
           std::to_string(kRetailMaster.size()) + "|" + Hash(kRetailMaster) + ";DATA/GROUP24|" + std::to_string(kRetailGroup24.size()) +
           "|" + Hash(kRetailGroup24) + "\n";
    out += "[t-fr]\nname = Test French\nversion = 1.2\ntext_language = French\nvoice_language = English" + head + "required = " +
           trio + common + "\nkey_files = " + exe_key + ";CD/DATA/MASTER|" + std::to_string(kFrenchMaster.size()) + "|" +
           Hash(kFrenchMaster) + ";DATA/GROUP24|" + std::to_string(kFrenchGroup24.size()) + "|" + Hash(kFrenchGroup24) + "\n";
    out += "[t-gog]\nname = Test GOG English\nversion = 1.2\ntext_language = English\nvoice_language = English\nexe = SK.EXE\nexe_size = " +
           std::to_string(kExe.size()) + "\nexe_sha256 = " + Hash(kExe) + "\nrequired = SK.EXE|" + common + "\nkey_files = SK.EXE|" +
           std::to_string(kExe.size()) + "|" + Hash(kExe) + ";CD/DATA/MASTER|" + std::to_string(kGogMaster.size()) + "|" + Hash(kGogMaster) +
           ";DATA/GROUP24|" + std::to_string(kGogGroup24.size()) + "|" + Hash(kGogGroup24) + "\n";
    return out;
}

void Write(const fs::path& path, const std::string& content) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << content;
}

void WriteBytes(const fs::path& path, const std::vector<uint8_t>& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

std::string Read(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    std::stringstream text;
    text << stream.rdbuf();
    return text.str();
}

bool Contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

bool SamePath(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    return fs::weakly_canonical(a, ec) == fs::weakly_canonical(b, ec);
}

class Temp {
public:
    Temp() {
        root_ = fs::temp_directory_path() / "stonekeep_retail_tests";
        Clear();
        fs::create_directories(root_);
    }
    ~Temp() { Clear(); }
    fs::path Dir(const std::string& name) const {
        fs::path dir = root_ / sk::PathFromUtf8(name);
        fs::create_directories(dir);
        return dir;
    }

private:
    void Clear() {
        std::error_code ec;
        if (root_.filename() != "stonekeep_retail_tests" || !SamePath(root_.parent_path(), fs::temp_directory_path())) return;
        fs::remove_all(root_, ec);
    }
    fs::path root_;
};

std::map<std::string, std::string> Snapshot(const fs::path& root) {
    std::map<std::string, std::string> files;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code status;
        files[sk::PathToUtf8(it->path().lexically_relative(root))] =
            it->is_regular_file(status) ? Hash(Read(it->path())) : "dir";
    }
    return files;
}

std::vector<test_disc::DiscFile> RetailDisc() {
    return {{"DATA/MASTER", kRetailMaster},
            {"DATA/VOICES", "voices of the disc"},
            {"DATA/SK.EXE", "retail 1.0 executable"},
            {"DATA/GROUP02", "group02 from the cd"},
            {"MOVIES/IPLOGOH.MVE", "movie"},
            {"IDATA/README.TXT", "installer data"}};
}

// A retail hard-disk install: no executable and the 1.0 groups.
void BuildRetailRoot(const fs::path& root, const std::string& group24 = kRetailGroup24) {
    Write(root / "CONFIG", "config of the retail install");
    Write(root / "SK.BAT", "@echo off");
    Write(root / "DATA" / "GROUP01", "group01");
    Write(root / "DATA" / "GROUP24", group24);
    Write(root / "SAVEGAME" / "GAME00" / "SAVE", "a save");
}

void WritePatchZip(const fs::path& path) {
    WriteBytes(path, std::vector<uint8_t>(std::begin(kPatchZip), std::end(kPatchZip)));
}

void AddLoosePatch(const fs::path& root, const fs::path& scratch) {
    WritePatchZip(scratch / "patch.zip");
    const auto patch = sk::OfficialPatch::Load(scratch / "patch.zip", nullptr);
    for (const sk::PatchFile& file : patch->files())
        WriteBytes(root / sk::PathFromUtf8(file.relative), std::vector<uint8_t>(file.bytes->begin(), file.bytes->end()));
}

void WriteDiscs(const fs::path& folder, bool iso, bool bin) {
    if (iso) WriteBytes(folder / "retail.iso", test_disc::Build(RetailDisc(), false));
    if (bin) {
        WriteBytes(folder / "retail.bin", test_disc::Build(RetailDisc(), true));
        Write(folder / "retail.cue", "FILE \"retail.bin\" BINARY\r\n  TRACK 01 MODE1/2352\r\n    INDEX 01 00:00:00\r\n");
    }
}

const sk::Candidate* Find(const sk::DiscoveryResult& found, const fs::path& root) {
    for (const sk::Candidate& candidate : found.candidates)
        if (SamePath(candidate.root, root)) return &candidate;
    return nullptr;
}

fs::path ImportTo(const fs::path& out, const sk::Candidate& candidate, sk::ImportResult* result) {
    sk::ImportOptions options;
    options.source = candidate.root;
    options.cd_root = candidate.cd_root;
    options.disc = candidate.disc;
    options.patch = candidate.patch;
    options.destination = out / "prepared";
    options.staging_root = out / "staging";
    *result = sk::ImportGame(options, nullptr, nullptr);
    return options.destination;
}

void CheckPreparedRetail(const fs::path& prepared, bool patch_from_archive) {
    CHECK(Read(prepared / "PATCH" / "SK_V12.EXE") == kExe);
    CHECK(Hash(Read(prepared / "PATCH" / "WAHOOKA.S02")) == kWahookaSha && Hash(Read(prepared / "PATCH" / "DOMBUR.S10")) == kDomburSha);
    CHECK(Read(prepared / "CD" / "DATA" / "MASTER") == kRetailMaster && Read(prepared / "CD" / "DATA" / "GROUP02") == "group02 from the cd");
    CHECK(Read(prepared / "CD" / "MOVIES" / "IPLOGOH.MVE") == "movie");
    CHECK(!fs::exists(prepared / "CD" / "DATA" / "SK.EXE"));  // the CD's 1.0 executable is never used
    CHECK(!fs::exists(prepared / "CD" / "IDATA"));            // only the CD's DATA and MOVIES come along
    CHECK(Read(prepared / "DATA" / "GROUP24") == kRetailGroup24 && Read(prepared / "CONFIG") == "config of the retail install");
    sk::IniFile manifest;
    CHECK(manifest.Load(prepared / "install.ini", nullptr));
    CHECK(manifest.Get("install", "version") == "t-retail" && manifest.Get("install", "original_version") == "1.0" &&
          manifest.Get("install", "prepared_version") == "1.2" &&
          manifest.Get("install", "official_patch_added") == (patch_from_archive ? "1" : "0") &&
          manifest.Get("install", "cd_from_image") == "1");
    const sk::InstallCheck installed = sk::ValidateInstalled(prepared);
    CHECK(installed.ok && installed.version_id == "t-retail" && !installed.patch_needed && !installed.cd_from_image);
}

// The 1995 layout: the hard-disk install and its own BIN/CUE side by side, the patch archive at the top.
void TestInstallWithOwnImage(const Temp& temp) {
    const fs::path selection = temp.Dir("own-image");
    const fs::path root = selection / "stonkeep" / "STONEK";
    BuildRetailRoot(root);
    WriteDiscs(selection / "stonkeep" / "CD", false, true);
    WritePatchZip(selection / "SK_P12.ZIP");
    const auto before = Snapshot(selection);

    const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
    const sk::Candidate* candidate = Find(found, root);
    CHECK(candidate && found.candidates.size() == 1);
    if (!candidate) return;
    CHECK(candidate->state == sk::CandidateState::kReady && candidate->reason.empty());
    CHECK(candidate->check.version_id == "t-retail" && candidate->check.exe == "PATCH/SK_V12.EXE");
    CHECK(candidate->check.version_number == "1.0" && candidate->check.prepared_version == "1.2");
    CHECK(candidate->check.patch_needed && candidate->check.cd_from_image);
    CHECK(!candidate->disc.empty() && candidate->disc.parent_path().filename() == "CD");
    CHECK(candidate->patch.filename() == "SK_P12.ZIP");
    CHECK(candidate->check.exe_path.empty());  // the executable comes from the patch archive, not from a file on disk

    sk::ImportResult result;
    const fs::path prepared = ImportTo(temp.Dir("own-image-out"), *candidate, &result);
    CHECK(result.ok && result.patch_applied && result.cd_extracted);
    CHECK(result.original_version == "1.0" && result.prepared_version == "1.2");
    CheckPreparedRetail(prepared, true);
    CHECK(before == Snapshot(selection));        // the sources were only read
    CHECK(!sk::ValidateSource(root).ok);         // the original install itself still lacks the patch and the CD
}

// The "Preinstalled" layout: the official files already in PATCH, a placeholder CD folder, the ISO at the top.
void TestPatchedInstallWithLooseIso(const Temp& temp) {
    const fs::path selection = temp.Dir("preinstalled");
    const fs::path root = selection / "C" / "STONEK";
    BuildRetailRoot(root);
    AddLoosePatch(root, temp.Dir("preinstalled-scratch"));
    Write(selection / "CD" / "cd.txt", "the cd is the iso");
    WriteDiscs(selection, true, false);
    const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
    const sk::Candidate* candidate = Find(found, root);
    CHECK(candidate && candidate->state == sk::CandidateState::kReady);
    if (!candidate) return;
    CHECK(!candidate->check.patch_needed && candidate->patch.empty() && candidate->check.cd_from_image);
    CHECK(candidate->check.exe_path.filename() == "SK_V12.EXE");
    CHECK(candidate->disc.filename() == "retail.iso");
    sk::ImportResult result;
    const fs::path prepared = ImportTo(temp.Dir("preinstalled-out"), *candidate, &result);
    CHECK(result.ok && !result.patch_applied && result.cd_extracted);
    CheckPreparedRetail(prepared, false);
}

void TestWhatIsMissing(const Temp& temp) {
    {   // no patch anywhere
        const fs::path selection = temp.Dir("no-patch");
        BuildRetailRoot(selection / "install");
        WriteDiscs(selection, true, false);
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Find(found, selection / "install");
        CHECK(candidate && candidate->state == sk::CandidateState::kPatchMissing && candidate->check.version_id == "t-retail");
        CHECK(candidate && Contains(candidate->reason, "official 1.2 patch") && Contains(candidate->reason, "SK_P12.ZIP"));
        CHECK(sk::ReadyCandidates(found).empty());
    }
    {   // no CD at all
        const fs::path selection = temp.Dir("no-cd");
        BuildRetailRoot(selection / "install");
        WritePatchZip(selection / "SK_P12.ZIP");
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Find(found, selection / "install");
        CHECK(candidate && candidate->state == sk::CandidateState::kIncomplete && candidate->disc.empty());
        CHECK(candidate && Contains(candidate->reason, "CD data was not found"));
    }
    {   // an image that is not this edition's CD
        const fs::path selection = temp.Dir("wrong-cd");
        BuildRetailRoot(selection / "install");
        WritePatchZip(selection / "SK_P12.ZIP");
        WriteBytes(selection / "other.iso", test_disc::Build({{"DATA/MASTER", "master of another game"}, {"MOVIES/X.MVE", "x"}}, false));
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Find(found, selection / "install");
        CHECK(candidate && candidate->state == sk::CandidateState::kIncomplete);
        CHECK(candidate && Contains(candidate->reason, "none of the 1 disc image"));
    }
    {   // the hard-disk data is another release's
        const fs::path selection = temp.Dir("wrong-data");
        BuildRetailRoot(selection / "install", "group24 of something else");
        WritePatchZip(selection / "SK_P12.ZIP");
        WriteDiscs(selection, true, false);
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Find(found, selection / "install");
        CHECK(candidate && candidate->state != sk::CandidateState::kReady);
        CHECK(sk::ReadyCandidates(found).empty());
    }
    {   // a damaged patch archive never stands in for the patch
        const fs::path selection = temp.Dir("bad-patch");
        BuildRetailRoot(selection / "install");
        WriteDiscs(selection, true, false);
        Write(selection / "SK_P12.ZIP", "this is not a zip archive");
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Find(found, selection / "install");
        CHECK(candidate && candidate->state == sk::CandidateState::kPatchMissing);
    }
}

// An ISO and a BIN/CUE of the same release are one CD; two installs share one image and one patch archive.
void TestSharedMedia(const Temp& temp) {
    const fs::path selection = temp.Dir("shared");
    BuildRetailRoot(selection / "a" / "install");
    BuildRetailRoot(selection / "b" / "install");
    WriteDiscs(selection, true, true);
    WritePatchZip(selection / "patch" / "SK_V12.ZIP");
    const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
    CHECK(found.candidates.size() == 2 && sk::ReadyCandidates(found).size() == 2);
    for (const sk::Candidate& candidate : found.candidates) {
        CHECK(candidate.check.version_id == "t-retail" && candidate.check.patch_needed && candidate.check.cd_from_image);
        CHECK(candidate.patch.filename() == "SK_V12.ZIP");
    }
}

// An extracted CD folder, or a localized release with its own PATCH, never needs the image or the archive.
void TestOtherSourcesAreUnaffected(const Temp& temp) {
    const fs::path selection = temp.Dir("unaffected");
    const fs::path extracted = selection / "extracted";
    BuildRetailRoot(extracted / "install");
    AddLoosePatch(extracted / "install", temp.Dir("unaffected-scratch"));
    for (const test_disc::DiscFile& file : RetailDisc()) {
        if (file.path.rfind("DATA/", 0) == 0 || file.path.rfind("MOVIES/", 0) == 0) Write(extracted / "CD" / file.path, file.content);
    }
    const fs::path french = selection / "french";
    Write(french / "CONFIG", "config");
    Write(french / "DATA" / "GROUP01", "group01");
    Write(french / "DATA" / "GROUP24", kFrenchGroup24);
    Write(french / "CD" / "DATA" / "MASTER", kFrenchMaster);
    Write(french / "CD" / "DATA" / "VOICES", "voices");
    Write(french / "CD" / "MOVIES" / "IPLOGOH.MVE", "movie");
    AddLoosePatch(french, temp.Dir("unaffected-scratch-fr"));
    WriteDiscs(selection, true, false);
    WritePatchZip(selection / "SK_P12.ZIP");
    const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
    const sk::Candidate* retail = Find(found, extracted / "install");
    const sk::Candidate* localized = Find(found, french);
    CHECK(retail && retail->state == sk::CandidateState::kReady && retail->check.version_id == "t-retail");
    CHECK(retail && !retail->check.cd_from_image && !retail->check.patch_needed && retail->disc.empty() && retail->patch.empty());
    CHECK(localized && localized->state == sk::CandidateState::kReady && localized->check.version_id == "t-fr");
    CHECK(localized && !localized->check.cd_from_image && !localized->check.patch_needed && localized->disc.empty());
}

// The executable of a release that has its own SK.EXE is reported even though the patch archive and the image in the
// selection would also supply a PATCH/SK_V12.EXE to the other releases.
void TestOwnExecutableWinsOverPatchArchive(const Temp& temp) {
    const fs::path selection = temp.Dir("gog");
    const fs::path root = selection / "gog";
    Write(root / "SK.EXE", kExe);
    Write(root / "CONFIG", "config");
    Write(root / "DATA" / "GROUP01", "group01");
    Write(root / "DATA" / "GROUP24", kGogGroup24);
    Write(root / "CD" / "DATA" / "MASTER", kGogMaster);
    Write(root / "CD" / "DATA" / "VOICES", "voices");
    Write(root / "CD" / "MOVIES" / "IPLOGOH.MVE", "movie");
    WritePatchZip(selection / "SK_P12.ZIP");
    WriteDiscs(selection, true, false);
    const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
    const sk::Candidate* candidate = Find(found, root);
    CHECK(candidate && candidate->state == sk::CandidateState::kReady && candidate->check.version_id == "t-gog");
    CHECK(candidate && candidate->check.exe_path.filename() == "SK.EXE" && candidate->check.exe_path.parent_path() == candidate->root);
    CHECK(candidate && !candidate->check.patch_needed && !candidate->check.cd_from_image && candidate->patch.empty() && candidate->disc.empty());
}

// A patch archive and an image in the selection never turn an unrelated folder, or a demo, into a retail installation.
void TestUnrelatedFoldersStayUnrelated(const Temp& temp) {
    const fs::path selection = temp.Dir("unrelated");
    Write(selection / "stuff" / "SK.BAT", "@echo off");
    Write(selection / "stuff" / "DATA" / "GROUP01", "some other game's data");
    Write(selection / "demo" / "SKDEMO.EXE", "demo executable");
    Write(selection / "demo" / "DATA" / "GROUP01", "demo data");
    WritePatchZip(selection / "SK_P12.ZIP");
    WriteDiscs(selection, true, false);
    const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
    const sk::Candidate* stuff = Find(found, selection / "stuff");
    const sk::Candidate* demo = Find(found, selection / "demo");
    CHECK(stuff && stuff->state == sk::CandidateState::kNoExecutable && stuff->check.version_id.empty() && stuff->disc.empty());
    CHECK(demo && demo->state == sk::CandidateState::kDemo && demo->check.version_id.empty());
    CHECK(sk::ReadyCandidates(found).empty());
}

// Importing again over a prepared install keeps its saves and its CONFIG, as for every other edition.
void TestReimportKeepsSaves(const Temp& temp) {
    const fs::path selection = temp.Dir("reimport");
    BuildRetailRoot(selection / "install");
    WriteDiscs(selection, true, false);
    WritePatchZip(selection / "SK_P12.ZIP");
    const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
    const sk::Candidate* candidate = Find(found, selection / "install");
    CHECK(candidate && candidate->state == sk::CandidateState::kReady);
    if (!candidate) return;
    const fs::path out = temp.Dir("reimport-out");
    sk::ImportResult first;
    const fs::path prepared = ImportTo(out, *candidate, &first);
    CHECK(first.ok);
    Write(prepared / "savegame" / "GAME01" / "SAVE", "progress made in the prepared install");
    Write(prepared / "CONFIG", "settings made in the prepared install");
    sk::ImportResult second;
    ImportTo(out, *candidate, &second);
    CHECK(second.ok);
    CHECK(Read(prepared / "savegame" / "GAME01" / "SAVE") == "progress made in the prepared install");
    CHECK(Read(prepared / "CONFIG") == "settings made in the prepared install");
    CHECK(sk::ValidateInstalled(prepared).ok);
}

}

int main() {
    const fs::path catalog = fs::temp_directory_path() / "stonekeep_retail_catalog.ini";
    std::ofstream(catalog, std::ios::binary) << Catalog();
    const std::string catalog_text = catalog.string();
#ifdef _WIN32
    _putenv_s("STONEKEEP_VERSIONS_FILE", catalog_text.c_str());
#else
    setenv("STONEKEEP_VERSIONS_FILE", catalog_text.c_str(), 1);
#endif
    {
        Temp temp;
        TestInstallWithOwnImage(temp);
        TestPatchedInstallWithLooseIso(temp);
        TestWhatIsMissing(temp);
        TestSharedMedia(temp);
        TestOtherSourcesAreUnaffected(temp);
        TestOwnExecutableWinsOverPatchArchive(temp);
        TestUnrelatedFoldersStayUnrelated(temp);
        TestReimportKeepsSaves(temp);
    }
    std::error_code ec;
    fs::remove(catalog, ec);
    if (g_failures == 0) std::puts("stonekeep_retail_tests: ok");
    return g_failures == 0 ? 0 : 1;
}
