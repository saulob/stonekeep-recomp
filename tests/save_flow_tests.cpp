// The Save screen's own recompiled code (0x40A080, 0x408CEE and the C library under them) on the real dos32.c, redirect, save hook and
// save_guard.cpp, in a temporary folder: Enter to the files of the slot, and back through the game's slot reader in another session.
// Only sound, drawing, the mouse, memory and the current floor's file are stand-ins.
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

#include "core/game_version.h"
#include "core/paths.h"
#include "core/save_guard.h"
#include "core/save_vfs.h"
#include "dos32.h"
#include "support/dos32_host.h"
#include "support/test_isolation.h"

extern "C" {
#include "menu_state.h"
#include "recomp_types.h"

extern const uint32_t recomp_image_base, recomp_image_size, recomp_image_stack;
extern const uint8_t recomp_image[];
extern const recomp_dispatch_entry_t save_flow_routines[];
extern const uint32_t save_flow_routines_count;

void sub_0040A080(void);
void sub_00408EFF(void);
}

namespace {

namespace fs = std::filesystem;

int g_checks, g_failures;

void Check(bool ok, const std::string& what) {
    ++g_checks;
    if (ok) return;
    ++g_failures;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
}

constexpr uint32_t kPage = 0x69C64C, kState = 0x6388C6, kEditOff = 0x5CA4B8, kActive = 0x5CA418, kLastButtons = 0x69C412;
constexpr uint32_t kFirstSlot = 0x6388BE, kRow = 0x6388C0, kRowsDrawn = 0x5CA4B6, kControls = 0x5CA2A8, kControlSize = 0x16;
constexpr uint32_t kWorkBuffer = 0x4ECD05, kCopyBuffer = 0x62316C, kItemTypes = 0x69A170, kDataSelector = 0x4A8AC5;
constexpr uint32_t kKeyTail = 0x4E4FC4, kKeys = 0x6387C0, kSaveFailed = 0x4E11E6;
constexpr uint32_t kNameBytes = 0x100, kThumbnailRow = 2 * 0x7E4 + 4, kEntry = 0x10;
constexpr int kSaving = 10, kLoading = 11, kSaved = 0x10, kEnter = 13;

uint32_t g_picture;
int g_buttons, g_pointer_x, g_pointer_y;
std::vector<uint32_t> g_prompts;

void PutWord(uint32_t va, int value) {
    const uint16_t word = static_cast<uint16_t>(value);
    std::memcpy(dos32_mem(va), &word, sizeof word);
}
void PutDword(uint32_t va, uint32_t value) { std::memcpy(dos32_mem(va), &value, sizeof value); }
int Word(uint32_t va) {
    uint16_t value;
    std::memcpy(&value, dos32_mem(va), sizeof value);
    return value;
}
uint32_t Dword(uint32_t va) {
    uint32_t value;
    std::memcpy(&value, dos32_mem(va), sizeof value);
    return value;
}

void Return(uint32_t value) {
    g_eax = value;
    g_esp += 4;
}

}  // namespace

extern "C" {

void sk_menu_reset_rows(void) {}
void sk_menu_stage_rows(const sk_menu_rows*) {}

void lifted_trap(uint32_t address) {
    std::fprintf(stderr, "FAIL: the save reached 0x%08X, which this test does not run\n", address);
    std::fflush(stderr);
    std::_Exit(1);
}

void sub_00469B13(void) { Return(static_cast<uint32_t>(g_buttons)); }
void sub_00469458(void) {
    PutWord(g_eax, g_pointer_x);
    PutWord(g_eax + 2, g_pointer_y);
    g_esp += 4;
}
void sub_0048C984(void) { Return(0); }
void sub_004094EF(void) { Return(0); }
void sub_00409180(void) { Return(0); }
void sub_0044D378(void) { Return(1); }
void sub_0040F150(void) { Return(g_picture); }
void sub_004AC110(void) { Return(dos32_heap_alloc(g_eax)); }
void sub_004AC0B2(void) { Return(0); }
void sub_0041B000(void) {
    g_prompts.push_back(Dword(g_esp + 8));
    Return(0);
}

}  // extern "C"

