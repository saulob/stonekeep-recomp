// The redirect of the player's files (save_vfs MapDosPath, the code behind dos32_map_path in the game) against the real dos32.c: files
// the game writes, creates, deletes, renames, reads and searches, with a path that fits the DOS layer's buffer, one that fills it
// exactly and one that is a byte too long, in a plain and in a Unicode folder. Nothing under the game's own folder may change.
// The buffer of 600 bytes is dos32's: the tests give the mapper a smaller one, so no path here is longer than a filesystem takes.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "dos32.h"
#include "core/game_version.h"
#include "core/log.h"
#include "core/paths.h"
#include "core/save_vfs.h"
#include "core/sha256.h"
#include "support/dos32_host.h"
#include "support/test_isolation.h"

namespace fs = std::filesystem;

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(condition)                                                                       \
    do {                                                                                       \
        ++g_checks;                                                                            \
        if (!(condition)) {                                                                    \
            ++g_failures;                                                                      \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);          \
        }                                                                                      \
    } while (0)

constexpr size_t kDosBuffer = 600;
const char* const kRoots[] = {
    "plain",
    "with several  spaces",
    "Jo\xC3\xA3o C\xC3\xB3" "digo a\xC3\xA7\xC3\xA3o",
    "K\xC3\xB6nig Stra\xC3\x9F" "e \xC3\xBC\xC3\x84",
    "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 \xD0\xB8\xD0\xB3\xD1\x80\xD0\xB0",
    "\xE6\xB5\x8B\xE8\xAF\x95 \xE6\xB8\xB8\xE6\x88\x8F",
    "Stonekeep \xC3\xBCn\xC3\xAF c\xC3\xB3" "digo \xE6\xB5\x8B\xE8\xAF\x95 \xF0\x9F\x98\x80",
};

std::string ReadAll(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream all;
    all << in.rdbuf();
    return all.str();
}

void WriteAll(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}

using Snapshot = std::vector<std::pair<std::string, std::string>>;

Snapshot TakeSnapshot(const fs::path& root) {
    Snapshot out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; it != end; it.increment(ec)) {
        std::string hex;
        if (it->is_directory(ec)) out.emplace_back(sk::PathToUtf8(fs::relative(it->path(), root)) + "/", "");
        else if (sk::Sha256File(it->path(), &hex)) out.emplace_back(sk::PathToUtf8(fs::relative(it->path(), root)), hex);
    }
    std::sort(out.begin(), out.end());
    return out;
}

struct World {
    fs::path base;
    sk::SaveRoots roots;
    Snapshot original;

    fs::path Game() const { return roots.game; }
    fs::path Saved(const std::string& relative) const { return roots.saves_dir / sk::PathFromUtf8(relative); }
    fs::path Session(const std::string& relative) const { return roots.session_dir / sk::PathFromUtf8(relative); }
    bool GameUntouched() const { return TakeSnapshot(roots.game) == original; }
};

World MakeWorld(const fs::path& parent, const char* name) {
    World world;
    world.base = parent / sk::PathFromUtf8(name);
    const fs::path game = world.base / "game" / "prepared" / "retail-en";
    WriteAll(game / "CONFIG", "original config");
    WriteAll(game / "savegame" / "game01" / "gameinfo.sav", "original slot one");
    WriteAll(game / "savegame" / "game01" / "notes.dat", "original notes");
    WriteAll(game / "savegame" / "game02" / "gameinfo.sav", "original slot two");
    WriteAll(game / "savegame" / "work.sav", "original work file");
    WriteAll(game / "intro" / "movie.bin", "original movie");
    world.roots = sk::SaveRoots{game, world.base / "user" / "config" / "retail-en", world.base / "user" / "saves" / "retail-en",
                                world.base / "user" / "cache" / "retail-en", {}};
    world.original = TakeSnapshot(game);
    return world;
}

// What the game's calls reach: dos32.c, whose paths go through the mapper below with a buffer of at most g_limit bytes.
sk::SaveRoots g_roots;
int g_pending_slot = -1;
size_t g_limit = kDosBuffer;
sk::RedirectLog g_log;

