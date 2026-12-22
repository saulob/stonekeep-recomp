// Retail installations whose CD is an image or a folder, with or without Interplay's official 1.2 patch: discovery
// pairs them, the import makes the 1.2 scripts from the CD's own (the patch archive only when it must), and nothing in
// the sources changes. Synthetic data in a temp folder; the catalog is a test catalog (STONEKEEP_VERSIONS_FILE).
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#include "core/cd_install.h"
#include "core/discovery.h"
#include "core/file_lock.h"
#include "core/game_version.h"
#include "core/inflate.h"
#include "core/ini.h"
#include "core/inno_setup.h"
#include "core/install.h"
#include "core/official_patch.h"
#include "core/paths.h"
#include "core/script_fixes.h"
#include "core/sha256.h"
#include "core/source_files.h"
#include "disc_builder.h"
#include "inno_builder.h"
#include "support/test_isolation.h"
#include "support/zip_fixture.h"

#ifndef _WIN32
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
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
const std::string kExe = "stonekeep 1.2 executable";            // PATCH/SK_V12.EXE of the archive above
const std::string kRetailExe = "retail 1.05 executable";        // DATA/SK.EXE of the CD
const std::string kFrenchExe = "french release executable";     // CD/DATA/SK.EXE of a localized release
const std::string kCdExe = "the executable of a CD imported alone";
const std::string kCdExeNoCaptions = "a CD whose installer turns the captions off";
const std::string kWahookaSha = "c0803d6ae476a952b66b2eafb0cc4cd4045069f12ad469308b922f9fdb0145a0";
const std::string kDomburSha = "b1fac9ce5381e5d03ad6fd3fb41d398aac428da78da061ae7019c81cc9a67883";
const std::string kRetailMaster = "master-retail";
const std::string kRetailGroup24 = "group24-retail";
const std::string kFrenchMaster = "master-fr";
const std::string kFrenchGroup24 = "group24-fr";
const std::string kBrazilianExe = "brazilian portuguese release executable";
const std::string kBrazilianMaster = "master-ptbr";
const std::string kBrazilianGroup24 = "group24-ptbr";
const std::string kGogMaster = "master-gog";
const std::string kGermanExe = "german release executable";
const std::string kGermanMaster = "master-de";
const std::string kGermanGroup24 = "group24-de";

// The archive's 1.2 scripts, and the older ones the CD holds: WAHOOKA two bytes apart, DOMBUR also 23 bytes shorter.
struct Scripts {
    std::string wahooka12, dombur12, wahooka105, dombur105, wahooka_edits, dombur_edits;
};
Scripts g;

std::string Hash(const std::string& text) { return sk::Sha256Hex(reinterpret_cast<const uint8_t*>(text.data()), text.size()); }
std::string Sized(const std::string& bytes) { return std::to_string(bytes.size()) + "|" + Hash(bytes); }
std::vector<uint8_t> Bytes(const std::string& text) { return std::vector<uint8_t>(text.begin(), text.end()); }

std::string Hex(const std::string& bytes) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (const unsigned char c : bytes) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}

// `to` with the bytes at `changed` altered and everything from `cut` on missing; `edits` undoes that.
std::string Older(const std::string& to, const std::vector<size_t>& changed, size_t cut, std::string* edits) {
    std::string from = to.substr(0, cut);
    edits->clear();
    for (const size_t at : changed) {
        from[at] = static_cast<char>(from[at] ^ 0x5A);
        *edits += (edits->empty() ? "" : ";") + std::to_string(at) + ":" + Hex(to.substr(at, 1));
    }
    if (cut < to.size()) *edits += (edits->empty() ? "" : ";") + std::to_string(cut) + ":" + Hex(to.substr(cut));
    return from;
}

// A group file: u16 count, then 22-byte entries {char name[13]; u8; u32 offset; u32 size}, then the members.
std::string Group(const std::vector<std::pair<std::string, std::string>>& members) {
    std::string out(2 + 22 * members.size(), '\0');
    out[0] = static_cast<char>(members.size() & 0xFF);
    out[1] = static_cast<char>(members.size() >> 8);
    uint32_t at = static_cast<uint32_t>(out.size());
    for (size_t i = 0; i < members.size(); ++i) {
        const size_t entry = 2 + 22 * i;
        std::copy(members[i].first.begin(), members[i].first.end(), out.begin() + static_cast<std::ptrdiff_t>(entry));
        const uint32_t size = static_cast<uint32_t>(members[i].second.size());
        for (size_t b = 0; b < 4; ++b) {
            out[entry + 14 + b] = static_cast<char>(at >> (8 * b));
            out[entry + 18 + b] = static_cast<char>(size >> (8 * b));
        }
        at += size;
    }
    for (const auto& member : members) out += member.second;
    return out;
}

std::string Group02(const std::string& wahooka) { return Group({{"WAHOOKA.S02", wahooka}, {"SHOP.S02", "a shop"}}); }
std::string Group24(const std::string& dombur) { return Group({{"GATE.S10", "a gate"}, {"DOMBUR.S10", dombur}}); }
std::string Group01() { return Group({{"MAP.A01", "the first floor"}, {"PAL.A01", "its palette"}, {"MON.A01", "its monsters"}}); }

// A hard-disk group as the installer copies it: the CD's group without its directory.
std::string WithoutDirectory(const std::string& group) {
    const size_t count = static_cast<unsigned char>(group[0]) | (static_cast<unsigned char>(group[1]) << 8);
    return group.substr(2 + 22 * count);
}

