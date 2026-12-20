// Settings and saves kept between sessions, with the production code (IniFile, IniSettingsStore, storage_diagnostics,
// save_vfs, save_guard, the logger). Headless. The parent starts itself as separate child processes, one per session of
// the launcher or of the game, in a temporary portable root with a Unicode name; the children end normally, or die in the
// middle of a write, and the next one reads what is on the disk. Every file operation is in that root, and nothing under
// the game's own (original) folder may change.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "core/ini.h"
#include "core/log.h"
#include "core/paths.h"
#include "core/process.h"
#include "core/save_guard.h"
#include "core/save_vfs.h"
#include "core/settings.h"
#include "core/sha256.h"
#include "core/storage_diagnostics.h"
#include "launcher/settings_store.h"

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

constexpr size_t kNameFileBytes = 0x100 + 2 * 0x7E4 + 4;
constexpr size_t kPartyBytes = 15 + 4 * 0x4CF;
const char* const kUnicodeRoot = "Stonekeep \xC3\xBCn\xC3\xAF c\xC3\xB3" "digo \xE6\xB5\x8B\xE8\xAF\x95";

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

std::string Hash(const fs::path& path) {
    std::string hex;
    sk::Sha256File(path, &hex);
    return hex;
}

std::vector<std::pair<std::string, std::string>> Snapshot(const fs::path& root) {
    std::vector<std::pair<std::string, std::string>> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; it != end; it.increment(ec))
        if (it->is_regular_file(ec)) out.emplace_back(sk::PathToUtf8(fs::relative(it->path(), root)), Hash(it->path()));
    std::sort(out.begin(), out.end());
    return out;
}

// A temporary folder that is removed only when it is where this test made it.
class TempBase {
public:
    TempBase() {
        std::error_code ec;
        const fs::path temp = fs::weakly_canonical(fs::temp_directory_path(), ec);
        path_ = temp / ("stonekeep-persistence-" + std::to_string(std::random_device{}()));
        fs::create_directories(path_, ec);
    }
    ~TempBase() {
        std::error_code ec;
        const fs::path temp = fs::weakly_canonical(fs::temp_directory_path(), ec);
        const fs::path mine = fs::weakly_canonical(path_, ec);
        if (!ec && mine.parent_path() == temp && mine.filename().string().rfind("stonekeep-persistence-", 0) == 0)
            fs::remove_all(mine, ec);
    }
    const fs::path& path() const { return path_; }

private:
    fs::path path_;
};

sk::Layout PortableLayout(const fs::path& root) {
    sk::LayoutInput input;
    input.exe_dir = root / "exe-elsewhere";
    input.portable_dir = sk::PathToUtf8(root);
    return sk::ResolveLayout(input);
}

std::string SaveBytes(char tag, size_t size) {
    std::string text(size, tag);
    return text;
}

std::string PartyFile(char tag) {
    std::string text = SaveBytes(tag, kPartyBytes + 64);
    text[0] = 1;
    text[1] = 0;
    return text;
}

// ---- the children: one session each --------------------------------------------------------------------------------

sk::Layout g_layout;

int WriteSlot(const std::string& edition, int slot, char tag, bool die_in_write, bool die_after_mark) {
    const fs::path saves = sk::SavesDirFor(edition);
    sk::SlotSave save;
    std::string error;
    sk::SaveGuardOptions options;
    options.attempts = 1;
    if (die_after_mark) {
        options.fault = [](const char* operation, const fs::path&) {
            if (std::strcmp(operation, "rename") == 0) std::_Exit(9);
            return std::error_code();
        };
    }
    if (!sk::BeginSlotSave(saves, slot, 0, &save, &error, options)) return 2;
    std::string name, party;
    const std::string folder = "savegame\\game" + std::string(slot < 10 ? "0" : "") + std::to_string(slot);
    if (!sk::MapPendingSave(saves, slot, folder + "\\gameinfo.dat", &name) || !sk::MapPendingSave(saves, slot, folder + "\\gameinfo.sav", &party))
        return 3;
    WriteAll(sk::PathFromUtf8(name), SaveBytes(tag, kNameFileBytes));
    if (die_in_write) {
        WriteAll(sk::PathFromUtf8(party), PartyFile(tag).substr(0, 100));
        std::_Exit(9);
    }
    WriteAll(sk::PathFromUtf8(party), PartyFile(tag));
    return sk::FinishSlotSave(saves, slot, &save, true, 0, &error, options) ? 0 : 4;
}