extern "C" const char* TestMapper(const char* path, dos32_path_op op, char* buf, size_t size) {
    return sk::MapDosPath(g_roots, g_pending_slot, path, static_cast<sk::PathOp>(op), buf, std::min(size, g_limit), &g_log).path;
}

constexpr uint32_t kName = 0x1000, kOtherName = 0x1400, kData = 0x2000, kDta = 0x180;

void PutString(uint32_t address, const std::string& text) { dos_host_poke(address, text.c_str(), text.size() + 1); }

// True when the call worked; `value` is eax afterwards.
bool Call(uint32_t eax, uint32_t ebx, uint32_t ecx, uint32_t edx, uint32_t edi = 0, uint32_t* value = nullptr) {
    uint32_t result = 0;
    const bool failed = dos_host_call(eax, ebx, ecx, edx, edi, &result) != 0;
    if (value) *value = result;
    return !failed;
}

constexpr uint32_t kCreate = 0x3C00, kOpenRead = 0x3D00, kOpenWrite = 0x3D01, kOpenReadWrite = 0x3D02;

int Open(const std::string& dos, uint32_t mode, uint32_t* error = nullptr) {
    PutString(kName, dos);
    uint32_t value = 0;
    const bool ok = Call(mode, 0, 0, kName, 0, &value);
    if (error) *error = ok ? 0 : (value & 0xFFFF);
    return ok ? static_cast<int>(value & 0xFFFF) : -1;
}

bool Close(int handle) { return Call(0x3E00, static_cast<uint32_t>(handle), 0, 0); }

bool Put(int handle, const std::string& text) {
    dos_host_poke(kData, text.data(), text.size());
    uint32_t written = 0;
    return Call(0x4000, static_cast<uint32_t>(handle), static_cast<uint32_t>(text.size()), kData, 0, &written) && (written & 0xFFFF) == text.size();
}

std::string Get(int handle) {
    std::string text;
    char block[0x400];
    for (;;) {
        uint32_t got = 0;
        if (!Call(0x3F00, static_cast<uint32_t>(handle), sizeof block, kData, 0, &got)) break;
        got &= 0xFFFF;
        if (got == 0) break;
        dos_host_peek(kData, block, got);
        text.append(block, got);
    }
    return text;
}

bool Delete(const std::string& dos, uint32_t* error = nullptr) {
    PutString(kName, dos);
    uint32_t value = 0;
    const bool ok = Call(0x4100, 0, 0, kName, 0, &value);
    if (error) *error = ok ? 0 : (value & 0xFFFF);
    return ok;
}

bool Rename(const std::string& from, const std::string& to, uint32_t* error = nullptr) {
    PutString(kName, from);
    PutString(kOtherName, to);
    uint32_t value = 0;
    const bool ok = Call(0x5600, 0, 0, kName, kOtherName, &value);
    if (error) *error = ok ? 0 : (value & 0xFFFF);
    return ok;
}

bool MakeFolder(const std::string& dos, uint32_t* error = nullptr) {
    PutString(kName, dos);
    uint32_t value = 0;
    const bool ok = Call(0x3900, 0, 0, kName, 0, &value);
    if (error) *error = ok ? 0 : (value & 0xFFFF);
    return ok;
}

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

// The names a search finds, lowercase and sorted.
std::vector<std::string> Find(const std::string& pattern) {
    std::vector<std::string> names;
    PutString(kName, pattern);
    uint32_t sink = 0;
    Call(0x1A00, 0, 0, kDta);
    bool more = Call(0x4E00, 0, 0x20, kName, 0, &sink);
    while (more) {
        char name[16] = {};
        dos_host_peek(kDta + 0x1E, name, 13);
        name[13] = 0;
        names.push_back(Lower(name));
        more = Call(0x4F00, 0, 0, 0, 0, &sink);
    }
    std::sort(names.begin(), names.end());
    return names;
}

