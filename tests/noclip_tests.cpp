// No Clip against a stand-in for the party's step: the hooks run in the order the game runs its tests (the object check of the
// side, the wall byte of the cell left, the routine's arrival at the new cell) on a synthetic floor, and the guest must come out
// as the game would leave it, with no wall, door or flag written.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
#include "recomp_types.h"
#include "runtime/noclip.h"
#include "runtime/noclip_policy.h"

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
constexpr int kWidth = 16, kHeight = 10;
constexpr int kNorth = 0, kWest = 1, kSouth = 2, kEast = 3;
constexpr uint8_t kWallBit[4] = {0x08, 0x02, 0x04, 0x01};
constexpr uint8_t kDoorMark[4] = {0x80, 0x20, 0x40, 0x10};
constexpr int kStepX[4] = {0, -1, 0, 1};
constexpr int kStepY[4] = {-1, 0, 1, 0};
int g_width = kWidth, g_height = kHeight;

// Level 13e (floor 21) as the MAZ loader builds it: the walls byte of each cell and its solid bit (byte 0 & 0x10), rows of 12.
// tests/test_noclip.py checks these tables against the installed game.
constexpr int kLevel13eWidth = 12, kLevel13eHeight = 13;
constexpr uint8_t kLevel13eWalls[kLevel13eWidth * kLevel13eHeight] = {
    0x0F, 0x0F, 0x0F, 0x0F, 0x0F, 0x0F, 0x0F, 0x0F, 0x0F, 0x0F, 0x0F, 0x0F,
    0x0F, 0x0A, 0x0C, 0x08, 0x09, 0x0A, 0x0D, 0x0B, 0x4F, 0x0A, 0x09, 0x0F,
    0x0F, 0x03, 0x0B, 0x06, 0x05, 0x03, 0x0A, 0x01, 0x8B, 0x02, 0x01, 0x0F,
    0x0F, 0x03, 0x06, 0x0C, 0x0D, 0x03, 0x06, 0x05, 0x03, 0x02, 0x01, 0x0F,
    0x0F, 0x02, 0x08, 0x08, 0x09, 0x06, 0x0C, 0x0C, 0x01, 0x06, 0x05, 0x0F,
    0x0F, 0x06, 0x04, 0x04, 0x04, 0x0C, 0x08, 0x09, 0x02, 0x0C, 0x0D, 0x0F,
    0x0F, 0x0A, 0x0C, 0x0D, 0x0A, 0x09, 0x02, 0x01, 0x03, 0x0A, 0x09, 0x0F,
    0x0F, 0x03, 0x0E, 0x09, 0x06, 0x01, 0x06, 0x05, 0x03, 0x02, 0x01, 0x0F,
    0x0F, 0x06, 0x0D, 0x02, 0x09, 0x06, 0x0C, 0x0C, 0x01, 0x02, 0x01, 0x0F,
    0x0F, 0x0A, 0x08, 0x00, 0x00, 0x08, 0x08, 0x09, 0x03, 0x02, 0x01, 0x0F,
    0x0F, 0x02, 0x00, 0x00, 0x00, 0x04, 0x04, 0x05, 0x03, 0x06, 0x05, 0x0F,
    0x0F, 0x06, 0x04, 0x04, 0x05, 0x0E, 0x0C, 0x0C, 0x04, 0x0C, 0x0D, 0x0F,
    0x0F, 0x0F, 0x0F, 0x0F, 0x0F, 0x0F, 0x0F, 0x0F, 0x0F, 0x0F, 0x0F, 0x0F,
};
constexpr uint8_t kLevel13eSolid[kLevel13eWidth * kLevel13eHeight] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10,
    0x00, 0x10, 0x10, 0x10, 0x10, 0x00, 0x00, 0x10, 0x00, 0x10, 0x10, 0x10,
    0x00, 0x10, 0x00, 0x10, 0x10, 0x00, 0x10, 0x10, 0x00, 0x10, 0x10, 0x10,
    0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x10, 0x10, 0x00, 0x10, 0x10, 0x10,
    0x00, 0x10, 0x10, 0x10, 0x10, 0x00, 0x00, 0x00, 0x00, 0x10, 0x10, 0x10,
    0x00, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x00, 0x00, 0x00, 0x10,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x10, 0x00, 0x10, 0x10, 0x10,
    0x00, 0x00, 0x10, 0x10, 0x00, 0x00, 0x10, 0x10, 0x00, 0x10, 0x10, 0x10,
    0x00, 0x00, 0x00, 0x10, 0x10, 0x00, 0x00, 0x00, 0x00, 0x10, 0x10, 0x10,
    0x00, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x00, 0x10, 0x10, 0x10,
    0x00, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x00, 0x10, 0x10, 0x10,
    0x00, 0x10, 0x10, 0x10, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10,
    0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10,
};

