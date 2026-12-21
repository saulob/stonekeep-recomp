// The diagnostics of an edition the catalog does not know, on synthetic media in private temporary folders: what is
// fingerprinted and logged for a folder, a CD folder, an ISO, a BIN/CUE and a ZIP, the same files with divergent or missing
// resources, several executables and editions at once, truncated executables, cancellation, the log's retention, and the
// Bug Report page's work with it (a game installed or not, the selected attempt, the privacy filter and the size limit).
// Nothing is executed, nothing is sent, and no real game file is read.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "bug_report.h"
#include "core/discovery.h"
#include "core/edition_diagnostics.h"
#include "core/game_version.h"
#include "core/log.h"
#include "core/paths.h"
#include "core/sha256.h"
#include "disc_builder.h"
#include "log_scrubber.h"
#include "support/zip_fixture.h"

namespace fs = std::filesystem;

namespace {

int g_checks = 0;
int g_failures = 0;
#define CHECK(condition)                                                                       \
    do {                                                                                       \
        ++g_checks;                                                                            \
        if (!(condition)) {                                                                    \
            std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);                 \
            ++g_failures;                                                                      \
        }                                                                                      \
    } while (0)

std::string Hash(const std::string& text) { return sk::Sha256Hex(reinterpret_cast<const uint8_t*>(text.data()), text.size()); }

bool Contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

size_t Count(const std::string& text, const std::string& part) {
    size_t count = 0;
    for (size_t at = text.find(part); at != std::string::npos; at = text.find(part, at + part.size())) ++count;
    return count;
}

void Write(const fs::path& path, const std::string& content) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << content;
}

std::string Read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

class Temp {
public:
    Temp() {
        root_ = fs::temp_directory_path() / "stonekeep_edition_diagnostics_tests";
        Clear();
        fs::create_directories(root_);
    }
    ~Temp() { Clear(); }
    fs::path Dir(const std::string& name) const {
        fs::path dir = root_ / name;
        fs::create_directories(dir);
        return dir;
    }
    const fs::path& root() const { return root_; }

private:
    // Only the folder this test owns, directly inside the temp folder, is ever removed.
    void Clear() {
        std::error_code ec;
        const fs::path parent = fs::weakly_canonical(root_.parent_path(), ec);
        if (root_.empty() || root_.filename() != "stonekeep_edition_diagnostics_tests" || parent != fs::weakly_canonical(fs::temp_directory_path(), ec)) return;
        fs::remove_all(root_, ec);
    }
    fs::path root_;
};

const std::string kExe = "stonekeep 1.2 executable";
const std::string kMaster = "master-en";
const std::string kGroup24 = "group24";

// The one catalog entry the tests add to the real catalog: a supported release with the usual key files.
std::string Catalog() {
    const std::string size = std::to_string(kExe.size());
    return "[t-en]\nname = Test English\nversion = 1.2\ntext_language = Text\nvoice_language = Voice\nexe = SK.EXE\nexe_size = " + size +
           "\nexe_sha256 = " + Hash(kExe) +
           "\nrequired = SK.EXE|CONFIG|DATA|CD/DATA|CD/MOVIES|CD/DATA/MASTER|CD/DATA/VOICES|CD/MOVIES/IPLOGOH.MVE|DATA/GROUP01|DATA/GROUP24"
           "\nkey_files = SK.EXE|" + size + "|" + Hash(kExe) + ";CD/DATA/MASTER|" + std::to_string(kMaster.size()) + "|" + Hash(kMaster) +
           ";DATA/GROUP24|" + std::to_string(kGroup24.size()) + "|" + Hash(kGroup24) + "\n";
}

// A DOS4GW executable's outline: MZ stub, an LE header, the runtime's own text, the message and the two version strings.
std::string DosExecutable(const std::string& message, const std::string& game, const std::string& save, const std::string& tag) {
    const std::string nul(1, '\0');
    std::string bytes(0x400, '\0');
    bytes[0] = 'M';
    bytes[1] = 'Z';
    bytes[4] = 2;
    bytes[8] = 4;
    bytes[0x3D] = 0x01;
    bytes.replace(0x100, 2, "LE");
    bytes[0x108] = 2;
    bytes[0x10A] = 1;
    const std::string strings = nul + message + nul + "WATCOM C/C++32 Run-Time system" + nul + "DOS4GPATH" + nul + game + nul + save + nul + tag;
    bytes.replace(0x200, strings.size(), strings);
    return bytes;
}

const std::string kFrenchExe = DosExecutable("MAUVAISE VERSION MAZE", "1.3", "1.3", "unknown french retail");

void BuildGame(const fs::path& root, const std::string& exe, const std::string& master = kMaster, bool group24 = true) {
    Write(root / "SK.EXE", exe);
    Write(root / "CONFIG", "config");
    Write(root / "DATA" / "GROUP01", "group01");
    if (group24) Write(root / "DATA" / "GROUP24", kGroup24);
    Write(root / "CD" / "DATA" / "MASTER", master);
    Write(root / "CD" / "DATA" / "VOICES", "voices");
    Write(root / "CD" / "MOVIES" / "IPLOGOH.MVE", "movie");
}

std::vector<test_disc::DiscFile> DiscFiles(const std::string& exe) {
    return {{"DATA/SK.EXE", exe}, {"DATA/MASTER", kMaster}, {"DATA/VOICES", "voices"}, {"MOVIES/IPLOGOH.MVE", "movie"}};
}

struct Outcome {
    sk::DiscoveryResult found;
    std::vector<std::string> block;
    std::string text;

    bool Has(const std::string& part) const { return Contains(text, part); }
    std::string Summary(size_t index = 0) const {
        size_t seen = 0;
        for (const std::string& line : block)
            if (Contains(line, sk::kEditionSummary) && seen++ == index) return line;
        return {};
    }
    size_t Described() const { return Count(text, std::string(sk::kEditionSummary)); }
};