void Begin(World& world, size_t limit = kDosBuffer, int pending_slot = -1) {
    g_roots = world.roots;
    g_pending_slot = pending_slot;
    g_limit = limit;
    g_log.failures = 0;
    g_log.too_long = 0;
    dos32_map_path = TestMapper;
    static std::string root;
    root = sk::PathToUtf8(world.roots.game);
    dos_host_start(root.c_str());
}

// The path the redirect uses for a DOS name, as a string.
std::string Mapped(const World& world, const std::string& relative) { return sk::PathToUtf8(sk::StorageFor(world.roots, relative)); }

// ---- the mapper itself, no dos32 -------------------------------------------------------------------------------------------------

void TestFitDosPath() {
    char buf[kDosBuffer];
    for (sk::PathOp op : {sk::PathOp::kRead, sk::PathOp::kWrite, sk::PathOp::kCreate, sk::PathOp::kMkdir, sk::PathOp::kDelete,
                          sk::PathOp::kFind, sk::PathOp::kRenameFrom}) {
        for (size_t length : {size_t{1}, kDosBuffer - 2, kDosBuffer - 1}) {
            bool too_long = true;
            const std::string path(length, 'a');
            const char* fitted = sk::FitDosPath(op, path, buf, sizeof buf, &too_long);
            CHECK(!too_long && fitted == buf && path == buf);
        }
        for (size_t length : {kDosBuffer, kDosBuffer + 1, kDosBuffer * 3}) {
            std::memset(buf, 'x', sizeof buf);
            bool too_long = false;
            const char* fitted = sk::FitDosPath(op, std::string(length, 'a'), buf, sizeof buf, &too_long);
            CHECK(too_long);
            if (op == sk::PathOp::kRead || op == sk::PathOp::kFind) {
                CHECK(fitted == nullptr);
            } else {
                CHECK(fitted == buf && buf[0] == 0);
            }
            CHECK(buf[1] == 'x' || fitted == nullptr);
        }
    }
    // Bytes count, not characters: 199 characters of three bytes and two more fit exactly, and one more byte does not.
    std::string text;
    for (int i = 0; i < 199; ++i) text += "\xE6\xB5\x8B";
    bool too_long = true;
    CHECK(sk::FitDosPath(sk::PathOp::kCreate, text + "ab", buf, sizeof buf, &too_long) == buf && !too_long && std::string(buf) == text + "ab");
    CHECK(sk::FitDosPath(sk::PathOp::kCreate, text + "abc", buf, sizeof buf, &too_long) == buf && too_long && buf[0] == 0);
    CHECK(sk::FitDosPath(sk::PathOp::kRead, text + "abc", buf, sizeof buf, &too_long) == nullptr && too_long);
    CHECK(sk::FitDosPath(sk::PathOp::kCreate, "x", buf, sizeof buf, nullptr) == buf);
}

// Each operation on a path of exactly the limit and one byte beyond it, with the real files and the real mapping.
void TestTheLimitOfEveryOperation(World& world) {
    const std::string slot_file = "savegame\\game01\\notes.dat";
    const std::string fresh_file = "savegame\\game01\\fresh.dat";
    const std::string search = "savegame\\game01\\*.*";
    const std::string host = sk::PathToUtf8(world.roots.game) + "\\";
    WriteAll(world.Saved("savegame/game01/notes.dat"), "player notes");
    WriteAll(world.Saved("savegame/game01/to-rename.dat"), "player rename");

    struct Case {
        sk::PathOp op;
        std::string relative;
    };
    const std::vector<Case> cases = {{sk::PathOp::kRead, slot_file},       {sk::PathOp::kWrite, slot_file},
                                     {sk::PathOp::kCreate, fresh_file},    {sk::PathOp::kMkdir, "savegame\\game05"},
                                     {sk::PathOp::kDelete, slot_file},     {sk::PathOp::kFind, search},
                                     {sk::PathOp::kRenameFrom, "savegame\\game01\\to-rename.dat"}};
    for (const Case& test : cases) {
        const std::string expected = Mapped(world, test.relative);
        char buf[kDosBuffer];
        const std::string path = host + test.relative;

        sk::RedirectLog log;
        sk::DosPath exact = sk::MapDosPath(world.roots, -1, path.c_str(), test.op, buf, expected.size() + 1, &log);
        CHECK(exact.redirected && exact.path == buf && expected == buf);
        CHECK(log.too_long == 0);

        sk::DosPath beyond = sk::MapDosPath(world.roots, -1, path.c_str(), test.op, buf, expected.size(), &log);
        CHECK(beyond.redirected);
        CHECK(log.too_long == 1);
        if (test.op == sk::PathOp::kRead || test.op == sk::PathOp::kFind) {
            CHECK(beyond.path == nullptr);
        } else {
            CHECK(beyond.path == buf && buf[0] == 0);
        }
    }
    CHECK(world.GameUntouched());
}