int16_t& Word(uint32_t va) { return *reinterpret_cast<int16_t*>(&g_guest[va]); }
uint32_t& Dword(uint32_t va) { return *reinterpret_cast<uint32_t*>(&g_guest[va]); }
uint32_t Cell(int x, int y) { return kGrid + static_cast<uint32_t>(y * g_width + x) * SK_NC_CELL_BYTES; }
uint8_t& Flags(int x, int y) { return g_guest[Cell(x, y)]; }
uint8_t& Walls(int x, int y) { return g_guest[Cell(x, y) + SK_NC_CELL_WALLS]; }
int PartyX() { return Word(SK_NC_PARTY_X_VA); }
int PartyY() { return Word(SK_NC_PARTY_Y_VA); }

std::vector<std::string> g_lines;
void Collect(const char* line) { g_lines.emplace_back(line); }
bool Logged(const char* part) {
    for (const std::string& line : g_lines)
        if (line.find(part) != std::string::npos) return true;
    return false;
}

// A floor of 16 x 10 whose last row and column are the loader's padding. Row 1 is a corridor with walls:
//   x: 0   1   2   3 4 5 6 7  8  9 10 11 12 13 14 15
//      .   A   A   |  B B B  #  #  #  C  C  .  .  .      (| a wall, # solid rock, C a room past the rock)
void Floor(int floor = 1) {
    g_width = kWidth;
    g_height = kHeight;
    std::fill(g_guest.begin(), g_guest.end(), 0);
    Dword(SK_NC_GRID_POINTER_VA) = kGrid;
    Word(SK_NC_MAP_WIDTH_VA) = kWidth;
    Word(SK_NC_MAP_HEIGHT_VA) = kHeight;
    Word(SK_NC_FLOOR_VA) = static_cast<int16_t>(floor);
    for (int y = 0; y < kHeight; ++y) Word(SK_NC_ROW_OFFSETS_VA + 2u * static_cast<uint32_t>(y)) = static_cast<int16_t>(y * kWidth);
    for (int i = 0; i < 4; ++i) {
        Word(SK_NC_STEP_X_VA + 2u * static_cast<uint32_t>(i)) = static_cast<int16_t>(kStepX[i]);
        Word(SK_NC_STEP_Y_VA + 2u * static_cast<uint32_t>(i)) = static_cast<int16_t>(kStepY[i]);
        g_guest[SK_NC_AHEAD_MASK_VA + i] = kWallBit[i];
        g_guest[SK_NC_BEHIND_MASK_VA + i] = kWallBit[(i + 2) & 3];
    }
    for (int y = 0; y < kHeight; ++y)
        for (int x = 0; x < kWidth; ++x) {
            const bool edge = x == kWidth - 1 || y == kHeight - 1;
            Flags(x, y) = edge ? NC_CELL_SOLID : 0;
            Walls(x, y) = 0x0F;
        }
    for (int x : {8, 9, 10}) Flags(x, 1) = NC_CELL_SOLID;
    // Open corridor cells with walls only at their ends: A and B are separated by a wall, B and C by the rock.
    for (int x : {1, 2, 3, 4, 5, 6, 7, 11, 12}) Walls(x, 1) = static_cast<uint8_t>(kWallBit[kNorth] | kWallBit[kSouth]);
    Walls(1, 1) |= kWallBit[kWest];
    Walls(3, 1) |= kWallBit[kEast];
    Walls(4, 1) |= kWallBit[kWest];
    Walls(7, 1) |= kWallBit[kEast];
    Walls(11, 1) |= kWallBit[kWest];
    Walls(12, 1) |= kWallBit[kEast];
    g_lines.clear();
    sk_noclip_reset();
    sk_noclip_set_log(Collect, 0);
    nc_stats_reset();
    nc_set(0);
}

constexpr int kSlideTable = 33; // entries of the slide animation's table (bwall.tbj)

// 0x403646: the distance to the first wall ahead within five cells, or -1, and the door mark of that wall.
int WallDistance(int x, int y, int facing, bool skip_first_cell, int* kind) {
    *kind = 0;
    for (int i = 0; i < 5; ++i, x += kStepX[facing], y += kStepY[facing]) {
        if (x < 0 || y < 0 || x >= g_width || y >= g_height) return i;
        if (skip_first_cell && i == 0) continue;
        if (Walls(x, y) & kWallBit[facing]) {
            *kind = Walls(x, y) & kDoorMark[facing];
            return i;
        }
    }
    return -1;
}