Outcome Diagnose(const fs::path& selection, std::function<bool()> cancel = {}, std::function<void(const sk::DiscoveryProgress&)> progress = {}) {
    sk::DiscoveryOptions options;
    options.diagnostics = true;
    options.cancel = std::move(cancel);
    options.progress = std::move(progress);
    Outcome outcome;
    outcome.found = sk::DiscoverInstallations(selection, options);
    outcome.block = sk::EditionDiagnosticsBlock(outcome.found, 1, "0.1.2");
    for (const std::string& line : outcome.block) outcome.text += line + "\n";
    return outcome;
}

// What every refused selection shares: not ready, a framed block, the executable's size and hash in the summary.
void CheckRefused(const Outcome& outcome, const std::string& exe) {
    CHECK(!outcome.found.candidates.empty());
    CHECK(sk::ReadyCandidates(outcome.found).empty());
    CHECK(!outcome.block.empty() && outcome.block.front() == "edition diagnostics begin: attempt 1");
    CHECK(!outcome.block.empty() && outcome.block.back() == "edition diagnostics end: attempt 1");
    const std::string summary = outcome.Summary();
    CHECK(sk::SummaryValue(summary, "exe_sha256") == Hash(exe));
    CHECK(sk::SummaryValue(summary, "exe_size") == std::to_string(exe.size()));
    CHECK(sk::SummaryValue(summary, "state") == "Incompatible");
    CHECK(outcome.Has("SHA-256 " + Hash(exe)));
    CHECK(outcome.Has("no catalog entry uses it"));
}

void TestFolder(const Temp& temp) {
    const fs::path selection = temp.Dir("folder");
    BuildGame(selection / "game", kFrenchExe);
    const Outcome outcome = Diagnose(selection);
    CheckRefused(outcome, kFrenchExe);
    CHECK(outcome.Has("candidate 1 of 1"));
    CHECK(outcome.Has("  media: game folder"));
    CHECK(outcome.Has("SK.EXE | installation | " + std::to_string(kFrenchExe.size()) + " | " + Hash(kFrenchExe)));
    CHECK(outcome.Has("CD/DATA/MASTER | CD folder | " + std::to_string(kMaster.size()) + " | " + Hash(kMaster)));
    CHECK(outcome.Has("DATA/GROUP24 | installation | " + std::to_string(kGroup24.size()) + " | " + Hash(kGroup24)));
    CHECK(outcome.Has("CD/DATA/VOICES | CD folder | 6 | " + Hash("voices")));
    CHECK(outcome.Has("closest known editions"));
    CHECK(outcome.Has("1. t-en"));
    CHECK(sk::SummaryValue(outcome.Summary(), "closest") == "t-en");
    CHECK(outcome.Has("rejection: Incompatible."));
    CHECK(outcome.Has("catalog: "));
    CHECK(outcome.Has("nothing was executed, copied or sent"));

    // what is read from the bytes is told apart from what is only inferred or unknown
    const size_t confirmed = outcome.text.find("confirmed (read from the files)");
    const size_t likely = outcome.text.find("likely (inferred, not proven)");
    const size_t unknown = outcome.text.find("unknown (not provable from these files)");
    const size_t language = outcome.text.find("messages in the executable are in French");
    CHECK(confirmed != std::string::npos && likely != std::string::npos && unknown != std::string::npos);
    CHECK(confirmed < likely && likely < language && language < unknown);
    CHECK(outcome.Has("format: DOS MZ, header 64 bytes, declared image 1024 bytes"));
    CHECK(outcome.Has("new-format header: LE at 0x100, CPU 80386, OS field OS/2"));
    CHECK(outcome.Has("runtime strings: \"DOS4GPATH\" \"WATCOM C/C++32 Run-Time system\""));
    CHECK(outcome.Has("\"1.3\" then \"1.3\""));
    CHECK(outcome.Has("declares game version \"1.3\" and save version \"1.3\""));
    CHECK(outcome.Has("message language marker: French"));
    CHECK(outcome.Has("the release name and edition: no catalog entry identifies this selection"));

    // a folder's name is never written, only its files'
    CHECK(!outcome.Has(sk::PathToUtf8(temp.root())));
    CHECK(!outcome.Has("stonekeep_edition_diagnostics_tests"));
    for (const sk::Candidate& candidate : outcome.found.candidates) CHECK(!candidate.sources);
}

void TestCdFolder(const Temp& temp) {
    const fs::path selection = temp.Dir("cd_folder");
    const std::string exe = DosExecutable("MAUVAISE VERSION MAZE", "1.3", "1.3", "retail cd executable");
    Write(selection / "CD" / "DATA" / "SK.EXE", exe);
    Write(selection / "CD" / "DATA" / "MASTER", kMaster);
    Write(selection / "CD" / "DATA" / "VOICES", "voices");
    Write(selection / "CD" / "MOVIES" / "IPLOGOH.MVE", "movie");
    const Outcome outcome = Diagnose(selection);
    CHECK(!outcome.found.candidates.empty() && sk::ReadyCandidates(outcome.found).empty());
    CHECK(outcome.Has("CD/DATA/SK.EXE | CD folder | " + std::to_string(exe.size()) + " | " + Hash(exe)));
    CHECK(sk::SummaryValue(outcome.Summary(), "exe_sha256") == Hash(exe));
    CHECK(sk::SummaryValue(outcome.Summary(), "exe") == "CD/DATA/SK.EXE");
    CHECK(outcome.Has("CD alone: yes"));
}