std::string Catalog() {
    const std::string common = "CONFIG|DATA|CD/DATA|CD/MOVIES|CD/DATA/MASTER|CD/DATA/VOICES|CD/MOVIES/IPLOGOH.MVE|DATA/GROUP01|"
                               "DATA/GROUP24|CD/DATA/GROUP02|CD/DATA/GROUP24";
    const std::string official = "\nalso_exe = PATCH/SK_V12.EXE|" + Sized(kExe) + "\ncode_sha256 = " + Hash(kExe) +
                                 "\nrun_as = PATCH/SK_V12.EXE\nscript_fixes = WAHOOKA.S02|DOMBUR.S10\n";
    const auto own = [](const std::string& exe) {
        return "\nexe = CD/DATA/SK.EXE\nexe_size = " + std::to_string(exe.size()) + "\nexe_sha256 = " + Hash(exe);
    };
    const auto key = [](const char* path, const std::string& content) { return std::string(path) + "|" + Sized(content); };
    std::string out;
    out += "[t-retail]\nname = Test retail\nversion = 1.05\nprepared_version = 1.2\ntext_language = English\nvoice_language = English" +
           own(kRetailExe) + official + "required = " + common + "\nkey_files = " + key("DATA/GROUP01", "group01") + ";" +
           key("CD/DATA/MASTER", kRetailMaster) + ";" + key("DATA/GROUP24", kRetailGroup24) + "\n";
    out += "[t-fr]\nname = Test French\nversion = 1.05\nprepared_version = 1.2\ntext_language = French\nvoice_language = English" +
           own(kFrenchExe) + official + "required = " + common + "\nkey_files = " + key("CD/DATA/MASTER", kFrenchMaster) + ";" +
           key("DATA/GROUP24", kFrenchGroup24) + "\n";
    out += "[t-gog]\nname = Test GOG English\nversion = 1.2\ntext_language = English\nvoice_language = English\nexe = SK.EXE\nexe_size = " +
           std::to_string(kExe.size()) + "\nexe_sha256 = " + Hash(kExe) + "\nalso_exe = CD/DATA/SK.EXE|" + Sized(kExe) +
           "\nscript_fixes = WAHOOKA.S02|DOMBUR.S10\nrequired = " + common + "\nkey_files = " +
           key("DATA/GROUP01", WithoutDirectory(Group01())) + ";" + key("CD/DATA/MASTER", kGogMaster) + ";" +
           key("DATA/GROUP24", WithoutDirectory(Group24(g.dombur12))) + "\n";
    // The same section names as the built-in catalog, so these replace its two script fixes.
    // Releases imported from their CD alone: the hard-disk groups the catalog knows are the CD's without the directory.
    const std::string cd_alone = official + "required = " + common + "\nkey_files = " + key("DATA/GROUP01", WithoutDirectory(Group01())) +
                                 ";" + key("CD/DATA/MASTER", kRetailMaster) + ";" +
                                 key("DATA/GROUP24", WithoutDirectory(Group24(g.dombur105))) + "\n";
    out += "[t-ptbr]\nname = Test Brazilian Portuguese\nversion = 1.05\nprepared_version = 1.2\ntext_language = Brazilian Portuguese\n"
           "voice_language = English" + own(kBrazilianExe) + official + "required = " + common + "\nkey_files = " +
           key("CD/DATA/MASTER", kBrazilianMaster) + ";" + key("DATA/GROUP24", kBrazilianGroup24) + "\n";
    out += "[t-de]\nname = Test German\nversion = 1.05\nprepared_version = 1.2\ntext_language = German\n"
           "voice_language = English" + own(kGermanExe) + official + "required = " + common + "\nkey_files = " +
           key("CD/DATA/MASTER", kGermanMaster) + ";" + key("DATA/GROUP24", kGermanGroup24) + "\n";
    out += "[t-cd]\nname = Test CD alone\ncd_name = Test original CD\ncd_edition = Original CD\nedition = Test shop\nversion = 1.05\nprepared_version = 1.2\ntext_language = English\nvoice_language = English" +
           own(kCdExe) + cd_alone;
    out += "[t-repack]\nname = Test repack\nversion = 1.05\nprepared_version = 1.2\nvariant_of = t-cd\nvariant_marker = " +
           key("CD/MOVIES/FQUEEN6.MVE", "changed soundtrack") + "\ntext_language = English\nvoice_language = Unverified" +
           own(kCdExe) + cd_alone;
    out += "[t-cd-nocaptions]\nname = Test CD without captions\nversion = 1.05\nprepared_version = 1.2\ntext_language = German\n"
           "voice_language = German\ncaptions = 0" + own(kCdExeNoCaptions) + cd_alone;
    out += "[script.wahooka.s02]\nscript = WAHOOKA.S02\ngroup = CD/DATA/GROUP02\nfrom = " + Sized(g.wahooka105) + "\nto = " +
           Sized(g.wahooka12) + "\nedits = " + g.wahooka_edits + "\n";
    out += "[script.dombur.s10]\nscript = DOMBUR.S10\ngroup = CD/DATA/GROUP24\nfrom = " + Sized(g.dombur105) + "\nto = " +
           Sized(g.dombur12) + "\nedits = " + g.dombur_edits + "\n";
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
    Temp() : root_(fs::temp_directory_path()) {}
    fs::path Dir(const std::string& name) const {
        fs::path dir = root_ / sk::PathFromUtf8(name);
        fs::create_directories(dir);
        return dir;
    }

private:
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

void WritePatchZip(const fs::path& path) {
    WriteBytes(path, std::vector<uint8_t>(std::begin(kPatchZip), std::end(kPatchZip)));
}

bool LoadScripts(const fs::path& scratch) {
    WritePatchZip(scratch / "patch.zip");
    const auto patch = sk::OfficialPatch::Load(scratch / "patch.zip", nullptr);
    const sk::PatchFile* wahooka = patch ? patch->Find("PATCH/WAHOOKA.S02") : nullptr;
    const sk::PatchFile* dombur = patch ? patch->Find("PATCH/DOMBUR.S10") : nullptr;
    if (!wahooka || !dombur) return false;
    g.wahooka12.assign(wahooka->bytes->begin(), wahooka->bytes->end());
    g.dombur12.assign(dombur->bytes->begin(), dombur->bytes->end());
    if (g.wahooka12.size() != 600 || g.dombur12.size() != 1260) return false;
    g.wahooka105 = Older(g.wahooka12, {100, 102}, g.wahooka12.size(), &g.wahooka_edits);
    g.dombur105 = Older(g.dombur12, {50}, g.dombur12.size() - 23, &g.dombur_edits);
    return true;
}

std::vector<test_disc::DiscFile> RetailDisc(const std::string& dombur) {
    return {{"DATA/MASTER", kRetailMaster},
            {"DATA/VOICES", "voices of the disc"},
            {"DATA/SK.EXE", kRetailExe},
            {"DATA/GROUP02", Group02(g.wahooka105)},
            {"DATA/GROUP24", Group24(dombur)},
            {"MOVIES/IPLOGOH.MVE", "movie"},
            {"IDATA/README.TXT", "installer data"}};
}
std::vector<test_disc::DiscFile> RetailDisc() { return RetailDisc(g.dombur105); }

// A whole CD, as a release ships it: every group the installer copies is on it.
std::vector<test_disc::DiscFile> WholeDisc(const std::string& exe, const std::string& group01 = Group01()) {
    return {{"DATA/MASTER", kRetailMaster},
            {"DATA/VOICES", "voices of the disc"},
            {"DATA/SK.EXE", exe},
            {"DATA/GROUP01", group01},
            {"DATA/GROUP02", Group02(g.wahooka105)},
            {"DATA/GROUP24", Group24(g.dombur105)},
            {"MOVIES/IPLOGOH.MVE", "movie"},
            {"IDATA/README.TXT", "installer data"}};
}

// A retail hard-disk install: no executable (it runs from the CD) and the retail groups.
void BuildRetailRoot(const fs::path& root, const std::string& group24 = kRetailGroup24) {
    Write(root / "CONFIG", "config of the retail install");
    Write(root / "SK.BAT", "@echo off");
    Write(root / "DATA" / "GROUP01", "group01");
    Write(root / "DATA" / "GROUP24", group24);
    Write(root / "SAVEGAME" / "GAME00" / "SAVE", "a save");
}

// GOG.com English as it ships: SK.EXE at its root and again in CD\DATA, beside the CD's whole DATA folder.
void BuildGogRoot(const fs::path& root) {
    Write(root / "SK.EXE", kExe);
    Write(root / "CONFIG", "config");
    Write(root / "DATA" / "GROUP01", WithoutDirectory(Group01()));
    Write(root / "DATA" / "GROUP24", WithoutDirectory(Group24(g.dombur12)));
    Write(root / "CD" / "DATA" / "SK.EXE", kExe);
    Write(root / "CD" / "DATA" / "MASTER", kGogMaster);
    Write(root / "CD" / "DATA" / "VOICES", "voices");
    Write(root / "CD" / "DATA" / "GROUP01", Group01());
    Write(root / "CD" / "DATA" / "GROUP02", Group02(g.wahooka12));
    Write(root / "CD" / "DATA" / "GROUP24", Group24(g.dombur12));
    Write(root / "CD" / "MOVIES" / "IPLOGOH.MVE", "movie");
}

void AddLoosePatch(const fs::path& root, const fs::path& scratch) {
    WritePatchZip(scratch / "patch.zip");
    const auto patch = sk::OfficialPatch::Load(scratch / "patch.zip", nullptr);
    for (const sk::PatchFile& file : patch->files())
        WriteBytes(root / sk::PathFromUtf8(file.relative), std::vector<uint8_t>(file.bytes->begin(), file.bytes->end()));
}

void WriteDiscs(const fs::path& folder, bool iso, bool bin, const std::vector<test_disc::DiscFile>& files = RetailDisc()) {
    if (iso) WriteBytes(folder / "retail.iso", test_disc::Build(files, false));
    if (bin) {
        WriteBytes(folder / "retail.bin", test_disc::Build(files, true));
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
    options.media = candidate.media;
    options.source = candidate.root;
    options.cd_root = candidate.cd_root;
    options.disc = candidate.disc;
    options.patch = candidate.patch;
    options.cd_only = candidate.cd_only;
    options.destination = out / "prepared";
    options.staging_root = out / "staging";
    *result = sk::ImportGame(options, nullptr, nullptr);
    return options.destination;
}

const std::vector<std::string> kBothDerived{"WAHOOKA.S02", "DOMBUR.S10"};

// The prepared folder of every retail source: the CD's executable identifies it, PATCH holds the 1.2 scripts and
// nothing else, and the CD's own groups are copied as they are.
void CheckPreparedRetail(const fs::path& prepared, const char* patch_added, const char* derived, bool cd_from_image) {
    CHECK(Read(prepared / "CD" / "DATA" / "SK.EXE") == kRetailExe && !fs::exists(prepared / "PATCH" / "SK_V12.EXE"));
    CHECK(Read(prepared / "PATCH" / "WAHOOKA.S02") == g.wahooka12 && Read(prepared / "PATCH" / "DOMBUR.S10") == g.dombur12);
    CHECK(Hash(g.wahooka12) == kWahookaSha && Hash(g.dombur12) == kDomburSha);
    CHECK(Read(prepared / "CD" / "DATA" / "GROUP02") == Group02(g.wahooka105));
    CHECK(Read(prepared / "CD" / "DATA" / "MASTER") == kRetailMaster && Read(prepared / "CD" / "MOVIES" / "IPLOGOH.MVE") == "movie");
    CHECK(!fs::exists(prepared / "CD" / "IDATA"));  // only the CD's DATA and MOVIES come along
    CHECK(Read(prepared / "DATA" / "GROUP24") == kRetailGroup24 && Read(prepared / "CONFIG") == "config of the retail install");
    sk::IniFile manifest;
    CHECK(manifest.Load(prepared / "install.ini", nullptr));
    CHECK(manifest.Get("install", "version") == "t-retail" && manifest.Get("install", "original_version") == "1.05" &&
          manifest.Get("install", "prepared_version") == "1.2" && manifest.Get("install", "official_patch_added") == patch_added &&
          manifest.Get("install", "scripts_derived") == derived &&
          manifest.Get("install", "cd_from_image") == (cd_from_image ? "1" : "0"));
    const sk::InstallCheck installed = sk::ValidateInstalled(prepared);
    CHECK(installed.ok && installed.version_id == "t-retail" && !installed.patch_needed && !installed.cd_from_image);
    CHECK(installed.exe == "CD/DATA/SK.EXE" && installed.code_sha256 == Hash(kExe) && installed.run_as == "PATCH/SK_V12.EXE");
    CHECK(installed.scripts_derived.empty());  // the prepared folder's PATCH scripts are already 1.2
}

// The script fixes on their own: all or nothing, checked before and after, read from a group wherever it is.
void TestScriptFixes(const Temp& temp) {
    const sk::ScriptFix* wahooka = sk::FindScriptFix("WAHOOKA.S02");
    const sk::ScriptFix* dombur = sk::FindScriptFix("dombur.s10");
    CHECK(wahooka && wahooka->to_sha256 == kWahookaSha && wahooka->from_sha256 == Hash(g.wahooka105));
    CHECK(dombur && dombur->to_size == 1260 && dombur->from_size == 1237 && dombur->edits.size() == 2);
    if (!wahooka || !dombur) return;
    std::vector<uint8_t> fixed;
    std::string error;
    CHECK(sk::ApplyScriptFix(*wahooka, Bytes(g.wahooka105), &fixed, &error) && fixed == Bytes(g.wahooka12));
    CHECK(sk::ApplyScriptFix(*dombur, Bytes(g.dombur105), &fixed, &error) && fixed == Bytes(g.dombur12));
    CHECK(!sk::ApplyScriptFix(*dombur, Bytes(g.dombur12), &fixed, &error) && fixed.empty() && Contains(error, "not the release's original"));
    sk::ScriptFix outside = *dombur;
    outside.edits.push_back({2000, {1}});
    CHECK(!sk::ApplyScriptFix(outside, Bytes(g.dombur105), &fixed, &error) && fixed.empty() && Contains(error, "outside"));
    sk::ScriptFix overlapping = *wahooka;
    overlapping.edits = {{10, {1, 2}}, {11, {3}}};
    CHECK(!sk::ApplyScriptFix(overlapping, Bytes(g.wahooka105), &fixed, &error) && Contains(error, "outside"));
    sk::ScriptFix wrong = *wahooka;
    wrong.edits.front().bytes.front() = static_cast<uint8_t>(wrong.edits.front().bytes.front() ^ 1);
    CHECK(!sk::ApplyScriptFix(wrong, Bytes(g.wahooka105), &fixed, &error) && fixed.empty() && Contains(error, "not the 1.2 script"));

    const std::string a64(64, 'a'), b64(64, 'B');
    CHECK(sk::ParseScriptFixes("[script.bad]\nscript = X.S01\ngroup = G\nfrom = 1|" + a64 + "\nto = 1|" + a64 + "\nedits = 0:zz\n").empty());
    CHECK(sk::ParseScriptFixes("[script.short]\nscript = X.S01\ngroup = G\nfrom = 1|abc\nto = 1|" + a64 + "\nedits = 0:00\n").empty());
    const std::vector<sk::ScriptFix> parsed =
        sk::ParseScriptFixes("[script.good]\nscript = x.s01\ngroup = G\nfrom = 1|" + a64 + "\nto = 2|" + b64 + "\nedits = 0:0a0B\n");
    CHECK(parsed.size() == 1 && parsed[0].name == "X.S01" && parsed[0].to_sha256 == std::string(64, 'b') && parsed[0].to_size == 2);
    CHECK(parsed.size() == 1 && parsed[0].edits.size() == 1 && (parsed[0].edits[0].bytes == std::vector<uint8_t>{0x0a, 0x0b}));

    const fs::path dir = temp.Dir("groups");
    const std::string group24 = Group24(g.dombur105);
    Write(dir / "GROUP24", group24);
    sk::SourceFile disk;
    disk.path = dir / "GROUP24";
    disk.size = static_cast<long long>(group24.size());
    disk.found = true;
    std::vector<uint8_t> member;
    CHECK(sk::ReadGroupMember(disk, "dombur.s10", &member, &error) && member == Bytes(g.dombur105));  // the last member
    CHECK(sk::ReadGroupMember(disk, "GATE.S10", &member, &error) && member == Bytes("a gate"));
    CHECK(!sk::ReadGroupMember(disk, "WAHOOKA.S02", &member, &error) && Contains(error, "not in its group"));
    std::vector<uint8_t> part;
    CHECK(disk.Read(2, 8, &part) && part == Bytes(group24.substr(2, 8)));
    CHECK(!disk.Read(group24.size() - 1, 2, &part) && part.empty());

    const std::string group02 = Group02(g.wahooka105);
    sk::SourceFile memory;
    memory.bytes = std::make_shared<const std::vector<uint8_t>>(Bytes(group02));
    memory.size = static_cast<long long>(group02.size());
    memory.found = true;
    CHECK(sk::ReadGroupMember(memory, "WAHOOKA.S02", &member, &error) && member == Bytes(g.wahooka105));  // ends where SHOP.S02 starts
    sk::SourceFile truncated = memory;
    truncated.bytes = std::make_shared<const std::vector<uint8_t>>(Bytes(group02.substr(0, 30)));
    truncated.size = 30;
    CHECK(!sk::ReadGroupMember(truncated, "WAHOOKA.S02", &member, &error) && Contains(error, "no directory"));
    CHECK(!sk::ReadGroupMember(sk::SourceFile(), "WAHOOKA.S02", &member, &error));

    WriteBytes(dir / "cd.iso", test_disc::Build(RetailDisc(), false));
    sk::InstallRoots roots{dir, dir / "no cd folder"};
    roots.disc = dir / "cd.iso";
    sk::SourceSet sources(roots);
    const sk::SourceFile image = sources.Find("CD/DATA/GROUP24");
    CHECK(image.found && image.disc_entry && sk::ReadGroupMember(image, "DOMBUR.S10", &member, &error) && member == Bytes(g.dombur105));
    CHECK(image.Read(3, 5, &part) && part == Bytes(group24.substr(3, 5)) && !image.Read(static_cast<uint64_t>(image.size), 1, &part));
}

// Retail 1.05 without Interplay's patch, from its ISO, its BIN/CUE or a copied CD folder: the 1.2 scripts are made from
// the CD's own, and the CD's executable identifies the release.
void TestRetailWithoutPatch(const Temp& temp) {
    for (const char* layout : {"iso", "bincue", "folder"}) {
        const std::string name = layout;
        const bool image = name != "folder";
        const fs::path selection = temp.Dir("nopatch-" + name);
        const fs::path root = selection / "C" / "STONEK";
        BuildRetailRoot(root);
        if (image) {
            WriteDiscs(selection, name == "iso", name == "bincue");
        } else {
            for (const test_disc::DiscFile& file : RetailDisc()) Write(selection / "CD" / file.path, file.content);
        }
        const auto before = Snapshot(selection);
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Find(found, root);
        CHECK(candidate && found.candidates.size() == 1);
        if (!candidate) continue;
        const sk::InstallCheck& check = candidate->check;
        CHECK(candidate->state == sk::CandidateState::kReady && candidate->reason.empty());
        CHECK(check.version_id == "t-retail" && check.version_number == "1.05" && check.prepared_version == "1.2");
        CHECK(check.exe == "CD/DATA/SK.EXE" && check.exe_sha256 == Hash(kRetailExe) && check.code_sha256 == Hash(kExe));
        CHECK(check.run_as == "PATCH/SK_V12.EXE" && !check.patch_needed && candidate->patch.empty());
        CHECK(check.scripts_derived == kBothDerived);
        CHECK(check.cd_from_image == image && candidate->disc.empty() == !image && check.exe_path.empty() == image);
        sk::ImportResult result;
        const fs::path prepared = ImportTo(temp.Dir("nopatch-" + name + "-out"), *candidate, &result);
        CHECK(result.ok && !result.patch_applied && result.cd_extracted == image && result.scripts_derived == kBothDerived);
        CHECK(result.original_version == "1.05" && result.prepared_version == "1.2");
        CheckPreparedRetail(prepared, "0", "WAHOOKA.S02|DOMBUR.S10", image);
        CHECK(before == Snapshot(selection));  // the sources were only read
        if (image) CHECK(!sk::ValidateSource(root).ok);  // the install itself still lacks its CD
    }
}

// The patch archive changes nothing when the CD's own scripts give the 1.2 ones: the same prepared files either way.
void TestPatchIsOptional(const Temp& temp) {
    std::map<std::string, std::string> prepared_files[2];
    for (int with_zip = 0; with_zip < 2; ++with_zip) {
        const fs::path selection = temp.Dir(with_zip ? "optional-zip" : "optional-none");
        BuildRetailRoot(selection / "install");
        WriteDiscs(selection, true, false);
        if (with_zip) WritePatchZip(selection / "SK_P12.ZIP");
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Find(found, selection / "install");
        CHECK(candidate && candidate->state == sk::CandidateState::kReady && !candidate->check.patch_needed && candidate->patch.empty());
        if (!candidate) continue;
        sk::ImportResult result;
        const fs::path prepared = ImportTo(temp.Dir(with_zip ? "optional-zip-out" : "optional-none-out"), *candidate, &result);
        CHECK(result.ok && !result.patch_applied);
        CheckPreparedRetail(prepared, "0", "WAHOOKA.S02|DOMBUR.S10", true);
        prepared_files[with_zip] = Snapshot(prepared);
        prepared_files[with_zip].erase("install.ini");  // it records when the import ran
    }
    CHECK(!prepared_files[0].empty() && prepared_files[0] == prepared_files[1]);

    // Discovery can be told to leave patch archives aside; it still finds the release.
    const fs::path selection = temp.Dir("optional-zip");
    sk::DiscoveryOptions options;
    options.official_patch = false;
    const sk::DiscoveryResult found = sk::DiscoverInstallations(selection, options);
    const sk::Candidate* candidate = Find(found, selection / "install");
    CHECK(candidate && candidate->state == sk::CandidateState::kReady && candidate->patch.empty());
}

// A script of a revision the catalog does not know is never guessed: the official patch archive gives the 1.2 one, and
// only then is the archive used.
void TestUnknownScriptRevision(const Temp& temp) {
    const std::vector<test_disc::DiscFile> disc = RetailDisc("dombur of a revision nobody knows");
    {
        const fs::path selection = temp.Dir("unknown-none");
        BuildRetailRoot(selection / "install");
        WriteDiscs(selection, true, false, disc);
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Find(found, selection / "install");
        CHECK(candidate && candidate->state == sk::CandidateState::kPatchMissing && candidate->check.version_id == "t-retail");
        CHECK(candidate && candidate->check.missing == std::vector<std::string>{"PATCH/DOMBUR.S10"});
        CHECK(candidate && Contains(candidate->reason, "DOMBUR.S10") && Contains(candidate->reason, "does not know") &&
              Contains(candidate->reason, "SK_P12.ZIP"));
        CHECK(sk::ReadyCandidates(found).empty());
    }
    {
        const fs::path selection = temp.Dir("unknown-zip");
        BuildRetailRoot(selection / "install");
        WriteDiscs(selection, true, false, disc);
        WritePatchZip(selection / "SK_P12.ZIP");
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Find(found, selection / "install");
        CHECK(candidate && candidate->state == sk::CandidateState::kReady && candidate->check.patch_needed);
        if (!candidate) return;
        CHECK(candidate->patch.filename() == "SK_P12.ZIP" && candidate->check.scripts_derived == std::vector<std::string>{"WAHOOKA.S02"});
        sk::ImportResult result;
        const fs::path prepared = ImportTo(temp.Dir("unknown-zip-out"), *candidate, &result);
        CHECK(result.ok && result.patch_applied);
        CheckPreparedRetail(prepared, "1", "WAHOOKA.S02", true);
    }
    {   // a damaged archive never stands in for the patch
        const fs::path selection = temp.Dir("unknown-bad-zip");
        BuildRetailRoot(selection / "install");
        WriteDiscs(selection, true, false, disc);
        Write(selection / "SK_P12.ZIP", "this is not a zip archive");
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Find(found, selection / "install");
        CHECK(candidate && candidate->state == sk::CandidateState::kPatchMissing);
    }
}

// A PATCH script on disk is what the 1.2 code reads first, so one that is not the official 1.2 script refuses the
// installation even when the archive or the CD could give the right one.
void TestWrongLooseScript(const Temp& temp) {
    const fs::path selection = temp.Dir("wrong-loose");
    BuildRetailRoot(selection / "install");
    Write(selection / "install" / "PATCH" / "WAHOOKA.S02", "a script edited by hand");
    WriteDiscs(selection, true, false);
    WritePatchZip(selection / "SK_P12.ZIP");
    const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
    const sk::Candidate* candidate = Find(found, selection / "install");
    CHECK(candidate && candidate->state == sk::CandidateState::kPatchMissing);
    CHECK(candidate && Contains(candidate->reason, "is not the official 1.2 script"));
    CHECK(sk::ReadyCandidates(found).empty());
}

// The 1995 layout: the hard-disk install and its own BIN/CUE side by side, the patch archive at the top, unused.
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
    CHECK(candidate->check.version_id == "t-retail" && candidate->check.exe == "CD/DATA/SK.EXE");
    CHECK(candidate->check.version_number == "1.05" && candidate->check.prepared_version == "1.2");
    CHECK(!candidate->check.patch_needed && candidate->check.cd_from_image && candidate->patch.empty());
    CHECK(!candidate->disc.empty() && candidate->disc.parent_path().filename() == "CD");
    CHECK(candidate->check.exe_path.empty());  // the executable is inside the image

    sk::ImportResult result;
    const fs::path prepared = ImportTo(temp.Dir("own-image-out"), *candidate, &result);
    CHECK(result.ok && !result.patch_applied && result.cd_extracted);
    CheckPreparedRetail(prepared, "0", "WAHOOKA.S02|DOMBUR.S10", true);
    CHECK(before == Snapshot(selection));
    CHECK(!sk::ValidateSource(root).ok);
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
    CHECK(candidate->check.scripts_derived.empty() && candidate->check.exe == "CD/DATA/SK.EXE");
    CHECK(candidate->disc.filename() == "retail.iso");
    sk::ImportResult result;
    const fs::path prepared = ImportTo(temp.Dir("preinstalled-out"), *candidate, &result);
    CHECK(result.ok && !result.patch_applied && result.cd_extracted);
    CheckPreparedRetail(prepared, "0", "", true);
}

// A folder an earlier version of the port prepared (PATCH\SK_V12.EXE, the 1.2 scripts, no CD executable) stays valid.
void TestEarlierPreparedLayout(const Temp& temp) {
    const fs::path root = temp.Dir("earlier-prepared") / "retail-en";
    BuildRetailRoot(root);
    if (!sk::IsSafeRemovalTarget(root / "SK.BAT", fs::temp_directory_path())) { CHECK(false); return; }
    fs::remove(root / "SK.BAT");
    AddLoosePatch(root, temp.Dir("earlier-scratch"));
    for (const test_disc::DiscFile& file : RetailDisc())
        if (file.path != "DATA/SK.EXE" && file.path.rfind("IDATA/", 0) != 0) Write(root / "CD" / file.path, file.content);
    Write(root / "install.ini", "[install]\nversion = t-retail\n");
    const sk::InstallCheck check = sk::ValidateInstalled(root);
    CHECK(check.ok && check.version_id == "t-retail" && check.exe == "PATCH/SK_V12.EXE" && check.exe_sha256 == Hash(kExe));
    CHECK(check.code_sha256 == Hash(kExe) && check.run_as == "PATCH/SK_V12.EXE" && check.scripts_derived.empty() && !check.patch_needed);
    const sk::DiscoveryResult found = sk::DiscoverInstallations(root.parent_path());
    CHECK(found.candidates.size() == 1 && sk::ReadyCandidates(found).size() == 1);
}

// An ISO and a BIN/CUE of the same release are one CD; two installs share one image, and a patch archive beside them
// stays unused.
void TestSharedMedia(const Temp& temp) {
    const fs::path selection = temp.Dir("shared");
    BuildRetailRoot(selection / "a" / "install");
    BuildRetailRoot(selection / "b" / "install");
    WriteDiscs(selection, true, true);
    WritePatchZip(selection / "patch" / "SK_V12.ZIP");
    const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
    CHECK(found.candidates.size() == 2 && sk::ReadyCandidates(found).size() == 2);
    for (const sk::Candidate& candidate : found.candidates) {
        CHECK(candidate.check.version_id == "t-retail" && candidate.check.cd_from_image && !candidate.check.patch_needed);
        CHECK(candidate.check.scripts_derived == kBothDerived && candidate.patch.empty());
    }
}

void TestWhatIsMissing(const Temp& temp) {
    for (const bool zip : {false, true}) {   // no CD at all
        const fs::path selection = temp.Dir(zip ? "no-cd-zip" : "no-cd");
        BuildRetailRoot(selection / "install");
        if (zip) WritePatchZip(selection / "SK_P12.ZIP");
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const sk::Candidate* candidate = Find(found, selection / "install");
        CHECK(candidate && candidate->state == sk::CandidateState::kIncomplete && candidate->disc.empty());
        CHECK(candidate && candidate->check.version_id == "t-retail" && Contains(candidate->reason, "CD data was not found"));
    }
    {   // an image that is not this edition's CD
        const fs::path selection = temp.Dir("wrong-cd");
        BuildRetailRoot(selection / "install");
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
}

// An extracted CD folder, or a localized release with or without its PATCH folder, never needs an image or the archive.
void TestOtherSourcesAreUnaffected(const Temp& temp) {
    const fs::path selection = temp.Dir("unaffected");
    const fs::path extracted = selection / "extracted";
    BuildRetailRoot(extracted / "install");
    AddLoosePatch(extracted / "install", temp.Dir("unaffected-scratch"));
    for (const test_disc::DiscFile& file : RetailDisc()) {
        if (file.path.rfind("DATA/", 0) == 0 || file.path.rfind("MOVIES/", 0) == 0) Write(extracted / "CD" / file.path, file.content);
    }
    const auto french = [&](const fs::path& root) {
        Write(root / "CONFIG", "config");
        Write(root / "DATA" / "GROUP01", "group01");
        Write(root / "DATA" / "GROUP24", kFrenchGroup24);
        Write(root / "CD" / "DATA" / "MASTER", kFrenchMaster);
        Write(root / "CD" / "DATA" / "VOICES", "voices");
        Write(root / "CD" / "DATA" / "GROUP02", Group02(g.wahooka12));
        Write(root / "CD" / "DATA" / "GROUP24", Group24(g.dombur12));
        Write(root / "CD" / "MOVIES" / "IPLOGOH.MVE", "movie");
    };
    const fs::path with_patch = selection / "french";
    french(with_patch);
    AddLoosePatch(with_patch, temp.Dir("unaffected-scratch-fr"));
    const fs::path own = selection / "french-own";
    french(own);
    Write(own / "CD" / "DATA" / "SK.EXE", kFrenchExe);
    WriteDiscs(selection, true, false);
    WritePatchZip(selection / "SK_P12.ZIP");
    const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
    const sk::Candidate* retail = Find(found, extracted / "install");
    const sk::Candidate* localized = Find(found, with_patch);
    const sk::Candidate* native = Find(found, own);
    CHECK(retail && retail->state == sk::CandidateState::kReady && retail->check.version_id == "t-retail");
    CHECK(retail && !retail->check.cd_from_image && !retail->check.patch_needed && retail->disc.empty() && retail->patch.empty());
    CHECK(retail && retail->check.scripts_derived.empty());  // its PATCH folder already holds the 1.2 scripts
    CHECK(localized && localized->state == sk::CandidateState::kReady && localized->check.version_id == "t-fr");
    CHECK(localized && !localized->check.cd_from_image && !localized->check.patch_needed && localized->disc.empty());
    CHECK(native && native->state == sk::CandidateState::kReady && native->check.version_id == "t-fr");
    CHECK(native && native->check.exe == "CD/DATA/SK.EXE" && native->check.exe_sha256 == Hash(kFrenchExe));
    CHECK(native && native->check.scripts_derived.empty() && !native->check.patch_needed && native->patch.empty());
    if (!native) return;
    sk::ImportResult result;
    const fs::path prepared = ImportTo(temp.Dir("french-own-out"), *native, &result);
    CHECK(result.ok && !result.patch_applied && result.scripts_derived.empty());
    CHECK(Read(prepared / "CD" / "DATA" / "SK.EXE") == kFrenchExe && !fs::exists(prepared / "PATCH"));
    const sk::InstallCheck installed = sk::ValidateInstalled(prepared);
    CHECK(installed.ok && installed.version_id == "t-fr" && installed.code_sha256 == Hash(kExe) && installed.run_as == "PATCH/SK_V12.EXE");
}

// A localized release that carries its own executable and the 1.2 scripts imports without the patch, whatever the language.
void TestLocalizedReleaseWithOwnExecutable(const Temp& temp) {
    const fs::path selection = temp.Dir("ptbr");
    const fs::path root = selection / "install";
    Write(root / "CONFIG", "config");
    Write(root / "DATA" / "GROUP01", "group01");
    Write(root / "DATA" / "GROUP24", kBrazilianGroup24);
    Write(root / "CD" / "DATA" / "SK.EXE", kBrazilianExe);
    Write(root / "CD" / "DATA" / "MASTER", kBrazilianMaster);
    Write(root / "CD" / "DATA" / "VOICES", "voices");
    Write(root / "CD" / "DATA" / "GROUP02", Group02(g.wahooka12));
    Write(root / "CD" / "DATA" / "GROUP24", Group24(g.dombur12));
    Write(root / "CD" / "MOVIES" / "IPLOGOH.MVE", "movie");
    const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
    const sk::Candidate* candidate = Find(found, root);
    CHECK(candidate && candidate->state == sk::CandidateState::kReady && candidate->check.version_id == "t-ptbr");
    CHECK(candidate && candidate->check.exe_sha256 == Hash(kBrazilianExe) && !candidate->check.patch_needed);
    if (!candidate) return;
    sk::ImportResult result;
    const fs::path prepared = ImportTo(temp.Dir("ptbr-out"), *candidate, &result);
    CHECK(result.ok && !result.patch_applied && result.scripts_derived.empty());
    const sk::InstallCheck installed = sk::ValidateInstalled(prepared);
    CHECK(installed.ok && installed.version_id == "t-ptbr" && installed.code_sha256 == Hash(kExe));
    Write(root / "CD" / "DATA" / "MASTER", "master of another language");
    const sk::DiscoveryResult changed = sk::DiscoverInstallations(selection);
    const sk::Candidate* wrong = Find(changed, root);
    CHECK(!wrong || wrong->state != sk::CandidateState::kReady);
}

// The executable of a release that has its own SK.EXE is reported even though the patch archive and the image in the
// selection would also supply a PATCH/SK_V12.EXE to the other releases.
void TestOwnExecutableWinsOverPatchArchive(const Temp& temp) {
    const fs::path selection = temp.Dir("gog");
    const fs::path root = selection / "gog";
    BuildGogRoot(root);
    WritePatchZip(selection / "SK_P12.ZIP");
    WriteDiscs(selection, true, false);
    const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
    const sk::Candidate* candidate = Find(found, root);
    CHECK(candidate && candidate->state == sk::CandidateState::kReady && candidate->check.version_id == "t-gog");
    CHECK(candidate && candidate->check.exe_path.filename() == "SK.EXE" && candidate->check.exe_path.parent_path() == candidate->root);
    CHECK(candidate && !candidate->check.patch_needed && !candidate->check.cd_from_image && candidate->patch.empty() && candidate->disc.empty());
    CHECK(candidate && candidate->check.scripts_derived.empty() && candidate->check.run_as == "SK.EXE");
}

// A retail CD image and a GOG.com English install under one folder: GOG's CD folder, asked for alone, is its own
// release and never the image's.
void TestRetailAndGogSideBySide(const Temp& temp) {
    const fs::path selection = temp.Dir("retail-and-gog");
    const fs::path gog = selection / "EnglishGOG";
    BuildGogRoot(gog);
    WriteDiscs(selection, true, false, WholeDisc(kCdExe));
    WritePatchZip(selection / "SK_P12.ZIP");
    const auto before = Snapshot(selection);
    sk::DiscoveryOptions options;
    options.cd_alone = true;
    const sk::DiscoveryResult found = sk::DiscoverInstallations(selection, options);
    CHECK(found.candidates.size() == 3 && sk::ReadyCandidates(found).size() == 3);
    const sk::Candidate* retail = Find(found, selection / "retail.iso");
    CHECK(retail && retail->cd_only && retail->check.version_id == "t-cd" && !retail->check.patch_needed && retail->patch.empty());
    const sk::Candidate* cd = Find(found, gog / "CD");
    CHECK(cd && cd->cd_only && cd->state == sk::CandidateState::kReady && cd->check.version_id == "t-gog");
    if (!cd) return;
    CHECK(cd->disc.empty() && cd->patch.empty() && !cd->check.patch_needed && !cd->check.cd_from_image);
    CHECK(cd->check.hd_from_cd && cd->check.exe == "CD/DATA/SK.EXE");
    sk::ImportResult result;
    const fs::path prepared = ImportTo(temp.Dir("retail-and-gog-out"), *cd, &result);
    CHECK(result.ok && result.hd_from_cd && !result.patch_applied && !result.cd_extracted);
    CHECK(Read(prepared / "CD" / "DATA" / "MASTER") == kGogMaster);
    CHECK(Read(prepared / "DATA" / "GROUP24") == WithoutDirectory(Group24(g.dombur12)));
    CHECK(!fs::exists(prepared / "SK.EXE") && !fs::exists(prepared / "PATCH"));
    CHECK(sk::ValidateInstalled(prepared).version_id == "t-gog");
    CHECK(before == Snapshot(selection));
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
    CHECK(stuff && stuff->check.exe_state == sk::ExeState::kNone && stuff->check.unknown_exes.empty() && stuff->check.exe.empty());
    CHECK(demo && demo->state == sk::CandidateState::kDemo && demo->check.version_id.empty());
    CHECK(sk::ReadyCandidates(found).empty());
}

// The hard-disk part of a CD-ROM installation made from the CD alone, as INSTALL.EXE's full install and SETUP.EXE make
// it: each DATA\GROUPnn is the CD's group without its directory, and CONFIG is the installer's, pointing at drive D.
void TestInstallerFiles() {
    CHECK(sk::IsGroupFileName("GROUP01") && sk::IsGroupFileName("group81") && sk::IsGroupFileName("Group24"));
    CHECK(!sk::IsGroupFileName("GROUP1") && !sk::IsGroupFileName("GROUP011") && !sk::IsGroupFileName("GROUPAB") &&
          !sk::IsGroupFileName("MASTER") && !sk::IsGroupFileName("GROUP01.BAK"));
    uint64_t header = 0;
    const std::string group = Group01();
    CHECK(sk::GroupHeaderSize(Bytes(group.substr(0, 2)), static_cast<long long>(group.size()), &header) && header == 2 + 22 * 3);
    CHECK(!sk::GroupHeaderSize(Bytes(std::string("\0\0", 2)), 100, &header));       // no members
    CHECK(!sk::GroupHeaderSize(Bytes(std::string("\xff\xff", 2)), 1000, &header));  // a directory longer than the file
    CHECK(!sk::GroupHeaderSize(Bytes(std::string("\x01", 1)), 1000, &header));
    const std::string config = sk::InstallerConfig(true);
    CHECK(config.size() == 246 && config.rfind("CD=D:\\\r\nreverse=0\r\nfull=1\r\nsound=E016\r\n", 0) == 0);
    CHECK(Contains(config, "\r\ncaption_on_\r\n") && Contains(config, "\r\nvideo=svga\r\n") && Contains(config, "\r\n#SFX_DISABLED\r\n"));
    const std::string silent = sk::InstallerConfig(false);
    CHECK(Contains(silent, "\r\n#caption_on_\r\n") && silent.size() == config.size() + 1);
}

void CheckPreparedFromCd(const fs::path& prepared, const std::string& exe, const std::string& version, bool captions, bool image) {
    CHECK(Read(prepared / "DATA" / "GROUP01") == WithoutDirectory(Group01()));
    CHECK(Read(prepared / "DATA" / "GROUP02") == WithoutDirectory(Group02(g.wahooka105)));
    CHECK(Read(prepared / "DATA" / "GROUP24") == WithoutDirectory(Group24(g.dombur105)));
    std::error_code ec;
    size_t data_files = 0;
    for (fs::directory_iterator it(prepared / "DATA", ec), end; !ec && it != end; it.increment(ec)) ++data_files;
    CHECK(data_files == 3);  // the groups and nothing else of the CD's DATA folder
    CHECK(Read(prepared / "CONFIG") == sk::InstallerConfig(captions));
    CHECK(Read(prepared / "CD" / "DATA" / "SK.EXE") == exe && Read(prepared / "CD" / "DATA" / "GROUP24") == Group24(g.dombur105));
    CHECK(Read(prepared / "CD" / "DATA" / "MASTER") == kRetailMaster && !fs::exists(prepared / "CD" / "IDATA"));
    CHECK(Read(prepared / "PATCH" / "WAHOOKA.S02") == g.wahooka12 && Read(prepared / "PATCH" / "DOMBUR.S10") == g.dombur12);
    CHECK(!fs::exists(prepared / "PATCH" / "SK_V12.EXE"));
    sk::IniFile manifest;
    CHECK(manifest.Load(prepared / "install.ini", nullptr));
    CHECK(manifest.Get("install", "version") == version && manifest.Get("install", "hd_from_cd") == "1" &&
          manifest.Get("install", "official_patch_added") == "0" && manifest.Get("install", "scripts_derived") == "WAHOOKA.S02|DOMBUR.S10" &&
          manifest.Get("install", "cd_from_image") == (image ? "1" : "0"));
    const sk::InstallCheck installed = sk::ValidateInstalled(prepared);
    CHECK(installed.ok && installed.version_id == version && !installed.hd_from_cd && installed.code_sha256 == Hash(kExe));
    CHECK(installed.exe == "CD/DATA/SK.EXE" && installed.run_as == "PATCH/SK_V12.EXE" && installed.scripts_derived.empty());
}

void TestDirectMedia(const Temp& temp) {
    const uint8_t block[] = {0x4b, 0x44, 0x22, 0x01};
    std::vector<uint8_t> window;
    CHECK(!sk::Inflate(block, sizeof block, 12, &window));
    window = {'a', 'b', 'c', 'd', 'e', 'f'};
    CHECK(sk::Inflate(block, sizeof block, 12, &window, {}, window.size()));
    CHECK(std::string(window.begin(), window.end()) == "abcdefabcdefabcdef");
    const auto folder = temp.Dir("direct");
    const auto disc = WholeDisc(kCdExe);
    WriteDiscs(folder, true, true, disc);
    const auto iso = Read(folder / "retail.iso");
    const auto bin = Read(folder / "retail.bin");
    const auto cue = Read(folder / "retail.cue");
    Write(folder / "iso.zip", MakeZip({{"CD/game.ISO", iso}}));
    Write(folder / "tracks.zip", MakeZip({{"copy/retail.CUE", cue}, {"copy/retail.BIN", bin}}));
    std::vector<std::pair<std::string, std::string>> entries;
    for (const auto& file : disc) entries.emplace_back("Stonekeep/" + file.path, file.content);
    Write(folder / "cd.zip", MakeZip(entries));
    const auto install = temp.Dir("complete");
    BuildGogRoot(install);
    entries.clear();
    for (const auto& file : fs::recursive_directory_iterator(install)) {
        if (file.is_regular_file()) entries.emplace_back("GOG/" + file.path().lexically_relative(install).generic_string(), Read(file.path()));
    }
    Write(folder / "install.zip", MakeZip(entries));
    auto repack = disc;
    repack.push_back({"MOVIES/FQUEEN6.MVE", "changed soundtrack"});
    WriteBytes(folder / "repack.iso", test_disc::Build(repack, false));
    const auto before = Snapshot(folder);
    for (const std::string name : {"retail.iso", "retail.bin", "retail.cue", "iso.zip", "tracks.zip", "cd.zip", "install.zip", "repack.iso"}) {
        fs::path temporary;
        const auto out = temp.Dir("direct-out-" + name);
        {
            const auto found = sk::DiscoverInstallations(folder / name);
            const auto ready = sk::ReadyCandidates(found);
            CHECK(ready.size() == 1);
            if (ready.size() != 1) continue;
            const auto& candidate = *ready.front();
            CHECK(candidate.media && SamePath(candidate.media->original, folder / name));
            if (candidate.media && candidate.media->temporary) temporary = *candidate.media->temporary;
            const std::string id = name == "install.zip" ? "t-gog" : name == "repack.iso" ? "t-repack" : "t-cd";
            CHECK(candidate.check.version_id == id);
            sk::ImportResult imported;
            const auto prepared = ImportTo(out, candidate, &imported);
            CHECK(imported.ok && sk::ValidateInstalled(prepared).version_id == id);
            if (id != "t-gog") CheckPreparedFromCd(prepared, kCdExe, id, true, name != "cd.zip");
            if (name == "iso.zip") {
                sk::ImportOptions options;
                options.media = candidate.media;
                options.source = candidate.root;
                options.disc = candidate.disc;
                options.cd_only = true;
                options.destination = folder;
                options.staging_root = out / "staging";
                CHECK(!sk::ImportGame(options, nullptr, nullptr).ok);
                options.destination = prepared;
                const auto original = Snapshot(prepared);
                CHECK(sk::ImportGame(options, nullptr, [] { return true; }).cancelled);
                CHECK(Snapshot(prepared) == original);
                std::error_code ec;
                const auto link = prepared / "savegame";
                fs::create_directory_symlink(folder, link, ec);
                if (!ec) {
                    CHECK(!sk::ImportGame(options, nullptr, nullptr).ok);
                    const auto root = fs::temp_directory_path();
                    const bool safe = fs::is_symlink(link, ec) && SamePath(link, folder) &&
                                      sk::IsSafeRemovalTarget(prepared, root) && sk::IsSafeRemovalTarget(link, root);
                    CHECK(safe && fs::remove(link, ec) && !ec);
                }
            }
        }
        if (!temporary.empty()) CHECK(!fs::exists(temporary));
    }
    CHECK(Snapshot(folder) == before);
    sk::DiscoveryOptions cancel;
    bool reading = false;
    cancel.progress = [&](const sk::DiscoveryProgress& p) { reading = p.current.filename() == "game.ISO"; };
    cancel.cancel = [&] { return reading; };
    const auto stopped = sk::DiscoverInstallations(folder / "iso.zip", cancel);
    CHECK(stopped.cancelled && stopped.candidates.empty());

    int count = 0;
    const auto reject = [&](const std::string& bytes) {
        const auto file = folder / ("invalid-" + std::to_string(++count) + ".zip");
        Write(file, bytes);
        const auto found = sk::DiscoverInstallations(file);
        CHECK(!bytes.empty() && sk::ReadyCandidates(found).empty() && !sk::DescribeNoInstallation(found).empty());
    };
    for (const char* path : {"../escape", "a\\..\\escape", "C:/escape", "a:NUL", "NUL.txt", "bad./file"})
        reject(MakeZip({{path, "test"}, {"game.iso", iso}}));
    reject(MakeZip({{"game.iso", iso}, {"GAME.ISO", iso}}));
    reject(MakeZip({{"disc.cue", cue}}));
    reject(MakeZip({{"GOG/SK.EXE", kExe}}));
    auto broken = Read(folder / "iso.zip");
    if (broken.size() > 64) broken[62] ^= 0x55;
    reject(broken);
    auto link = Read(folder / "iso.zip");
    const auto central = link.rfind("PK\x01\x02");
    CHECK(central != std::string::npos);
    if (central != std::string::npos) {
        auto absolute = link;
        absolute[30] = absolute[central + 46] = '/';
        reject(absolute);
        auto huge = link;
        huge[25] = huge[central + 27] = 0x70;
        reject(huge);
        link[central + 41] = static_cast<char>(0xa0);
        reject(link);
    }
    Write(folder / "orphan.cue", "FILE \"absent.bin\" BINARY\n");
    CHECK(Contains(sk::DescribeNoInstallation(sk::DiscoverInstallations(folder / "orphan.cue")), "absent.bin"));
    Write(folder / "traversal.cue", "FILE \"../direct/retail.bin\" BINARY\n");
    CHECK(sk::ReadyCandidates(sk::DiscoverInstallations(folder / "traversal.cue")).empty());
    WriteBytes(folder / "unknown.iso", test_disc::Build({{"SETUP/DATA1.CAB", "bad"}, {"SETUP/STONEKEEP.MSI", "bad"}}, false));
    CHECK(sk::ReadyCandidates(sk::DiscoverInstallations(folder / "unknown.iso")).empty());
}

// GOG.com installers read without running them: the files they would install are found as the installation they make.
void TestInnoInstallers(const Temp& temp) {
    const fs::path gog = temp.Dir("inno-gog-files");
    BuildGogRoot(gog);
    std::vector<test_inno::Entry> plain, galaxy;
    for (const auto& file : fs::recursive_directory_iterator(gog)) {
        if (!file.is_regular_file()) continue;
        std::string relative = file.path().lexically_relative(gog).generic_string();
        std::replace(relative.begin(), relative.end(), '/', '\\');
        plain.push_back({"{app}\\" + relative, Read(file.path())});
        galaxy.push_back({relative, Read(file.path())});
    }
    plain.push_back({"{app}\\DOSBOX\\DOSBox.exe", "not game data"});
    plain.push_back({"{tmp}\\helper.dll", "installer helper"});
    plain.push_back({"{app}\\..\\escaped.txt", "outside the installation"});
    plain.push_back({"{app}\\GOG.DLL", std::string("\xE8\x10\x00\x00\x00\xE9\xF0\xFF\xFF\xFF--\xE8\x01\x02\x03\x04", 17), true});
    galaxy.push_back({"__redist\\ISI\\scriptinterpreter.exe", "redistributable"});
    galaxy.push_back({"..\\escaped.txt", "outside the installation"});

    const fs::path folder = temp.Dir("inno");
    test_inno::Options parted;
    parted.galaxy = true;
    parted.slices = true;
    parted.part_size = 7;
    const test_inno::Installer split = test_inno::Build(galaxy, parted);
    Write(folder / "setup_stonekeep.exe", split.exe);
    Write(folder / "setup_stonekeep-1.bin", split.slice);
    test_inno::Options solid;
    solid.solid = true;
    const test_inno::Installer single = test_inno::Build(plain, solid);
    Write(folder / "single" / "SETUP.EXE", single.exe);
    WriteBytes(folder / "gog.iso", test_disc::Build({{"SETUP_ST.EXE", split.exe}, {"SETUP_ST.BIN", split.slice}}, false));
    // The 2012 GOG.com release: a CD as a .gog image with its .inst cue sheet, inside an installer on a BIN/CUE. The CD
    // decides the release: the shipped one is GOG.com's 1.2 CD, and a retail CD packed the same way stays retail.
    const auto packed = [&folder](const std::string& name, const std::vector<test_disc::DiscFile>& disc) {
        const auto bytes = test_disc::Build(disc, true);
        const test_inno::Installer setup = test_inno::Build(
            {{"{app}\\CONFIG", "config"},
             {"{app}\\STONKEEP.GOG", std::string(bytes.begin(), bytes.end())},
             {"{app}\\STONKEEP.INST", "FILE \"STONKEEP.gog\" BINARY\r\nTRACK 01 MODE1/2352\r\nINDEX 01 00:00:00\r\n"}},
            {});
        WriteBytes(folder / (name + ".bin"), test_disc::Build({{"SETUP.EXE", setup.exe}}, true));
        Write(folder / (name + ".cue"), "FILE \"" + name + ".bin\" BINARY\r\n  TRACK 01 MODE1/2352\r\n    INDEX 01 00:00:00\r\n");
    };
    packed("ik", WholeDisc(kCdExe));
    packed("ik-gog", {{"DATA/MASTER", kGogMaster},
                      {"DATA/VOICES", "voices of the disc"},
                      {"DATA/SK.EXE", kExe},
                      {"DATA/GROUP01", Group01()},
                      {"DATA/GROUP02", Group02(g.wahooka12)},
                      {"DATA/GROUP24", Group24(g.dombur12)},
                      {"MOVIES/IPLOGOH.MVE", "movie"},
                      {"IDATA/README.TXT", "installer data"}});
    std::map<std::string, std::map<std::string, std::string>> prepared_files;
    const auto before = Snapshot(folder);

    struct Case {
        fs::path selection;
        std::string edition;
        bool cd_only;
    };
    for (const Case& item : {Case{folder / "setup_stonekeep.exe", "t-gog", false}, Case{folder / "single" / "SETUP.EXE", "t-gog", false},
                             Case{folder / "single", "t-gog", false}, Case{folder / "gog.iso", "t-gog", false},
                             Case{folder / "ik.bin", "t-cd", true}, Case{folder / "ik.cue", "t-cd", true},
                             Case{folder / "ik-gog.bin", "t-gog", true}, Case{folder / "ik-gog.cue", "t-gog", true}}) {
        fs::path temporary;
        {
            const sk::DiscoveryResult found = sk::DiscoverInstallations(item.selection);
            const auto ready = sk::ReadyCandidates(found);
            CHECK(ready.size() == 1);
            if (ready.size() != 1) {
                std::printf("  %s: %s\n", sk::PathToUtf8(item.selection).c_str(), sk::DescribeNoInstallation(found).c_str());
                continue;
            }
            const sk::Candidate& candidate = *ready.front();
            CHECK(candidate.check.version_id == item.edition && candidate.cd_only == item.cd_only);
            CHECK(candidate.media && SamePath(candidate.media->original, item.selection) && candidate.media->temporary);
            if (!candidate.media || !candidate.media->temporary) continue;
            temporary = *candidate.media->temporary;
            const std::string location = sk::CandidateLocation(candidate);
            CHECK(location.rfind(sk::PathToUtf8(candidate.media->original), 0) == 0 && !Contains(location, sk::PathToUtf8(temporary)));
            CHECK(!fs::exists(temporary.parent_path() / "escaped.txt") && !fs::exists(temporary / "escaped.txt"));
            for (const auto& file : fs::recursive_directory_iterator(temporary)) {
                const std::string name = sk::PathToUtf8(file.path().filename());
                CHECK(name != "DOSBox.exe" && name != "helper.dll" && name != "scriptinterpreter.exe" && name != "escaped.txt");
                if (name == "GOG.DLL") CHECK(Read(file.path()) == plain[plain.size() - 1].content);
            }
            sk::ImportResult imported;
            const fs::path prepared = ImportTo(temp.Dir("inno-out-" + sk::PathToUtf8(item.selection.filename())), candidate, &imported);
            CHECK(imported.ok && sk::ValidateInstalled(prepared).version_id == item.edition);
            if (!item.cd_only) CHECK(Read(prepared / "SK.EXE") == kExe && Read(prepared / "CD" / "DATA" / "VOICES") == "voices");
            if (!item.cd_only) continue;
            for (const auto& file : fs::recursive_directory_iterator(prepared))
                if (file.is_regular_file() && file.path().filename() != "install.ini")
                    prepared_files[sk::PathToUtf8(item.selection.filename())]
                                  [file.path().lexically_relative(prepared).generic_string()] = Read(file.path());
        }
        CHECK(!temporary.empty() && !fs::exists(temporary));
    }
    CHECK(Snapshot(folder) == before);  // the installers were only read
    for (const char* name : {"ik", "ik-gog"}) {
        const std::string image = name;
        CHECK(!prepared_files[image + ".bin"].empty() && prepared_files[image + ".bin"] == prepared_files[image + ".cue"]);
    }

    {   // cancelled while unpacking: nothing is offered and nothing stays behind
        sk::DiscoveryOptions options;
        fs::path seen;
        options.progress = [&](const sk::DiscoveryProgress& p) {
            if (p.total > 0) seen = p.current;
        };
        options.cancel = [&] { return !seen.empty(); };
        const auto stopped = sk::DiscoverInstallations(folder / "setup_stonekeep.exe", options);
        CHECK(stopped.cancelled && stopped.candidates.empty());
    }

    const fs::path bad = temp.Dir("inno-bad");
    const auto refused = [&](const fs::path& selection, const std::string& reason) {
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        const std::string text = sk::DescribeNoInstallation(found);
        CHECK(sk::ReadyCandidates(found).empty() && Contains(text, reason) && !Contains(text, "stonekeep-import-"));
        if (!Contains(text, reason)) std::printf("  %s: %s\n", sk::PathToUtf8(selection).c_str(), text.c_str());
    };
    Write(bad / "lonely" / "setup_stonekeep.exe", split.exe);
    refused(bad / "lonely" / "setup_stonekeep.exe", "setup_stonekeep-1.bin");
    std::string damaged = split.slice;
    damaged[split.first_chunk + 3] ^= 0x5a;
    Write(bad / "damaged" / "setup_stonekeep.exe", split.exe);
    Write(bad / "damaged" / "setup_stonekeep-1.bin", damaged);
    refused(bad / "damaged" / "setup_stonekeep.exe", "damaged");
    test_inno::Options locked;
    locked.encrypted = true;
    Write(bad / "locked.exe", test_inno::Build(plain, locked).exe);
    refused(bad / "locked.exe", "password protected");
    Write(bad / "notes.exe", "MZ this is some other program");
    refused(bad / "notes.exe", "This program is not a Stonekeep installer");
    Write(bad / "empty.exe", test_inno::Build({{"{app}\\README.TXT", "no game"}}, {}).exe);
    refused(bad / "empty.exe", "The installer does not contain Stonekeep.");
    Write(bad / "twice.exe", test_inno::Build({{"{app}\\SK.EXE", "one"}, {"{app}\\sk.exe", "two"}}, {}).exe);
    refused(bad / "twice.exe", "several versions");
    WriteBytes(bad / "nothing.iso", test_disc::Build({{"README.TXT", "no game"}}, false));
    refused(bad / "nothing.iso", "This image does not contain a Stonekeep CD or installer.");
}

void TestCdAlone(const Temp& temp) {
    for (const char* layout : {"iso", "bincue", "folder"}) {
        const std::string name = layout;
        const bool image = name != "folder";
        const fs::path selection = temp.Dir("cd-alone-" + name);
        if (image) {
            WriteDiscs(selection, name == "iso", name == "bincue", WholeDisc(kCdExe));
        } else {
            for (const test_disc::DiscFile& file : WholeDisc(kCdExe)) Write(selection / "STONEKEEP" / file.path, file.content);
        }
        const auto before = Snapshot(selection);
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        CHECK(found.candidates.size() == 1);
        if (found.candidates.size() != 1) continue;
        const sk::Candidate& candidate = found.candidates.front();
        CHECK(candidate.cd_only && candidate.state == sk::CandidateState::kReady && candidate.reason.empty());
        CHECK(image ? SamePath(candidate.root.parent_path(), selection) && !candidate.disc.empty() : SamePath(candidate.root, selection / "STONEKEEP"));
        const sk::InstallCheck& check = candidate.check;
        CHECK(check.version_id == "t-cd" && check.hd_from_cd && check.cd_from_image == image && !check.patch_needed);
        CHECK(check.exe == "CD/DATA/SK.EXE" && check.exe_sha256 == Hash(kCdExe) && check.scripts_derived == kBothDerived);
        sk::ImportResult result;
        const fs::path prepared = ImportTo(temp.Dir("cd-alone-" + name + "-out"), candidate, &result);
        CHECK(result.ok && result.hd_from_cd && !result.patch_applied && result.cd_extracted == image);
        CheckPreparedFromCd(prepared, kCdExe, "t-cd", true, image);
        CHECK(before == Snapshot(selection));  // the CD was only read
    }

    {   // the installer of a release that turns the captions off writes #caption_on_
        const fs::path selection = temp.Dir("cd-alone-nocaptions");
        WriteDiscs(selection, true, false, WholeDisc(kCdExeNoCaptions));
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        CHECK(found.candidates.size() == 1 && found.candidates.front().check.version_id == "t-cd-nocaptions");
        if (found.candidates.size() == 1) {
            sk::ImportResult result;
            const fs::path prepared = ImportTo(temp.Dir("cd-alone-nocaptions-out"), found.candidates.front(), &result);
            CHECK(result.ok);
            CheckPreparedFromCd(prepared, kCdExeNoCaptions, "t-cd-nocaptions", false, true);
        }
    }

    {   // an installation beside its CD stays the installation; the CD is offered alone only when asked for
        const fs::path selection = temp.Dir("cd-alone-with-install");
        BuildRetailRoot(selection / "install");
        WriteDiscs(selection, true, true);
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        CHECK(found.candidates.size() == 1 && Find(found, selection / "install") && !found.candidates.front().cd_only);
        sk::DiscoveryOptions options;
        options.cd_alone = true;
        const sk::DiscoveryResult alone = sk::DiscoverInstallations(selection, options);
        CHECK(alone.candidates.size() == 2 &&
              std::count_if(alone.candidates.begin(), alone.candidates.end(), [](const sk::Candidate& c) { return c.cd_only; }) == 1);
    }

    {   // a group the CD holds damaged stops the import before anything is written, and an earlier import stays as it was
        const fs::path selection = temp.Dir("cd-alone-damaged");
        const fs::path out = temp.Dir("cd-alone-damaged-out");
        WriteDiscs(selection, true, false, WholeDisc(kCdExe));
        const sk::DiscoveryResult good = sk::DiscoverInstallations(selection);
        CHECK(good.candidates.size() == 1);
        if (good.candidates.size() != 1) return;
        sk::ImportResult first;
        const fs::path prepared = ImportTo(out, good.candidates.front(), &first);
        CHECK(first.ok);
        const auto imported = Snapshot(prepared);
        std::string broken = Group01();
        broken[0] = '\xff';
        broken[1] = '\x7f';
        WriteDiscs(selection, true, false, WholeDisc(kCdExe, broken));
        const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
        CHECK(found.candidates.size() == 1 && found.candidates.front().state != sk::CandidateState::kReady);
        CHECK(sk::ReadyCandidates(found).empty());
        sk::ImportResult second;
        ImportTo(out, good.candidates.front(), &second);
        CHECK(!second.ok && Contains(second.error, "GROUP01"));
        CHECK(Snapshot(prepared) == imported);
        std::error_code ec;
        size_t staged = 0;
        for (fs::directory_iterator it(out / "staging", ec), end; !ec && it != end; it.increment(ec)) ++staged;
        CHECK(staged == 0);
    }
}

// A release whose files are the same on GOG.com and on its original CD is named after where they are: by itself a CD is the
// original one, beside GOG.com's own files it is GOG.com's. INSTALL.EXE only points to the CD: it is never run.
void TestOriginalCdName(const Temp& temp) {
    const fs::path selection = temp.Dir("original-cd");
    const fs::path cd = selection / "CDROM";
    for (const test_disc::DiscFile& file : WholeDisc(kCdExe)) Write(cd / file.path, file.content);
    Write(cd / "INSTALL.EXE", "MZ a DOS installer");
    const auto before = Snapshot(selection);
    const auto only = [](const sk::DiscoveryResult& found) { return found.candidates.size() == 1 && found.error.empty() ? &found.candidates.front() : nullptr; };

    const sk::DiscoveryResult from_installer = sk::DiscoverInstallations(cd / "INSTALL.EXE"), from_folder = sk::DiscoverInstallations(cd);
    const sk::Candidate *a = only(from_installer), *b = only(from_folder);
    CHECK(a && b && SamePath(from_installer.selected, cd / "INSTALL.EXE"));
    if (!a || !b) return;
    CHECK(a->state == sk::CandidateState::kReady && a->cd_only && SamePath(a->root, b->root) && a->check.version_id == "t-cd");
    for (const sk::Candidate* candidate : {a, b})
        CHECK(candidate->check.original_cd && candidate->check.version_name == "Test original CD v1.05" && sk::ShownEdition(candidate->check) == "Test original CD" &&
              candidate->check.edition == "Original CD");

    const fs::path out = temp.Dir("original-cd-out");
    sk::ImportResult result;
    const fs::path prepared = ImportTo(out, *a, &result);
    CHECK(result.ok && result.version_id == "t-cd" && result.version_name == "Test original CD v1.05");
    CHECK(Snapshot(selection) == before);
    sk::IniFile manifest;
    CHECK(manifest.Load(prepared / "install.ini", nullptr) && manifest.Get("install", "original_cd") == "1");
    sk::InstallCheck installed = sk::ValidateInstalled(prepared);
    CHECK(installed.ok && installed.version_id == "t-cd" && installed.version_name == "Test original CD v1.05" && installed.edition == "Original CD");
    // As 0.1.2 left it: the CD alone is all its manifest says.
    manifest.Remove("install", "original_cd");
    CHECK(manifest.Save(prepared / "install.ini", nullptr));
    CHECK(sk::ValidateInstalled(prepared).version_name == "Test original CD v1.05");
    manifest.Set("install", "hd_from_cd", "0");
    CHECK(manifest.Save(prepared / "install.ini", nullptr));
    CHECK(sk::ValidateInstalled(prepared).version_name == "Test CD alone v1.05");

    for (const char* marker : {"goggame-1207658671.info", "GOGLOG.INI", "gog.ico"}) {
        Write(selection / marker, "GOG.com's");
        sk::DiscoveryOptions options;
        options.cd_alone = true;
        const sk::DiscoveryResult found = sk::DiscoverInstallations(cd, options);
        CHECK(!found.candidates.empty());
        for (const sk::Candidate& candidate : found.candidates)
            CHECK(!candidate.check.original_cd && candidate.check.version_name == "Test CD alone v1.05" && candidate.check.edition == "Test shop");
        if (!found.candidates.empty()) {
            const fs::path again = ImportTo(out, found.candidates.front(), &result);
            CHECK(result.ok && sk::ValidateInstalled(again).version_name == "Test CD alone v1.05");
        }
        std::error_code ec;
        fs::remove(selection / marker, ec);
    }

    // An installer without a whole CD beside it is refused as before, whatever its name.
    std::error_code ec;
    fs::remove(cd / "DATA" / "MASTER", ec);
    CHECK(sk::DiscoverInstallations(cd / "INSTALL.EXE").error.rfind("This program is not a Stonekeep installer", 0) == 0);
    Write(cd / "DATA" / "MASTER", kRetailMaster);
    Write(cd / "DATA" / "SK.EXE", "MZ an executable no release has");
    const sk::DiscoveryResult unknown = sk::DiscoverInstallations(cd / "INSTALL.EXE");
    CHECK(sk::ReadyCandidates(unknown).empty() && unknown.candidates.size() == 1);
}

// Importing again over a prepared install keeps its saves and its CONFIG, as for every other edition.
void TestReimportKeepsSaves(const Temp& temp) {
    const fs::path selection = temp.Dir("reimport");
    BuildRetailRoot(selection / "install");
    WriteDiscs(selection, true, false);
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

void BuildOwnExeRoot(const fs::path& root, const std::string& exe, const std::string& master, const std::string& group24) {
    Write(root / "CONFIG", "config");
    Write(root / "DATA" / "GROUP01", "group01");
    Write(root / "DATA" / "GROUP24", group24);
    Write(root / "CD" / "DATA" / "SK.EXE", exe);
    Write(root / "CD" / "DATA" / "MASTER", master);
    Write(root / "CD" / "DATA" / "VOICES", "voices");
    Write(root / "CD" / "DATA" / "GROUP02", Group02(g.wahooka12));
    Write(root / "CD" / "DATA" / "GROUP24", Group24(g.dombur12));
    Write(root / "CD" / "MOVIES" / "IPLOGOH.MVE", "movie");
}

std::string InstallerOf(const fs::path& root) {
    std::vector<test_inno::Entry> entries;
    for (const auto& file : fs::recursive_directory_iterator(root)) {
        if (!file.is_regular_file()) continue;
        std::string relative = file.path().lexically_relative(root).generic_string();
        std::replace(relative.begin(), relative.end(), '/', '\\');
        entries.push_back({"{app}\\" + relative, Read(file.path())});
    }
    test_inno::Options solid;
    solid.solid = true;
    return test_inno::Build(entries, solid).exe;
}

// What the launcher keeps after a search: copies of the ready candidates, while the search result itself is gone.
std::vector<sk::Candidate> Offer(const fs::path& selection) {
    std::vector<sk::Candidate> offered;
    const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
    for (const sk::Candidate* candidate : sk::ReadyCandidates(found)) offered.push_back(*candidate);
    return offered;
}

const sk::Candidate* WithEdition(const std::vector<sk::Candidate>& offered, const std::string& id) {
    for (const sk::Candidate& candidate : offered)
        if (candidate.check.version_id == id) return &candidate;
    return nullptr;
}

sk::ImportOptions OptionsFor(const fs::path& out, const std::string& folder, const sk::Candidate& candidate) {
    sk::ImportOptions options;
    options.media = candidate.media;
    options.source = candidate.root;
    options.cd_root = candidate.cd_root;
    options.disc = candidate.disc;
    options.patch = candidate.patch;
    options.cd_only = candidate.cd_only;
    options.destination = out / "prepared" / folder;
    options.staging_root = out / "staging";
    options.rename_attempts = 3;
    options.rename_pause_ms = 0;
    return options;
}

std::error_code BusyError() {
#ifdef _WIN32
    return std::error_code(5, std::system_category());
#else
    return std::make_error_code(std::errc::device_or_resource_busy);
#endif
}

size_t EntriesIn(const fs::path& folder) {
    std::error_code ec;
    size_t count = 0;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) ++count;
    return count;
}

// Nothing may hold a handle inside an installed folder: Windows refuses to rename a folder that has one open.
bool CanBeRenamed(const fs::path& folder) {
    fs::path moved = folder;
    moved += ".probe";
    std::error_code ec;
    fs::rename(folder, moved, ec);
    if (ec) return false;
    fs::rename(moved, folder, ec);
    return !ec;
}

bool ImportLockGone(const fs::path& destination) {
    std::error_code ec;
    return !fs::exists(destination.parent_path() / "import.lock", ec);
}

bool Settled(const fs::path& out, const fs::path& destination) {
    fs::path backup = destination;
    backup += ".old";
    return EntriesIn(out / "staging") == 0 && !fs::exists(backup) && CanBeRenamed(destination) && ImportLockGone(destination);
}

// The launcher's own sequence: a first import, then a search of a disc with four installers whose candidates stay offered
// while the editions are imported one after another, an installed one again included, in one process.
void TestConsecutiveImports(const Temp& temp) {
    const fs::path media = temp.Dir("txn-media");
    const fs::path gog = temp.Dir("txn-gog");
    BuildGogRoot(gog);
    const fs::path french = temp.Dir("txn-fr");
    BuildOwnExeRoot(french, kFrenchExe, kFrenchMaster, kFrenchGroup24);
    const fs::path brazilian = temp.Dir("txn-ptbr");
    BuildOwnExeRoot(brazilian, kBrazilianExe, kBrazilianMaster, kBrazilianGroup24);
    const fs::path german = temp.Dir("txn-de");
    BuildOwnExeRoot(german, kGermanExe, kGermanMaster, kGermanGroup24);
    Write(media / "single" / "SETUP.EXE", InstallerOf(gog));
    WriteBytes(media / "four.iso", test_disc::Build({{"SETUP_EN.EXE", InstallerOf(gog)}, {"SETUP_FR.EXE", InstallerOf(french)},
                                                      {"SETUP_PT.EXE", InstallerOf(brazilian)}, {"SETUP_DE.EXE", InstallerOf(german)}},
                                                     false));
    const auto before = Snapshot(media);
    const fs::path out = temp.Dir("txn-out");
    const fs::path english = out / "prepared" / "t-gog";

    {
        const std::vector<sk::Candidate> offered = Offer(media / "single");
        const sk::Candidate* candidate = WithEdition(offered, "t-gog");
        CHECK(offered.size() == 1 && candidate);
        if (!candidate) return;
        CHECK(sk::ImportGame(OptionsFor(out, "t-gog", *candidate), nullptr, nullptr).ok);
    }
    CHECK(Settled(out, english) && sk::ValidateInstalled(english).version_id == "t-gog");
    Write(english / "savegame" / "GAME01" / "SAVE", "progress in the installed edition");
    Write(english / "CONFIG", "settings of the player");

    std::vector<sk::Candidate> offered = Offer(media / "four.iso");
    CHECK(offered.size() == 4);
    for (const char* id : {"t-gog", "t-fr", "t-ptbr", "t-de"}) CHECK(WithEdition(offered, id));
    for (const char* id : {"t-gog", "t-fr", "t-ptbr", "t-de", "t-gog"}) {
        const sk::Candidate* candidate = WithEdition(offered, id);
        if (!candidate) continue;
        const fs::path destination = out / "prepared" / id;
        const bool installed = fs::exists(destination);
        const sk::ImportResult result = sk::ImportGame(OptionsFor(out, id, *candidate), nullptr, nullptr);
        CHECK(result.ok && result.transaction.empty());
        if (!result.ok) std::printf("  %s (installed: %d): %s | %s\n", id, installed ? 1 : 0, result.error.c_str(), result.transaction.c_str());
        CHECK(sk::ValidateInstalled(destination).version_id == id && Settled(out, destination));
        CHECK(std::string(id) == "t-gog" ? Read(english / "savegame" / "GAME01" / "SAVE") == "progress in the installed edition" &&
                                               Read(english / "CONFIG") == "settings of the player"
                                         : !fs::exists(destination / "savegame"));
    }
    for (const sk::Candidate& candidate : offered) {
        CHECK(candidate.media && candidate.media->temporary);
        if (candidate.media && candidate.media->temporary) CHECK(fs::exists(*candidate.media->temporary));
    }
    offered.clear();
    CHECK(Snapshot(media) == before);
}

// A swap of the installation that fails at either rename, for a busy file or for good, leaves the previous installation
// exactly as it was, and an interrupted one is finished by the next import.
void TestSwapFailures(const Temp& temp) {
    const fs::path selection = temp.Dir("swap");
    BuildRetailRoot(selection / "install");
    WriteDiscs(selection, true, false);
    const sk::DiscoveryResult found = sk::DiscoverInstallations(selection);
    const sk::Candidate* candidate = Find(found, selection / "install");
    CHECK(candidate && candidate->state == sk::CandidateState::kReady);
    if (!candidate) return;
    const fs::path out = temp.Dir("swap-out");
    const sk::ImportOptions options = OptionsFor(out, "t-retail", *candidate);
    const fs::path destination = options.destination;
    fs::path backup = destination;
    backup += ".old";
    CHECK(sk::ImportGame(options, nullptr, nullptr).ok);
    Write(destination / "savegame" / "GAME01" / "SAVE", "progress");
    Write(destination / "CONFIG", "settings");
    auto before = Snapshot(destination);

    int calls = 0;
    const auto is_backup = [&](const fs::path&, const fs::path& to) { return to.filename() == backup.filename(); };
    const auto is_restore = [&](const fs::path& from, const fs::path& to) {
        return from.filename() == backup.filename() && to.filename() == destination.filename();
    };
    const auto is_commit = [&](const fs::path& from, const fs::path& to) {
        return to.filename() == destination.filename() && from.filename() != backup.filename();
    };
    const auto swap = [&](std::function<bool(const fs::path&, const fs::path&)> refuse, std::error_code error) {
        calls = 0;
        sk::ImportOptions attempt = options;
        attempt.rename = [&, refuse, error](const fs::path& from, const fs::path& to) {
            ++calls;
            if (refuse(from, to)) return error;
            std::error_code ec;
            fs::rename(from, to, ec);
            return ec;
        };
        return sk::ImportGame(attempt, nullptr, nullptr);
    };

    {   // the existing installation cannot be moved aside: it was never touched
        const sk::ImportResult result = swap(is_backup, BusyError());
        CHECK(!result.ok && calls == options.rename_attempts);
        CHECK(Contains(result.error, "cannot replace the existing installation") && Contains(result.error, "Your current installation was kept"));
        CHECK(Contains(result.transaction, "step=backup") && Contains(result.transaction, "operation=rename") &&
              Contains(result.transaction, "native_error=") && Contains(result.transaction, "from=") && Contains(result.transaction, "to="));
        CHECK(!Contains(result.error, "install-") && Snapshot(destination) == before && Settled(out, destination));
    }
    {   // the new one cannot be put in place: the old one comes back
        const sk::ImportResult result = swap(is_commit, BusyError());
        CHECK(!result.ok && calls == 1 + options.rename_attempts + 1);
        CHECK(Contains(result.error, "cannot commit the installation") && Contains(result.error, "Your current installation was kept"));
        CHECK(Contains(result.transaction, "step=commit") && Contains(result.transaction, "rollback=restored") &&
              Contains(result.transaction, "previous=kept"));
        CHECK(Snapshot(destination) == before && Settled(out, destination));
    }
    {   // an error that is not a busy file is not retried
        const sk::ImportResult result = swap(is_commit, std::make_error_code(std::errc::invalid_argument));
        CHECK(!result.ok && calls == 3 && Contains(result.transaction, "attempts=1") && Contains(result.transaction, "rollback=restored"));
        CHECK(Snapshot(destination) == before && Settled(out, destination));
    }
    {   // a file a scanner holds for a moment: retried, then the import completes with the player's data
        int refused = 0;
        const sk::ImportResult result = swap([&](const fs::path& from, const fs::path& to) { return is_commit(from, to) && refused++ < 2; }, BusyError());
        CHECK(result.ok && result.transaction.empty() && calls == 1 + 3 && refused == 3);
        CHECK(Read(destination / "savegame" / "GAME01" / "SAVE") == "progress" && Read(destination / "CONFIG") == "settings");
        CHECK(sk::ValidateInstalled(destination).ok && Settled(out, destination));
        before = Snapshot(destination);
    }
    {   // the old one cannot be put back either: it stays in .old, and the next import finishes the job
        const sk::ImportResult result = swap([&](const fs::path& from, const fs::path& to) { return is_commit(from, to) || is_restore(from, to); }, BusyError());
        CHECK(!result.ok && Contains(result.error, "ending in .old") && Contains(result.transaction, "rollback=failed") &&
              Contains(result.transaction, "previous=kept-in-backup"));
        CHECK(!fs::exists(destination) && Snapshot(backup) == before && EntriesIn(out / "staging") == 0);
        const sk::ImportResult next = sk::ImportGame(options, nullptr, nullptr);
        CHECK(next.ok && !fs::exists(backup) && Settled(out, destination));
        CHECK(Read(destination / "savegame" / "GAME01" / "SAVE") == "progress" && Read(destination / "CONFIG") == "settings");
    }
    {   // a backup an earlier import could not delete is removed by the next one
        Write(backup / "left-over", "the previous generation");
        const sk::ImportResult result = sk::ImportGame(options, nullptr, nullptr);
        CHECK(result.ok && !fs::exists(backup) && Settled(out, destination));
        CHECK(Read(destination / "savegame" / "GAME01" / "SAVE") == "progress");
    }
    {   // a backup is kept while the installation beside it cannot be verified
        const std::string manifest = Read(destination / "install.ini");
        Write(destination / "install.ini", "[install]\nversion=another\n");
        Write(backup / "left-over", "the previous generation");
        const sk::ImportResult result = sk::ImportGame(options, nullptr, nullptr);
        CHECK(!result.ok && Contains(result.transaction, "step=cleanup") && Contains(result.error, "ending in .old"));
        CHECK(Read(backup / "left-over") == "the previous generation" && EntriesIn(out / "staging") == 0);
        Write(destination / "install.ini", manifest);
        CHECK(sk::ImportGame(options, nullptr, nullptr).ok && !fs::exists(backup) && Settled(out, destination));
    }
#ifdef _WIN32
    {   // a file another program holds open inside the installation blocks the rename on Windows
        before = Snapshot(destination);
        std::ifstream held(destination / "CONFIG", std::ios::binary);
        CHECK(held.is_open());
        sk::ImportOptions blocked = options;
        blocked.rename_attempts = 2;
        const sk::ImportResult result = sk::ImportGame(blocked, nullptr, nullptr);
        held.close();
        CHECK(!result.ok && Contains(result.transaction, "step=backup") && Contains(result.transaction, "native_error="));
        CHECK(Snapshot(destination) == before && Settled(out, destination));
        CHECK(sk::ImportGame(options, nullptr, nullptr).ok && Settled(out, destination));
    }
#endif
}

// A process of its own, started from this executable.
class ChildProcess {
public:
    explicit ChildProcess(const std::vector<std::string>& arguments) {
#ifdef _WIN32
        std::wstring module(32768, L'\0');
        module.resize(GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size())));
        std::wstring command = L"\"" + module + L"\"";
        for (const std::string& argument : arguments) command += L" \"" + sk::PathFromUtf8(argument).wstring() + L"\"";
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        if (CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) {
            process_ = process.hProcess;
            CloseHandle(process.hThread);
        }
#else
        pid_ = fork();
        if (pid_ == 0) {
            std::vector<char*> argv{const_cast<char*>("stonekeep-retail-tests")};
            for (const std::string& argument : arguments) argv.push_back(const_cast<char*>(argument.c_str()));
            argv.push_back(nullptr);
            execv("/proc/self/exe", argv.data());
            _exit(127);
        }
#endif
    }
    // The exit code, or -1 when the process is still running after the limit.
    int Wait(int milliseconds) {
#ifdef _WIN32
        if (!process_ || WaitForSingleObject(process_, static_cast<DWORD>(milliseconds)) != WAIT_OBJECT_0) return -1;
        DWORD code = 0;
        GetExitCodeProcess(process_, &code);
        CloseHandle(process_);
        process_ = nullptr;
        return static_cast<int>(code);
#else
        for (int waited = 0; pid_ > 0 && waited <= milliseconds; waited += 10) {
            int status = 0;
            if (waitpid(pid_, &status, WNOHANG) == pid_) {
                pid_ = -1;
                return WIFEXITED(status) ? WEXITSTATUS(status) : -2;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return -1;
#endif
    }
    void Kill() {
#ifdef _WIN32
        if (process_) {
            TerminateProcess(process_, 1);
            WaitForSingleObject(process_, 10000);
            CloseHandle(process_);
            process_ = nullptr;
        }
#else
        if (pid_ > 0) {
            kill(pid_, SIGKILL);
            waitpid(pid_, nullptr, 0);
            pid_ = -1;
        }
#endif
    }
    ~ChildProcess() { Kill(); }
    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;

private:
#ifdef _WIN32
    HANDLE process_ = nullptr;
#else
    pid_t pid_ = -1;
#endif
};

// The processes agree through files: each side waits for the other's file, with a limit.
bool WaitForFile(const fs::path& path, int milliseconds = 60000) {
    std::error_code ec;
    for (int waited = 0; waited <= milliseconds; waited += 5) {
        if (fs::exists(path, ec)) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

// An import that stops, with the installation moved aside and the new one staged, until the parent lets it commit.
int RunPausedImport(char** arguments) {
    const fs::path selection = sk::PathFromUtf8(arguments[0]);
    const std::string edition = arguments[1];
    const fs::path out = sk::PathFromUtf8(arguments[2]);
    const fs::path ready = sk::PathFromUtf8(arguments[3]);
    const fs::path go = sk::PathFromUtf8(arguments[4]);
    const std::vector<sk::Candidate> offered = Offer(selection);
    const sk::Candidate* candidate = WithEdition(offered, edition);
    if (!candidate) return 20;
    sk::ImportOptions options = OptionsFor(out, edition, *candidate);
    const fs::path destination = options.destination;
    options.rename = [&](const fs::path& from, const fs::path& to) {
        if (to.filename() == destination.filename() && from.filename().string().rfind("install-", 0) == 0) {
            std::ofstream(ready).put('x');
            if (!WaitForFile(go)) return std::make_error_code(std::errc::timed_out);
        }
        std::error_code ec;
        fs::rename(from, to, ec);
        return ec;
    };
    return sk::ImportGame(options, nullptr, nullptr).ok ? 0 : 21;
}

class LockGate {
public:
    void Open() {
        {
            std::lock_guard<std::mutex> guard(mutex_);
            open_ = true;
        }
        changed_.notify_all();
    }
    bool Wait() {
        std::unique_lock<std::mutex> guard(mutex_);
        return changed_.wait_for(guard, std::chrono::seconds(20), [&] { return open_; });
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    bool open_ = false;
};

std::set<std::string> NamesIn(const fs::path& folder) {
    std::set<std::string> names;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) names.insert(it->path().filename().string());
    return names;
}

// The lock is a file only its holder removes: whoever opened it before the removal never shares a path with a later holder.
void TestFileLock(const Temp& temp) {
    const fs::path path = temp.Dir("file-lock") / "prepared" / "import.lock";
    {
        sk::FileLock first(path);
        sk::FileLock second(path);
        CHECK(first.held() && !second.held() && second.busy());
    }
    std::error_code ec;
    CHECK(!fs::exists(path, ec));

    LockGate a_held, a_release, a_released, b_opened, b_resume, b_done, c_held, c_release;
    bool a_ok = false, b_ok = true, c_ok = false;
    std::atomic<int> opens{0};
    std::thread a([&] {
        {
            sk::FileLock lock(path);
            a_ok = lock.held();
            a_held.Open();
            a_release.Wait();
        }
        a_released.Open();
    });
    CHECK(a_held.Wait());
    std::thread b([&] {
        sk::FileLock lock(path, [&] {
            if (opens++ == 0) {
                b_opened.Open();
                b_resume.Wait();
            }
        });
        b_ok = lock.held();
        b_done.Open();
        c_release.Wait();
    });
    CHECK(b_opened.Wait());
    a_release.Open();
    CHECK(a_released.Wait());
    std::thread c([&] {
        sk::FileLock lock(path);
        c_ok = lock.held();
        c_held.Open();
        b_resume.Open();
        b_done.Wait();
        c_release.Open();
    });
    c.join();
    a.join();
    b.join();
    CHECK(a_ok && c_ok && !b_ok);
    {
        sk::FileLock later(path);
        CHECK(later.held());
    }
    CHECK(!fs::exists(path, ec));
}

// Two processes import into one prepared folder: the second is refused before it touches anything, an interrupted
// import is settled only when nobody holds the lock, and the player's saves and the previous installation survive.
void TestImportLock(const Temp& temp) {
    const fs::path selection = temp.Dir("lock-selection");
    BuildRetailRoot(selection / "install");
    WriteDiscs(selection, true, false);
    const fs::path gog = temp.Dir("lock-gog");
    BuildGogRoot(gog);
    const std::vector<sk::Candidate> retail = Offer(selection);
    const std::vector<sk::Candidate> english = Offer(gog);
    const sk::Candidate* candidate = WithEdition(retail, "t-retail");
    const sk::Candidate* other = WithEdition(english, "t-gog");
    CHECK(candidate && other);
    if (!candidate || !other) return;
    const fs::path out = temp.Dir("lock-out");
    const sk::ImportOptions options = OptionsFor(out, "t-retail", *candidate);
    const sk::ImportOptions other_options = OptionsFor(out, "t-gog", *other);
    const fs::path destination = options.destination;
    const fs::path prepared = destination.parent_path();
    fs::path backup = destination;
    backup += ".old";
    CHECK(sk::ImportGame(options, nullptr, nullptr).ok && Settled(out, destination));
    Write(destination / "savegame" / "GAME01" / "SAVE", "progress");
    Write(destination / "CONFIG", "settings");
    auto before = Snapshot(destination);
    const fs::path flags = temp.Dir("lock-flags");

    const auto pause = [&](int round, fs::path* go) {
        const fs::path ready = flags / ("ready" + std::to_string(round));
        *go = flags / ("go" + std::to_string(round));
        auto child = std::make_unique<ChildProcess>(std::vector<std::string>{
            "--import-paused", sk::PathToUtf8(selection), "t-retail", sk::PathToUtf8(out), sk::PathToUtf8(ready), sk::PathToUtf8(*go)});
        const bool paused = WaitForFile(ready);
        CHECK(paused);
        return child;
    };
    const auto lock_free = [&] {
        for (int waited = 0; waited < 10000; waited += 20) {
            if (sk::FileLock(prepared / "import.lock").held()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return false;
    };

    {   // paused between the two renames: the installation is in .old and nothing is at its place
        fs::path go;
        const auto child = pause(1, &go);
        const auto staged = Snapshot(out / "staging");
        const auto names = NamesIn(prepared);
        CHECK(!fs::exists(destination) && Snapshot(backup) == before && staged.size() > 0);

        const sk::ImportResult same = sk::ImportGame(options, nullptr, nullptr);
        CHECK(!same.ok && same.busy && Contains(same.error, "Another import or reinstallation is running"));
        const sk::ImportResult different = sk::ImportGame(other_options, nullptr, nullptr);
        CHECK(!different.ok && different.busy && !fs::exists(other_options.destination));
        CHECK(!fs::exists(destination) && Snapshot(backup) == before && Snapshot(out / "staging") == staged &&
              NamesIn(prepared) == names);

        Write(go, "go");
        CHECK(child->Wait(60000) == 0);
        CHECK(Settled(out, destination) && sk::ValidateInstalled(destination).version_id == "t-retail");
        CHECK(Read(destination / "savegame" / "GAME01" / "SAVE") == "progress" && Read(destination / "CONFIG") == "settings");
        CHECK(lock_free());
        before = Snapshot(destination);
    }
    {   // the other edition goes in once the lock is free
        CHECK(sk::ImportGame(other_options, nullptr, nullptr).ok && ImportLockGone(destination));
        CHECK(sk::ValidateInstalled(other_options.destination).version_id == "t-gog" && sk::ValidateInstalled(destination).ok);
    }
    {   // the process dies mid-transaction: the lock goes with it, and the next import settles .old and keeps the saves
        fs::path go;
        auto child = pause(2, &go);
        child->Kill();
        CHECK(lock_free() && ImportLockGone(destination));
        CHECK(!fs::exists(destination) && Snapshot(backup) == before && NamesIn(out / "staging").size() == 1);
        const sk::ImportResult next = sk::ImportGame(options, nullptr, nullptr);
        CHECK(next.ok && !next.busy && !fs::exists(backup) && ImportLockGone(destination));
        CHECK(sk::ValidateInstalled(destination).version_id == "t-retail");
        CHECK(Read(destination / "savegame" / "GAME01" / "SAVE") == "progress" && Read(destination / "CONFIG") == "settings");
        std::error_code ec;
        for (const std::string& name : NamesIn(out / "staging")) fs::remove_all(out / "staging" / name, ec);
        CHECK(Settled(out, destination));
    }
    {   // a game session in use refuses the import and changes nothing
        const auto installed = Snapshot(destination);
        sk::ImportOptions running = options;
        running.game_running = [] { return true; };
        const sk::ImportResult result = sk::ImportGame(running, nullptr, nullptr);
        CHECK(!result.ok && !result.busy && Contains(result.error, "The game is running"));
        CHECK(Snapshot(destination) == installed && Settled(out, destination));
    }
    {   // a lock that cannot be taken refuses it too
        const auto installed = Snapshot(destination);
        fs::create_directory(prepared / "import.lock");
        const sk::ImportResult result = sk::ImportGame(options, nullptr, nullptr);
        std::error_code ec;
        fs::remove(prepared / "import.lock", ec);
        CHECK(!result.ok && !result.busy && Contains(result.error, "lock could not be taken"));
        CHECK(Snapshot(destination) == installed && Settled(out, destination));
        CHECK(sk::ImportGame(options, nullptr, nullptr).ok && Settled(out, destination));
    }
}

// The "Preinstalled" ZIP: the installation and a CD folder as siblings, the CD itself an image the DOSBox configuration
// names. With the image the installation imports; without it, only the CD folder's placeholder, it is refused and says why.
void TestPreinstalledArchive(const Temp& temp) {
    const fs::path scratch = temp.Dir("zip-pre-scratch");
    const fs::path root = scratch / "C" / "STONEK";
    BuildRetailRoot(root);
    AddLoosePatch(root, temp.Dir("zip-pre-patch"));
    std::vector<std::pair<std::string, std::string>> install;
    for (const auto& file : fs::recursive_directory_iterator(root))
        if (file.is_regular_file()) install.emplace_back("C/STONEK/" + file.path().lexically_relative(root).generic_string(), Read(file.path()));
    const std::vector<uint8_t> disc = test_disc::Build(RetailDisc(), false);
    const std::string image(disc.begin(), disc.end());
    const auto archive = [&](const std::string& mount, const std::string& image_entry) {
        auto entries = install;
        entries.emplace_back("CD/cd.txt", "CD-ISO directory");
        entries.emplace_back("dosbox.play.conf", "[autoexec]\r\n@echo off\r\nmount C C\r\n" + mount + "\r\nC:\r\n");
        if (!image_entry.empty()) entries.emplace_back(image_entry, image);
        return MakeZip(entries);
    };
    const fs::path folder = temp.Dir("zip-pre");
    Write(folder / "complete.zip", archive("imgmount D \"CD\\Stonekeep.iso\" -t iso", "CD/Stonekeep.iso"));
    Write(folder / "cases.zip", archive("IMGMOUNT d CD/STONEKEEP.ISO -t iso", "cd/stonekeep.iso"));
    Write(folder / "missing.zip", archive("imgmount D \"CD\\Stonekeep.iso\" -t iso", ""));
    const auto before = Snapshot(folder);

    for (const char* name : {"complete.zip", "cases.zip"}) {
        const sk::DiscoveryResult found = sk::DiscoverInstallations(folder / name);
        const auto ready = sk::ReadyCandidates(found);
        CHECK(ready.size() == 1);
        if (ready.size() != 1) continue;
        CHECK(ready.front()->check.version_id == "t-retail" && ready.front()->check.cd_from_image && !ready.front()->disc.empty());
        sk::ImportResult result;
        const fs::path prepared = ImportTo(temp.Dir(std::string("zip-pre-out-") + name), *ready.front(), &result);
        CHECK(result.ok && result.cd_extracted);
        CheckPreparedRetail(prepared, "0", "", true);
    }
    const sk::DiscoveryResult found = sk::DiscoverInstallations(folder / "missing.zip");
    CHECK(sk::ReadyCandidates(found).empty());
    const sk::Candidate* installation = nullptr;
    for (const sk::Candidate& candidate : found.candidates)
        if (candidate.check.version_id == "t-retail") installation = &candidate;
    CHECK(installation && installation->state == sk::CandidateState::kIncomplete);
    if (installation) {
        CHECK(Contains(installation->reason, "CD data was not found") && Contains(installation->reason, "CD\\Stonekeep.iso") &&
              Contains(installation->reason, "which is not in the folder"));
    }
    const std::string text = sk::DescribeNoInstallation(found);
    CHECK(Contains(text, "Stonekeep.iso") && !Contains(text, "stonekeep-import-"));
    CHECK(Snapshot(folder) == before);
}

}

int main(int argc, char** argv) {
    if (argc == 7 && std::string_view(argv[1]) == "--import-paused") return RunPausedImport(argv + 2);
    isolation::TestTemporaryRoot isolated("stonekeep-retail", STONEKEEP_SOURCE_DIR);
    const fs::path catalog = fs::temp_directory_path() / "stonekeep_retail_catalog.ini";
    {
        Temp temp;
        if (!LoadScripts(temp.Dir("scripts"))) {
            std::puts("FAILED: the synthetic patch archive does not hold its two scripts");
            return 1;
        }
        std::ofstream(catalog, std::ios::binary) << Catalog();
        const std::string catalog_text = catalog.string();
#ifdef _WIN32
        _putenv_s("STONEKEEP_VERSIONS_FILE", catalog_text.c_str());
#else
        setenv("STONEKEEP_VERSIONS_FILE", catalog_text.c_str(), 1);
#endif
        TestScriptFixes(temp);
        TestRetailWithoutPatch(temp);
        TestPatchIsOptional(temp);
        TestUnknownScriptRevision(temp);
        TestWrongLooseScript(temp);
        TestInstallWithOwnImage(temp);
        TestPatchedInstallWithLooseIso(temp);
        TestEarlierPreparedLayout(temp);
        TestSharedMedia(temp);
        TestWhatIsMissing(temp);
        TestOtherSourcesAreUnaffected(temp);
        TestLocalizedReleaseWithOwnExecutable(temp);
        TestOwnExecutableWinsOverPatchArchive(temp);
        TestRetailAndGogSideBySide(temp);
        TestUnrelatedFoldersStayUnrelated(temp);
        TestReimportKeepsSaves(temp);
        TestConsecutiveImports(temp);
        TestSwapFailures(temp);
        TestFileLock(temp);
        TestImportLock(temp);
        TestPreinstalledArchive(temp);
        TestInstallerFiles();
        TestCdAlone(temp);
        TestOriginalCdName(temp);
        TestDirectMedia(temp);
        TestInnoInstallers(temp);
    }
    CHECK(isolated.Cleanup());
    if (g_failures == 0) std::puts("stonekeep_retail_tests: ok");
    return g_failures == 0 ? 0 : 1;
}