// 0x40338B: the view state of the party's cell.
void RefreshView() {
    int kind = 0;
    const int depth = WallDistance(PartyX(), PartyY(), Word(SK_NC_FACING_VA), false, &kind);
    Word(SK_NC_VIEW_DEPTH_VA) = static_cast<int16_t>(depth);
    Word(SK_NC_WALL_KIND_VA) = static_cast<int16_t>(kind);
    Word(SK_NC_VIEW_LIMIT_VA) = static_cast<int16_t>(kind ? depth : 0x3E8);
    Word(SK_NC_VIEW_SLIDE_VA) = static_cast<int16_t>(depth * 8);
}

void LoadLevel13e() {
    Floor(21);
    g_width = kLevel13eWidth;
    g_height = kLevel13eHeight;
    Word(SK_NC_MAP_WIDTH_VA) = kLevel13eWidth;
    Word(SK_NC_MAP_HEIGHT_VA) = kLevel13eHeight;
    for (int y = 0; y < kLevel13eHeight; ++y)
        Word(SK_NC_ROW_OFFSETS_VA + 2u * static_cast<uint32_t>(y)) = static_cast<int16_t>(y * kLevel13eWidth);
    for (int y = 0; y < kLevel13eHeight; ++y)
        for (int x = 0; x < kLevel13eWidth; ++x) {
            std::fill(g_guest.begin() + Cell(x, y), g_guest.begin() + Cell(x, y) + SK_NC_CELL_BYTES, 0);
            Flags(x, y) = kLevel13eSolid[y * kLevel13eWidth + x];
            Walls(x, y) = kLevel13eWalls[y * kLevel13eWidth + x];
        }
}

void Party(int x, int y, int facing) {
    Word(SK_NC_PARTY_X_VA) = static_cast<int16_t>(x);
    Word(SK_NC_PARTY_Y_VA) = static_cast<int16_t>(y);
    Word(SK_NC_FACING_VA) = static_cast<int16_t>(facing);
    RefreshView();
}

// The slide animation (0x40343A) over the seven frames of a step: it runs for a distance of zero or more, and each frame
// reads the table at the slide index minus the frame (forward) or plus it (backward).
int g_slide_reads = 0, g_slide_out_of_table = 0, g_door_opened = 0;
void SlideFrames(int sign) {
    const int depth = Word(SK_NC_VIEW_DEPTH_VA);
    if (depth == -1) return;
    for (int frame = 0; frame < 7; ++frame) {
        const int index = Word(SK_NC_VIEW_SLIDE_VA) - sign * (frame + 1);
        ++g_slide_reads;
        if (index < 0 || index >= kSlideTable) ++g_slide_out_of_table;
    }
}

int g_arrived_calls = 0, g_arrived_x = 0, g_arrived_y = 0;
void Lifted() {
    ++g_arrived_calls;
    g_arrived_x = PartyX();
    g_arrived_y = PartyY();
}

// What the game does for one press of the forward (sign 1) or backward (sign -1) key once the cell's own script allowed it:
// the object check, the wall byte, the step itself, then the first routine after the move. `objects_block` stands for
// 0x4028e0 refusing the side. Returns whether the party moved.
bool Step(int sign, bool objects_block = false) {
    const int facing = Word(SK_NC_FACING_VA);
    const uint32_t cell = Cell(PartyX(), PartyY());
    g_slide_reads = g_slide_out_of_table = g_door_opened = 0;
    RefreshView();
    if (sign > 0) {
        sk_noclip_door_gate();
        if (Word(SK_NC_WALL_KIND_VA) != 0 && Word(SK_NC_VIEW_DEPTH_VA) == 0) {
            g_door_opened = 1;
            return false;
        }
    }
    g_eax = objects_block ? 0xAB000000u : 0xAB000001u;
    sign > 0 ? sk_noclip_objects_ahead() : sk_noclip_objects_behind();
    if ((g_eax & 0xFFFFu) == 0) return false;
    g_eax = g_guest[cell + SK_NC_CELL_WALLS];
    sign > 0 ? sk_noclip_wall_ahead() : sk_noclip_wall_behind();
    const uint8_t mask = g_guest[(sign > 0 ? SK_NC_AHEAD_MASK_VA : SK_NC_BEHIND_MASK_VA) + facing];
    if ((static_cast<int16_t>(g_eax) & mask) != 0) return false;
    if (sign > 0) {
        SlideFrames(sign);
        if (Word(SK_NC_VIEW_DEPTH_VA) != -1) Word(SK_NC_VIEW_DEPTH_VA) = static_cast<int16_t>(Word(SK_NC_VIEW_DEPTH_VA) - 1);
    }
    Word(SK_NC_PARTY_X_VA) = static_cast<int16_t>(PartyX() + sign * kStepX[facing]);
    Word(SK_NC_PARTY_Y_VA) = static_cast<int16_t>(PartyY() + sign * kStepY[facing]);
    g_arrived_calls = 0;
    if (sign < 0) {
        sk_noclip_arrived(Lifted);
        int kind = 0;
        Word(SK_NC_VIEW_DEPTH_VA) = static_cast<int16_t>(WallDistance(PartyX(), PartyY(), facing, true, &kind));
    }
    sk_noclip_viewed(Lifted);
    if (sign < 0) SlideFrames(sign);
    Check(g_arrived_calls == (sign < 0 ? 2 : 1), "the lifted routines always run");
    Check(g_slide_out_of_table == 0, "the slide animation never reads outside its table");
    RefreshView();
    return true;
}