int ExpectSlot(const std::string& edition, int slot, char tag) {
    const fs::path folder = sk::SavesDirFor(edition) / "savegame" / (std::string("game") + (slot < 10 ? "0" : "") + std::to_string(slot));
    if (tag == '-') return fs::exists(folder / "gameinfo.sav") ? 5 : 0;
    const std::string party = ReadAll(folder / "gameinfo.sav");
    return party == PartyFile(tag) && ReadAll(folder / "gameinfo.dat") == SaveBytes(tag, kNameFileBytes) ? 0 : 6;
}

int Child(const std::string& step, const fs::path& control, const std::vector<std::string>& args) {
    const fs::path root = sk::PathFromUtf8(ReadAll(control / "root.txt"));
    g_layout = PortableLayout(root);
    sk::SetLayoutForTesting(&g_layout);
    const fs::path settings = sk::SettingsPath();

    if (step == "launcher-write") {
        sk::IniSettingsStore store(settings);
        store.Set(sk::settings::kDisplayMode, "borderless");
        store.Set(sk::settings::kFilter, "sharp");
        store.Set(sk::settings::kMinimap, "0");
        return store.Save() ? 0 : 2;
    }
    if (step == "launcher-quit-unsaved") {
        sk::IniSettingsStore store(settings);
        store.Set(sk::settings::kLanguage, "pt-BR");
        return store.dirty() && store.SaveIfDirty() && !store.dirty() ? 0 : 2;
    }
    if (step == "game-session") {
        sk::IniFile ini;
        const sk::SettingsLoad load = sk::LoadSettingsFile(ini, settings);
        if (load.state != sk::IniRead::kLoaded || ini.Get("display", "mode") != "borderless" || ini.Get("gameplay", "language") != "pt-BR") return 2;
        ini.Set("graphics", "render_resolution", "1600x1200");
        std::string error;
        if (!ini.Save(settings, &error) || !sk::MarkSessionOpen(settings, true, &error)) return 3;
        std::_Exit(0);
    }
    if (step == "launcher-check") {
        sk::IniSettingsStore store(settings);
        if (store.Get(sk::settings::kDisplayMode) != "borderless" || store.Get(sk::settings::kFilter) != "sharp" ||
            store.Get(sk::settings::kMinimap) != "0" || store.Get(sk::settings::kLanguage) != "pt-BR" ||
            store.Get(sk::settings::kRenderResolution) != "1600x1200" || store.GetInt(sk::settings::kLastExit, 0) != -1)
            return 2;
        std::string error;
        return sk::MarkSessionOpen(settings, false, &error) && !store.dirty() ? 0 : 3;
    }
    if (step == "settings-final") {
        sk::IniFile ini;
        if (ini.Read(settings) != sk::IniRead::kLoaded) return 2;
        return !ini.Has("session", "last_exit") && ini.Get("graphics", "render_resolution") == "1600x1200" &&
                       ini.Get("gameplay", "minimap") == "0" && ini.Get("display", "mode") == "borderless"
                   ? 0
                   : 3;
    }
    if (step == "save") return WriteSlot(args[0], std::atoi(args[1].c_str()), args[2][0], false, false);
    if (step == "save-die-in-write") return WriteSlot(args[0], std::atoi(args[1].c_str()), args[2][0], true, false);
    if (step == "save-die-after-mark") return WriteSlot(args[0], std::atoi(args[1].c_str()), args[2][0], false, true);
    if (step == "expect") return ExpectSlot(args[0], std::atoi(args[1].c_str()), args[2][0]);
    if (step == "recover") {
        std::string error;
        sk::RecoverSaves(sk::SavesDirFor(args[0]), &error);
        return error.empty() ? 0 : 2;
    }
    return 90;
}

// ---- the parent ----------------------------------------------------------------------------------------------------

struct Parent {
    fs::path self, control;

    int Run(const std::string& step, const std::vector<std::string>& args = {}) const {
        std::vector<std::string> all = {"--child", step, sk::PathToUtf8(control)};
        all.insert(all.end(), args.begin(), args.end());
        const sk::ProcessResult result = sk::RunProcess(self, all, control);
        return result.started ? result.exit_code : -1;
    }
};

