// Unlock All Doors against a stand-in for the door routine's guest state at 0x41CEC2: the callback has answered in AX, the
// party's cell holds its code and lock word. The hook may only turn a lock-word refusal into a yes and never writes the guest.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
#include "recomp_types.h"
#include "runtime/door_policy.h"
#include "runtime/door_unlock.h"

uint32_t g_eax, g_ebx, g_ecx, g_edx, g_esp, g_cur_func;
std::vector<uint8_t> g_guest(0x800000);
uint8_t* dos32_mem(uint32_t va) { return g_guest.data() + va; }
}

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

constexpr uint32_t kGrid = 0x700000;
constexpr int kWidth = 29, kHeight = 26;
constexpr int kNorth = 0, kSouth = 2;
constexpr uint8_t kClosedSouthDoor = 0x40 | 0x04;
constexpr uint32_t kCallbackBase = 0x450000;

int16_t& Word(uint32_t va) { return *reinterpret_cast<int16_t*>(&g_guest[va]); }
uint32_t& Dword(uint32_t va) { return *reinterpret_cast<uint32_t*>(&g_guest[va]); }
uint32_t Cell(int x, int y) { return kGrid + static_cast<uint32_t>(y * kWidth + x) * SK_CELL_BYTES; }
uint32_t CallbackOf(int code) { return kCallbackBase + static_cast<uint32_t>(code) * 0x10; }

std::vector<std::string> g_lines;
void Collect(const char* line) { g_lines.emplace_back(line); }

// Level01 as the capture holds it: a floor of 29 x 26, the code table filled, and the party at (14, 10) facing the door south
// of it, which its key (155) opens.
void Floor() {
    std::fill(g_guest.begin(), g_guest.end(), 0);
    Dword(SK_GRID_POINTER_VA) = kGrid;
    Word(SK_MAP_WIDTH_VA) = kWidth;
    Word(SK_MAP_HEIGHT_VA) = kHeight;
    Word(SK_FLOOR_VA) = 1;
    for (int y = 0; y < kHeight; ++y) Word(SK_ROW_OFFSETS_VA + 2u * static_cast<uint32_t>(y)) = static_cast<int16_t>(y * kWidth);
    for (int code = 0; code < 600; ++code) Dword(SK_CELL_CALLBACKS_VA + 4u * static_cast<uint32_t>(code)) = CallbackOf(code);
    g_lines.clear();
}

void Party(int x, int y, int direction, int code, int lock, uint8_t walls = kClosedSouthDoor) {
    Word(SK_DOOR_X_VA) = static_cast<int16_t>(x);
    Word(SK_DOOR_Y_VA) = static_cast<int16_t>(y);
    Word(SK_DOOR_DIR_VA) = static_cast<int16_t>(direction);
    g_guest[Cell(x, y) + SK_CELL_WALLS] = walls;
    Word(Cell(x, y) + SK_CELL_CODE) = static_cast<int16_t>(code);
    Word(Cell(x, y) + SK_CELL_LOCK) = static_cast<int16_t>(lock);
    Word(Cell(x, y) + SK_CELL_KEY) = 155;
    Dword(SK_DOOR_CALLBACK_VA) = CallbackOf(code);
}

// The callback's answer through the hook; the guest must come out byte for byte as it went in.
int Ask(int answer, bool* untouched = nullptr) {
    g_eax = 0xABCD0000u | static_cast<uint32_t>(answer);
    const std::vector<uint8_t> before = g_guest;
    sk_door_authorize();
    if (untouched) *untouched = before == g_guest;
    Check((g_eax & 0xFFFF0000u) == 0xABCD0000u, "only AX is answered");
    return static_cast<int>(g_eax & 0xFFFFu);
}