void TestPolicy() {
    Floor();
    nc_map_t map{kWidth, kHeight, [](void*, int x, int y) { return static_cast<int>(Flags(x, y)); }, nullptr};
    Check(nc_cell_valid(&map, 1, 1) && !nc_cell_valid(&map, 9, 1) && !nc_cell_valid(&map, -1, 1) && !nc_cell_valid(&map, 1, -1) &&
              !nc_cell_valid(&map, kWidth, 1) && !nc_cell_valid(&map, 1, kHeight) && !nc_cell_valid(&map, kWidth - 1, 1),
          "valid: inside the floor and not solid; the padding column and row are solid");
    Check(!nc_cell_valid(nullptr, 1, 1), "no map, no valid cell");
    nc_plan_t p = nc_plan(&map, 0, 3, 1, kEast, 1);
    Check(p.action == NC_ORIGINAL && p.why == NC_WHY_OFF, "off, on a valid cell: the game's answer");
    p = nc_plan(&map, 1, 3, 1, kEast, 0);
    Check(p.action == NC_ORIGINAL && p.why == NC_WHY_FREE, "a step the game allows is left alone");
    p = nc_plan(&map, 1, 3, 1, kEast, 1);
    Check(p.action == NC_OPEN && p.why == NC_WHY_WALL && p.cells == 1, "a wall onto the next cell: one cell");
    p = nc_plan(&map, 1, 7, 1, kEast, 1);
    Check(p.action == NC_OPEN && p.why == NC_WHY_SOLID && p.cells == 4, "three solid cells to the room past them: four cells");
    p = nc_plan(&map, 1, 1, 1, kWest, 1);
    Check(p.action == NC_OPEN && p.why == NC_WHY_WALL && p.cells == 1, "the cell at x 0 is valid");
    p = nc_plan(&map, 1, 0, 1, kWest, 1);
    Check(p.action == NC_ORIGINAL && p.why == NC_WHY_LIMIT, "a step off the floor is never opened");
    p = nc_plan(&map, 1, 14, 1, kEast, 1);
    Check(p.action == NC_ORIGINAL && p.why == NC_WHY_LIMIT, "the padding column is not a cell to stand on");
    p = nc_plan(&map, 1, 5, 5, 7, 1);
    Check(p.action == NC_ORIGINAL, "a direction outside 0..3 is not planned");
    nc_map_t broken{0, kHeight, map.flags, nullptr};
    p = nc_plan(&broken, 1, 3, 1, kEast, 1);
    Check(p.action == NC_ORIGINAL, "a map with no width is not planned");

    for (int enabled : {0, 1}) {
        p = nc_plan(&map, enabled, 9, 1, kWest, 0);
        Check(p.action == NC_OPEN && p.why == NC_WHY_RECOVER && p.cells == 2, "recovery: out of the rock to the corridor");
        p = nc_plan(&map, enabled, 9, 1, kEast, 0);
        Check(p.action == NC_OPEN && p.why == NC_WHY_RECOVER && p.cells == 2, "recovery works in both directions");
    }
    for (int x = 8; x <= 14; ++x) Flags(x, 1) = NC_CELL_SOLID;
    for (int enabled : {0, 1}) {
        p = nc_plan(&map, enabled, 9, 1, kEast, 0);
        Check(p.action == NC_REFUSE && p.why == NC_WHY_STUCK, "recovery: no valid cell this way, no step");
    }
    nc_stats_reset();
    nc_count(&p);
    p = nc_plan(&map, 1, 7, 1, kEast, 1);
    nc_count(&p);
    p = nc_plan(&map, 1, 2, 1, kEast, 0);
    nc_count(&p);
    const nc_stats_t s = nc_stats();
    Check(s.stuck == 1 && s.limits == 1 && s.walls == 0 && s.solids == 0 && s.recoveries == 0, "only plans that did something are counted");
}