// ---- the game's calls, through dos32.c ---------------------------------------------------------------------------------------------

void TestAPathThatFits(World& world) {
    Begin(world);
    const std::string slot = "\\savegame\\game03\\gameinfo.sav";

    int file = Open(slot, kCreate);
    CHECK(file >= 0 && Put(file, "new slot three") && Close(file));
    CHECK(ReadAll(world.Saved("savegame/game03/gameinfo.sav")) == "new slot three");
    CHECK(!fs::exists(world.Game() / "savegame" / "game03"));
    file = Open(slot, kOpenRead);
    CHECK(file >= 0 && Get(file) == "new slot three" && Close(file));

    file = Open("\\savegame\\game01\\notes.dat", kOpenReadWrite);
    CHECK(file >= 0 && Put(file, "changed") && Close(file));
    CHECK(ReadAll(world.Saved("savegame/game01/notes.dat")).compare(0, 7, "changed") == 0);
    CHECK(world.GameUntouched());

    file = Open("\\CONFIG", kCreate);
    CHECK(file >= 0 && Put(file, "player config") && Close(file));
    CHECK(ReadAll(world.roots.config_dir / "CONFIG") == "player config");

    file = Open("\\savegame\\work.sav", kCreate);
    CHECK(file >= 0 && Put(file, "session") && Close(file));
    CHECK(Rename("\\savegame\\work.sav", "\\savegame\\work2.sav"));
    CHECK(ReadAll(world.Session("savegame/work2.sav")) == "session" && !fs::exists(world.Session("savegame/work.sav")));

    CHECK(MakeFolder("\\savegame\\game04") && fs::is_directory(world.Saved("savegame/game04")) && !fs::exists(world.Game() / "savegame" / "game04"));

    const std::vector<std::string> own = Find("\\savegame\\game01\\*.*");
    CHECK(own == std::vector<std::string>{"notes.dat"});
    const std::vector<std::string> originals = Find("\\savegame\\game02\\*.*");
    CHECK(originals == std::vector<std::string>{"gameinfo.sav"});
    file = Open("\\savegame\\game02\\gameinfo.sav", kOpenRead);
    CHECK(file >= 0 && Get(file) == "original slot two" && Close(file));
    file = Open("\\intro\\movie.bin", kOpenRead);
    CHECK(file >= 0 && Get(file) == "original movie" && Close(file));

    CHECK(Delete(slot) && !fs::exists(world.Saved("savegame/game03/gameinfo.sav")));
    uint32_t error = 0;
    CHECK(!Delete("\\savegame\\game03\\gameinfo.sav", &error) && error != 0);
    CHECK(world.GameUntouched());
    CHECK(g_log.too_long == 0);
}