void TestSettingsAcrossProcesses(const Parent& parent, const fs::path& root) {
    const fs::path ini = root / "user" / "stonekeep.ini";
    CHECK(parent.Run("launcher-write") == 0);
    CHECK(fs::exists(ini) && !fs::exists(fs::path(ini).concat(".tmp")));
    CHECK(parent.Run("launcher-quit-unsaved") == 0);
    CHECK(parent.Run("game-session") == 0);
    CHECK(ReadAll(ini).find("last_exit = -1") != std::string::npos);
    CHECK(parent.Run("launcher-check") == 0);
    CHECK(parent.Run("settings-final") == 0);
}

void TestSavesAcrossProcesses(const Parent& parent, const fs::path& root) {
    const fs::path game = root / "game" / "prepared" / "retail-en";
    WriteAll(game / "CD" / "DATA" / "SK.EXE", "original executable");
    WriteAll(game / "DATA" / "GROUP01", "original data");
    const auto original = Snapshot(root / "game");

    for (int slot : {0, 1, 2}) CHECK(parent.Run("save", {"retail-en", std::to_string(slot), "A"}) == 0);
    CHECK(parent.Run("save", {"gog-en", "1", "G"}) == 0);
    for (int slot : {0, 1, 2}) CHECK(parent.Run("expect", {"retail-en", std::to_string(slot), "A"}) == 0);
    CHECK(parent.Run("expect", {"gog-en", "1", "G"}) == 0);
    CHECK(parent.Run("expect", {"gog-en", "0", "-"}) == 0);

    CHECK(parent.Run("save", {"retail-en", "1", "B"}) == 0);
    CHECK(parent.Run("expect", {"retail-en", "1", "B"}) == 0);
    CHECK(parent.Run("expect", {"retail-en", "0", "A"}) == 0);
    CHECK(parent.Run("expect", {"gog-en", "1", "G"}) == 0);

    CHECK(parent.Run("save-die-in-write", {"retail-en", "1", "C"}) == 9);
    CHECK(parent.Run("expect", {"retail-en", "1", "B"}) == 0);
    CHECK(parent.Run("recover", {"retail-en"}) == 0);
    CHECK(parent.Run("expect", {"retail-en", "1", "B"}) == 0);
    CHECK(!fs::exists(root / "user" / "saves" / "retail-en" / "pending" / "game01"));

    CHECK(parent.Run("save-die-after-mark", {"retail-en", "2", "D"}) == 9);
    CHECK(parent.Run("expect", {"retail-en", "2", "A"}) == 0);
    CHECK(parent.Run("recover", {"retail-en"}) == 0);
    CHECK(parent.Run("expect", {"retail-en", "2", "D"}) == 0);
    CHECK(parent.Run("expect", {"retail-en", "1", "B"}) == 0);

    CHECK(Snapshot(root / "game") == original);
}

void TestEarlierInstall(const Parent& parent, const fs::path& root) {
    WriteAll(root / "user" / "stonekeep.ini",
             "; Stonekeep Recompiled settings\n[display]\nfullscreen = 1\n\n[gameplay]\nminimap = 0\nlanguage = pt-BR\n\n[game]\nversion = retail-en\n");
    const fs::path slot = root / "user" / "saves" / "retail-en" / "savegame" / "game00";
    WriteAll(slot / "gameinfo.sav", PartyFile('E'));
    WriteAll(slot / "gameinfo.dat", SaveBytes('E', kNameFileBytes));
    CHECK(parent.Run("expect", {"retail-en", "0", "E"}) == 0);
    CHECK(parent.Run("save", {"retail-en", "3", "F"}) == 0);
    CHECK(parent.Run("expect", {"retail-en", "0", "E"}) == 0);
    CHECK(parent.Run("launcher-write") == 0);
    sk::IniFile ini;
    CHECK(ini.Read(root / "user" / "stonekeep.ini") == sk::IniRead::kLoaded);
    CHECK(ini.Get("gameplay", "language") == "pt-BR" && ini.Get("game", "version") == "retail-en" && ini.Get("display", "mode") == "borderless");
}

// ---- in-process: the failures --------------------------------------------------------------------------------------