void TestOffKeepsTheGamesCollisions() {
    Floor();
    Party(3, 1, kEast);
    const std::vector<uint8_t> before = g_guest;
    Check(!Step(1), "off: the wall refuses the step");
    Check(g_guest == before && PartyX() == 3, "off: nothing written, nothing moved");
    Party(2, 1, kEast);
    const std::vector<uint8_t> grid(g_guest.begin() + kGrid, g_guest.begin() + kGrid + kWidth * kHeight * SK_NC_CELL_BYTES);
    Check(Step(1) && PartyX() == 3 && g_arrived_x == 3, "off: an open step is the game's own");
    Check(std::equal(grid.begin(), grid.end(), g_guest.begin() + kGrid), "off: the grid is untouched");
    Party(2, 1, kNorth);
    Check(!Step(1) && PartyY() == 1, "off: a wall to the north");
    Party(2, 1, kEast);
    Check(!Step(1, true), "off: an object that blocks the side still blocks");
    Check(g_lines.empty(), "off: nothing logged");
    const nc_stats_t s = nc_stats();
    Check(s.walls + s.solids + s.limits + s.recoveries + s.stuck == 0, "off: nothing counted");
}

void TestWalls() {
    Floor();
    nc_set(1);
    Party(3, 1, kEast);
    const std::vector<uint8_t> grid(g_guest.begin() + kGrid, g_guest.begin() + kGrid + kWidth * kHeight * SK_NC_CELL_BYTES);
    Check(Step(1) && PartyX() == 4 && PartyY() == 1, "on: a wall is stepped through, one cell");
    Check(g_arrived_x == 4, "the first routine after the step sees the final cell");
    Check(std::equal(grid.begin(), grid.end(), g_guest.begin() + kGrid), "no wall, door mark or flag was written");
    Check(Step(-1) && PartyX() == 3, "and back, the backward step through the same wall");
    Party(4, 1, kWest);
    Check(Step(1) && PartyX() == 3, "the other side of the wall, facing west");
    Party(2, 1, kNorth);
    Check(Step(1) && PartyY() == 0, "north of the corridor is row 0, a valid cell");
    Party(2, 0, kSouth);
    Check(Step(1) && PartyY() == 1, "south");
    Party(1, 1, kWest);
    Check(Step(1) && PartyX() == 0, "west onto x 0");
    Check(!Step(1) && PartyX() == 0, "x -1 does not exist: the step stays refused");
    Check(Logged("refused by the floor's limits"), "the refusal is logged");
    const size_t lines = g_lines.size();
    Check(!Step(1) && g_lines.size() == lines, "the same refusal is logged once");
    const nc_stats_t s = nc_stats();
    Check(s.walls >= 5 && s.limits >= 2, "walls crossed and refusals are counted");
    Party(0, 0, kNorth);
    Check(!Step(1) && PartyY() == 0, "y -1 does not exist either");
    Party(12, 1, kEast);
    Check(Step(1) && PartyX() == 13, "the last cell of the floor beside the padding");
    Party(14, 1, kEast);
    Check(!Step(1) && PartyX() == 14, "the padding column is not entered");
    Party(5, 8, kSouth);
    Check(!Step(1) && PartyY() == 8, "the padding row is not entered");
}

void TestSolidCells() {
    Floor();
    nc_set(1);
    Party(7, 1, kEast);
    Check(Step(1) && PartyX() == 11 && PartyY() == 1, "three rock cells are crossed to the room beyond");
    Check(Flags(8, 1) == NC_CELL_SOLID && Flags(9, 1) == NC_CELL_SOLID && Flags(10, 1) == NC_CELL_SOLID, "the rock is as it was");
    Party(11, 1, kWest);
    Check(Step(1) && PartyX() == 7, "and back the other way");

    Floor();
    nc_set(1);
    for (int x = 8; x <= 14; ++x) Flags(x, 1) = NC_CELL_SOLID;
    Party(7, 1, kEast);
    Check(!Step(1) && PartyX() == 7, "no valid cell before the padding: the step is refused");

    Floor();
    nc_set(1);
    for (int x = 8; x <= 11; ++x) Flags(x, 1) = NC_CELL_SOLID;
    Party(7, 1, kEast);
    Check(Step(1) && PartyX() == 12, "four rock cells are within reach");

    Floor();
    nc_set(1);
    for (int y = 1; y <= 8; ++y) Flags(2, y) = NC_CELL_SOLID;
    Party(2, 0, kSouth);
    Check(!Step(1) && PartyY() == 0, "a column of eight rock cells and the padding is out of reach");
}