// The limit is exact: a file whose redirected path fills the buffer works, one byte more is refused to the game.
void TestTheLimitThroughDos(World& world) {
    const std::string name = "\\savegame\\game06\\gameinfo.sav";
    const std::string mapped = Mapped(world, "savegame\\game06\\gameinfo.sav");

    Begin(world, mapped.size() + 1);
    int file = Open(name, kCreate);
    CHECK(file >= 0 && Put(file, "fits exactly") && Close(file));
    CHECK(ReadAll(world.Saved("savegame/game06/gameinfo.sav")) == "fits exactly");
    CHECK(g_log.too_long == 0);

    Begin(world, mapped.size());
    uint32_t error = 0;
    const unsigned errors_before = dos_host_file_errors();
    CHECK(Open(name, kCreate, &error) == -1 && error != 0);
    CHECK(dos_host_file_errors() == errors_before + 1);
    CHECK(Open(name, kOpenWrite, &error) == -1 && error != 0);
    CHECK(Open(name, kOpenReadWrite, &error) == -1 && error != 0);
    CHECK(ReadAll(world.Saved("savegame/game06/gameinfo.sav")) == "fits exactly");
    CHECK(!fs::exists(world.Game() / "savegame" / "game06"));
    CHECK(g_log.too_long == 3);
    CHECK(world.GameUntouched());
}

// A change of a file the player owns that cannot be addressed must fail and leave both the player's copy and the original.
void TestChangesThatDoNotFitFail(World& world) {
    WriteAll(world.Saved("savegame/game01/notes.dat"), "player notes");
    WriteAll(world.Saved("savegame/game01/moving.dat"), "player moving");
    uint32_t error = 0;

    Begin(world, Mapped(world, "savegame\\game01\\notes.dat").size());
    CHECK(!Delete("\\savegame\\game01\\notes.dat", &error) && error != 0);
    CHECK(Open("\\savegame\\game01\\notes.dat", kOpenWrite, &error) == -1);
    CHECK(Open("\\savegame\\game01\\notes.dat", kCreate, &error) == -1);
    CHECK(ReadAll(world.Saved("savegame/game01/notes.dat")) == "player notes");
    CHECK(world.GameUntouched());

    // The source does not fit, the target does; then the source fits and the target does not.
    Begin(world, Mapped(world, "savegame\\game01\\moving.dat").size());
    unsigned before = dos_host_file_errors();
    CHECK(!Rename("\\savegame\\game01\\moving.dat", "\\savegame\\game01\\moved.dat", &error) && error != 0);
    CHECK(dos_host_file_errors() == before + 1);
    Begin(world, Mapped(world, "savegame\\game01\\moving.dat").size() + 1);
    before = dos_host_file_errors();
    CHECK(!Rename("\\savegame\\game01\\moving.dat", "\\savegame\\game01\\moved-to-a-longer-name.dat", &error) && error != 0);
    CHECK(dos_host_file_errors() == before + 1);
    CHECK(ReadAll(world.Saved("savegame/game01/moving.dat")) == "player moving");
    CHECK(!fs::exists(world.Saved("savegame/game01/moved.dat")) && !fs::exists(world.Game() / "savegame" / "game01" / "moved.dat"));
    CHECK(world.GameUntouched());

    Begin(world, Mapped(world, "savegame\\game07").size());
    CHECK(!MakeFolder("\\savegame\\game07", &error) && error != 0);
    CHECK(!fs::exists(world.Game() / "savegame" / "game07") && !fs::exists(world.Saved("savegame/game07")));
    CHECK(world.GameUntouched());

    Begin(world, Mapped(world, "CONFIG").size());
    CHECK(Open("\\CONFIG", kCreate, &error) == -1);
    CHECK(Open("\\CONFIG", kOpenReadWrite, &error) == -1);
    CHECK(!Delete("\\CONFIG", &error));
    CHECK(world.GameUntouched());
}

// A read or a search whose path does not fit is left to the game folder and never fails for it.
void TestReadsAndSearchesThatDoNotFit(World& world) {
    WriteAll(world.Saved("savegame/game01/notes.dat"), "player notes");
    Begin(world, Mapped(world, "savegame\\game01\\notes.dat").size());
    const int file = Open("\\savegame\\game01\\notes.dat", kOpenRead);
    CHECK(file >= 0 && Get(file) == "original notes" && Close(file));
    CHECK(g_log.too_long == 1);
    Begin(world, Mapped(world, "savegame\\game01\\*.*").size());
    CHECK(Find("\\savegame\\game01\\*.*") == (std::vector<std::string>{"gameinfo.sav", "notes.dat"}));
    CHECK(g_log.too_long == 1);
    CHECK(world.GameUntouched());
}

