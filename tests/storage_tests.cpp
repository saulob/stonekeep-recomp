// The portable storage layout, the redirect of the player's files, the numbered
// logs with their retention and captures, and the crash report. Headless: every file operation happens in a temporary
// folder this test creates and removes, after checking that the path is inside the temporary root.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "core/crash_report.h"
#include "core/game_config.h"
#include "core/ini.h"
#include "core/log.h"
#include "core/paths.h"
#include "core/save_guard.h"
#include "core/save_vfs.h"
#include "core/save_preview.h"
#include "core/sha256.h"

namespace fs = std::filesystem;

namespace {

int g_checks = 0;

#define CHECK(condition)                                                                       \
    do {                                                                                       \
        ++g_checks;                                                                            \
        if (!(condition)) {                                                                    \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);          \
            std::exit(1);                                                                      \
        }                                                                                      \
    } while (0)

class TempRoot {
public:
    TempRoot() {
        static int counter = 0;
        std::error_code ec;
        const fs::path base = fs::weakly_canonical(fs::temp_directory_path(), ec);
        root_ = base / ("stonekeep_storage_" + std::to_string(++counter) + "_" +
                        std::to_string(static_cast<unsigned long long>(std::chrono::steady_clock::now().time_since_epoch().count())));
        fs::remove_all(root_, ec);
        fs::create_directories(root_, ec);
    }
    ~TempRoot() {
        std::error_code ec;
        if (sk::IsSafeRemovalTarget(root_, fs::weakly_canonical(fs::temp_directory_path(), ec))) fs::remove_all(root_, ec);
    }
    const fs::path& path() const { return root_; }
    fs::path operator/(const char* name) const { return root_ / name; }

private:
    fs::path root_;
};

void Write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}

std::string Read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream all;
    all << in.rdbuf();
    return all.str();
}

std::string Hash(const fs::path& path) {
    std::string hex;
    sk::Sha256File(path, &hex);
    return hex;
}

// Every regular file under `root` with its hash: to prove a tree was not touched.
std::vector<std::pair<std::string, std::string>> Snapshot(const fs::path& root) {
    std::vector<std::pair<std::string, std::string>> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; it != end; it.increment(ec))
        if (it->is_regular_file(ec)) out.emplace_back(sk::PathToUtf8(fs::relative(it->path(), root)), Hash(it->path()));
    std::sort(out.begin(), out.end());
    return out;
}

#ifdef _WIN32
#define TEST_ROOT "S:"
#else
#define TEST_ROOT ""
#endif

// ---- the layout ----------------------------------------------------------------------------------------------------

void TestDevelopmentLayout() {
    const fs::path repo = fs::path(TEST_ROOT "/work/stonekeep");
    for (const fs::path& exe_dir : {repo / "build" / "stage", repo / "build" / "cmake" / "clang64",
                                    repo / "build" / "cmake" / "clang64" / "bin"}) {
        sk::LayoutInput input;
        input.exe_dir = exe_dir;
        const sk::Layout layout = sk::ResolveLayout(input);
        CHECK(layout.mode == sk::LayoutMode::kDevelopment);
        CHECK(layout.root == sk::Absolute(repo));
        CHECK(layout.prepared_dir == sk::Absolute(repo) / "game" / "prepared");
        CHECK(layout.user_dir == sk::Absolute(repo) / "user");
        CHECK(layout.settings_file == sk::Absolute(repo) / "user" / "stonekeep.ini");
        CHECK(layout.logs_dir == sk::Absolute(repo) / "build" / "logs");
        CHECK(layout.build_logs_dir == sk::Absolute(repo) / "build" / "logs" / "build");
        // What a build clean removes (build\cmake, build\stage) holds none of the data.
        for (const fs::path& kept : {layout.prepared_dir, layout.user_dir, layout.saves_dir, layout.config_dir, layout.settings_file})
            CHECK(!sk::IsPathInside(kept, sk::Absolute(repo) / "build" / "cmake") && !sk::IsPathInside(kept, sk::Absolute(repo) / "build" / "stage"));
    }
    sk::LayoutInput elsewhere;
    elsewhere.exe_dir = repo / "build" / "tests";
    CHECK(sk::ResolveLayout(elsewhere).mode == sk::LayoutMode::kPortable);
}

void TestPortableLayout() {
    sk::LayoutInput input;
    input.exe_dir = fs::path(TEST_ROOT "/Games/Stonekeep");
    const sk::Layout layout = sk::ResolveLayout(input);
    CHECK(layout.mode == sk::LayoutMode::kPortable && layout.root == sk::Absolute(input.exe_dir));
    CHECK(layout.prepared_dir == layout.root / "game" / "prepared" && layout.user_dir == layout.root / "user");
    CHECK(layout.logs_dir == layout.root / "logs" && layout.build_logs_dir.empty());
    CHECK(layout.saves_dir == layout.user_dir / "saves" && layout.config_dir == layout.user_dir / "config" &&
          layout.cache_dir == layout.user_dir / "cache");
    CHECK(sk::PathToUtf8(layout.settings_file.filename()) == "stonekeep.ini");

    input.portable_dir = TEST_ROOT "/Portable";
    const sk::Layout moved = sk::ResolveLayout(input);
    CHECK(moved.root == sk::Absolute(TEST_ROOT "/Portable") && moved.user_dir == moved.root / "user");

    input.user_dir = TEST_ROOT "/Elsewhere/user";
    input.logs_dir = TEST_ROOT "/Elsewhere/logs";
    input.game_dir = TEST_ROOT "/Elsewhere/game";
    const sk::Layout explicit_paths = sk::ResolveLayout(input);
    CHECK(explicit_paths.user_dir == sk::Absolute(TEST_ROOT "/Elsewhere/user") && explicit_paths.logs_dir == sk::Absolute(TEST_ROOT "/Elsewhere/logs") &&
          explicit_paths.prepared_dir == sk::Absolute(TEST_ROOT "/Elsewhere/game"));
    CHECK(explicit_paths.settings_file == explicit_paths.user_dir / "stonekeep.ini");
}