std::error_code Fail(const char* wanted, const char* operation, std::errc code = std::errc::io_error) {
    return std::strcmp(wanted, operation) == 0 ? std::make_error_code(code) : std::error_code();
}

void TestIniNeverLosesTheFile(const fs::path& base) {
    const fs::path file = base / "ini" / "stonekeep.ini";
    sk::IniFile first;
    first.Set("display", "mode", "borderless");
    first.Set("gameplay", "minimap", "0");
    std::string error;
    CHECK(first.Save(file, &error) && error.empty());
    const std::string before = ReadAll(file);
    CHECK(before.find("mode = borderless") != std::string::npos);

    sk::IniFile changed;
    changed.Set("display", "mode", "windowed");
    for (const char* operation : {"create", "write", "flush", "replace", "sync"}) {
        sk::IniSaveOptions options;
        options.pause_ms = 0;
        options.fault = [&](const char* op, const fs::path&) { return Fail(operation, op); };
        error.clear();
        const bool saved = changed.Save(file, &error, options);
        if (std::strcmp(operation, "sync") == 0) {
            CHECK(!saved && !error.empty() && ReadAll(file) == changed.ToText());
            first.Save(file);
        } else {
            CHECK(!saved && !error.empty());
            CHECK(ReadAll(file) == before);
        }
        CHECK(!fs::exists(fs::path(file).concat(".tmp")));
    }

    sk::IniSaveOptions full;
    full.fault = [](const char* op, const fs::path&) { return Fail("write", op, std::errc::no_space_on_device); };
    error.clear();
    CHECK(!changed.Save(file, &error, full) && error.find("space") != std::string::npos && ReadAll(file) == before);

    int refusals = 2;
    sk::IniSaveOptions busy;
    busy.pause_ms = 0;
    busy.fault = [&](const char* op, const fs::path&) {
        if (std::strcmp(op, "replace") == 0 && refusals > 0) {
            --refusals;
            return std::make_error_code(std::errc::device_or_resource_busy);
        }
        return std::error_code();
    };
    CHECK(changed.Save(file, &error, busy) && ReadAll(file) == changed.ToText());

    const fs::path folder = base / "ini" / "a-folder";
    fs::create_directories(folder / "keep");
    error.clear();
    CHECK(!changed.Save(folder, &error) && !error.empty() && fs::is_directory(folder / "keep"));
    CHECK(!fs::exists(fs::path(folder).concat(".tmp")));

    WriteAll(base / "ini" / "plain", "x");
    CHECK(!changed.Save(base / "ini" / "plain" / "stonekeep.ini", &error) && ReadAll(base / "ini" / "plain") == "x");
}

#ifdef _WIN32
class Exclusive {
public:
    explicit Exclusive(const fs::path& file) : handle_(CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)) {}
    ~Exclusive() {
        if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
    }
    bool held() const { return handle_ != INVALID_HANDLE_VALUE; }

private:
    HANDLE handle_;
};
#else
class Exclusive {
public:
    explicit Exclusive(const fs::path& file) : file_(file) { held_ = chmod(file.c_str(), 0) == 0 && access(file.c_str(), R_OK) != 0; }
    ~Exclusive() { chmod(file_.c_str(), 0644); }
    bool held() const { return held_; }

private:
    fs::path file_;
    bool held_ = false;
};
#endif

void TestUnreadableSettingsAreNeverReplacedByDefaults(const fs::path& base) {
    const fs::path file = base / "unreadable" / "stonekeep.ini";
    sk::IniFile player;
    player.Set("display", "mode", "borderless");
    player.Set("gameplay", "minimap", "0");
    CHECK(player.Save(file));
    const std::string before = ReadAll(file);
    {
        Exclusive hold(file);
        if (!hold.held()) {
            std::printf("persistence: an unreadable file cannot be made here (running as an administrator?), that check is skipped\n");
            return;
        }
        sk::IniFile ini;
        const sk::SettingsLoad load = sk::LoadSettingsFile(ini, file);
        CHECK(load.state == sk::IniRead::kUnreadable && ini.Size() == 0);
        CHECK(sk::SettingsLoadLine(file, load).find("could not be read") != std::string::npos);
        ini.Set("display", "mode", "windowed");
        std::string error;
        CHECK(!ini.Save(file, &error) && error.find("left as it is") != std::string::npos);
        CHECK(!sk::MarkSessionOpen(file, true, &error));
    }
    CHECK(ReadAll(file) == before);
    sk::IniFile again;
    CHECK(again.Read(file) == sk::IniRead::kLoaded && again.Get("display", "mode") == "borderless");
    CHECK(again.Save(file));
}