namespace {

// ---- files -----------------------------------------------------------------------------------------------------------------------

using Files = std::map<std::string, std::string>;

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

// Every file under a folder, by its lowercase path in it.
Files Tree(const fs::path& root) {
    Files found;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code status;
        if (!it->is_regular_file(status)) continue;
        std::string name = sk::PathToUtf8(fs::relative(it->path(), root));
        for (char& c : name) c = c == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        found[name] = ReadAll(it->path());
    }
    return found;
}

std::string Bytes(size_t size, char first) {
    std::string text(size, 0);
    for (size_t i = 0; i < size; ++i) text[i] = static_cast<char>(first + i % 251);
    return text;
}

struct World {
    sk::SaveRoots roots;
    Files original;

    fs::path Slot(int slot) const {
        char name[16];
        std::snprintf(name, sizeof name, "game%02d", slot);
        return roots.saves_dir / "savegame" / name;
    }
    fs::path Pending() const { return roots.saves_dir / "pending"; }
};

const char* const kSessionFiles[] = {"runes.dat", "bmap.dat", "notes.dat", "inven.txt", "imptext.txt", "level01.SAV"};

void WriteSessionFiles(const World& world, char fill) {
    size_t size = 1000;
    for (const char* name : kSessionFiles) {
        WriteAll(world.roots.session_dir / "savegame" / name, Bytes(size, fill));
        size += 14321; // the last ones are longer than the game's copy buffer
    }
}

World MakeWorld(const fs::path& base) {
    World world;
    const fs::path game = base / "game" / "prepared" / "gog-en";
    WriteAll(game / "CONFIG", "original config");
    WriteAll(game / "savegame" / "game07" / "gameinfo.dat", std::string("Shipped") + std::string(kNameBytes - 7 + kThumbnailRow, 0));
    WriteAll(game / "savegame" / "game07" / "gameinfo.sav", "shipped slot");
    world.roots = sk::SaveRoots{game, base / "user" / "config" / "gog-en", base / "user" / "saves" / "gog-en", base / "user" / "cache" / "gog-en", {}};
    world.original = Tree(game);
    WriteSessionFiles(world, 'a');
    return world;
}

// ---- the host's side, as main.cpp has it -----------------------------------------------------------------------------------------

const World* g_world;
sk::SlotSave g_slot_save;
sk::RedirectLog g_redirect_log;
std::string g_refused_because;
std::vector<std::string> g_file_errors;

const char* MapPath(const char* path, dos32_path_op op, char* buf, size_t size) {
    return sk::MapDosPath(g_world->roots, g_slot_save.slot, path, static_cast<sk::PathOp>(op), buf, size, &g_redirect_log).path;
}
void NoteFileError(const char* operation, const char* name, int error) {
    g_file_errors.push_back(std::string(operation) + " " + name + (error ? "" : " without a reason"));
}
int Begin(int slot) { return sk::BeginSlotSave(g_world->roots.saves_dir, slot, dos32_file_errors(), &g_slot_save, &g_refused_because); }
int Finish(int slot, int written) {
    return sk::FinishSlotSave(g_world->roots.saves_dir, slot, &g_slot_save, written != 0, dos32_file_errors(), &g_refused_because);
}
int EndTheProgram(int, int) {
    g_slot_save.slot = -1;
    return 0;
}

// ---- the guest -------------------------------------------------------------------------------------------------------------------

std::function<void()> g_script;

dos32_resolve_fn FailUnresolved(uint32_t address) {
    if (address != RECOMP_RETADDR && !recomp_lookup(address)) lifted_trap(address);
    return nullptr;
}

void Entry() {
    g_script();
    g_eax = 0x4C00; // DOS: end the program
    recomp_int(0x21);
}