void TestLayoutIgnoresTheWorkingDirectory() {
    TempRoot a, b;
    sk::LayoutInput input;
    input.exe_dir = fs::path(TEST_ROOT "/Games/Stonekeep");
    const fs::path before = fs::current_path();
    fs::current_path(a.path());
    const sk::Layout first = sk::ResolveLayout(input);
    fs::current_path(b.path());
    const sk::Layout second = sk::ResolveLayout(input);
    fs::current_path(before);
    CHECK(first.root == second.root && first.user_dir == second.user_dir && first.logs_dir == second.logs_dir);
    CHECK(first.prepared_dir == second.prepared_dir && first.settings_file == second.settings_file);
    CHECK(!sk::IsPathInside(first.user_dir, a.path()) && !sk::IsPathInside(second.user_dir, b.path()));
}

void TestLinuxLayout() {
    sk::LayoutInput input;
    input.linux = true;
    input.exe_dir = "/tmp/.mount_stoneAbC/usr/bin";
    input.appimage = "/home/player/Games/Stonekeep.AppImage";
    input.home = "/home/player";
    input.writable = [](const fs::path&) { return true; };
    const sk::Layout beside = sk::ResolveLayout(input);
    CHECK(beside.mode == sk::LayoutMode::kPortable && beside.root == sk::Absolute("/home/player/Games"));
    CHECK(beside.user_dir == beside.root / "user" && beside.logs_dir == beside.root / "logs");

    input.writable = [](const fs::path&) { return false; };
    const sk::Layout read_only = sk::ResolveLayout(input);
    CHECK(read_only.mode == sk::LayoutMode::kUserData);
    CHECK(read_only.root == sk::Absolute("/home/player/.local/share/stonekeep-recompiled"));
    input.xdg_data_home = "/home/player/data";
    CHECK(sk::ResolveLayout(input).root == sk::Absolute("/home/player/data/stonekeep-recompiled"));

    input.portable_dir = "/srv/stonekeep";
    const sk::Layout given = sk::ResolveLayout(input);
    CHECK(given.root == sk::Absolute("/srv/stonekeep") && given.user_dir == given.root / "user");

    sk::LayoutInput plain;
    plain.linux = true;
    plain.exe_dir = "/opt/stonekeep";
    CHECK(sk::ResolveLayout(plain).root == sk::Absolute("/opt/stonekeep"));
}

void TestEditionsAreSeparate() {
    sk::Layout layout = sk::ResolveLayout([] {
        sk::LayoutInput input;
        input.exe_dir = fs::path(TEST_ROOT "/Games/Stonekeep");
        return input;
    }());
    sk::SetLayoutForTesting(&layout);
    CHECK(sk::InstallDirFor("gog-en") == layout.prepared_dir / "gog-en" && sk::InstallDir() == sk::InstallDirFor("gog-en"));
    CHECK(sk::InstallDirFor("gog-ptbr") != sk::InstallDirFor("gog-en"));
    CHECK(sk::SavesDirFor("gog-en") != sk::SavesDirFor("gog-ptbr") && sk::SavesDirFor("gog-en") == layout.saves_dir / "gog-en");
    CHECK(sk::GameConfigDirFor("gog-ptbr") == layout.config_dir / "gog-ptbr" && sk::SessionDirFor("gog-fr") == layout.cache_dir / "gog-fr");
    CHECK(sk::EditionFolder("a/b c") == "a_b_c" && sk::EditionFolder("") == "gog-en");
    CHECK(sk::StagingRoot() == layout.cache_dir / "staging");
    sk::SetLayoutForTesting(nullptr);
}

// ---- which files are which -----------------------------------------------------------------------------------------

void TestClassification() {
    using sk::FileClass;
    CHECK(sk::ClassifyGameFile("CONFIG") == FileClass::kConfig && sk::ClassifyGameFile("\\config") == FileClass::kConfig);
    for (const char* slot : {"savegame\\game00\\gameinfo.sav", "SAVEGAME\\GAME19\\level01.SAV", "savegame/game05/notes.dat", "\\savegame\\game03", "savegame\\game04\\"})
        CHECK(sk::ClassifyGameFile(slot) == FileClass::kPersistent);
    for (const char* work : {"savegame", "savegame\\bmap.dat", "SAVEGAME\\*.SAV", "savegame\\voiceshd", "savegame\\level01a.SAV", "savegame\\runes.dat",
                             "savegame\\imptext.txt", "savegame\\inven.txt", "savegame\\notes.dat", "savegame\\game", "savegame\\game1\\x", "savegame\\game100\\x", "testfp0.dat", "TESTFP14.DAT"})
        CHECK(sk::ClassifyGameFile(work) == FileClass::kSession);
    for (const char* original : {"SK.EXE", "PATCH\\SK_V12.EXE", "DATA\\GROUP01", "CD\\DATA\\VOICES", "CD\\MOVIES\\CRACK.MVE", "install.ini", "SK.DAT",
                                 "CONFIG.BAK", "savegames\\x", "mysavegame\\x", "testfp.dat", "testfpa.dat", "testfp0.dat.bak"})
        CHECK(sk::ClassifyGameFile(original) == FileClass::kOriginal);
}

void TestStartWrites() {
    using sk::PathOp;
    TempRoot root;
    const fs::path game = root.path() / "game";
    Write(game / "CONFIG", "config");
    Write(game / "SK.EXE", "program");
    const auto expected = [&](const char* path, PathOp op, const char* program = "PATCH/SK_V12.EXE") { return sk::IsStartWrite(game, program, path, op); };
    CHECK(expected("SK_V12.DAT", PathOp::kCreate) && expected("\\sk_v12.dat", PathOp::kWrite) && expected("SK.DAT", PathOp::kCreate, "SK.EXE"));
    CHECK(expected("GROUP01", PathOp::kDelete) && expected("PATCH", PathOp::kMkdir) && expected("DATA", PathOp::kMkdir));
    // Anything that would change a file of the release, or is somewhere else, is not.
    CHECK(!expected("SK.EXE", PathOp::kDelete) && !expected("config", PathOp::kDelete) && !expected("SK.DAT", PathOp::kCreate) && !expected("SK_V12.DAT", PathOp::kRead));
    CHECK(!expected("DATA\\GROUP01", PathOp::kDelete) && !expected("DATA\\SK_V12.DAT", PathOp::kCreate) && !expected("OTHER", PathOp::kMkdir) && !expected("", PathOp::kCreate));
    CHECK(sk::ClassifyGameFile("SK_V12.DAT") == sk::FileClass::kOriginal);

    // What the program logs for it.
    const auto kind = [&](const char* path, PathOp op) { return sk::ClassifyOwnWrite(game, "PATCH/SK_V12.EXE", path, op); };
    CHECK(kind("SK_V12.DAT", PathOp::kCreate) == sk::OwnWrite::kFirstRunMarker && kind("GROUP01", PathOp::kDelete) == sk::OwnWrite::kStartHousekeeping);
    CHECK(kind("DATA", PathOp::kMkdir) == sk::OwnWrite::kStartHousekeeping && kind("SK.EXE", PathOp::kDelete) == sk::OwnWrite::kUnexpected);
    CHECK(kind("CONFIG", PathOp::kWrite) == sk::OwnWrite::kUnexpected && kind("CONFIG", PathOp::kRead) == sk::OwnWrite::kNone);
    CHECK(kind("", PathOp::kWrite) == sk::OwnWrite::kNone && kind("SK.EXE", PathOp::kRenameFrom) == sk::OwnWrite::kNone);
}