void TestMissingAndPartialSettings(const fs::path& base) {
    sk::IniFile ini;
    const sk::SettingsLoad missing = sk::LoadSettingsFile(ini, base / "none" / "stonekeep.ini");
    CHECK(missing.state == sk::IniRead::kMissing && ini.Size() == 0);
    CHECK(sk::SettingsLoadLine(base / "none" / "stonekeep.ini", missing).find("does not exist yet") != std::string::npos);
    std::string error;
    CHECK(sk::MarkSessionOpen(base / "none" / "stonekeep.ini", true, &error));
    CHECK(ini.Read(base / "none" / "stonekeep.ini") == sk::IniRead::kLoaded && ini.GetInt("session", "last_exit", 0) == -1);

    const fs::path odd = base / "odd" / "stonekeep.ini";
    WriteAll(odd, "garbage without equals\n\xFF\xFE binary\n[display\nmode = borderless\n[gameplay]\nminimap = 0\nbroken line\nlanguage=pt-BR\n[game]\nversion = retail-en");
    sk::IniFile partial;
    const sk::SettingsLoad load = sk::LoadSettingsFile(partial, odd);
    CHECK(load.state == sk::IniRead::kLoaded && load.values >= 3);
    CHECK(partial.Get("gameplay", "minimap") == "0" && partial.Get("gameplay", "language") == "pt-BR" && partial.Get("game", "version") == "retail-en");
    CHECK(sk::MarkSessionOpen(odd, true, &error) && sk::MarkSessionOpen(odd, false, &error));
    CHECK(partial.Read(odd) == sk::IniRead::kLoaded && partial.Get("gameplay", "minimap") == "0" && !partial.Has("session", "last_exit"));
}

void TestSettingsStoreSavesWhatChanged(const fs::path& base) {
    const fs::path file = base / "store" / "stonekeep.ini";
    {
        sk::IniSettingsStore store(file);
        CHECK(!fs::exists(file));
        store.Set(sk::settings::kFilter, "sharp");
        CHECK(store.dirty());
        CHECK(store.SaveIfDirty() && !store.dirty());
        store.Set(sk::settings::kFilter, "sharp");
        CHECK(!store.dirty());
    }
    sk::IniSettingsStore reopened(file);
    CHECK(reopened.Get(sk::settings::kFilter) == "sharp" && !reopened.dirty());
    reopened.Set(sk::settings::kFilter, "nearest");
    CHECK(reopened.dirty());
    {
        Exclusive hold(file);
        if (hold.held()) {
            sk::IniSettingsStore blocked(file);
            blocked.Set(sk::settings::kFilter, "windowed");
            CHECK(!blocked.SaveIfDirty());
        }
    }
    sk::IniSettingsStore after(file);
    CHECK(after.Get(sk::settings::kFilter) == "sharp");
}

void TestStorageFailuresAreLogged(const fs::path& base) {
    const fs::path logs = base / "logs";
    CHECK(sk::Log().Open("stonekeep", logs));
    sk::Log().SetDetailed(false);
    const std::string session = sk::Log().session();
    sk::ReportStorageFailure("settings were not saved", "cannot replace the file");
    sk::Log().Finish(true);
    CHECK(fs::exists(logs / (session + ".log")) && fs::exists(logs / (session + ".storage")));
    CHECK(ReadAll(logs / (session + ".log")).find("[error] storage: settings were not saved: cannot replace the file") != std::string::npos);
    CHECK(sk::SessionHasArtifacts(logs, session));
    CHECK(sk::PruneSessions(logs, "stonekeep", 1, "") == 0);

    CHECK(sk::Log().Open("stonekeep", logs));
    sk::Log().SetDetailed(false);
    const std::string clean = sk::Log().session();
    sk::Log().Info("storage: nothing wrong");
    sk::Log().Finish(true);
    CHECK(!fs::exists(logs / (clean + ".log")));
}