// One run of the program: a fresh machine with the original image, and nothing left of the run before but the files.
void Session(const World& world, const std::function<void()>& script) {
    std::vector<recomp_dispatch_entry_t> table(save_flow_routines, save_flow_routines + save_flow_routines_count);
    table.push_back({kEntry, Entry});
    table.push_back({0x41B000, sub_0041B000});
    std::sort(table.begin(), table.end(), [](const auto& a, const auto& b) { return a.address < b.address; });

    const std::string root = sk::PathToUtf8(world.roots.game);
    dos32_config config = {};
    config.root = root.c_str();
    config.cwd = "\\";
    config.progname = "C:\\SK.EXE";
    config.args = "";
    config.image = recomp_image;
    config.image_base = recomp_image_base;
    config.image_size = recomp_image_size;
    config.entry = kEntry;
    config.stack = recomp_image_stack;
    config.dispatch = table.data();
    config.dispatch_count = static_cast<uint32_t>(table.size());

    g_world = &world;
    g_slot_save = {};
    g_refused_because.clear();
    g_file_errors.clear();
    g_prompts.clear();
    dos32_map_path = MapPath;
    dos32_on_file_error = NoteFileError;
    dos32_resolve_hook = FailUnresolved;
    sk_menu_set_slot_guard(Begin, Finish);
    dos_host_fail(0, 0);

    bool ran = false;
    g_script = [&] {
        PutWord(kDataSelector, g_seg_ds);
        recomp_set_seg(0, g_seg_ds); // as the C library's start leaves es
        g_picture = dos32_heap_alloc(3 * kThumbnailRow);
        PutDword(kWorkBuffer, dos32_heap_alloc(0x1000));
        PutDword(kCopyBuffer, dos32_heap_alloc(0x10000));
        PutDword(kItemTypes, dos32_heap_alloc(0x4000));
        script();
        ran = true;
    };
    dos32_run(&config);
    dos_host_fail(0, 0);
    Check(ran, "the session ran to its end");
}

void Call(void (*routine)(void)) {
    const uint32_t stack = g_esp;
    g_esp -= 4;
    PutDword(g_esp, RECOMP_RETADDR);
    g_ebx = 0xB1, g_esi = 0xE1, g_edi = 0xD1, g_ebp = 0xB9;
    routine();
    Check(g_esp == stack && g_ebx == 0xB1 && g_esi == 0xE1 && g_edi == 0xD1 && g_ebp == 0xB9, "the caller's registers and stack");
}

int RowTop(int row) { return 0x38 + row * 0x29; }

// The Save screen as it is while the name of `row` is being typed.
void ShowSaveScreen(int first, int row, const std::string& name) {
    PutWord(kPage, 7);
    std::memset(dos32_mem(kControls), 0, 9 * kControlSize);
    for (int i = 0; i < 9; ++i) {
        const uint32_t control = kControls + static_cast<uint32_t>(i) * kControlSize, text = dos32_heap_alloc(kNameBytes);
        const int fields[][2] = {{0, 1}, {2, 0xF8}, {4, RowTop(i / 3)}, {6, 0x12F}, {8, RowTop(i / 3) + 0x26}, {0x14, static_cast<int>(kNameBytes)}};
        for (const auto& field : fields) PutWord(control + static_cast<uint32_t>(field[0]), field[1]);
        PutDword(control + 0x10, text);
        if (i == row * 3) std::memcpy(dos32_mem(text), name.data(), std::min<size_t>(name.size(), kNameBytes));
    }
    PutWord(kState, kSaving);
    PutWord(kFirstSlot, first);
    PutWord(kRow, row);
    PutWord(kLastButtons, 0);
    PutWord(kEditOff, 0);
    PutDword(kActive, kControls + static_cast<uint32_t>(row) * 3 * kControlSize);
}

void PressKey(int character) {
    const uint32_t tail = Dword(kKeyTail);
    *dos32_mem(kKeys + tail) = static_cast<uint8_t>(character);
    PutDword(kKeyTail, (tail + 1) % 0x20);
}

void Pass(int pointer_row, bool button) {
    g_pointer_x = 0x100;
    g_pointer_y = RowTop(pointer_row) + 8;
    g_buttons = button;
    Call(sub_0040A080);
}