sk::SaveRoots Roots(const TempRoot& root) {
    return {root.path() / "game" / "prepared" / "gog-en", root.path() / "user" / "config" / "gog-en",
            root.path() / "user" / "saves" / "gog-en", root.path() / "user" / "cache" / "gog-en", {}};
}

std::string HostPath(const sk::SaveRoots& roots, const std::string& dos) { return sk::PathToUtf8(roots.game) + dos; }

void TestRelativeToGame() {
    TempRoot root;
    const sk::SaveRoots roots = Roots(root);
    CHECK(sk::RelativeToGame(roots.game, HostPath(roots, "\\savegame\\game01\\gameinfo.sav")) == "savegame\\game01\\gameinfo.sav");
    CHECK(sk::RelativeToGame(roots.game, HostPath(roots, "/savegame/bmap.dat")) == "savegame\\bmap.dat");
    CHECK(sk::RelativeToGame(roots.game, sk::PathToUtf8(roots.game)).empty());
    CHECK(sk::RelativeToGame(roots.game, sk::PathToUtf8(roots.game) + "-other\\savegame\\x").empty());
    CHECK(sk::RelativeToGame(roots.game, sk::PathToUtf8(root.path() / "elsewhere" / "savegame" / "x")).empty());
    CHECK(sk::StorageFor(roots, "CONFIG") == roots.config_dir / "CONFIG");
    CHECK(sk::StorageFor(roots, "savegame\\game02\\a.sav") == roots.saves_dir / "savegame" / "game02" / "a.sav");
    CHECK(sk::StorageFor(roots, "savegame\\level01a.SAV") == roots.session_dir / "savegame" / "level01a.SAV");
    CHECK(sk::StorageFor(roots, "DATA\\GROUP01").empty());
}

void TestSaveRedirect() {
    TempRoot root;
    const sk::SaveRoots roots = Roots(root);
    Write(roots.game / "CONFIG", "music_vol=5\r\n");
    Write(roots.game / "DATA" / "GROUP01", "g");
    Write(roots.game / "savegame" / "game00" / "gameinfo.sav", "old install copy");
    const auto snapshot = Snapshot(roots.game);
    std::string out, error;

    // Originals are never redirected, whatever the operation.
    for (sk::PathOp op : {sk::PathOp::kRead, sk::PathOp::kWrite, sk::PathOp::kCreate, sk::PathOp::kDelete, sk::PathOp::kFind})
        CHECK(!sk::MapGamePath(roots, HostPath(roots, "\\DATA\\GROUP01"), op, &out, &error));

    // Reading before the player has written: the game folder's copy (CONFIG) or nothing at all (a slot).
    CHECK(!sk::MapGamePath(roots, HostPath(roots, "\\CONFIG"), sk::PathOp::kRead, &out, &error));
    CHECK(!sk::MapGamePath(roots, HostPath(roots, "\\savegame\\game03\\gameinfo.dat"), sk::PathOp::kRead, &out, &error));

    // A first write to CONFIG copies the release's file, so nothing the game reads is lost.
    CHECK(sk::MapGamePath(roots, HostPath(roots, "\\CONFIG"), sk::PathOp::kWrite, &out, &error) && out == sk::PathToUtf8(roots.config_dir / "CONFIG"));
    CHECK(Read(roots.config_dir / "CONFIG") == "music_vol=5\r\n");
    Write(roots.config_dir / "CONFIG", "music_vol=9\r\n");
    CHECK(sk::MapGamePath(roots, HostPath(roots, "\\config"), sk::PathOp::kRead, &out, &error) && out == sk::PathToUtf8(roots.config_dir / "CONFIG"));
    CHECK(Read(roots.game / "CONFIG") == "music_vol=5\r\n");

    // mkdir and create make their folders in the player's tree.
    CHECK(sk::MapGamePath(roots, HostPath(roots, "\\savegame"), sk::PathOp::kMkdir, &out, &error) && out == sk::PathToUtf8(roots.session_dir / "savegame"));
    CHECK(fs::is_directory(roots.session_dir));
    CHECK(sk::MapGamePath(roots, HostPath(roots, "\\savegame\\game04"), sk::PathOp::kMkdir, &out, &error));
    CHECK(out == sk::PathToUtf8(roots.saves_dir / "savegame" / "game04") && fs::is_directory(roots.saves_dir / "savegame"));
    CHECK(sk::MapGamePath(roots, HostPath(roots, "\\savegame\\game04\\gameinfo.sav"), sk::PathOp::kCreate, &out, &error));
    CHECK(out == sk::PathToUtf8(roots.saves_dir / "savegame" / "game04" / "gameinfo.sav"));
    Write(roots.saves_dir / "savegame" / "game04" / "gameinfo.sav", "slot 4");
#ifdef _WIN32
    CHECK(sk::MapGamePath(roots, HostPath(roots, "\\SAVEGAME\\GAME04\\GAMEINFO.SAV"), sk::PathOp::kRead, &out, &error));
#endif
    CHECK(sk::MapGamePath(roots, HostPath(roots, "\\savegame\\game04\\*.*"), sk::PathOp::kFind, &out, &error));
    CHECK(out == sk::PathToUtf8(roots.saves_dir / "savegame" / "game04" / "*.*"));
    CHECK(!sk::MapGamePath(roots, HostPath(roots, "\\savegame\\game05\\*.*"), sk::PathOp::kFind, &out, &error));

    // The session's work files and the slot's are in different trees; the game's rename between them is the host's to do.
    CHECK(sk::MapGamePath(roots, HostPath(roots, "\\savegame\\level01a.SAV"), sk::PathOp::kCreate, &out, &error));
    CHECK(out == sk::PathToUtf8(roots.session_dir / "savegame" / "level01a.SAV"));
    Write(roots.session_dir / "savegame" / "level01a.SAV", "floor");
    CHECK(sk::MapGamePath(roots, HostPath(roots, "\\savegame\\*.SAV"), sk::PathOp::kFind, &out, &error));
    CHECK(out == sk::PathToUtf8(roots.session_dir / "savegame" / "*.SAV"));

    // A delete reaches only the player's copy; the old install's file in the game folder stays.
    CHECK(sk::MapGamePath(roots, HostPath(roots, "\\savegame\\game00\\gameinfo.sav"), sk::PathOp::kDelete, &out, &error));
    CHECK(out == sk::PathToUtf8(roots.saves_dir / "savegame" / "game00" / "gameinfo.sav") && !fs::exists(out));

    CHECK(Snapshot(roots.game) == snapshot);
    CHECK(error.empty());

    // Another edition's roots never meet this one's.
    const sk::SaveRoots other{root.path() / "game" / "prepared" / "gog-ptbr", root.path() / "user" / "config" / "gog-ptbr",
                              root.path() / "user" / "saves" / "gog-ptbr", root.path() / "user" / "cache" / "gog-ptbr", {}};
    CHECK(sk::MapGamePath(other, sk::PathToUtf8(other.game) + "\\savegame\\game04\\gameinfo.sav", sk::PathOp::kCreate, &out, &error));
    CHECK(sk::IsPathInside(out, root.path() / "user" / "saves" / "gog-ptbr") && !fs::exists(out));
    CHECK(!sk::MapGamePath(other, sk::PathToUtf8(other.game) + "\\savegame\\game04\\gameinfo.sav", sk::PathOp::kRead, &out, &error));
}