void TestIsoAndBinCue(const Temp& temp) {
    const std::string exe = DosExecutable("MAUVAISE VERSION MAZE", "1.3", "1.3", "retail cd image");
    const fs::path folder = temp.Dir("images");
    const std::vector<uint8_t> iso = test_disc::Build(DiscFiles(exe), false, "STONEKEEP");
    const std::vector<uint8_t> bin = test_disc::Build(DiscFiles(exe), true, "STONEKEEP");
    {
        std::ofstream out(folder / "game.iso", std::ios::binary);
        out.write(reinterpret_cast<const char*>(iso.data()), static_cast<std::streamsize>(iso.size()));
    }
    {
        std::ofstream out(folder / "tracks.bin", std::ios::binary);
        out.write(reinterpret_cast<const char*>(bin.data()), static_cast<std::streamsize>(bin.size()));
    }
    Write(folder / "tracks.cue", "FILE \"tracks.bin\" BINARY\r\n  TRACK 01 MODE1/2352\r\n    INDEX 01 00:00:00\r\n");

    const Outcome by_file = Diagnose(folder / "game.iso");
    CHECK(!by_file.found.candidates.empty() && sk::ReadyCandidates(by_file.found).empty());
    CHECK(sk::SummaryValue(by_file.Summary(), "exe_sha256") == Hash(exe));
    CHECK(by_file.Has("selection: ISO image \"game.iso\""));
    CHECK(by_file.Has("media: ISO image \"game.iso\""));
    CHECK(by_file.Has("CD/DATA/SK.EXE | disc image | " + std::to_string(exe.size()) + " | " + Hash(exe)));
    CHECK(by_file.Has("CD/DATA/MASTER | disc image | " + std::to_string(kMaster.size()) + " | " + Hash(kMaster)));
    CHECK(by_file.Has("disc volume label \"STONEKEEP\""));
    CHECK(by_file.Has("disc folder DATA/: 3 files"));
    CHECK(!by_file.Has(sk::PathToUtf8(temp.root())));

    const Outcome by_cue = Diagnose(folder / "tracks.cue");
    CHECK(!by_cue.found.candidates.empty() && sk::ReadyCandidates(by_cue.found).empty());
    CHECK(sk::SummaryValue(by_cue.Summary(), "exe_sha256") == Hash(exe));
    CHECK(by_cue.Has("media: BIN/CUE image \"tracks.cue\""));
    CHECK(by_cue.Has("CD/DATA/SK.EXE | disc image |"));

    // the same CD as an ISO and as a BIN/CUE in one folder is one disc, described once
    const fs::path both = temp.Dir("images_both");
    fs::copy_file(folder / "game.iso", both / "game.iso");
    fs::copy_file(folder / "tracks.bin", both / "tracks.bin");
    fs::copy_file(folder / "tracks.cue", both / "tracks.cue");
    const Outcome one = Diagnose(both);
    CHECK(one.found.candidates.size() == 1 && one.Described() == 1);
    CHECK(one.Has("selection: folder (name not recorded)"));
    CHECK(sk::SummaryValue(one.Summary(), "exe_sha256") == Hash(exe));
}

void TestZip(const Temp& temp) {
    const std::string exe = DosExecutable("BAD MAZE VERSION", "1.2", "1.05", "unknown english zip");
    const fs::path folder = temp.Dir("zips");
    Write(folder / "game.zip", MakeZip({{"SK.EXE", exe}, {"CONFIG", "config"}, {"DATA/GROUP01", "group01"}, {"DATA/GROUP24", kGroup24},
                                        {"CD/DATA/MASTER", kMaster}, {"CD/DATA/VOICES", "voices"}, {"CD/MOVIES/IPLOGOH.MVE", "movie"}}));
    const Outcome outcome = Diagnose(folder / "game.zip");
    CHECK(!outcome.found.candidates.empty() && sk::ReadyCandidates(outcome.found).empty());
    CHECK(sk::SummaryValue(outcome.Summary(), "exe_sha256") == Hash(exe));
    CHECK(outcome.Has("selection: ZIP archive \"game.zip\""));
    CHECK(outcome.Has("media: ZIP archive \"game.zip\""));
    CHECK(outcome.Has("message language marker: English"));
    CHECK(outcome.Has("\"1.2\" then \"1.05\""));
    CHECK(!outcome.Has(sk::PathToUtf8(temp.root())));
    for (const sk::Candidate& candidate : outcome.found.candidates) {
        CHECK(candidate.media && candidate.media->temporary);
        if (candidate.media && candidate.media->temporary) CHECK(!outcome.Has(sk::PathToUtf8(*candidate.media->temporary)));
    }

    // a disc image inside an archive
    const std::string cd_exe = DosExecutable("MAUVAISE VERSION MAZE", "1.3", "1.3", "retail cd in a zip");
    const std::vector<uint8_t> iso = test_disc::Build(DiscFiles(cd_exe), false);
    Write(folder / "cd.zip", MakeZip({{"CD/game.ISO", std::string(iso.begin(), iso.end())}}));
    const Outcome inner = Diagnose(folder / "cd.zip");
    CHECK(!inner.found.candidates.empty() && sk::ReadyCandidates(inner.found).empty());
    CHECK(sk::SummaryValue(inner.Summary(), "exe_sha256") == Hash(cd_exe));
    CHECK(inner.Has("ZIP archive \"cd.zip\""));
    CHECK(inner.Has("CD/DATA/SK.EXE | disc image |"));
}

std::string LineWith(const Outcome& outcome, const std::string& part) {
    for (const std::string& line : outcome.block)
        if (Contains(line, part)) return line;
    return {};
}

void TestKnownExecutableWithDivergentData(const Temp& temp) {
    const fs::path selection = temp.Dir("divergent");
    const std::string other_master = "master-xx";
    BuildGame(selection, kExe, other_master, false);
    const Outcome outcome = Diagnose(selection);
    const sk::Candidate* candidate = outcome.found.candidates.size() == 1 ? &outcome.found.candidates.front() : nullptr;
    CHECK(candidate && candidate->state == sk::CandidateState::kIncomplete && !candidate->check.ok);
    CHECK(sk::SummaryValue(outcome.Summary(), "state") == "Incomplete");
    CHECK(sk::SummaryValue(outcome.Summary(), "exe_sha256") == Hash(kExe));
    CHECK(outcome.Has("catalog entries using it: t-en"));
    CHECK(Contains(LineWith(outcome, "required files absent:"), "DATA/GROUP24"));
    CHECK(Contains(LineWith(outcome, "files different from the release:"), "CD/DATA/MASTER"));
    // the same size with another hash is a difference, never a match
    CHECK(outcome.Has("CD/DATA/MASTER: same size " + std::to_string(kMaster.size()) + ", SHA-256 differs (found " + Hash(other_master) +
                      ", expected " + Hash(kMaster) + ")"));
    CHECK(outcome.Has("DATA/GROUP24: absent"));
    CHECK(outcome.Has("1. t-en"));
    CHECK(outcome.Has("executable identical"));
    CHECK(!outcome.Has("CD/DATA/MASTER is byte-identical"));
    CHECK(outcome.Has("DATA/GROUP24 | absent"));
}

