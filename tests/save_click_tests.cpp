// The click routine of the Save and Load screen (0x408219) with the real override (menu_state.c). Built twice: alone, with a
// stand-in for the lifted routine, and with STONEKEEP_SAVE_CLICK_LIFTED against the generated recompilation itself.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

#include "core/paths.h"
#include "core/save_guard.h"

extern "C" {
#include "recomp_types.h"
#include "menu_state.h"

uint32_t g_eax, g_ebx, g_ecx, g_edx, g_esp, g_esi, g_edi, g_ebp, g_cur_func, g_es_base, g_cs_base;
ptrdiff_t g_mem_base;
uint32_t g_icall_trace[ICALL_TRACE_SIZE], g_icall_from[ICALL_TRACE_SIZE], g_icall_trace_idx, g_icall_count;

void sk_menu_slot_click(void (*lifted)(void));
void sk_menu_save_slot(void (*lifted)(void));
#ifdef STONEKEEP_SAVE_CLICK_LIFTED
void sub_00408219(void);
void sub_00408219_lifted(void);
#endif
}

namespace {

constexpr uint32_t kStackTop = 0x700000, kPage = 0x69C64C, kState = 0x6388C6, kActive = 0x5CA418, kControls = 0x5CA2A8;
constexpr uint32_t kControlSize = 0x16;
constexpr uint32_t kEbx = 0xB1B1B1B1, kEcx = 0xC1C1C1C1, kEsi = 0xE1E1E1E1, kEdi = 0xD1D1D1D1, kEbp = 0xB9B9B9B9;

std::vector<uint8_t> g_guest(0x800000);
std::vector<uint32_t> g_fields;
int g_checks, g_failures, g_lifted_runs;

void Check(bool ok, const std::string& what) {
    ++g_checks;
    if (ok) return;
    ++g_failures;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
}

void PutWord(uint32_t va, int value) {
    const uint16_t word = static_cast<uint16_t>(value);
    std::memcpy(&g_guest[va], &word, sizeof word);
}
void PutDword(uint32_t va, uint32_t value) { std::memcpy(&g_guest[va], &value, sizeof value); }
uint32_t Dword(uint32_t va) {
    uint32_t value;
    std::memcpy(&value, &g_guest[va], sizeof value);
    return value;
}
int Word(uint32_t va) {
    uint16_t value;
    std::memcpy(&value, &g_guest[va], sizeof value);
    return value;
}

void World(int page, int state, uint32_t active) {
    std::memset(g_guest.data(), 0, g_guest.size());
    g_mem_base = reinterpret_cast<ptrdiff_t>(g_guest.data());
    std::memcpy(g_guest.data(), "PATH=C:\\\0DOS4G=QUIET", 21);
    PutWord(kPage, page);
    PutWord(kState, state);
    PutDword(kActive, active);
    for (uint32_t i = 0; i < 9; ++i) {
        const uint32_t control = kControls + i * kControlSize;
        const int top = 0x38 + static_cast<int>(i / 3) * 0x29;
        PutWord(control, 1);
        PutWord(control + 2, 0xF8);
        PutWord(control + 4, top);
        PutWord(control + 6, 0x12F);
        PutWord(control + 8, top + 0x26);
    }
}

void Click(void (*routine)(void), int x, int y) {
    g_fields.clear();
    g_lifted_runs = 0;
    g_esp = kStackTop - 4;
    PutDword(g_esp, RECOMP_RETADDR);
    g_eax = static_cast<uint32_t>(x);
    g_edx = static_cast<uint32_t>(y);
    g_ebx = kEbx, g_ecx = kEcx, g_esi = kEsi, g_edi = kEdi, g_ebp = kEbp;
    routine();
}

void CheckReturn(const std::string& who, uint32_t answer) {
    Check((g_eax & 0xFFFFu) == answer, who + ": the answer");
    Check(g_esp == kStackTop, who + ": the stack");
    Check(g_ebx == kEbx && g_ecx == kEcx && g_esi == kEsi && g_edi == kEdi && g_ebp == kEbp, who + ": the caller's registers");
}

void StandIn() {
    ++g_lifted_runs;
    g_eax = 1;
    g_esp += 4;
}
void Guarded() { sk_menu_slot_click(StandIn); }

void TestOnlyTheClickWithoutAFieldIsAnswered() {
    for (int page : {1, 2, 4, 5, 7}) {
        for (int state = 0; state <= 0x1D; ++state) {
            for (uint32_t active : {0u, kControls}) {
                World(page, state, active);
                const std::vector<uint8_t> before(g_guest.begin(), g_guest.begin() + kStackTop - 0x1000);
                Click(Guarded, 0x100, 0x40);
                const bool answered = page == 7 && state != 10 && state != 11 && !active;
                const std::string who = "page " + std::to_string(page) + " state " + std::to_string(state) + (active ? " field" : " no field");
                Check(g_lifted_runs == (answered ? 0 : 1), who + ": who answers");
                CheckReturn(who, answered ? 0 : 1);
                Check(std::memcmp(before.data(), g_guest.data(), before.size()) == 0, who + ": the override writes nothing");
            }
        }
    }
}

constexpr uint32_t kFirstSlot = 0x6388BE, kRow = 0x6388C0, kSlotInProgress = 0x4E4344, kPrompt = 0x41B000, kSaveFailed = 0x4E11E6;
std::vector<std::string> g_steps;
int g_may_begin, g_save_answer, g_finish_answer;

int Begin(int slot) {
    g_steps.push_back("begin " + std::to_string(slot));
    return g_may_begin;
}
int Finish(int slot, int written) {
    g_steps.push_back("finish " + std::to_string(slot) + (written ? " written" : " failed"));
    return written && g_finish_answer;
}
void Save() {
    g_steps.push_back("save");
    PutDword(kSlotInProgress, g_save_answer ? 0xFFFFFFFFu : 5u);
    g_eax = 0xABCD0000u | static_cast<uint32_t>(g_save_answer);
    g_esp += 4;
}
void Prompt() {
    Check(Dword(g_esp) == RECOMP_RETADDR && Dword(g_esp + 4) == 0 && Dword(g_esp + 8) == kSaveFailed, "the game's own message");
    g_steps.push_back("prompt");
    g_eax = 0x1C0D;
    g_esp += 4;
}
void GuardedSave() { sk_menu_save_slot(Save); }

void TestASaveIsConfirmedOrReported() {
    const std::string begin = "begin 5", save = "save", prompt = "prompt", failed = "finish 5 failed", written = "finish 5 written";
    const struct {
        int may_begin, answer, finish;
        std::vector<std::string> steps;
    } cases[] = {
        {0, 1, 1, {begin, prompt}},
        {1, 1, 1, {begin, save, written}},
        {1, 1, 0, {begin, save, written, prompt}},
        {1, 0, 1, {begin, save, failed}}, // the game has shown the message itself
    };
    for (const auto& one : cases) {
        World(7, 10, kControls);
        PutWord(kFirstSlot, 3);
        PutWord(kRow, 2);
        PutDword(kSlotInProgress, 5);
        sk_menu_set_slot_guard(Begin, Finish);
        g_may_begin = one.may_begin, g_save_answer = one.answer, g_finish_answer = one.finish;
        g_steps.clear();
        Click(GuardedSave, 0, 0);
        Check(g_steps == one.steps, "the steps of the save");
        CheckReturn("save", one.may_begin && one.answer && one.finish);
        Check(Dword(kSlotInProgress) == 0xFFFFFFFFu, "the game has no slot left to empty");
    }
    sk_menu_set_slot_guard(nullptr, nullptr);
}


namespace fs = std::filesystem;
using SlotFiles = std::map<std::string, std::string>;

struct TempFolder {
    fs::path base, path;
    TempFolder() {
        std::error_code ec;
        base = fs::weakly_canonical(fs::temp_directory_path(), ec);
        path = base / ("stonekeep_save_click_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(path, ec);
    }
    ~TempFolder() {
        std::error_code ec;
        if (sk::IsSafeRemovalTarget(path, base)) fs::remove_all(path, ec);
    }
};

SlotFiles SlotContents(char fill) {
    return {{"gameinfo.dat", std::string(4300, fill)},
            {"gameinfo.sav", std::string("\1\0", 2) + std::string(4998, fill)},
            {"level01a.SAV", std::string(500, fill)}};
}

void WriteFiles(const fs::path& folder, const SlotFiles& files) {
    std::error_code ec;
    fs::create_directories(folder, ec);
    for (const auto& file : files) std::ofstream(folder / file.first, std::ios::binary | std::ios::trunc) << file.second;
}

SlotFiles ReadFiles(const fs::path& folder) {
    SlotFiles found;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code status;
        if (!it->is_regular_file(status)) continue;
        std::ifstream in(it->path(), std::ios::binary);
        std::ostringstream all;
        all << in.rdbuf();
        found[sk::PathToUtf8(it->path().filename())] = all.str();
    }
    return found;
}

fs::path g_saves;
sk::SlotSave g_slot_save;
unsigned g_file_errors, g_game_failures;
char g_fill;
int g_game_runs;

int RealBegin(int slot) {
    std::string error;
    return sk::BeginSlotSave(g_saves, slot, g_file_errors, &g_slot_save, &error);
}
int RealFinish(int slot, int written) {
    std::string error;
    return sk::FinishSlotSave(g_saves, slot, &g_slot_save, written != 0, g_file_errors, &error);
}

// The game's routine, as far as the host sees it: its files go where dos32_map_path sends them while a save is in progress.
void GameSave() {
    ++g_game_runs;
    const int slot = Word(kFirstSlot) + Word(kRow);
    char folder[16];
    std::snprintf(folder, sizeof folder, "game%02d", slot);
    for (const auto& file : SlotContents(g_fill)) {
        std::string target;
        Check(g_slot_save.slot == slot && sk::MapPendingSave(g_saves, g_slot_save.slot, std::string("savegame\\") + folder + "\\" + file.first, &target),
              "the game's file goes beside the slot");
        std::ofstream(sk::PathFromUtf8(target), std::ios::binary | std::ios::trunc) << file.second;
    }
    g_file_errors += g_game_failures;
    PutDword(kSlotInProgress, g_save_answer ? 0xFFFFFFFFu : 5u);
    g_eax = 0xABCD0000u | (g_save_answer ? 1u : 0u);
    g_esp += 4;
}
void RealGuardedSave() { sk_menu_save_slot(GameSave); }

void RunSave(char fill, int answer, unsigned failures) {
    World(7, 10, kControls);
    PutWord(kFirstSlot, 3);
    PutWord(kRow, 2);
    PutDword(kSlotInProgress, 5);
    g_fill = fill, g_save_answer = answer, g_game_failures = failures, g_game_runs = 0;
    g_steps.clear();
    Click(RealGuardedSave, 0, 0);
}

bool NothingPending() { return !fs::exists(g_saves / "pending") || fs::is_empty(g_saves / "pending"); }
bool Prompted() { return std::count(g_steps.begin(), g_steps.end(), std::string("prompt")) == 1 && g_steps.size() == 1; }

// The override from menu_state.c around the real save_guard.cpp and real files: new, replaced and consecutive saves, a write the host
// counted as failed, the game's own failure, a slot that cannot be swapped, and the files read back.
void TestTheRealGuardAroundTheSave() {
    TempFolder folder;
    g_saves = folder.path / "saves" / "gog-de";
    const fs::path slot = g_saves / "savegame" / "game05", neighbour = g_saves / "savegame" / "game06";
    const fs::path other_edition = folder.path / "saves" / "gog-en" / "savegame" / "game05";
    WriteFiles(neighbour, SlotContents('z'));
    WriteFiles(other_edition, SlotContents('y'));
    g_file_errors = 0;
    sk_menu_set_slot_guard(RealBegin, RealFinish);

    RunSave('a', 1, 0);
    CheckReturn("a new save", 1);
    Check(g_game_runs == 1 && g_steps.empty() && ReadFiles(slot) == SlotContents('a') && NothingPending(), "a first save takes the slot");
    for (const char fill : {'b', 'c', 'd'}) {
        RunSave(fill, 1, 0);
        CheckReturn("a consecutive save", 1);
        Check(g_steps.empty() && ReadFiles(slot) == SlotContents(fill) && NothingPending(), "each save replaces the one before");
    }

    RunSave('f', 1, 1);
    CheckReturn("a write the host counted as failed", 0);
    Check(g_game_runs == 1 && Prompted() && ReadFiles(slot) == SlotContents('d') && NothingPending(), "the earlier save is kept and the game says so");
    Check(Dword(kSlotInProgress) == 0xFFFFFFFFu, "the game has no slot left to empty after a failed save");

    RunSave('g', 0, 0);
    CheckReturn("a save the game itself reported as failed", 0);
    Check(g_steps.empty() && ReadFiles(slot) == SlotContents('d') && NothingPending(), "the game's own message is the only one");

    std::error_code ec;
    fs::create_directories(slot / "notes", ec);
    RunSave('h', 1, 0);
    CheckReturn("a slot that cannot be swapped", 0);
    Check(g_game_runs == 0 && Prompted() && ReadFiles(slot) == SlotContents('d'), "nothing is written for it and the game says so");
    fs::remove(slot / "notes", ec);

    RunSave('i', 1, 0);
    CheckReturn("a save after the failures", 1);
    SlotFiles loaded = ReadFiles(slot);
    Check(loaded == SlotContents('i') && NothingPending(), "the next save works");
    Check(loaded["gameinfo.dat"].size() == 0x100 + 2 * 0x7E4 + 4 && loaded["gameinfo.sav"].compare(0, 2, std::string("\1\0", 2)) == 0,
          "the saved files read back with the sizes and the header of a save");
    Check(ReadFiles(neighbour) == SlotContents('z') && ReadFiles(other_edition) == SlotContents('y'), "another slot and another edition are not touched");
    sk_menu_set_slot_guard(nullptr, nullptr);
}

#ifdef STONEKEEP_SAVE_CLICK_LIFTED
constexpr uint32_t kRowSize = 0x42;

void TestTheLiftedRoutineFollowedTheMissingField() {
    for (int state : {0x10, 0x11}) {
        World(7, state, 0);
        Check(Dword(0x10) == 0x54454955u, "the DOS environment holds the reported address at 0x10");
        Click(sub_00408219_lifted, 0x100, 0x40);
        Check(g_fields == std::vector<uint32_t>{0}, "without the override the field passed on is NULL");
    }
}

void TestTheOverrideAnswersLikeAClickOutsideTheRows() {
    for (int state : {0x10, 0x11}) {
        World(7, state, 0);
        Click(sub_00408219_lifted, 2, 2);
        CheckReturn("outside", 0);
        const std::vector<uint8_t> outside(g_guest.begin(), g_guest.begin() + kStackTop - 0x1000);
        World(7, state, 0);
        Click(sub_00408219, 0x100, 0x40);
        CheckReturn("after the save", 0);
        Check(g_fields.empty(), "no field is followed");
        Check(std::memcmp(outside.data(), g_guest.data(), outside.size()) == 0, "the guest is left as by a click outside the rows");
    }
}

void TestTheOtherClicksAreTheGamesOwn() {
    for (uint32_t row = 0; row < 3; ++row) {
        const int y = 0x40 + static_cast<int>(row) * 0x29;
        World(7, 10, 0);
        Click(sub_00408219, 0x100, y);
        CheckReturn("save row", 1);
        Check(g_fields == std::vector<uint32_t>{kControls + row * kRowSize}, "the row's name field is edited");
        Check(Dword(kActive) == kControls + row * kRowSize, "and becomes the active one");
        World(7, 11, 0);
        Click(sub_00408219, 0x100, y);
        CheckReturn("load row", 1);
        Check(g_fields.empty(), "a load edits nothing");
    }
    World(1, 0, 0);
    Click(sub_00408219, 0x100, 0x40);
    CheckReturn("journal page", 1);
    Check(g_fields == std::vector<uint32_t>{kControls}, "a journal page keeps its own field");
}

void Leaf() {
    Check(Dword(g_esp) == RECOMP_RETADDR, "a leaf is called with the return address on top of the stack");
    g_eax = 0;
    g_esp += 4;
}
#endif

} // namespace