// The CONFIG the port writes is the player's copy; the release's file in the game folder is the seed.
void TestGameConfigOutsideTheGameFolder() {
    TempRoot root;
    const sk::SaveRoots roots = Roots(root);
    Write(roots.game / "CONFIG", "CD=D:\\\r\nmusic_vol=5\r\nsfx_vol=8\r\n");
    sk::GameOptions options;
    options.music = 2;
    std::string error;
    CHECK(sk::UpdateGameConfigFile(roots.config_dir / "CONFIG", roots.game / "CONFIG", options, &error));
    CHECK(Read(roots.config_dir / "CONFIG") == "CD=D:\\\r\nmusic_vol=2\r\nsfx_vol=8\r\n");
    CHECK(Read(roots.game / "CONFIG") == "CD=D:\\\r\nmusic_vol=5\r\nsfx_vol=8\r\n");
    options.music = -1;
    options.sfx = 4;
    CHECK(sk::UpdateGameConfigFile(roots.config_dir / "CONFIG", roots.game / "CONFIG", options, &error));
    CHECK(Read(roots.config_dir / "CONFIG") == "CD=D:\\\r\nmusic_vol=2\r\nsfx_vol=4\r\n");
    CHECK(!sk::UpdateGameConfigFile(roots.config_dir / "none" / "CONFIG", roots.game / "missing", options, &error) && !error.empty());
}

// A reinstall replaces only the prepared folder; the saves, the CONFIG and the settings are elsewhere and stay.
void TestReinstallKeepsPlayerData() {
    TempRoot root;
    const sk::SaveRoots roots = Roots(root);
    Write(roots.saves_dir / "savegame" / "game01" / "gameinfo.sav", "my slot");
    Write(roots.config_dir / "CONFIG", "music_vol=9\r\n");
    Write(root.path() / "user" / "stonekeep.ini", "[display]\nmode = windowed\n");
    Write(roots.session_dir / "savegame" / "level01a.SAV", "floor");
    Write(roots.game / "DATA" / "GROUP01", "old");
    const auto user_before = Snapshot(root.path() / "user");
    fs::remove_all(roots.game);
    Write(roots.game / "DATA" / "GROUP01", "new");
    CHECK(Snapshot(root.path() / "user") == user_before);
    CHECK(Read(roots.game / "DATA" / "GROUP01") == "new");
}

// ---- logs ----------------------------------------------------------------------------------------------------------

void TestLogNumbering() {
    TempRoot root;
    const fs::path logs = root.path() / "logs";
    std::set<std::string> seen;
    for (int i = 0; i < 4; ++i) {
        sk::Logger logger;
        CHECK(logger.Open("stonekeep", logs));
        CHECK(seen.insert(logger.session()).second);
        logger.Info("session " + std::to_string(i));
    }
    CHECK(seen == std::set<std::string>({"stonekeep_001", "stonekeep_002", "stonekeep_003", "stonekeep_004"}));
    CHECK(Read(logs / "stonekeep_001.log").find("session 0") != std::string::npos);
    CHECK(Read(logs / "stonekeep_004.log").find("session 3") != std::string::npos);

    // Deleting the newest log does not hand its number out again while a dump or a crash report keeps it.
    Write(logs / "stonekeep_005.dmp", "dump");
    Write(logs / "stonekeep_006_2.dmp", "second dump");
    sk::Logger next;
    CHECK(next.Open("stonekeep", logs) && next.session() == "stonekeep_007");
    // A file already there is never opened for writing.
    Write(logs / "stonekeep_008.log", "someone else's");
    next.Close();
    sk::Logger after;
    CHECK(after.Open("stonekeep", logs) && after.session() == "stonekeep_009" && Read(logs / "stonekeep_008.log") == "someone else's");
    // Launcher and game number separately.
    sk::Logger launcher;
    CHECK(launcher.Open("launcher", logs) && launcher.session() == "launcher_001");
    CHECK(sk::HighestSession(logs, "stonekeep") == 9 && sk::HighestSession(logs, "launcher") == 1);
}