void TestSameSizeOtherExecutable(const Temp& temp) {
    std::string same_size = kExe;
    same_size.back() = static_cast<char>(same_size.back() ^ 1);
    CHECK(same_size.size() == kExe.size() && same_size != kExe);
    const fs::path selection = temp.Dir("same_size");
    BuildGame(selection, same_size);
    const Outcome outcome = Diagnose(selection);
    const sk::Candidate* candidate = outcome.found.candidates.size() == 1 ? &outcome.found.candidates.front() : nullptr;
    CHECK(candidate && candidate->state == sk::CandidateState::kIncompatible && !candidate->check.ok);
    CHECK(sk::ReadyCandidates(outcome.found).empty());
    CHECK(sk::SummaryValue(outcome.Summary(), "exe_size") == std::to_string(kExe.size()));
    CHECK(sk::SummaryValue(outcome.Summary(), "exe_sha256") == Hash(same_size));
    CHECK(sk::SummaryValue(outcome.Summary(), "exe_sha256") != Hash(kExe));
    CHECK(outcome.Has("no catalog entry uses it"));
    CHECK(outcome.Has("executable different"));
    CHECK(outcome.Has("sharing files does not make it that edition"));
}

void TestSeveralExecutablesAndEditions(const Temp& temp) {
    const fs::path selection = temp.Dir("several");
    const std::string a = DosExecutable("BAD MAZE VERSION", "1.2", "1.05", "unknown a");
    const std::string b = DosExecutable("FALSCHE LABYRINTHVERSION", "1.3", "1.3", "unknown b");
    const std::string c = DosExecutable("MAUVAISE VERSION MAZE", "1.3", "1.3", "unknown c");
    BuildGame(selection / "a", a);
    BuildGame(selection / "ready", kExe);
    BuildGame(selection / "c", b);
    Write(selection / "c" / "CD" / "DATA" / "SK.EXE", c);
    const Outcome outcome = Diagnose(selection);
    CHECK(outcome.found.candidates.size() == 3);
    CHECK(sk::ReadyCandidates(outcome.found).size() == 1);
    CHECK(outcome.Has("3 candidate(s), 1 ready, 2 described below"));
    CHECK(outcome.Described() == 2);
    CHECK(outcome.Has("candidate 1 of 2") && outcome.Has("candidate 2 of 2"));
    CHECK(outcome.Has(Hash(a)) && outcome.Has(Hash(b)) && outcome.Has(Hash(c)));
    CHECK(outcome.Has("CD/DATA/SK.EXE | CD folder | " + std::to_string(c.size()) + " | " + Hash(c)));
    CHECK(outcome.Has("SK.EXE | installation | " + std::to_string(b.size()) + " | " + Hash(b)));
    for (const sk::Candidate& candidate : outcome.found.candidates)
        CHECK((candidate.state == sk::CandidateState::kReady) == candidate.diagnostics.empty());
    CHECK(outcome.Has("message language marker: English") && outcome.Has("message language marker: German") &&
          outcome.Has("message language marker: French"));

    // the ready edition is the one a player would import: it is described only when a block exists for the others
    const std::string ready_hash = Hash(kExe);
    CHECK(!outcome.Has("exe_sha256=" + ready_hash));
}

void TestReadyEditionsAreUntouched(const Temp& temp) {
    const fs::path selection = temp.Dir("ready_only");
    BuildGame(selection, kExe);
    const sk::DiscoveryResult plain = sk::DiscoverInstallations(selection);
    const Outcome outcome = Diagnose(selection);
    CHECK(plain.candidates.size() == 1 && outcome.found.candidates.size() == 1);
    CHECK(plain.candidates.front().state == sk::CandidateState::kReady && outcome.found.candidates.front().state == sk::CandidateState::kReady);
    CHECK(plain.candidates.front().check.version_id == "t-en" && outcome.found.candidates.front().check.version_id == "t-en");
    CHECK(plain.candidates.front().check.exe_sha256 == outcome.found.candidates.front().check.exe_sha256);
    CHECK(outcome.block.empty());
    CHECK(outcome.found.candidates.front().diagnostics.empty() && !outcome.found.candidates.front().sources);
    // diagnostics are opt-in: a plain search never describes anything
    const fs::path refused = temp.Dir("plain_refused");
    BuildGame(refused, kFrenchExe);
    const sk::DiscoveryResult without = sk::DiscoverInstallations(refused);
    CHECK(!without.candidates.empty() && without.candidates.front().diagnostics.empty());
    CHECK(sk::EditionDiagnosticsBlock(without, 1, "0.1.2").empty());
    CHECK(!sk::NeedsDiagnostics(sk::CandidateState::kReady) && !sk::NeedsDiagnostics(sk::CandidateState::kDemo));
    CHECK(sk::NeedsDiagnostics(sk::CandidateState::kIncompatible) && sk::NeedsDiagnostics(sk::CandidateState::kNoExecutable));
}