extern "C" {
recomp_func_t recomp_lookup_manual(uint32_t) { return nullptr; }
recomp_func_t recomp_lookup_import(uint32_t) { return nullptr; }
#ifdef STONEKEEP_SAVE_CLICK_LIFTED
void sub_004048EE(void);
recomp_func_t recomp_lookup(uint32_t va) { return va == 0x4048EE ? sub_004048EE : va == kPrompt ? Prompt : nullptr; }
#else
recomp_func_t recomp_lookup(uint32_t va) { return va == kPrompt ? Prompt : nullptr; }
#endif
uint8_t* dos32_mem(uint32_t va) { return g_guest.data() + va; }
void sk_menu_reset_rows(void) {}
void sk_menu_stage_rows(const sk_menu_rows*) {}
#ifdef STONEKEEP_SAVE_CLICK_LIFTED
void sub_004080C0(void) {
    g_fields.push_back(g_eax);
    Leaf();
}
void sub_004094EF(void) { Leaf(); }
void sub_00409180(void) { Leaf(); }
#endif
}

int main() {
    TestASaveIsConfirmedOrReported();
    TestTheRealGuardAroundTheSave();
    TestOnlyTheClickWithoutAFieldIsAnswered();
#ifdef STONEKEEP_SAVE_CLICK_LIFTED
    TestTheLiftedRoutineFollowedTheMissingField();
    TestTheOverrideAnswersLikeAClickOutsideTheRows();
    TestTheOtherClicksAreTheGamesOwn();
#endif
    if (g_failures) {
        std::fprintf(stderr, "%d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("save click: all %d checks passed\n", g_checks);
    return 0;
}