void TestRetentionKeepsWhatMatters() {
    TempRoot root;
    const fs::path logs = root.path() / "logs";
    for (int i = 1; i <= 120; ++i) {
        char name[32];
        std::snprintf(name, sizeof name, "stonekeep_%03d.log", i);
        Write(logs / name, "x");
    }
    Write(logs / "stonekeep_003.crash.txt", "crash");
    Write(logs / "stonekeep_003.dmp", "dump");
    Write(logs / "stonekeep_010_2.dmp", "second dump");
    Write(logs / "stonekeep_020" / "scene_capture_1" / "memory.bin", "capture");
    Write(logs / "scene_capture_1" / "memory.bin", "capture of an old version");
    Write(logs / "launcher_001.log", "launcher");
    const int removed = sk::PruneSessions(logs, "stonekeep", sk::kSessionsKept, "stonekeep_120");
    CHECK(removed > 0);
    std::error_code ec;
    for (const char* kept : {"stonekeep_003.log", "stonekeep_003.crash.txt", "stonekeep_003.dmp", "stonekeep_010.log", "stonekeep_020.log", "stonekeep_120.log",
                             "stonekeep_119.log", "stonekeep_074.log"})
        CHECK(fs::exists(logs / kept, ec));
    CHECK(fs::exists(logs / "stonekeep_020" / "scene_capture_1" / "memory.bin") && fs::exists(logs / "stonekeep_010_2.dmp"));
    CHECK(!fs::exists(logs / "stonekeep_001.log", ec) && !fs::exists(logs / "stonekeep_002.log", ec) && !fs::exists(logs / "stonekeep_050.log", ec) &&
          !fs::exists(logs / "stonekeep_073.log", ec));
    CHECK(fs::exists(logs / "scene_capture_1" / "memory.bin") && fs::exists(logs / "launcher_001.log"));
    // The newest 50 sessions stay counted; protected sessions do not make room for more removals.
    int logs_left = 0;
    for (const auto& entry : fs::directory_iterator(logs, ec)) logs_left += entry.path().filename().string().rfind("stonekeep_", 0) == 0 && entry.path().extension() == ".log";
    CHECK(logs_left >= sk::kSessionsKept && logs_left <= sk::kSessionsKept + 3);
    CHECK(sk::PruneSessions(logs, "stonekeep", sk::kSessionsKept, "stonekeep_120") == 0);
}

void TestCapturesBelongToTheirSession() {
    TempRoot root;
    const fs::path logs = root.path() / "logs";
    fs::path first_capture;
    {
        sk::Logger logger;
        CHECK(logger.Open("stonekeep", logs));
        first_capture = logger.NewCaptureDir();
        CHECK(first_capture == logs / "stonekeep_001" / "scene_capture_1" && fs::is_directory(first_capture));
        Write(first_capture / "memory.bin", "session one capture");
        CHECK(logger.NewCaptureDir() == logs / "stonekeep_001" / "scene_capture_2");
        CHECK(sk::SessionHasArtifacts(logs, "stonekeep_001"));
    }
    {
        sk::Logger logger;
        CHECK(logger.Open("stonekeep", logs) && logger.session() == "stonekeep_002");
        const fs::path capture = logger.NewCaptureDir();
        CHECK(capture == logs / "stonekeep_002" / "scene_capture_1" && capture != first_capture);
        Write(capture / "memory.bin", "session two capture");
    }
    CHECK(Read(first_capture / "memory.bin") == "session one capture");
    CHECK(Read(logs / "stonekeep_002" / "scene_capture_1" / "memory.bin") == "session two capture");
    // The tools that take a capture folder take either layout.
    Write(logs / "scene_capture_7" / "memory.bin", "old layout");
    CHECK(fs::exists(logs / "scene_capture_7" / "memory.bin") && fs::exists(logs / "stonekeep_001" / "scene_capture_1" / "memory.bin"));
}

void TestDetailedLoggingOff() {
    TempRoot root;
    const fs::path logs = root.path() / "logs";
    {
        sk::Logger logger;
        CHECK(logger.Open("stonekeep", logs));
        logger.SetDetailed(false);
        logger.Info("clean");
        logger.Finish(true);
    }
    CHECK(!fs::exists(logs / "stonekeep_001.log"));
    {
        sk::Logger logger;
        CHECK(logger.Open("stonekeep", logs));
        logger.SetDetailed(false);
        logger.Finish(false);
    }
    CHECK(fs::exists(logs / "stonekeep_001.log"));
    {
        sk::Logger logger;
        CHECK(logger.Open("stonekeep", logs));
        logger.SetDetailed(false);
        CHECK(!logger.NewCaptureDir().empty());
        logger.Finish(true);
    }
    CHECK(fs::exists(logs / "stonekeep_002.log"));
    {
        sk::Logger logger;
        CHECK(logger.Open("stonekeep", logs));
        logger.SetDetailed(false);
        Write(logger.CrashReportPath(), "crash");
        logger.Finish(true);
    }
    CHECK(fs::exists(logs / "stonekeep_003.log"));
    {
        sk::Logger logger;
        CHECK(logger.Open("stonekeep", logs));
        logger.Info("kept");
        logger.Finish(true);
    }
    CHECK(fs::exists(logs / "stonekeep_004.log"));
}

// ---- the crash report ----------------------------------------------------------------------------------------------

void TestCrashReport() {
    CrashReport report;
    std::memset(&report, 0, sizeof report);
    report.event = "Windows unhandled exception";
    report.version = "0.9.1";
    report.game_build = "built Dec  6 2026";
    report.session = "stonekeep_042";
    report.original = "GOG.com English v1.2 (gog-en), SK.EXE SHA-256 5517ddeb";
    report.uptime_ms = 3723000;
    report.code = 0xC0000005u;
    report.address = 0x140123456ull;
    report.location = "stonekeep.exe+0x123456";
    report.parameter_count = 2;
    report.parameters[0] = 1;
    report.parameters[1] = 0x1000;
    report.thread_id = 77;
    report.process_id = 88;
    report.context = "Paths: portable layout\nGuest: sub_00415607";
    char text[2048];
    const size_t n = crash_report_format(&report, text, sizeof text);
    const std::string out(text, n);
    for (const char* needle : {"CRASH REPORT", "Product: Stonekeep Recompiled 0.9.1", "Session: stonekeep_042", "Port build: built Dec  6 2026",
                               "Original game: GOG.com English v1.2 (gog-en)", "Uptime: 01:02:03", "Exception code: 0xC0000005 (ACCESS_VIOLATION)",
                               "Exception address: 0x0000000140123456", "Faulting module: stonekeep.exe+0x123456", "Memory access: write",
                               "Referenced address: 0x0000000000001000", "Thread ID: 77", "Paths: portable layout", "Guest: sub_00415607"})
        CHECK(out.find(needle) != std::string::npos);
    char tiny[40];
    CHECK(crash_report_format(&report, tiny, sizeof tiny) < sizeof tiny && std::strlen(tiny) < sizeof tiny);
    CHECK(std::strcmp(crash_exception_name(0xC00000FDu), "STATUS_STACK_OVERFLOW") == 0 && crash_exception_name(0x12345678u) == nullptr);

    char dump[300];
    CHECK(crash_dump_path(dump, sizeof dump, "C:\\game\\logs\\stonekeep_042.log", 1) && std::string(dump) == "C:\\game\\logs\\stonekeep_042.dmp");
    CHECK(crash_dump_path(dump, sizeof dump, "C:\\game\\logs\\stonekeep_042.log", 3) && std::string(dump) == "C:\\game\\logs\\stonekeep_042_3.dmp");
    CHECK(crash_dump_path(dump, sizeof dump, "/home/p/logs/stonekeep_042.log", 2) && std::string(dump) == "/home/p/logs/stonekeep_042_2.dmp");
    CHECK(!crash_dump_path(dump, sizeof dump, "C:\\dir.d\\nolog", 1) && !crash_dump_path(dump, 8, "C:\\game\\logs\\stonekeep_042.log", 1));
    CHECK(!crash_dump_path(dump, sizeof dump, nullptr, 1));
}