// While a slot is being saved its files go beside it; a path that does not fit still never reaches the game folder.
void TestAPendingSave(World& world) {
    const std::string name = "\\savegame\\game01\\gameinfo.sav";
    const fs::path pending = world.roots.saves_dir / "pending" / "game01";
    fs::create_directories(pending);
    std::string mapped;
    {
        Begin(world, kDosBuffer, 1);
        const int file = Open(name, kCreate);
        CHECK(file >= 0 && Put(file, "pending bytes") && Close(file));
        CHECK(ReadAll(pending / "gameinfo.sav") == "pending bytes");
        mapped = sk::PathToUtf8(pending / "gameinfo.sav");
    }
    Begin(world, mapped.size(), 1);
    uint32_t error = 0;
    CHECK(Open(name, kCreate, &error) == -1 && error != 0);
    CHECK(ReadAll(pending / "gameinfo.sav") == "pending bytes");
    CHECK(world.GameUntouched());
}

// fopen("wb") of the game's C library on the folder of a save in progress and on a session file: every file of a save is made this way.
void TestFilesMadeTheCLibrarysWay(World& world) {
    fs::create_directories(world.roots.saves_dir / "pending" / "game04");
    Begin(world, kDosBuffer, 4);
    const unsigned before = dos_host_file_errors();
    for (const char* name : {"\\savegame\\game04\\gameinfo.dat", "\\savegame\\game04\\gameinfo.sav", "\\savegame\\bmap.dat"}) {
        uint32_t error = 0;
        CHECK(Open(name, kOpenWrite, &error) == -1 && error == 2);
        int file = Open(name, 0x3C80);
        CHECK(file >= 0 && Close(file));
        file = Open(name, kOpenWrite);
        CHECK(file >= 0 && Put(file, name) && Close(file));
    }
    CHECK(dos_host_file_errors() == before);
    CHECK(ReadAll(world.roots.saves_dir / "pending" / "game04" / "gameinfo.sav") == "\\savegame\\game04\\gameinfo.sav");
    CHECK(ReadAll(world.Session("savegame/bmap.dat")) == "\\savegame\\bmap.dat");
    CHECK(!fs::exists(world.Saved("savegame/game04")) && world.GameUntouched());

    Begin(world, sk::PathToUtf8(world.roots.saves_dir / "pending" / "game04" / "notes.dat").size(), 4);
    CHECK(Open("\\savegame\\game04\\notes.dat", kOpenWrite) == -1);
    CHECK(dos_host_file_errors() == before + 1); // refused by the redirect, not merely missing
}

// How many files of a folder have that name, whatever its casing.
int Named(const fs::path& folder, const std::string& name) {
    int count = 0;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        count += Lower(sk::PathToUtf8(it->path().filename())) == Lower(name);
    return count;
}

// Saves of a DOS installation are upper case and imported ones lower case: the game asks by its own casing.
void TestAnotherCasing(World& world) {
    const fs::path slot = world.roots.saves_dir / "savegame" / "game01";
    WriteAll(slot / "GAMEINFO.SAV", "player slot one");
    WriteAll(slot / "level01a.sav", "player floor");
    WriteAll(world.Session("savegame/BMAP.DAT"), "player map");
    WriteAll(world.roots.config_dir / "config", "player config");
    Begin(world);

    int file = Open("\\savegame\\game01\\gameinfo.sav", kOpenRead);
    CHECK(file >= 0 && Get(file) == "player slot one" && Close(file));
    file = Open("\\savegame\\game01\\level01a.SAV", kOpenRead);
    CHECK(file >= 0 && Get(file) == "player floor" && Close(file));
    file = Open("\\SAVEGAME\\bmap.dat", kOpenRead);
    CHECK(file >= 0 && Get(file) == "player map" && Close(file));
    file = Open("\\CONFIG", kOpenRead);
    CHECK(file >= 0 && Get(file) == "player config" && Close(file));

    file = Open("\\savegame\\game01\\gameinfo.sav", kOpenWrite);
    CHECK(file >= 0 && Put(file, "PLAYER") && Close(file));
    CHECK(ReadAll(sk::ResolveNoCase(slot, "gameinfo.sav")) == "PLAYER slot one");
    file = Open("\\savegame\\game01\\level01a.SAV", kCreate);
    CHECK(file >= 0 && Put(file, "new floor") && Close(file));
    CHECK(ReadAll(sk::ResolveNoCase(slot, "level01a.SAV")) == "new floor");
    CHECK(Named(slot, "gameinfo.sav") == 1 && Named(slot, "level01a.sav") == 1);
    CHECK(Find("\\savegame\\game01\\*.sav") == (std::vector<std::string>{"gameinfo.sav", "level01a.sav"}));
    CHECK(Delete("\\savegame\\game01\\level01a.SAV") && Named(slot, "level01a.sav") == 0);
    CHECK(world.GameUntouched());
}