void TestMalformedExecutables(const Temp& temp) {
    struct Case {
        const char* name;
        std::string bytes;
        const char* expected;
    };
    std::string beyond(100, '\0');
    beyond[0] = 'M';
    beyond[1] = 'Z';
    beyond[4] = 1;
    beyond[8] = 4;
    beyond[0x3C] = static_cast<char>(0x88);
    beyond[0x3D] = 0x13;
    std::string cut(0x50, '\0');
    cut[0] = 'M';
    cut[1] = 'Z';
    cut[4] = 1;
    cut[8] = 4;
    cut[0x3C] = 0x40;
    cut[0x40] = 'L';
    cut[0x41] = 'E';
    std::string foreign(200, '\0');
    foreign[0] = 'M';
    foreign[1] = 'Z';
    foreign[4] = 1;
    foreign[8] = 4;
    foreign[0x3C] = 0x80;
    foreign[0x80] = 'P';
    foreign[0x81] = 'E';
    std::string wrapping(100, '\0');
    wrapping[0] = 'M';
    wrapping[1] = 'Z';
    wrapping[4] = 1;
    wrapping[8] = 4;
    for (int i = 0; i < 4; ++i) wrapping[0x3C + i] = static_cast<char>(0xFF);
    wrapping[0x3C] = static_cast<char>(0xFD);
    std::string last_byte = wrapping;
    last_byte[0x3C] = static_cast<char>(0xFF);
    const std::string big(8u * 1024 * 1024 + 1, 'a');
    const Case cases[] = {
        {"truncated", "MZ" + std::string(10, 'x'), "truncated: 12 bytes"},
        {"beyond", beyond, "new-format header: none (offset 0x1388)"},
        {"cut", cut, "new-format header: LE at 0x40, truncated"},
        {"wrapping", wrapping, "new-format header: none (offset 0xfffffffd)"},
        {"last_byte", last_byte, "new-format header: none (offset 0xffffffff)"},
        {"foreign", foreign, "signature \"PE\" at 0x80 (not LE or LX)"},
        {"text", "this is not a program, only some text standing in for SK.EXE" + std::string(20, '.'), "not a DOS MZ executable, first bytes"},
        {"huge", big, "is outside 1 byte to 8 MiB"},
    };
    for (const Case& test : cases) {
        const fs::path selection = temp.Dir(std::string("malformed_") + test.name);
        BuildGame(selection, test.bytes);
        const Outcome outcome = Diagnose(selection);
        CHECK(!outcome.found.candidates.empty() && sk::ReadyCandidates(outcome.found).empty());
        CHECK(outcome.Has(test.expected));
        CHECK(sk::SummaryValue(outcome.Summary(), "exe_sha256") == Hash(test.bytes));
        CHECK(!outcome.block.empty() && outcome.block.back() == "edition diagnostics end: attempt 1");
        CHECK(!outcome.Has("message language marker: English"));
    }
}