void TestSavePreviews() {
    TempRoot temp;
    const auto saves = temp / "edition";
    const auto slot = saves / "savegame" / "game19";
    const auto file = saves / "previews" / "game19.skp";
    const auto dat = slot / "GAMEINFO.DAT", sav = slot / "gameinfo.sav";
    sk::SavePreview picture{640, 480, std::vector<uint32_t>(640 * 480, 0x00334455)};
    picture.pixels.back() = 0x00abcdef;
    CHECK(!sk::WriteSavePreview(saves, 19, picture));
    Write(dat, "teste");
    Write(sav, "party");
    CHECK(!sk::ReadSavePreview(saves, 19));
    CHECK(!sk::WriteSavePreview(saves, -1, picture));
    CHECK(!sk::WriteSavePreview(saves, 20, picture));
    CHECK(sk::WriteSavePreview(saves, 19, picture));
    const auto first = sk::ReadSavePreview(saves, 19);
    CHECK(first && first->width == 640 && first->height == 480 && first->pixels == picture.pixels);
    CHECK(Read(dat) == "teste" && Read(sav) == "party");
    CHECK(!sk::ReadSavePreview(temp / "other", 19));
    Write(dat, "outro");
    CHECK(!sk::ReadSavePreview(saves, 19));
    Write(dat, "teste");
    Write(sav, "other");
    CHECK(!sk::ReadSavePreview(saves, 19));
    picture.pixels.front() = 0x00bb7700;
    CHECK(sk::WriteSavePreview(saves, 19, picture));
    const auto second = sk::ReadSavePreview(saves, 19);
    CHECK(second && second->pixels == picture.pixels);
    picture.pixels.pop_back();
    CHECK(!sk::WriteSavePreview(saves, 19, picture));
    auto bytes = Read(file);
    CHECK(bytes.size() > 140);
    Write(file, bytes.substr(0, bytes.size() - 1));
    CHECK(!sk::ReadSavePreview(saves, 19));
    bytes[7] = 127;
    Write(file, bytes);
    CHECK(!sk::ReadSavePreview(saves, 19));
}

constexpr size_t kNameFileSize = 4300, kPartyFileSize = 5000;

void WriteSaveFiles(const fs::path& folder, char text) {
    Write(folder / "gameinfo.dat", std::string(kNameFileSize, text));
    Write(folder / "gameinfo.sav", std::string("\1\0" "1.05", 6) + std::string(kPartyFileSize - 6, text));
    Write(folder / "level01a.SAV", std::string(500, text));
}

using Files = std::vector<std::pair<std::string, std::string>>;

struct SavedEdition {
    TempRoot temp;
    fs::path saves = temp.path() / sk::PathFromUtf8("S\xC3\xA4ve Gr\xC3\xB6\xC3\x9F" "e") / "gog-de";
    fs::path other_edition = temp.path() / "gog-en";
    sk::SaveGuardOptions options;
    Files earlier, later, neighbour, elsewhere;

    SavedEdition() {
        options.attempts = 2;
        options.pause_ms = 0;
        WriteSaveFiles(temp.path() / "later", 'n');
        later = Snapshot(temp.path() / "later");
        WriteSaveFiles(Slot(3), 'e');
        WriteSaveFiles(Slot(4), 'x');
        WriteSaveFiles(other_edition / "savegame" / "game03", 'y');
        earlier = Snapshot(Slot(3));
        neighbour = Snapshot(Slot(4));
        elsewhere = Snapshot(other_edition);
    }
    fs::path Slot(int slot) const { return saves / "savegame" / ("game0" + std::to_string(slot)); }
    bool Settled() const { return !fs::exists(saves / "pending") || fs::is_empty(saves / "pending"); }
    void CheckOthers() const { CHECK(Snapshot(Slot(4)) == neighbour && Snapshot(other_edition) == elsewhere); }
    bool Save(bool written, std::string* error) {
        if (!sk::BeginSave(saves, 3, error, options)) return false;
        WriteSaveFiles(sk::PendingSave(saves, 3), 'n');
        return sk::FinishSave(saves, 3, written, error, options);
    }
};

void TestSaveGuardCommits() {
    SavedEdition edition;
    std::string error;
    CHECK(sk::BeginSave(edition.saves, 3, &error, edition.options));
    CHECK(Snapshot(edition.Slot(3)) == edition.earlier && fs::is_empty(sk::PendingSave(edition.saves, 3)));
    WriteSaveFiles(sk::PendingSave(edition.saves, 3), 'n');
    CHECK(Snapshot(edition.Slot(3)) == edition.earlier);
    CHECK(sk::FinishSave(edition.saves, 3, true, &error, edition.options) && error.empty());
    CHECK(Snapshot(edition.Slot(3)) == edition.later && edition.Settled());
    CHECK(edition.Save(true, &error) && Snapshot(edition.Slot(3)) == edition.later);

    // A first save to a slot, and the first one of an edition.
    for (const fs::path& saves : {edition.saves, edition.temp.path() / "gog-fr"}) {
        CHECK(sk::BeginSave(saves, 19, &error, edition.options) && !fs::exists(saves / "savegame" / "game19"));
        WriteSaveFiles(sk::PendingSave(saves, 19), 'n');
        CHECK(sk::FinishSave(saves, 19, true, &error, edition.options) && Snapshot(saves / "savegame" / "game19") == edition.later);
    }
    edition.CheckOthers();
    CHECK(error.empty());
}