struct Outcome {
    int state = 0;
    std::vector<uint32_t> prompts;
    unsigned failures = 0;
};

Outcome SaveNow(int slot, const std::string& name, bool click = false) {
    const int first = std::min(slot, 17), row = slot - first;
    const unsigned errors = dos32_file_errors();
    g_prompts.clear();
    ShowSaveScreen(first, row, name);
    PressKey(kEnter);
    Pass(row, click);
    return {Word(kState), g_prompts, dos32_file_errors() - errors};
}

void CheckSaved(const Outcome& outcome, const std::string& who) {
    std::string first = g_file_errors.empty() ? "" : ", first " + g_file_errors.front();
    Check(outcome.failures == 0, who + ": no file operation counts as failed (" + std::to_string(outcome.failures) + first + ")");
    Check(outcome.state == kSaved, who + ": the screen closes as after a save (" + g_refused_because + ")");
    Check(outcome.prompts.empty(), who + ": no failure is shown");
}

void CheckRefused(const Outcome& outcome, const std::string& who) {
    Check(outcome.failures > 0, who + ": the failure is counted");
    Check(outcome.state == kSaving, who + ": the screen stays");
    Check(outcome.prompts == std::vector<uint32_t>{kSaveFailed}, who + ": the game's own message, once");
}

std::vector<std::string> ReadNames(int first) {
    PutWord(kPage, 7);
    PutWord(kState, kLoading);
    PutWord(kFirstSlot, first);
    PutWord(kRowsDrawn, 0);
    Call(sub_00408EFF);
    std::vector<std::string> names;
    for (uint32_t row = 0; row < 3; ++row)
        names.emplace_back(reinterpret_cast<const char*>(dos32_mem(Dword(kControls + row * 3 * kControlSize + 0x10))));
    return names;
}

void CheckSlotHolds(const World& world, int slot, const std::string& name, char fill, const std::string& who) {
    const Files files = Tree(world.Slot(slot));
    Check(files.size() == 8, who + ": eight files (" + std::to_string(files.size()) + ")");
    const auto info = files.find("gameinfo.dat"), party = files.find("gameinfo.sav");
    Check(info != files.end() && info->second.size() == kNameBytes + kThumbnailRow && info->second.compare(0, name.size() + 1, name.c_str(), name.size() + 1) == 0,
          who + ": gameinfo.dat holds the name");
    Check(party != files.end() && party->second.size() > 15 + 4 * 0x4CF && party->second.compare(0, 2, std::string("\1\0", 2)) == 0,
          who + ": gameinfo.sav holds a party");
    size_t size = 1000;
    for (const char* session : kSessionFiles) {
        std::string lower = session;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const auto file = files.find(lower);
        Check(file != files.end() && file->second == Bytes(size, fill), who + ": " + session);
        size += 14321;
    }
}

void CheckNothingElse(const World& world, const std::string& who) {
    Check(Tree(world.roots.game) == world.original, who + ": the game's folder is as it was");
    Check(Tree(world.Pending()).empty() && !fs::exists(world.Pending() / "game00"), who + ": nothing is left pending");
}

// ---- tests -----------------------------------------------------------------------------------------------------------------------

void TestNewSavesAndOverwritesAcrossSessions(const fs::path& base, const std::string& who) {
    World world = MakeWorld(base);
    Session(world, [&] {
        CheckSaved(SaveNow(0, "First"), who + ", an empty slot");
        CheckSaved(SaveNow(19, "Last slot"), who + ", the last slot");
        CheckSaved(SaveNow(1, "Clicked", true), who + ", Enter and a click in one pass");
    });
    CheckSlotHolds(world, 0, "First", 'a', who);
    CheckSlotHolds(world, 1, "Clicked", 'a', who);
    CheckSlotHolds(world, 19, "Last slot", 'a', who);
    CheckNothingElse(world, who);

    const Files other = Tree(world.Slot(1));
    WriteSessionFiles(world, 'k');
    Session(world, [&] {
        Check(ReadNames(0) == std::vector<std::string>{"First", "Clicked", ""}, who + ": the next session reads the names");
        Check(ReadNames(17) == std::vector<std::string>{"", "", "Last slot"}, who + ": and the last page");
        CheckSaved(SaveNow(0, "Again"), who + ", an overwrite");
        CheckSaved(SaveNow(0, "And again"), who + ", a second overwrite");
    });
    CheckSlotHolds(world, 0, "And again", 'k', who);
    Check(Tree(world.Slot(1)) == other, who + ": the other slot is as it was");
    CheckNothingElse(world, who);
    Session(world, [&] { Check(ReadNames(0) == std::vector<std::string>{"And again", "Clicked", ""}, who + ": and the session after that"); });
}