void TestNothingIsChanged(const Temp& temp) {
    const fs::path selection = temp.Dir("untouched");
    BuildGame(selection, kFrenchExe);
    Write(selection / "CD" / "DATA" / "MASTER2", "another");
    const auto snapshot = [&] {
        std::map<std::string, std::string> files;
        std::error_code ec;
        for (fs::recursive_directory_iterator it(selection, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code status;
            files[sk::PathToUtf8(it->path().lexically_relative(selection))] =
                it->is_regular_file(status) ? std::to_string(fs::file_size(it->path(), status)) + "|" + Hash(Read(it->path())) : "dir";
        }
        return files;
    };
    const auto before = snapshot();
    const Outcome outcome = Diagnose(selection);
    CHECK(!outcome.block.empty());
    CHECK(snapshot() == before);
}

void TestCancellation(const Temp& temp) {
    const fs::path selection = temp.Dir("cancel");
    BuildGame(selection, kFrenchExe);
    bool hashing = false;
    int reads = 0;
    const Outcome outcome = Diagnose(
        selection, [&] { return hashing; },
        [&](const sk::DiscoveryProgress& progress) {
            if (progress.total > 0) {
                hashing = true;
                ++reads;
            }
        });
    CHECK(reads > 0);
    CHECK(outcome.found.cancelled);
    CHECK(outcome.block.empty());
    CHECK(sk::ReadyCandidates(outcome.found).empty());
    for (const sk::Candidate& candidate : outcome.found.candidates) CHECK(candidate.diagnostics.empty() && !candidate.sources);
    // the same selection searched again without cancelling is described in full
    const Outcome full = Diagnose(selection);
    CHECK(!full.found.cancelled && full.Has(Hash(kFrenchExe)));
}

void TestProgressCountsBytes(const Temp& temp) {
    const fs::path selection = temp.Dir("progress");
    BuildGame(selection, kFrenchExe);
    long long last_total = 0;
    bool within = true;
    const Outcome outcome = Diagnose(selection, {}, [&](const sk::DiscoveryProgress& progress) {
        if (progress.total <= 0) return;
        last_total = progress.total;
        within = within && progress.done >= 0 && progress.done <= progress.total;
    });
    CHECK(!outcome.block.empty() && within && last_total > 0);
}

void TestLogRetention(const Temp& temp) {
    const fs::path dir = temp.Dir("logs");
    std::string kept_session;
    {
        sk::Logger logger;
        CHECK(logger.Open("stonekeep", dir));
        logger.SetDetailed(false);
        logger.Info("edition diagnostics begin: attempt 1");
        logger.Retain();
        logger.Retain();
        kept_session = logger.session();
        logger.Finish(true);
    }
    CHECK(fs::exists(dir / (kept_session + ".log")) && fs::exists(dir / (kept_session + ".edition")));
    CHECK(sk::SessionHasArtifacts(dir, kept_session));
    std::string plain_session;
    {
        sk::Logger logger;
        CHECK(logger.Open("stonekeep", dir));
        logger.SetDetailed(false);
        logger.Info("an ordinary clean session");
        plain_session = logger.session();
        logger.Finish(true);
    }
    CHECK(!fs::exists(dir / (plain_session + ".log")));
    std::string last;
    for (int i = 0; i < 3; ++i) {
        sk::Logger logger;
        CHECK(logger.Open("stonekeep", dir));
        logger.Info("session");
        last = logger.session();
    }
    sk::PruneSessions(dir, "stonekeep", 1, last);
    CHECK(fs::exists(dir / (kept_session + ".log")));
}

// A log as the launcher writes it: every line timestamped, the diagnostics block between ordinary lines.
std::string SessionLog(const std::vector<std::string>& before, const std::vector<std::string>& block, const std::vector<std::string>& after) {
    std::string text;
    const auto add = [&](const std::string& line) { text += "2026-12-20 10:00:00 [info] " + line + "\n"; };
    for (const std::string& line : before) add(line);
    for (const std::string& line : block) add(line);
    for (const std::string& line : after) add(line);
    return text;
}

sk::ReportFacts InstalledFacts() {
    sk::ReportFacts facts;
    facts.project = "Stonekeep Recompiled";
    facts.launcher_version = "0.1.2";
    facts.build = "built Dec 20 2026 10:00:00";
    facts.game_build = "GOG.com English v1.2";
    facts.game_version = "1.2";
    facts.game_edition = "GOG.com";
    facts.original_language = "English";
    facts.text_language = "English";
    facts.voice_language = "English";
    facts.exe_sha256 = std::string(64, 'a');
    facts.operating_system = "Windows 11";
    facts.cpu = "cpu";
    facts.audio = "SDL3";
    return facts;
}

sk::ReportFacts NotInstalledFacts() {
    sk::ReportFacts facts = InstalledFacts();
    facts.game_build = "Not installed";
    facts.game_version.clear();
    facts.game_edition.clear();
    facts.original_language.clear();
    facts.voice_language.clear();
    facts.exe_sha256.clear();
    return facts;
}

sk::PrivateFacts PrivateData() {
    sk::PrivateFacts facts;
    facts.user_names = {"ana.silva"};
    facts.machine_names = {"DESKTOP-ANA7"};
    facts.profile_folders = {"C:\\Users\\ana.silva"};
    facts.install_folders = {"D:\\Games\\Stonekeep"};
    return facts;
}

void TestBugReportWithoutAGame(const Temp& temp) {
    const fs::path selection = temp.Dir("report_source");
    BuildGame(selection, kFrenchExe);
    const Outcome outcome = Diagnose(selection);
    CHECK(!outcome.block.empty());

    const fs::path dir = temp.Dir("report_logs");
    const fs::path log = dir / "stonekeep_010.log";
    Write(log, SessionLog({"launcher shown", "searching for installations in C:\\Users\\ana.silva\\Downloads\\Stonekeep (up to 5 levels)"},
                          outcome.block,
                          {"The selection cannot be imported: Selected: C:\\Users\\ana.silva\\Downloads\\Stonekeep | see D:\\Games\\Stonekeep\\SK.EXE"}));

    const std::vector<sk::GameLog> logs = sk::FindGameLogs(dir, log);
    CHECK(logs.size() == 1 && logs.front().HasEditionDiagnostics());
    CHECK(logs.front().edition_attempt == 1 && !logs.front().edition_resolved);
    CHECK(std::string(sk::EditionLogText(logs.front())) == "Unknown edition diagnostics");

    const sk::EditionAttempt attempt = sk::ReadEditionAttempt(log);
    CHECK(attempt.attempt == 1 && attempt.exe_sha256 == Hash(kFrenchExe) && attempt.state == "Incompatible" && attempt.candidates == 1);
    CHECK(Contains(attempt.block, "edition diagnostics begin: attempt 1") && Contains(attempt.block, "edition diagnostics end: attempt 1"));
    CHECK(!Contains(attempt.block, "2026-12-20 10:00:00"));

    const auto package = sk::BuildIncidentPackage("The French retail CD is refused", logs.front(), NotInstalledFacts(), PrivateData(), false);
    CHECK(package.has_value());
    if (!package) return;
    const std::string text = package->Value("log_text");
    CHECK(text.rfind("Unknown edition diagnostics of attempt 1 in this session", 0) == 0);
    CHECK(Contains(text, Hash(kFrenchExe)));
    CHECK(Contains(text, "CD/DATA/MASTER | CD folder | " + std::to_string(kMaster.size()) + " | " + Hash(kMaster)));
    CHECK(Count(text, "edition diagnostics begin: attempt 1") == 1);
    CHECK(Contains(text, "edition diagnostics end: attempt 1"));
    CHECK(text.size() <= sk::kMostLogBytes);
    CHECK(!Contains(text, "ana.silva") && !Contains(text, "D:\\Games\\Stonekeep") && !Contains(text, sk::PathToUtf8(temp.root())));
    CHECK(package->Value("exe_sha256") == Hash(kFrenchExe));
    CHECK(package->Value("game_build") == "Unrecognised edition, not imported");
    CHECK(package->Value("game_version").empty() && package->Value("game_edition").empty());
    CHECK(package->Value("log_file") == "stonekeep_010.log");
    CHECK(Contains(sk::IncidentPreviewText(*package), Hash(kFrenchExe)));
    CHECK(Contains(sk::IncidentRequestJson(*package, std::string(32, 'c')), Hash(kFrenchExe)));
}

void TestBugReportWithAnotherEditionInstalled(const Temp& temp) {
    const fs::path selection = temp.Dir("report_other_source");
    BuildGame(selection, kFrenchExe);
    const Outcome outcome = Diagnose(selection);
    const fs::path dir = temp.Dir("report_other_logs");
    const fs::path log = dir / "stonekeep_020.log";
    Write(log, SessionLog({"launcher shown"}, outcome.block, {}));
    const std::vector<sk::GameLog> logs = sk::FindGameLogs(dir, log);
    CHECK(logs.size() == 1);
    const auto refused = sk::BuildIncidentPackage("An unknown edition next to GOG English", logs.front(), InstalledFacts(), PrivateData(), false);
    CHECK(refused.has_value());
    if (!refused) return;
    CHECK(refused->Value("exe_sha256") == Hash(kFrenchExe) && refused->Value("exe_sha256") != std::string(64, 'a'));
    CHECK(refused->Value("game_build") == "Unrecognised edition, not imported (installed: GOG.com English v1.2)");
    CHECK(refused->Value("game_version").empty() && refused->Value("original_language").empty() && refused->Value("voice_language").empty());

    // once a game has been imported from the same session the facts are the installed game's again
    Write(log, SessionLog({"launcher shown"}, outcome.block, {"game imported: GOG.com English v1.2"}));
    const std::vector<sk::GameLog> resolved = sk::FindGameLogs(dir, log);
    CHECK(resolved.size() == 1 && resolved.front().HasEditionDiagnostics() && resolved.front().edition_resolved);
    CHECK(std::string(sk::EditionLogText(resolved.front())) == "Unknown edition diagnostics \xC2\xB7 imported later");
    const auto installed = sk::BuildIncidentPackage("The import worked afterwards", resolved.front(), InstalledFacts(), PrivateData(), false);
    CHECK(installed.has_value() && installed->Value("game_build") == "GOG.com English v1.2" && installed->Value("exe_sha256") == std::string(64, 'a'));

    // a log without a block is reported exactly as before
    const fs::path plain_dir = temp.Dir("report_plain_logs");
    const fs::path plain = plain_dir / "stonekeep_021.log";
    Write(plain, SessionLog({"launcher: starting the game", "game: GOG.com English v1.2", "a line of the game"}, {}, {}));
    const std::vector<sk::GameLog> plain_logs = sk::FindGameLogs(plain_dir, plain);
    CHECK(plain_logs.size() == 1 && !plain_logs.front().HasEditionDiagnostics() && sk::EditionLogText(plain_logs.front()) == nullptr);
    const auto normal = sk::BuildIncidentPackage("A report of a normal session", plain_logs.front(), InstalledFacts(), PrivateData(), false);
    CHECK(normal.has_value() && normal->Value("game_build") == "GOG.com English v1.2" && !Contains(normal->Value("log_text"), "Unknown edition"));
}

void TestSelectionOfTheAttempt(const Temp& temp) {
    const fs::path selection = temp.Dir("attempt_source");
    BuildGame(selection, kFrenchExe);
    const Outcome first = Diagnose(selection);
    const std::string other_exe = DosExecutable("BAD MAZE VERSION", "1.2", "1.05", "second attempt");
    const fs::path second_selection = temp.Dir("attempt_second_source");
    BuildGame(second_selection, other_exe);
    sk::DiscoveryOptions options;
    options.diagnostics = true;
    const sk::DiscoveryResult second = sk::DiscoverInstallations(second_selection, options);
    const std::vector<std::string> second_block = sk::EditionDiagnosticsBlock(second, 2, "0.1.2");
    CHECK(!second_block.empty() && second_block.front() == "edition diagnostics begin: attempt 2");

    const fs::path dir = temp.Dir("attempt_logs");
    const fs::path current = dir / "stonekeep_031.log";
    const fs::path older = dir / "stonekeep_030.log";
    Write(older, SessionLog({"launcher: starting the game", "game: GOG.com English v1.2", "an earlier game session"}, {}, {}));
    Write(current, SessionLog({"launcher shown"}, first.block, {"a long line in between"}));
    {   // a second attempt in the same session is the one reported, the first only counted
        std::string text = Read(current);
        text += SessionLog({}, second_block, {});
        Write(current, text);
    }
    std::error_code ec;
    fs::last_write_time(older, fs::last_write_time(current, ec) - std::chrono::minutes(30), ec);

    const std::vector<sk::GameLog> logs = sk::FindGameLogs(dir, current);
    CHECK(logs.size() == 2 && logs.front().path == current);
    CHECK(logs.front().edition_attempt == 2);
    CHECK(sk::DefaultGameLog(logs) == 0);
    CHECK(sk::ChooseGameLog(logs, current) == 0);
    const sk::EditionAttempt attempt = sk::ReadEditionAttempt(current);
    CHECK(attempt.attempt == 2 && attempt.earlier_attempts == 1 && attempt.exe_sha256 == Hash(other_exe));
    CHECK(!Contains(attempt.block, Hash(kFrenchExe)));
    const auto package = sk::BuildIncidentPackage("Two attempts in one session", logs.front(), NotInstalledFacts(), PrivateData(), false);
    CHECK(package.has_value());
    if (package) {
        const std::string text = package->Value("log_text");
        CHECK(Contains(text, "attempt 2 in this session; 1 earlier attempt(s) left out"));
        CHECK(Contains(text, Hash(other_exe)) && !Contains(text, Hash(kFrenchExe)));
        CHECK(package->Value("exe_sha256") == Hash(other_exe));
    }

    // a session that ended in the launcher without starting the game is still offered when it holds an attempt
    Write(dir / "stonekeep_032.log", SessionLog({"launcher shown"}, first.block, {"launcher closed"}));
    const std::vector<sk::GameLog> all = sk::FindGameLogs(dir, current);
    const bool offered = std::any_of(all.begin(), all.end(), [](const sk::GameLog& log) { return log.name == "stonekeep_032.log" && log.HasEditionDiagnostics(); });
    CHECK(offered);
    Write(dir / "stonekeep_033.log", SessionLog({"launcher shown"}, {}, {"launcher closed"}));
    const std::vector<sk::GameLog> hidden = sk::FindGameLogs(dir, current);
    CHECK(std::none_of(hidden.begin(), hidden.end(), [](const sk::GameLog& log) { return log.name == "stonekeep_033.log"; }));
}

void TestReportSizeLimit(const Temp& temp) {
    const fs::path selection = temp.Dir("limit_source");
    BuildGame(selection, kFrenchExe);
    const Outcome outcome = Diagnose(selection);
    const fs::path dir = temp.Dir("limit_logs");
    const fs::path log = dir / "stonekeep_040.log";
    std::vector<std::string> after;
    for (int i = 0; i < 12000; ++i) after.push_back("line " + std::to_string(i) + " with C:\\Users\\ana.silva\\save.dat and 10.20.30.40");
    Write(log, SessionLog({"launcher shown"}, outcome.block, after));
    const std::vector<sk::GameLog> logs = sk::FindGameLogs(dir, log);
    CHECK(logs.size() == 1 && logs.front().HasEditionDiagnostics());
    const auto package = sk::BuildIncidentPackage("A very long session", logs.front(), NotInstalledFacts(), PrivateData(), false);
    CHECK(package.has_value());
    if (package) {
        const std::string text = package->Value("log_text");
        CHECK(text.size() <= sk::kMostLogBytes);
        CHECK(package->Value("log_clipped") == "yes");
        CHECK(text.rfind("Unknown edition diagnostics of attempt 1", 0) == 0);
        CHECK(Contains(text, Hash(kFrenchExe)) && Contains(text, "edition diagnostics end: attempt 1"));
        CHECK(Contains(text, "line 11999") && !Contains(text, "line 100 "));
        CHECK(!Contains(text, "ana.silva") && !Contains(text, "10.20.30.40"));
    }

    // a block larger than its share is shortened from the middle of the files list, its frame and summary kept
    std::vector<std::string> huge = {outcome.block.front()};
    huge.push_back(outcome.Summary());
    for (int i = 0; i < 1200; ++i) huge.push_back("    filler line " + std::to_string(i) + " of a very long list of files and their fingerprints");
    huge.push_back(outcome.block.back());
    const fs::path big_log = dir / "stonekeep_041.log";
    Write(big_log, SessionLog({"launcher shown"}, huge, {"the end"}));
    const std::vector<sk::GameLog> big = sk::FindGameLogs(dir, big_log);
    const auto clipped = sk::BuildIncidentPackage("A huge block of diagnostics", big.front(), NotInstalledFacts(), PrivateData(), false);
    CHECK(clipped.has_value());
    if (clipped) {
        const std::string text = clipped->Value("log_text");
        CHECK(text.size() <= sk::kMostLogBytes);
        CHECK(Contains(text, Hash(kFrenchExe)) && Contains(text, "shortened to fit the report"));
        CHECK(Contains(text, "edition diagnostics end: attempt 1") && Contains(text, "the end"));
        CHECK(clipped->Value("log_clipped") == "yes");
    }
}

void TestPrivacyFilterKeepsFingerprints() {
    const std::string sha = Hash("an executable");
    const std::string text = "  summary: candidate=1/1 state=Incompatible exe=SK.EXE exe_size=13 exe_sha256=" + sha +
                             " closest=none\n    CD/DATA/MASTER | CD folder | 9 | " + Hash(kMaster) + "\nfound in D:\\Games\\Stonekeep\\CD by ana.silva";
    const std::string scrubbed = sk::ScrubText(text, PrivateData());
    CHECK(Contains(scrubbed, sha) && Contains(scrubbed, Hash(kMaster)));
    CHECK(Contains(scrubbed, "CD/DATA/MASTER | CD folder | 9 |"));
    CHECK(!Contains(scrubbed, "ana.silva") && !Contains(scrubbed, "D:\\Games\\Stonekeep"));
    CHECK(Contains(scrubbed, "<install>"));
}

void TestWiring() {
    const std::string root = STONEKEEP_SOURCE_DIR;
    const std::string main_source = Read(root + "/src/launcher/main.cpp");
    CHECK(Contains(main_source, "options.diagnostics = true"));
    CHECK(Contains(main_source, "EditionDiagnosticsBlock"));
    CHECK(Contains(main_source, "Log().Retain()"));
    CHECK(Contains(main_source, "ShowRefusal"));
    CHECK(Contains(main_source, "nothing is sent automatically"));
    // refusing an edition never sends anything: only the Bug Report page's own Send button reaches the client
    CHECK(!Contains(main_source, "FileIncident") && !Contains(main_source, "PostJsonOverHttps"));
    const std::string page = Read(root + "/src/launcher/bug_report_page.cpp");
    const size_t refusal = page.find("void BugReportPage::ShowRefusal()");
    CHECK(refusal != std::string::npos);
    const size_t body_end = page.find("\n}", refusal);
    CHECK(body_end != std::string::npos && !Contains(page.substr(refusal, body_end - refusal), "FileIncident"));
}

void TestTranslations() {
    const std::string root = STONEKEEP_SOURCE_DIR;
    const char* rows[] = {
        "Unknown edition diagnostics",
        "Unknown edition diagnostics \xC2\xB7 imported later",
        "Report this edition",
        "Phrase::The technical details of this selection were saved in the log. Open the Bug Report page to review and send them; nothing is sent automatically.",
    };
    for (const char* language : {"en", "pt-BR"}) {
        const std::string table = Read(root + "/assets/translations/" + language + ".interface.txt");
        CHECK(!table.empty());
        for (const char* row : rows) CHECK(Contains(table, std::string("\n") + row + "\t"));
    }
}

}  // namespace