void TestSaveGuardRefusesAnIncompleteSave() {
    SavedEdition edition;
    const auto cut = [&](const char* name, uintmax_t size) {
        return [&edition, name, size] { fs::resize_file(sk::PendingSave(edition.saves, 3) / name, size); };
    };
    const std::vector<std::function<void()>> damages = {
        cut("gameinfo.dat", 0), cut("gameinfo.dat", kNameFileSize - 1), cut("gameinfo.sav", 0), cut("gameinfo.sav", 4096),
        [&] { fs::remove(sk::PendingSave(edition.saves, 3) / "gameinfo.dat"); },
        [&] { fs::remove(sk::PendingSave(edition.saves, 3) / "gameinfo.sav"); },
        [&] { Write(sk::PendingSave(edition.saves, 3) / "gameinfo.sav", std::string(kPartyFileSize, '\0')); },
    };
    for (const auto& damage : damages) {
        std::string error;
        CHECK(sk::BeginSave(edition.saves, 3, &error, edition.options));
        WriteSaveFiles(sk::PendingSave(edition.saves, 3), 'n');
        damage();
        CHECK(!sk::FinishSave(edition.saves, 3, true, &error, edition.options) && !error.empty());
        CHECK(Snapshot(edition.Slot(3)) == edition.earlier && edition.Settled());
    }
    // Whole to look at, but a write or a close of the game failed.
    std::string error;
    CHECK(!edition.Save(false, &error) && !error.empty());
    CHECK(Snapshot(edition.Slot(3)) == edition.earlier && edition.Settled());
    edition.CheckOthers();
    error.clear();
    CHECK(edition.Save(true, &error) && error.empty() && Snapshot(edition.Slot(3)) == edition.later);
}

void TestSaveGuardRefusesToBegin() {
    SavedEdition edition;
    std::string error;
    CHECK(!sk::BeginSave({}, 3, &error) && !sk::BeginSave("saves", 3, &error) && !sk::BeginSave(".", 3, &error) && !sk::BeginSave("..", 3, &error));
    CHECK(!sk::BeginSave(edition.saves, -1, &error) && !sk::BeginSave(edition.saves, 20, &error));
    CHECK(sk::RecoverSaves({}, &error) == 0 && !fs::exists(edition.saves / "pending"));

    edition.options.fault = [](const char* operation, const fs::path&) {
        return std::string(operation) == "create" ? std::make_error_code(std::errc::no_space_on_device) : std::error_code();
    };
    error.clear();
    CHECK(!sk::BeginSave(edition.saves, 3, &error, edition.options) && !error.empty());
    edition.options.fault = nullptr;

    fs::create_directories(edition.Slot(3) / "notes");
    CHECK(!sk::BeginSave(edition.saves, 3, &error, edition.options));
    fs::remove(edition.Slot(3) / "notes");
    std::error_code ec;
    fs::create_directory_symlink(edition.Slot(4), edition.Slot(5), ec);
    if (!ec) CHECK(!sk::BeginSave(edition.saves, 5, &error, edition.options) && fs::is_symlink(edition.Slot(5)));
    CHECK(Snapshot(edition.Slot(3)) == edition.earlier);
    edition.CheckOthers();
}

// Every step of a save fails in turn: once (the program goes on) or from then on (the program ended there).
void TestSaveGuardFaultAtEveryStep() {
    for (const bool ends : {false, true}) {
        for (const bool written : {true, false}) {
            bool reached = true;
            for (int step = 0; reached; ++step) {
                SavedEdition edition;
                int count = 0;
                reached = false;
                edition.options.attempts = 1;
                edition.options.fault = [&](const char*, const fs::path&) {
                    const int now = count++;
                    if (now < step || (!ends && now > step)) return std::error_code();
                    reached = true;
                    return std::make_error_code(std::errc::io_error);
                };
                std::string error;
                const bool saved = edition.Save(written, &error);
                CHECK(written || !saved);
                CHECK(!reached || !error.empty());
                if (fs::exists(edition.Slot(3))) {
                    const Files now = Snapshot(edition.Slot(3));
                    CHECK(now == edition.earlier || now == edition.later);
                }
                edition.CheckOthers();

                edition.options.fault = nullptr;
                error.clear();
                sk::RecoverSaves(edition.saves, &error, edition.options);
                const Files settled = Snapshot(edition.Slot(3));
                CHECK(error.empty() && edition.Settled());
                CHECK(settled == edition.later || (!saved && settled == edition.earlier));
                CHECK(written || settled == edition.earlier);
                CHECK(sk::RecoverSaves(edition.saves, &error, edition.options) == 0 && Snapshot(edition.Slot(3)) == settled);
                CHECK(edition.Save(true, &error) && error.empty() && Snapshot(edition.Slot(3)) == edition.later && edition.Settled());
                edition.CheckOthers();
            }
        }
    }
}

// A recovery that is itself interrupted at every step, from every state a save can leave.
void TestSaveGuardInterruptedRecovery() {
    for (int state = 0; state < 5; ++state) {
        bool reached = true;
        for (int step = 0; reached; ++step) {
            SavedEdition edition;
            const fs::path pending = edition.saves / "pending", slot = edition.Slot(3);
            fs::create_directories(pending);
            const bool complete = state >= 1 && state <= 3;
            if (state != 3 && state != 4) WriteSaveFiles(pending / "game03", 'n');
            if (state == 0) fs::resize_file(pending / "game03" / "gameinfo.sav", 10);
            if (complete) Write(pending / "game03.complete", "");
            if (state >= 2) fs::rename(slot, pending / "game03.old");
            if (state == 3) WriteSaveFiles(slot, 'n');
            const Files expected = complete ? edition.later : edition.earlier;

            int count = 0;
            reached = false;
            edition.options.attempts = 1;
            edition.options.fault = [&](const char*, const fs::path&) {
                if (count++ < step) return std::error_code();
                reached = true;
                return std::make_error_code(std::errc::io_error);
            };
            std::string error;
            sk::RecoverSaves(edition.saves, &error, edition.options);
            edition.options.fault = nullptr;
            error.clear();
            sk::RecoverSaves(edition.saves, &error, edition.options);
            CHECK(error.empty() && Snapshot(slot) == expected && edition.Settled());
            edition.CheckOthers();
        }
    }
}