void TestTheFailureIsLogged(const fs::path& base, World& world) {
    const fs::path logs = base / "logs";
    CHECK(sk::Log().Open("stonekeep", logs));
    sk::Log().SetDetailed(false);
    const std::string session = sk::Log().session();
    const std::string mapped = Mapped(world, "savegame\\game08\\gameinfo.sav");
    Begin(world, mapped.size());
    for (int i = 0; i < 12; ++i) CHECK(Open("\\savegame\\game08\\gameinfo.sav", kCreate) == -1);
    sk::Log().Finish(true);

    const std::string text = ReadAll(logs / (session + ".log"));
    const std::string line = "[error] storage: the player's files: path longer than the DOS layer accepts: " + mapped;
    size_t found = 0;
    for (size_t at = text.find(line); at != std::string::npos; at = text.find(line, at + 1)) ++found;
    CHECK(found == static_cast<size_t>(sk::RedirectLog::kMostReports));
    CHECK(fs::exists(logs / (session + ".storage")));
    CHECK(sk::SessionHasArtifacts(logs, session));
    CHECK(world.GameUntouched());
}

void TestARedirectThatCannotBeMadeFails(const fs::path& base) {
    World world = MakeWorld(base, "blocked");
    WriteAll(world.base / "user", "a file where the player's folder should be");
    Begin(world);
    uint32_t error = 0;
    CHECK(Open("\\savegame\\game09\\gameinfo.sav", kCreate, &error) == -1);
    CHECK(!MakeFolder("\\savegame\\game09"));
    CHECK(world.GameUntouched());
    CHECK(g_log.failures > 0);
}

void RunWorld(const fs::path& base, const char* name) {
    int folder = 0;
    const auto fresh = [&] { return MakeWorld(base / std::to_string(folder++), name); };
    {
        World world = fresh();
        TestTheLimitOfEveryOperation(world);
    }
    for (void (*test)(World&) : std::initializer_list<void (*)(World&)>{TestAPathThatFits, TestTheLimitThroughDos, TestChangesThatDoNotFitFail,
                                                                       TestReadsAndSearchesThatDoNotFit, TestAPendingSave, TestFilesMadeTheCLibrarysWay,
                                                                       TestAnotherCasing}) {
        World world = fresh();
        test(world);
    }
}

}  // namespace

int main() {
    isolation::TestTemporaryRoot temporary("sk-redirect", STONEKEEP_SOURCE_DIR);
    const fs::path base = temporary.path();

    TestFitDosPath();
    for (const char* name : kRoots) RunWorld(base / sk::PathFromUtf8(name), name);
    World world = MakeWorld(base / "logged", "logged");
    TestTheFailureIsLogged(base / "logged", world);
    TestARedirectThatCannotBeMadeFails(base / "unreadable");

    std::printf("save redirect tests: %d checks, %d failures\n", g_checks, g_failures);
    if (!temporary.Cleanup()) {
        std::fprintf(stderr, "the temporary folder was not removed\n");
        return 1;
    }
    return g_failures == 0 ? 0 : 1;
}