void TestStorageDescription(const fs::path& base) {
    const fs::path root = base / "described";
    sk::Layout layout = PortableLayout(root);
    WriteAll(layout.settings_file, "[display]\nmode = windowed\n");
    const fs::path slot = layout.saves_dir / "retail-en" / "savegame" / "GAME03";
    WriteAll(slot / "GAMEINFO.SAV", "x");
    WriteAll(layout.saves_dir / "retail-en" / "pending" / "game04" / "gameinfo.dat", "x");
    const std::vector<std::string> lines = sk::DescribeStorage(layout, "retail-en");
    std::string all;
    for (const std::string& line : lines) all += line + "\n";
    CHECK(all.find("portable layout, root " + sk::PathToUtf8(root)) != std::string::npos);
    CHECK(all.find("settings " + sk::PathToUtf8(layout.settings_file) + ", 26 bytes") != std::string::npos);
    CHECK(all.find("edition retail-en") != std::string::npos && all.find("1 slot(s) (03)") != std::string::npos);
    CHECK(all.find("1 pending item(s)") != std::string::npos);
    CHECK(all.find("saves writable, configuration writable, session files writable") != std::string::npos);
    CHECK(all.find("gog-en") == std::string::npos);
    CHECK(Snapshot(root).size() == 3);

    WriteAll(base / "blocked", "a file, not a folder");
    CHECK(!sk::ProbeWritable(base / "blocked" / "user").empty());
    CHECK(sk::ProbeWritable(base / "probe").empty() && fs::is_empty(base / "probe"));
}

void TestARedirectNeverFallsBackToTheGameFolder(const fs::path& base) {
    const fs::path game = base / "redirect" / "game" / "prepared" / "retail-en";
    WriteAll(game / "CONFIG", "original");
    WriteAll(base / "redirect" / "user", "a file where the player's folder should be");
    const sk::SaveRoots roots{game, base / "redirect" / "user" / "config" / "retail-en", base / "redirect" / "user" / "saves" / "retail-en",
                              base / "redirect" / "user" / "cache" / "retail-en", {}};
    const auto original = Snapshot(game);
    for (const char* relative : {"\\CONFIG", "\\savegame\\game00\\gameinfo.sav", "\\savegame\\level01a.SAV"}) {
        for (sk::PathOp op : {sk::PathOp::kCreate, sk::PathOp::kWrite, sk::PathOp::kMkdir}) {
            std::string out, error;
            const bool redirected = sk::MapGamePath(roots, sk::PathToUtf8(game) + relative, op, &out, &error);
            CHECK(redirected && !sk::IsPathInside(sk::PathFromUtf8(out), game));
            CHECK(!error.empty() || op == sk::PathOp::kWrite);
        }
    }
    CHECK(Snapshot(game) == original);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc >= 4 && std::strcmp(argv[1], "--child") == 0)
        return Child(argv[2], sk::PathFromUtf8(argv[3]), std::vector<std::string>(argv + 4, argv + argc));

    TempBase base;
    const fs::path self = fs::absolute(argv[0]);
    for (const char* name : {"plain", kUnicodeRoot}) {
        const fs::path root = base.path() / name;
        fs::create_directories(root);
        const fs::path control = base.path() / (std::string("control-") + (name[0] == 'p' ? "plain" : "unicode"));
        fs::create_directories(control);
        WriteAll(control / "root.txt", sk::PathToUtf8(root));
        const Parent parent{self, control};
        TestSettingsAcrossProcesses(parent, root);
        TestSavesAcrossProcesses(parent, root);
    }
    {
        const fs::path root = base.path() / "earlier";
        const fs::path control = base.path() / "control-earlier";
        fs::create_directories(control);
        WriteAll(control / "root.txt", sk::PathToUtf8(root));
        TestEarlierInstall(Parent{self, control}, root);
    }
    TestIniNeverLosesTheFile(base.path());
    TestUnreadableSettingsAreNeverReplacedByDefaults(base.path());
    TestMissingAndPartialSettings(base.path());
    TestSettingsStoreSavesWhatChanged(base.path());
    TestStorageFailuresAreLogged(base.path());
    TestStorageDescription(base.path());
    TestARedirectNeverFallsBackToTheGameFolder(base.path());
    std::printf("persistence tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