// Two faults in one save wherever they fall: a swap that fails and the rollback that fails after it, or the other way round.
void TestSaveGuardTwoFaults() {
    int steps = 0;
    {
        SavedEdition edition;
        edition.options.fault = [&](const char*, const fs::path&) {
            ++steps;
            return std::error_code();
        };
        std::string error;
        CHECK(edition.Save(true, &error) && error.empty());
    }
    CHECK(steps >= 12);
    int scenarios = 0;
    for (int first = 0; first < steps; ++first) {
        for (int second = first + 1; second < steps; ++second, ++scenarios) {
            SavedEdition edition;
            int count = 0;
            edition.options.attempts = 1;
            edition.options.fault = [&](const char*, const fs::path&) {
                const int now = count++;
                return now == first || now == second ? std::make_error_code(std::errc::io_error) : std::error_code();
            };
            std::string error;
            const bool saved = edition.Save(true, &error);
            CHECK(saved || !error.empty());
            if (fs::exists(edition.Slot(3))) {
                const Files now = Snapshot(edition.Slot(3));
                CHECK(now == edition.earlier || now == edition.later);
            }
            edition.CheckOthers();

            edition.options.fault = nullptr;
            error.clear();
            sk::RecoverSaves(edition.saves, &error, edition.options);
            const Files settled = Snapshot(edition.Slot(3));
            CHECK(error.empty() && edition.Settled());
            CHECK(settled == edition.later || (!saved && settled == edition.earlier));
            CHECK(!saved || settled == edition.later);
            CHECK(sk::RecoverSaves(edition.saves, &error, edition.options) == 0 && Snapshot(edition.Slot(3)) == settled);
            CHECK(edition.Save(true, &error) && error.empty() && Snapshot(edition.Slot(3)) == edition.later && edition.Settled());
            edition.CheckOthers();
        }
    }
    CHECK(scenarios == steps * (steps - 1) / 2);
}

// An earlier install may keep the slot's folders and files in another case (the German GOG tree is lower case); Linux tells them apart.
void TestSaveGuardKeepsTheCaseOfTheGamesFiles() {
    SavedEdition edition;
    const fs::path folder = edition.saves / "SaveGame";
    fs::rename(edition.saves / "savegame", folder);
    fs::rename(folder / "game03", folder / "GAME03");
    const fs::path mixed = folder / "GAME03";
    CHECK(Snapshot(mixed) == edition.earlier);
    std::string error;
    CHECK(sk::BeginSave(edition.saves, 3, &error, edition.options));
    const fs::path work = sk::PendingSave(edition.saves, 3);
    Write(work / "GAMEINFO.DAT", std::string(kNameFileSize, 'n'));
    Write(work / "GAMEINFO.SAV", std::string("\1\0" "1.05", 6) + std::string(kPartyFileSize - 6, 'n'));
    Write(work / "LEVEL01A.SAV", std::string(500, 'n'));
    const Files written = Snapshot(work);
    CHECK(Snapshot(mixed) == edition.earlier);
    CHECK(sk::FinishSave(edition.saves, 3, true, &error, edition.options) && error.empty());
    CHECK(Snapshot(mixed) == written && edition.Settled());
    CHECK(Snapshot(folder / "game04") == edition.neighbour && Snapshot(edition.other_edition) == edition.elsewhere);
}

void TestPendingSavePaths() {
    const fs::path saves = fs::path(TEST_ROOT "/work/saves/gog-de");
    std::string out;
    CHECK(sk::MapPendingSave(saves, 7, "savegame\\game07\\gameinfo.sav", &out) && out == sk::PathToUtf8(saves / "pending" / "game07" / "gameinfo.sav"));
    CHECK(sk::MapPendingSave(saves, 7, "SAVEGAME/GAME07/*.*", &out) && out == sk::PathToUtf8(saves / "pending" / "game07" / "*.*"));
    CHECK(sk::MapPendingSave(saves, 7, "savegame\\game07", &out) && out == sk::PathToUtf8(saves / "pending" / "game07"));
    for (const char* other : {"", "CONFIG", "savegame\\runes.dat", "savegame\\game08\\gameinfo.sav", "savegame\\game070\\a", "savegame\\game07\\..",
                              "savegame\\game07\\..\\game08\\a"})
        CHECK(!sk::MapPendingSave(saves, 7, other, &out));
}

void TestUtf8PathsRoundTrip() {
    const std::string name = "Jo\xC3\xA3o \xE6\x97\xA5\xE6\x9C\xAC/S\xC3\xA9rie 1";
    const fs::path path = sk::PathFromUtf8(name);
    CHECK(sk::PathToUtf8(path) == name);
    CHECK(sk::PathToUtf8(path.filename()) == "S\xC3\xA9rie 1");
    TempRoot temp;
    const fs::path file = temp.path() / sk::PathFromUtf8("Sa\xC3\xBA" "de.txt");
    { std::ofstream(file) << "x"; }
    CHECK(fs::exists(sk::PathFromUtf8(sk::PathToUtf8(file))));
}

} // namespace

int main() {
    TestDevelopmentLayout();
    TestPortableLayout();
    TestLayoutIgnoresTheWorkingDirectory();
    TestLinuxLayout();
    TestEditionsAreSeparate();
    TestClassification();
    TestStartWrites();
    TestRelativeToGame();
    TestSaveRedirect();
    TestSavePreviews();
    TestSaveGuardCommits();
    TestSaveGuardRefusesAnIncompleteSave();
    TestSaveGuardRefusesToBegin();
    TestSaveGuardFaultAtEveryStep();
    TestSaveGuardInterruptedRecovery();
    TestSaveGuardTwoFaults();
    TestSaveGuardKeepsTheCaseOfTheGamesFiles();
    TestPendingSavePaths();
    TestGameConfigOutsideTheGameFolder();
    TestReinstallKeepsPlayerData();
    TestLogNumbering();
    TestRetentionKeepsWhatMatters();
    TestCapturesBelongToTheirSession();
    TestDetailedLoggingOff();
    TestCrashReport();
    TestUtf8PathsRoundTrip();
    std::printf("storage: %d checks passed\n", g_checks);
    return 0;
}