int main() {
    const fs::path catalog = fs::temp_directory_path() / "stonekeep_edition_diagnostics_catalog.ini";
    std::ofstream(catalog, std::ios::binary) << Catalog();
    const std::string catalog_text = catalog.string();
#ifdef _WIN32
    _putenv_s("STONEKEEP_VERSIONS_FILE", catalog_text.c_str());
#else
    setenv("STONEKEEP_VERSIONS_FILE", catalog_text.c_str(), 1);
#endif
    {
        Temp temp;
        TestFolder(temp);
        TestCdFolder(temp);
        TestIsoAndBinCue(temp);
        TestZip(temp);
        TestKnownExecutableWithDivergentData(temp);
        TestSameSizeOtherExecutable(temp);
        TestSeveralExecutablesAndEditions(temp);
        TestReadyEditionsAreUntouched(temp);
        TestMalformedExecutables(temp);
        TestNothingIsChanged(temp);
        TestCancellation(temp);
        TestProgressCountsBytes(temp);
        TestLogRetention(temp);
        TestBugReportWithoutAGame(temp);
        TestBugReportWithAnotherEditionInstalled(temp);
        TestSelectionOfTheAttempt(temp);
        TestReportSizeLimit(temp);
    }
    TestPrivacyFilterKeepsFingerprints();
    TestWiring();
    TestTranslations();
    std::error_code ec;
    fs::remove(catalog, ec);
    if (g_failures == 0) std::printf("stonekeep_edition_diagnostics_tests: %d checks passed\n", g_checks);
    return g_failures == 0 ? 0 : 1;
}