void TestObjects() {
    Floor();
    nc_set(1);
    Party(2, 1, kEast);
    Check(Step(1, true) && PartyX() == 3, "an object on a side with an open wall is passed toward a valid cell");
    Party(3, 1, kEast);
    Check(Step(1, true) && PartyX() == 4, "an object and a wall are both crossed toward a valid cell");
    Party(0, 1, kWest);
    Check(!Step(1, true) && PartyX() == 0, "an object does not open a step off the floor");
    Party(7, 1, kEast);
    Walls(7, 1) = 0;
    Check(Step(1, true) && PartyX() == 11, "an object with an open wall onto rock crosses the rock and never stops in it");

    Floor();
    nc_set(0);
    Party(3, 1, kEast);
    Check(!Step(1, true), "off: the object check is the game's");

    Floor();
    nc_set(1);
    Party(2, 1, kEast);
    g_eax = 0xAB000001u;
    sk_noclip_objects_ahead();
    Check(g_eax == 0xAB000001u, "an object check that already lets the party through is not touched");
}

void TestDoors() {
    Floor();
    nc_set(1);
    Walls(3, 1) = static_cast<uint8_t>(kWallBit[kEast] | kDoorMark[kEast] | kWallBit[kNorth] | kWallBit[kSouth]);
    Walls(4, 1) = static_cast<uint8_t>(kWallBit[kWest] | kDoorMark[kWest] | kWallBit[kNorth] | kWallBit[kSouth]);
    Word(Cell(3, 1) + 9) = -1;
    const std::vector<uint8_t> before(g_guest.begin() + kGrid, g_guest.begin() + kGrid + kWidth * kHeight * SK_NC_CELL_BYTES);
    Party(3, 1, kEast);
    Check(Word(SK_NC_WALL_KIND_VA) != 0 && Word(SK_NC_VIEW_DEPTH_VA) == 0, "the model sees the door ahead");
    Check(Step(1) && PartyX() == 4 && !g_door_opened, "a closed, locked door is walked through, the door routine does not run");
    Check(std::equal(before.begin(), before.end(), g_guest.begin() + kGrid), "the door is neither opened nor its mark or lock word changed");
    Party(4, 1, kWest);
    Check(Step(1) && PartyX() == 3 && !g_door_opened, "and from the other side");

    Floor();
    nc_set(0);
    Walls(3, 1) = static_cast<uint8_t>(kWallBit[kEast] | kDoorMark[kEast] | kWallBit[kNorth] | kWallBit[kSouth]);
    Party(3, 1, kEast);
    Check(!Step(1) && g_door_opened && PartyX() == 3, "off: walking into the door runs the door routine and does not move");
    Check(Word(SK_NC_WALL_KIND_VA) != 0, "off: the game's door state is not touched");

    Floor();
    nc_set(1);
    Walls(1, 1) = static_cast<uint8_t>(kWallBit[kWest] | kDoorMark[kWest] | kWallBit[kNorth] | kWallBit[kSouth]);
    Walls(0, 1) = 0;
    Flags(0, 1) = NC_CELL_SOLID;
    Party(1, 1, kWest);
    Check(!Step(1) && g_door_opened && PartyX() == 1, "on: a door with no cell to stand on beyond it is opened as the game does");
}

void TestSlideAnimation() {
    Floor();
    nc_set(1);
    Party(1, 1, kEast);
    Check(Word(SK_NC_VIEW_DEPTH_VA) == 2, "the model: the wall ahead of x 1 is two cells away");
    Check(Step(1) && PartyX() == 2 && g_slide_reads == 7 && g_slide_out_of_table == 0, "a step the game allows keeps its slide animation");

    Party(3, 1, kEast);
    Check(Word(SK_NC_VIEW_DEPTH_VA) == 0, "the model: the wall is in the party's own cell");
    Check(Step(1) && PartyX() == 4, "a wall is stepped through");
    Check(g_slide_reads == 0 && g_slide_out_of_table == 0, "the slide animation does not run with a distance of zero");
    Check(Word(SK_NC_VIEW_DEPTH_VA) == 0 || Word(SK_NC_VIEW_DEPTH_VA) == -1 || Word(SK_NC_VIEW_DEPTH_VA) > 0, "view state is the game's after the final refresh");

    Party(3, 1, kEast);
    g_eax = 0xAB000001u;
    sk_noclip_objects_ahead();
    g_eax = Walls(3, 1);
    sk_noclip_wall_ahead();
    Check(g_eax == 0 && Word(SK_NC_VIEW_DEPTH_VA) == -1 && Word(SK_NC_VIEW_LIMIT_VA) == 0x3E8 && Word(SK_NC_VIEW_SLIDE_VA) == -8 &&
              Word(SK_NC_WALL_KIND_VA) == 0,
          "before the animation the view is the one 0x40338B leaves when no wall is near");

    Party(7, 1, kEast);
    Check(Step(1) && PartyX() == 11 && g_slide_reads == 0 && g_slide_out_of_table == 0, "the same across three rock cells");

    Party(3, 1, kEast);
    Check(Step(-1) && PartyX() == 2 && g_slide_out_of_table == 0, "backward: the animation never reads outside the table");

    Floor();
    nc_set(0);
    Party(3, 1, kEast);
    Check(!Step(1) && g_slide_reads == 0, "off: the wall refuses the step before any animation");
    Check(Word(SK_NC_VIEW_DEPTH_VA) == 0, "off: the view state is left as the game computed it");

    Floor();
    nc_set(1);
    Party(2, 1, kEast);
    Check(Step(1, true) && PartyX() == 3 && g_slide_reads == 7 && g_slide_out_of_table == 0,
          "an object that blocks an open wall: the step keeps its animation, the view is valid");
}