void TestAClickThatPicksARowAndEnter(const fs::path& base) {
    World world = MakeWorld(base);
    Session(world, [&] {
        const unsigned errors = dos32_file_errors();
        ShowSaveScreen(3, 0, "Upper");
        std::memcpy(dos32_mem(Dword(kControls + 3 * kControlSize + 0x10)), "Picked", 7);
        Pass(1, true);
        Pass(1, false);
        Check(Word(kState) == kSaving && g_prompts.empty(), "a click picks a row and saves nothing");
        PressKey(kEnter);
        Pass(1, false);
        CheckSaved({Word(kState), g_prompts, dos32_file_errors() - errors}, "Enter after a click");
    });
    CheckSlotHolds(world, 4, "Picked", 'a', "the row that was clicked");
    Check(!fs::exists(world.Slot(3)), "no other slot is written");
    CheckNothingElse(world, "a click and Enter");
}

void TestSavesOfEarlierVersions(const fs::path& base) {
    World world = MakeWorld(base);
    std::string info = "Before";
    info.resize(kNameBytes + kThumbnailRow, 0);
    const std::string party = std::string("\1\0", 2) + Bytes(9000, 'p');
    for (int slot : {2, 3}) {
        WriteAll(world.Slot(slot) / "gameinfo.dat", info);
        WriteAll(world.Slot(slot) / "gameinfo.sav", party);
        WriteAll(world.Slot(slot) / "level09a.SAV", "a floor the new save does not have");
    }
    const Files kept = Tree(world.Slot(3));
    std::string error;
    Check(sk::RecoverSaves(world.roots.saves_dir, &error) == 0 && error.empty() && Tree(world.Slot(3)) == kept, "a start leaves earlier saves alone");
    Session(world, [&] {
        Check(ReadNames(2) == std::vector<std::string>{"Before", "Before", ""}, "earlier saves are listed");
        Check(ReadNames(7) == std::vector<std::string>{"Shipped", "", ""}, "a slot that came with the game is listed");
        CheckSaved(SaveNow(2, "After"), "over an earlier version's save");
        CheckSaved(SaveNow(7, "Mine"), "over a slot that came with the game");
    });
    CheckSlotHolds(world, 2, "After", 'a', "over an earlier version's save");
    CheckSlotHolds(world, 7, "Mine", 'a', "over a slot that came with the game");
    Check(Tree(world.Slot(3)) == kept, "the other earlier save is as it was");
    CheckNothingElse(world, "earlier versions");
}

// Every close, and the writes, of one save fail in turn. The game takes most of these for a save.
void TestAFailedOperationKeepsTheEarlierSave(const fs::path& base) {
    World world = MakeWorld(base);
    Session(world, [&] { CheckSaved(SaveNow(0, "Kept"), "before the failures"); });
    const Files kept = Tree(world.Slot(0));
    WriteSessionFiles(world, 'k');
    for (const bool closing : {false, true}) {
        int fired = 0;
        for (int at = 1; at <= 200; ++at) {
            const std::string who = std::string(closing ? "close " : "write ") + std::to_string(at);
            Outcome outcome;
            bool failed = false;
            Session(world, [&] {
                dos_host_fail(closing ? 0 : at, closing ? at : 0);
                outcome = SaveNow(0, "Lost");
                failed = dos_host_failed() != 0;
            });
            if (!failed) {
                CheckSaved(outcome, who + " is past the last");
                break;
            }
            ++fired;
            CheckRefused(outcome, who);
            Check(g_file_errors.size() == outcome.failures && g_file_errors.front().compare(0, 5, closing ? "close" : "write") == 0,
                  who + ": the log names it");
            Check(Tree(world.Slot(0)) == kept, who + ": the earlier save is byte for byte there");
            CheckNothingElse(world, who);
        }
        Check(fired >= 8, closing ? "closes were tried" : "writes were tried");
        CheckSlotHolds(world, 0, "Lost", 'k', "the save after the failures");
        for (const auto& file : kept) WriteAll(sk::ResolveNoCase(world.Slot(0), file.first), file.second);
        Check(Tree(world.Slot(0)) == kept, "the earlier save is put back for the next round");
    }
}