void TestPolicy() {
    door_ask_t a{1, 0, 100, -1, 1, 1};
    Check(door_decide(&a) == DOOR_UNLOCKED, "a lock-word refusal is unlocked");
    a.enabled = 0;
    Check(door_decide(&a) == DOOR_ORIGINAL, "off: the original answer");
    a.enabled = 1;
    a.answer = 1;
    Check(door_decide(&a) == DOOR_ORIGINAL, "a door that opens is left alone");
    a.answer = 0;
    a.lock_word = 1;
    Check(door_decide(&a) == DOOR_PROTECTED_STATE, "a lock-word code refusing while unlocked is not overridden");
    a.lock_word = -1;
    for (int code : {0, 87, 97, 209, 211, 212, 231, 415}) {
        a.code = code;
        Check(door_decide(&a) == DOOR_PROTECTED_SCRIPT, "plain, story, scripted and never-opening doors stay protected");
    }
    a.code = 100;
    a.closed_door_ahead = 0;
    Check(door_decide(&a) == DOOR_PROTECTED_CONTEXT, "not facing a closed door of its own cell");
    a.closed_door_ahead = 1;
    a.own_callback = 0;
    Check(door_decide(&a) == DOOR_PROTECTED_CONTEXT, "another callback than the cell's");

    int previous = 0;
    for (int i = 0; i < door_lock_code_count(); ++i) {
        Check(door_lock_code_at(i) > previous, "the lock codes are sorted and unique");
        previous = door_lock_code_at(i);
    }
    for (int code : {2, 3, 88, 98, 99, 100, 101, 102, 103, 104, 106, 107})
        Check(door_lock_code(code) == 1, "level01's key doors are lock-word codes");
    Check(!door_lock_code(0) && !door_lock_code(-1) && door_lock_code_at(-1) == -1 && door_lock_code_at(999) == -1,
          "no code, no lock");
}

void TestHook() {
    Floor();
    sk_door_set_log(Collect);
    door_unlock_set(0);
    Party(14, 10, kSouth, 100, -1);
    bool untouched = false;
    Check(Ask(0, &untouched) == 0 && untouched, "off: the locked door stays shut, nothing written");
    Check(g_lines.empty(), "off: nothing logged");

    door_unlock_set(1);
    const door_stats_t before = door_stats();
    Check(Ask(0, &untouched) == 1 && untouched, "on: the locked door opens; no key, lock word or item written");
    Check(door_stats().unlocked == before.unlocked + 1, "on: the unlocked door is counted");
    Check(g_lines.size() == 1 && g_lines[0].find("level 1 (14, 10) facing S, code 100, lock word -1, key word 155: unlocked") !=
                                     std::string::npos,
          "on: floor, cell, facing, code and lock word are logged");
    Check(Word(Cell(14, 10) + SK_CELL_LOCK) == -1, "the lock word is still locked: a save holds the door as the game left it");
    Ask(0);
    Check(g_lines.size() == 1, "the same door again is not logged twice");

    Party(14, 10, kSouth, 100, 1);
    Check(Ask(1, &untouched) == 1 && untouched, "with the key used, the game's own yes passes through");

    door_unlock_set(0);
    Party(14, 10, kSouth, 100, -1);
    Check(Ask(0) == 0, "turned off during play: the next try needs the key again");
    door_unlock_set(1);

    Party(14, 6, kSouth, 97, 0);
    Check(Ask(0, &untouched) == 0 && untouched, "a door the game never opens by hand stays shut");
    Party(3, 2, kSouth, 87, 0);
    Check(Ask(0) == 0, "the stairway door waiting for its story event stays shut");
    Party(14, 10, kNorth, 100, -1);
    Check(Ask(0) == 0, "facing a wall that is no door: nothing changes");
    Party(14, 10, kSouth, 100, -1, 0x40);
    Check(Ask(0) == 0, "an open door is no locked door");
    Party(14, 10, kSouth, 100, -1);
    Dword(SK_DOOR_CALLBACK_VA) = CallbackOf(101);
    Check(Ask(0) == 0, "asked by another cell's callback: protected");
    Party(40, 10, kSouth, 100, -1);
    Check(Ask(0) == 0, "off the floor: protected");
    const door_stats_t after = door_stats();
    Check(after.protected_[DOOR_PROTECTED_SCRIPT] >= 2 && after.protected_[DOOR_PROTECTED_CONTEXT] >= 4,
          "protected refusals are counted by reason");
    Check(g_lines.size() >= 6, "each protected refusal is logged once");
    sk_door_set_log(nullptr);
    door_unlock_set(0);
}

}  // namespace

int main() {
    TestPolicy();
    TestHook();
    if (g_failures) return 1;
    std::printf("door unlock tests passed\n");
    return 0;
}