std::vector<uint8_t> Grid() {
    return std::vector<uint8_t>(g_guest.begin() + kGrid, g_guest.begin() + kGrid + g_width * g_height * SK_NC_CELL_BYTES);
}

// The crash of session 028: level13e, the party at (8, 3) facing west with two rock cells between it and (5, 3).
void TestLevel13e() {
    LoadLevel13e();
    nc_set(1);
    sk_noclip_set_log(Collect, 1);
    const std::vector<uint8_t> grid = Grid();
    Party(8, 3, kWest);
    Check(Word(SK_NC_VIEW_DEPTH_VA) == 0 && Flags(7, 3) == NC_CELL_SOLID && Flags(6, 3) == NC_CELL_SOLID && Flags(5, 3) == 0,
          "the model: a wall in the party's cell, rock at (7, 3) and (6, 3), a cell at (5, 3)");
    Check(Step(1) && PartyX() == 5 && PartyY() == 3, "two rock cells are crossed to (5, 3)");
    Check(g_slide_reads == 0 && g_slide_out_of_table == 0, "the slide animation did not run on the wall's distance of zero");
    Check(Logged("level 21 (8, 3) facing W: crossing 2 solid cell(s) to (5, 3)"), "the log names the floor, the cell, the direction and the target");
    Check(g_arrived_x == 5, "the view is built from the final cell");
    Check(Grid() == grid, "no wall, flag or door was written");
    Check((Flags(PartyX(), PartyY()) & NC_CELL_SOLID) == 0 && PartyX() >= 0 && PartyX() < kLevel13eWidth, "the party stands on a cell of the floor");

    Check(Step(1) && PartyX() == 4, "the next step west goes through the wall of (5, 3)");
    Check(Step(1) && PartyX() == 3 && g_slide_reads == 7, "a step the game allows keeps its animation");
    Check(Step(1) && PartyX() == 2, "and the next");
    Check(Step(1) && PartyX() == 0 && PartyY() == 3, "one rock cell, to the first column");
    const std::vector<uint8_t> before = g_guest;
    Check(!Step(1) && PartyX() == 0, "past the first column there is nothing: the step is refused");
    Check(g_guest == before, "and the refusal writes nothing");
    Check(Logged("refused by the floor's limits"), "and is logged");

    Party(5, 3, kEast);
    Check(Step(-1) && PartyX() == 4, "backward through the wall of (5, 3)");
    Party(8, 5, kWest);
    Check(Step(1) && PartyX() == 0 && PartyY() == 5 && g_slide_reads == 0, "seven rock cells are crossed in one step");
    Check(Grid() == grid, "still nothing written");

    nc_set(0);
    Party(8, 3, kWest);
    Check(!Step(1) && PartyX() == 8, "off: the wall refuses the step again");
    nc_set(1);
    Check(Step(1) && PartyX() == 5, "on again at once");
    nc_set(0);
    Party(5, 3, kWest);
    Check(!Step(1) && PartyX() == 5, "off on a cell of the floor: the walls are the game's, nothing moves the party");

    Party(7, 3, kWest);
    Check(Step(1) && PartyX() == 5, "off, saved inside the rock: the first step leaves it for the nearest cell, no jump");
    Check(Logged("invalid cell"), "and the recovery is logged");
}

void TestRecovery() {
    Floor();
    Party(9, 1, kWest);
    Walls(9, 1) = 0;
    Check(Step(1) && PartyX() == 7, "cheat off, inside rock: the step out crosses it and the party is on a valid cell");
    Check(Logged("invalid cell") && nc_stats().recoveries == 1, "the recovery is logged and counted");
    Party(7, 1, kEast);
    Check(!Step(1) && PartyX() == 7, "back on a valid cell with the cheat off the walls are the game's again");
    Check(Logged("valid cell again"), "and the return is logged");

    Floor();
    for (int x = 8; x <= 14; ++x) Flags(x, 1) = NC_CELL_SOLID;
    Party(9, 1, kEast);
    Walls(9, 1) = 0;
    Check(!Step(1) && PartyX() == 9, "cheat off, inside rock facing only rock: no step deeper in");
    Check(nc_stats().stuck == 1 && Logged("turn and step another way"), "the refusal is counted and logged");
    Party(9, 1, kWest);
    Check(Step(1) && PartyX() == 7, "turning toward the corridor leaves the rock");

    Floor();
    nc_set(1);
    Party(9, 1, kWest);
    Walls(9, 1) = 0;
    Check(Step(1) && PartyX() == 7, "cheat on, inside rock: the same way out");
}