void TestAFailureOnAnEmptySlotAndTheSaveAfterIt(const fs::path& base) {
    World world = MakeWorld(base);
    Session(world, [&] {
        dos_host_fail(1, 0);
        CheckRefused(SaveNow(5, "Refused"), "a failed write in an empty slot");
    });
    Check(Tree(world.Slot(5)).empty(), "an empty slot stays empty");
    Session(world, [&] { CheckSaved(SaveNow(5, "Accepted"), "the next save"); });
    CheckSlotHolds(world, 5, "Accepted", 'a', "the next save");
    CheckNothingElse(world, "after a failure");
}

void TestAProgramThatEndsDuringASave(const fs::path& base) {
    for (const bool confirmed : {false, true}) {
        const std::string who = confirmed ? "ended after the save was confirmed" : "ended before the save was confirmed";
        World world = MakeWorld(base / (confirmed ? "confirmed" : "unconfirmed"));
        Session(world, [&] { CheckSaved(SaveNow(0, "Earlier"), who); });
        WriteSessionFiles(world, 'k');
        Session(world, [&] {
            sk_menu_set_slot_guard(Begin, EndTheProgram);
            SaveNow(0, "Interrupted");
        });
        CheckSlotHolds(world, 0, "Earlier", 'a', who + ", the slot");
        Check(Tree(world.Pending() / "game00").size() == 8, who + ": the new files are beside it");
        if (confirmed) WriteAll(world.Pending() / "game00.complete", "");
        std::string error;
        Check(sk::RecoverSaves(world.roots.saves_dir, &error) == 1 && error.empty(), who + ": the next start settles one slot");
        CheckSlotHolds(world, 0, confirmed ? "Interrupted" : "Earlier", confirmed ? 'k' : 'a', who + ", settled");
        Session(world, [&] {
            Check(ReadNames(0).front() == (confirmed ? "Interrupted" : "Earlier"), who + ": the slot is listed");
            CheckSaved(SaveNow(0, "Next"), who + ", the next save");
        });
        CheckSlotHolds(world, 0, "Next", 'k', who + ", the next save");
        CheckNothingElse(world, who);
    }
}

}  // namespace

int main() {
    isolation::TestTemporaryRoot temporary("sk-save-flow", STONEKEEP_SOURCE_DIR);
    const fs::path base = temporary.path();

    const std::string roots[] = {"plain", "with several  spaces", "K\xC3\xB6nig stra\xC3\x9Fzug", "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 \xE6\xB5\x8B\xE8\xAF\x95"};
    for (const std::string& root : roots) TestNewSavesAndOverwritesAcrossSessions(base / sk::PathFromUtf8(root), root);
    TestAClickThatPicksARowAndEnter(base / "click");
    TestSavesOfEarlierVersions(base / "earlier");
    TestAFailedOperationKeepsTheEarlierSave(base / "failures");
    TestAFailureOnAnEmptySlotAndTheSaveAfterIt(base / "empty");
    TestAProgramThatEndsDuringASave(base / "ended");

    std::printf("save flow tests: %d checks, %d failures\n", g_checks, g_failures);
    if (!temporary.Cleanup()) {
        std::fprintf(stderr, "the temporary folder was not removed\n");
        return 1;
    }
    return g_failures == 0 ? 0 : 1;
}