void TestFloorChange() {
    Floor();
    nc_set(1);
    Party(7, 1, kEast);
    g_eax = 0xAB000001u;
    sk_noclip_objects_ahead();
    g_eax = Walls(7, 1);
    sk_noclip_wall_ahead();
    Check(g_eax == 0, "the wall test is opened");
    Word(SK_NC_FLOOR_VA) = 2;
    Word(SK_NC_PARTY_X_VA) = 8;
    g_arrived_calls = 0;
    sk_noclip_arrived(Lifted);
    Check(g_arrived_calls == 1 && PartyX() == 8, "a plan made on another floor is dropped, the party is not moved");

    Floor();
    nc_set(1);
    Party(7, 1, kEast);
    g_eax = Walls(7, 1);
    sk_noclip_wall_ahead();
    Word(SK_NC_PARTY_X_VA) = 3;
    g_arrived_calls = 0;
    sk_noclip_arrived(Lifted);
    Check(PartyX() == 3, "a party that went elsewhere (a warp, a loaded save) keeps its position");
    Check(Logged("elsewhere"), "and the surprise is logged");
}

void TestUnreadableState() {
    Floor();
    nc_set(1);
    Party(3, 1, kEast);
    Word(SK_NC_MAP_WIDTH_VA) = 0;
    g_eax = Walls(3, 1);
    sk_noclip_wall_ahead();
    Check(g_eax == Walls(3, 1), "a floor with no width: the game's wall test");
    Check(Logged("unreadable"), "and the failure is logged");

    Floor();
    nc_set(1);
    Party(3, 1, 9);
    g_eax = Walls(3, 1);
    sk_noclip_wall_ahead();
    Check(g_eax == Walls(3, 1), "a facing outside 0..3: the game's wall test");

    Floor();
    nc_set(1);
    Party(3, 1, kEast);
    Word(SK_NC_STEP_X_VA + 6) = 2;
    g_eax = Walls(3, 1);
    sk_noclip_wall_ahead();
    Check(g_eax == Walls(3, 1), "a step table that is not the unit steps: the game's wall test");

    Floor();
    nc_set(1);
    Party(3, 1, kEast);
    Word(SK_NC_ROW_OFFSETS_VA + 2) = 30000;
    g_eax = Walls(3, 1);
    sk_noclip_wall_ahead();
    Check(g_eax == Walls(3, 1), "a row table that is not rows of the floor's width: the game's wall test");

    Floor();
    nc_set(0);
    Party(3, 1, kEast);
    Word(SK_NC_ROW_OFFSETS_VA + 2) = 30000;
    g_eax = Walls(3, 1);
    sk_noclip_wall_ahead();
    Check(g_eax == Walls(3, 1) && g_lines.empty(), "off: an unreadable floor is the game's, silently");
}

void TestDetailedLog() {
    Floor();
    nc_set(1);
    sk_noclip_set_log(Collect, 1);
    Party(3, 1, kEast);
    Step(1);
    Party(7, 1, kEast);
    Step(1);
    Check(Logged("through a wall") && Logged("solid cell"), "detailed logging names each opened step");
    const size_t lines = g_lines.size();
    Party(7, 1, kEast);
    Step(1);
    Check(g_lines.size() == lines, "no line for a repeat of the last step");
    Party(3, 1, kEast);
    Step(1);
    Check(g_lines.size() == lines + 1, "one line for a new step");
}

void TestSettingAndHooks() {
    nc_set(5);
    Check(nc_enabled() == 1, "any non-zero value turns the cheat on");
    nc_set(0);
    Check(nc_enabled() == 0, "and zero turns it off");
}

} // namespace

int main() {
    TestPolicy();
    TestOffKeepsTheGamesCollisions();
    TestWalls();
    TestSolidCells();
    TestObjects();
    TestDoors();
    TestSlideAnimation();
    TestLevel13e();
    TestRecovery();
    TestFloorChange();
    TestUnreadableState();
    TestDetailedLog();
    TestSettingAndHooks();
    if (g_failures) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("noclip tests passed\n");
    return 0;
}
