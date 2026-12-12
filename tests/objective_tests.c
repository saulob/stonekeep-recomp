/* The campaign's objectives, headless (Trespasser's objective tests adapted): the table, which objective is current from the
 * game's own state, progress in and out of order, loads and new games taken quietly from the state, the notices, the goals
 * beside an object or at a stairway, SK.EXE's party_has ported over a guest memory of our own (keyrings included), the floors
 * saved on leaving them, and the texts in the four languages. Guest memory and the saved floors are only read. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "floor_entry.h"
#include "gates.h"
#include "nav_dump.h"
#include "navigation.h"
#include "objective_policy.h"
#include "objectives.h"
#include "overlay_panel.h"
#include "route.h"
#include "waypoint.h"

static int g_checks, g_failures;

#define CHECK(cond, ...)                                                                                                \
    do {                                                                                                                \
        g_checks++;                                                                                                     \
        if (!(cond)) {                                                                                                  \
            g_failures++;                                                                                               \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                 \
            printf(__VA_ARGS__);                                                                                        \
            printf("\n");                                                                                               \
        }                                                                                                               \
    } while (0)

static int ix(const char* id) {
    const int i = ob_index_of(id);
    if (i < 0) {
        printf("FAIL no objective %s\n", id);
        exit(1);
    }
    return i;
}

static uint64_t bit(const char* id) { return (uint64_t)1 << ix(id); }

/* ---- a guest memory of our own: the key masks and the item table up to the party */

#define LOW_VA 0x4EC000u
#define LOW_SIZE 0x1000u
#define CREATURES_VA 0x677000u
#define CREATURES_SIZE 0x7000u
#define HIGH_VA 0x67E000u
#define HIGH_SIZE 0x1F000u
#define GRID_VA 0x652AB0u
#define GRID_SIZE (NAV_CELLS_MAX * NAV_CELL_BYTES)
#define OBJECTS_SIZE (OB_OBJECTS_MAX * OB_OBJECT_BYTES)
#define MMS_DEFS_VA 0x4F0E26u
#define MMS_DEFS_SIZE (50 * 0x52)

typedef struct {
    uint8_t low[LOW_SIZE], creatures[CREATURES_SIZE], high[HIGH_SIZE], grid[GRID_SIZE];
    uint8_t objects[OBJECTS_SIZE];
    uint8_t scripts[MMS_DEFS_SIZE];
    int refuse; /* every read fails */
} guest_t;

static const uint8_t* guest_map(void* user, uint32_t va, uint32_t size) {
    guest_t* g = (guest_t*)user;
    if (g->refuse) return NULL;
    if (va >= LOW_VA && va + size <= LOW_VA + LOW_SIZE) return &g->low[va - LOW_VA];
    if (va >= CREATURES_VA && va + size <= CREATURES_VA + CREATURES_SIZE) return &g->creatures[va - CREATURES_VA];
    /* The object table lies inside the high block, so it is looked up first. */
    if (va >= OB_OBJECTS_VA && va + size <= OB_OBJECTS_VA + OBJECTS_SIZE) return &g->objects[va - OB_OBJECTS_VA];
    if (va >= HIGH_VA && va + size <= HIGH_VA + HIGH_SIZE) return &g->high[va - HIGH_VA];
    if (va >= GRID_VA && va + size <= GRID_VA + GRID_SIZE) return &g->grid[va - GRID_VA];
    if (va >= MMS_DEFS_VA && va + size <= MMS_DEFS_VA + MMS_DEFS_SIZE) return &g->scripts[va - MMS_DEFS_VA];
    return NULL;
}

static void put16(guest_t* g, uint32_t va, int value) {
    uint8_t* p = (uint8_t*)guest_map(g, va, 2);
    if (!p) {
        printf("FAIL the test writes outside its guest: 0x%X\n", va);
        exit(1);
    }
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)((unsigned)value >> 8);
}

static uint32_t item_va(int item) { return OB_ITEMS_VA + (uint32_t)item * OB_ITEM_BYTES; }

static void item(guest_t* g, int index, int type, int next) {
    put16(g, item_va(index), type);
    put16(g, item_va(index) + OB_ITEM_NEXT, next);
}

static uint32_t member_va(int i) { return OB_PARTY_VA + (uint32_t)i * OB_MEMBER_BYTES; }

/* Nothing held: the hand and the backpack empty, no one in the party. */
static void empty(guest_t* g) {
    memset(g, 0, sizeof *g);
    put16(g, OB_HAND_VA, -5);
    put16(g, OB_BACKPACK_VA, -4);
    for (int i = 0; i < OB_MEMBERS; i++) put16(g, member_va(i), -1);
}

static uint64_t checksum(const guest_t* g) {
    uint64_t h = 1469598103934665603ull;
    for (uint32_t i = 0; i < LOW_SIZE; i++) h = (h ^ g->low[i]) * 1099511628211ull;
    for (uint32_t i = 0; i < CREATURES_SIZE; i++) h = (h ^ g->creatures[i]) * 1099511628211ull;
    for (uint32_t i = 0; i < HIGH_SIZE; i++) h = (h ^ g->high[i]) * 1099511628211ull;
    for (uint32_t i = 0; i < GRID_SIZE; i++) h = (h ^ g->grid[i]) * 1099511628211ull;
    for (uint32_t i = 0; i < OBJECTS_SIZE; i++) h = (h ^ g->objects[i]) * 1099511628211ull;
    return h;
}

/* A floor item as 0x423A6C leaves one: its cell in the record, and first in the cell's list. */
static void lay(guest_t* g, int width, int index, int type, int x, int y) {
    uint8_t* cell = &g->grid[(size_t)(y * width + x) * NAV_CELL_BYTES + OB_CELL_ITEMS];
    const int head = (int16_t)(uint16_t)(cell[0] | cell[1] << 8);
    item(g, index, type, head);
    put16(g, item_va(index) + OB_ITEM_Y, y);
    put16(g, item_va(index) + OB_ITEM_X, x);
    cell[0] = (uint8_t)index;
    cell[1] = (uint8_t)((unsigned)index >> 8);
}

/* The diary picked up as SK.EXE does (0x4239B8): off its cell's list, its record freed as 0x46D9E0 frees one, the flag
 * set. It is never in the hand, the backpack or a slot. */
static void take_journal(guest_t* g, int width, int index, int x, int y) {
    uint8_t* cell = &g->grid[(size_t)(y * width + x) * NAV_CELL_BYTES + OB_CELL_ITEMS];
    const uint8_t* record = guest_map(g, item_va(index) + OB_ITEM_NEXT, 2);
    cell[0] = record[0];
    cell[1] = record[1];
    put16(g, item_va(index), -1);
    put16(g, item_va(index) + 0x0A, 5);
    put16(g, item_va(index) + 0x0C, 5);
    put16(g, item_va(index) + 0x16, -100);
    put16(g, item_va(index) + OB_ITEM_NEXT, -100);
    put16(g, OB_JOURNAL_VA, 1);
}

/* An item of the floor on no cell: in a container or carried. */
static void off_cells(guest_t* g, int index, int type) {
    item(g, index, type, -100);
    put16(g, item_va(index) + OB_ITEM_Y, -1);
    put16(g, item_va(index) + OB_ITEM_X, -1);
}

static void no_floor_items(guest_t* g) {
    for (int i = 0; i < NAV_CELLS_MAX; i++) {
        g->grid[i * NAV_CELL_BYTES + OB_CELL_ITEMS] = 0xFF;
        g->grid[i * NAV_CELL_BYTES + OB_CELL_ITEMS + 1] = 0xFF;
    }
    uint8_t* p = (uint8_t*)guest_map(g, NAV_GRID_POINTER_VA, 4);
    p[0] = (uint8_t)GRID_VA;
    p[1] = (uint8_t)(GRID_VA >> 8);
    p[2] = (uint8_t)(GRID_VA >> 16);
    p[3] = (uint8_t)(GRID_VA >> 24);
}

static void test_party_has(void) {
    static guest_t g;
    const nav_memory_t m = { guest_map, &g };
    empty(&g);
    CHECK(ob_party_has(&m, 41) == 0, "nothing held");
    put16(&g, OB_HAND_VA, 7);
    item(&g, 7, 41, -4);
    CHECK(ob_party_has(&m, 41) == 1 && ob_party_has(&m, 105) == 0, "the journal in the hand");
    put16(&g, OB_HAND_VA, -5);
    put16(&g, OB_BACKPACK_VA, 3);
    item(&g, 3, 127, 9);
    item(&g, 9, 105, -4);
    CHECK(ob_party_has(&m, 127) == 1 && ob_party_has(&m, 105) == 1 && ob_party_has(&m, 41) == 0, "the backpack's list, to its end");

    /* A keyring: types below 169 by the first mask table and the word +0x2B, from 169 by the second and +0x2D. */
    item(&g, 9, 175, -4);
    put16(&g, OB_KEY_MASKS_LOW_VA + 2u * 160, 0x0020);
    put16(&g, OB_KEY_MASKS_LOW_VA + 2u * 161, 0x0040);
    put16(&g, item_va(9) + 0x2B, 0x0020);
    CHECK(ob_party_has(&m, 160) == 1 && ob_party_has(&m, 161) == 0, "a key on the keyring by its own bit only");
    put16(&g, OB_KEY_MASKS_HIGH_VA + 2u * 170, 0x0100);
    CHECK(ob_party_has(&m, 170) == 0, "a high key without its bit");
    put16(&g, item_va(9) + 0x2D, 0x0100);
    CHECK(ob_party_has(&m, 170) == 1, "a high key in the keyring's second word");
    CHECK(ob_party_has(&m, 152) == 0 && ob_party_has(&m, 176) == 0, "only key types are looked for on a keyring");
    item(&g, 9, 174, -4);
    CHECK(ob_party_has(&m, 160) == 0, "the bits count only on a keyring");

    /* The party's hands and worn items: the type only, and only for members present. */
    put16(&g, OB_BACKPACK_VA, -4);
    put16(&g, member_va(2), 0);
    put16(&g, member_va(2) + 0x65, 20);
    item(&g, 20, 236, -4);
    CHECK(ob_party_has(&m, 236) == 1, "a statuette in a member's hand");
    put16(&g, member_va(2) + 0x65, 21);
    put16(&g, member_va(2) + 0x37, 20);
    item(&g, 21, 1, -4);
    CHECK(ob_party_has(&m, 236) == 1, "worn");
    put16(&g, member_va(2), -1);
    CHECK(ob_party_has(&m, 236) == 0, "an absent member's slots are not looked at");
    put16(&g, member_va(1), 0);
    put16(&g, member_va(1) + 0x63, 9);
    item(&g, 9, 175, -4);
    CHECK(ob_party_has(&m, 160) == 0, "a keyring held by a member is looked at for its type only, as the game does");

    /* What the game would not survive, and memory it cannot read. */
    put16(&g, OB_BACKPACK_VA, 3);
    item(&g, 3, 1, 3);
    CHECK(ob_party_has(&m, 236) == -1, "a backpack list that never ends");
    put16(&g, OB_BACKPACK_VA, -4);
    g.refuse = 1;
    CHECK(ob_party_has(&m, 41) == -1, "unreadable memory");
    g.refuse = 0;
    CHECK(ob_party_has(NULL, 41) == -1, "no memory");
    const uint64_t before = checksum(&g);
    for (int t = 0; t < OB_TYPES; t++) ob_party_has(&m, t);
    CHECK(checksum(&g) == before, "guest memory is only read");
}

/* SK.EXE's own answers over recorded inventories (tools/unicorn/party_has_cases.py, which marks a type it did not ask). */
#define PARTY_NOT_ASKED 0xFF

static void test_party_has_retail(void) {
    const char* path = getenv("STONEKEEP_PARTY_CASES");
    if (!path || !path[0]) {
        printf("objectives: STONEKEEP_PARTY_CASES not set, SK.EXE's party_has answers skipped\n");
        return;
    }
    FILE* f = fopen(path, "rb");
    char magic[8];
    uint32_t count = 0;
    CHECK(f && fread(magic, 1, 8, f) == 8 && !memcmp(magic, "SKPH0001", 8) && fread(&count, 4, 1, f) == 1 && count > 0,
          "the recorded cases %s", path);
    if (!f) return;
    static guest_t g;
    const nav_memory_t m = { guest_map, &g };
    int agree = 0, held = 0;
    for (uint32_t c = 0; c < count; c++) {
        uint8_t answers[OB_TYPES];
        memset(&g, 0, sizeof g);
        if (fread(g.low, 1, LOW_SIZE, f) != LOW_SIZE || fread(g.high, 1, HIGH_SIZE, f) != HIGH_SIZE ||
            fread(answers, 1, OB_TYPES, f) != OB_TYPES) {
            CHECK(0, "case %u is whole", c);
            break;
        }
        for (int t = 0; t < OB_TYPES; t++) {
            if (answers[t] == PARTY_NOT_ASKED) continue;
            const int port = ob_party_has(&m, t);
            CHECK(port == answers[t], "case %u, type %d: the port says %d, SK.EXE %d", c, t, port, answers[t]);
            agree += port == answers[t];
            held += answers[t];
        }
    }
    fclose(f);
    printf("objectives: party_has agrees with SK.EXE on %d answers (%d held) over %u inventories\n", agree, held, count);
}

/* ---- saved floors */

typedef struct {
    const char* names[NAV_LEVELS];
    int count, asked;
} files_t;

static int files_exist(void* user, const char* name) {
    files_t* f = (files_t*)user;
    f->asked++;
    for (int i = 0; i < f->count; i++)
        if (!strcmp(f->names[i], name)) return 1;
    return 0;
}

static void save(files_t* f, int level) {
    static char names[NAV_LEVELS][32];
    snprintf(names[level], sizeof names[level], "%s.SAV", ob_floor_file(level));
    for (int i = 0; i < f->count; i++)
        if (f->names[i] == names[level]) return;
    f->names[f->count++] = names[level];
}

/* The Save Editor moves a save to a floor's entrance: each one is an arrival the campaign's own tables prove. */
static const int k_step_dx[4] = { 0, -1, 0, 1 };
static const int k_step_dy[4] = { -1, 0, 1, 0 };

static void test_floor_entries(void) {
    CHECK(fe_progression_count() == FE_FLOORS - 1, "every floor but level00 is on the campaign's way");
    for (int floor = 0; floor < FE_FLOORS; floor++) {
        const char* file = fe_file(floor);
        CHECK(file && ob_floor_file(floor) && !strcmp(file, ob_floor_file(floor)), "floor %d keeps the game's file name", floor);
        fe_entry_t entry, arrival;
        if (!fe_entry(floor, &entry)) {
            CHECK(floor == 0 && !fe_arrival(floor, &arrival), "floor %d has an entrance", floor);
            continue;
        }
        CHECK(fe_arrival(floor, &arrival), "floor %d has an arrival", floor);
        CHECK(entry.facing >= 0 && entry.facing <= 3 && arrival.facing >= 0 && arrival.facing <= 3, "floor %d: the entrance faces a direction", floor);
        const int same_cell = entry.x == arrival.x && entry.y == arrival.y;
        const int through_door = entry.x == arrival.x + k_step_dx[arrival.facing] && entry.y == arrival.y + k_step_dy[arrival.facing];
        CHECK(same_cell || through_door, "floor %d: the entrance is the arrival cell or the one ahead of it", floor);
        CHECK(!through_door || entry.facing == arrival.facing || floor == 19, "floor %d: past the door the party keeps walking the same way", floor);
        if (floor == 15) {
            CHECK(entry.x == 3 && entry.y == 16 && entry.facing == 2 && same_cell && entry.facing == arrival.facing,
                  "level01a is entered at (3, 16) facing south, as a new game does");
            continue;
        }
        int proven = 0;
        for (int i = 0; i < ob_stairway_count(); i++) {
            const ob_stairway_t* s = ob_stairway_at(i);
            proven |= s->to == floor && s->arrive_x == arrival.x && s->arrive_y == arrival.y;
        }
        for (int i = 0; i < gt_warp_count(); i++) {
            const gt_warp_t* w = gt_warp_at(i);
            proven |= w->to_level == floor && w->to_x == arrival.x && w->to_y == arrival.y && w->to_dir == arrival.facing;
        }
        CHECK(proven, "floor %d: the arrival (%d, %d) is that of a proven stairway or portal", floor, arrival.x, arrival.y);
        CHECK(floor != 22 || (same_cell && entry.facing == arrival.facing && entry.x == 8 && entry.y == 9 && entry.facing == 0),
              "the end game's entrance is the one that was proven in play");
    }
    int seen[FE_FLOORS] = { 0 };
    for (int i = 0; i < fe_progression_count(); i++) {
        const int floor = fe_progression_at(i);
        CHECK(floor > 0 && floor < FE_FLOORS && !seen[floor], "the campaign order lists floor %d once", floor);
        if (floor > 0 && floor < FE_FLOORS) seen[floor] = 1;
    }
}

#define GRID_SIDE 40
#define GRID_CELL 21

static void grid_cell(unsigned char* cells, int x, int y, int flags, int walls) {
    unsigned char* cell = cells + ((size_t)y * GRID_SIDE + (size_t)x) * GRID_CELL;
    cell[0] = (unsigned char)flags;
    cell[2] = (unsigned char)walls;
}

static void test_floor_entry_in_grid(void) {
    static unsigned char cells[GRID_SIDE * GRID_SIDE * GRID_CELL];
    const fe_grid_t grid = { GRID_SIDE, GRID_SIDE, cells };
    for (int floor = 0; floor < FE_FLOORS; floor++) {
        fe_entry_t entry, arrival, got;
        memset(cells, 0, sizeof cells);
        if (!fe_entry(floor, &entry)) {
            CHECK(!fe_entry_in(floor, &grid, &got) && !fe_entry_in(floor, NULL, &got), "floor %d: no entrance on a saved floor either", floor);
            continue;
        }
        fe_arrival(floor, &arrival);
        CHECK(fe_entry_in(floor, NULL, &got) && got.x == entry.x && got.y == entry.y && got.facing == entry.facing,
              "floor %d: the original map's entrance is the table's", floor);
        CHECK(fe_entry_in(floor, &grid, &got) && got.x == entry.x && got.y == entry.y && got.facing == entry.facing,
              "floor %d: open cells keep the entrance", floor);

        const int wall[4] = { 0x08, 0x02, 0x04, 0x01 };
        grid_cell(cells, entry.x, entry.y, 0, wall[entry.facing]);
        CHECK(fe_entry_in(floor, &grid, &got) && got.x == arrival.x && got.y == arrival.y && got.facing == arrival.facing,
              "floor %d: a wall ahead of the entrance sends the party to the arrival", floor);

        grid_cell(cells, entry.x, entry.y, 0, 0);
        grid_cell(cells, entry.x + k_step_dx[entry.facing], entry.y + k_step_dy[entry.facing], 0x10, 0);
        CHECK(fe_entry_in(floor, &grid, &got) && (got.x == arrival.x && got.y == arrival.y && got.facing == arrival.facing),
              "floor %d: solid rock ahead of the entrance does the same", floor);

        grid_cell(cells, entry.x, entry.y, 0x10, 0);
        grid_cell(cells, arrival.x, arrival.y, 0x10, 0);
        CHECK(!fe_entry_in(floor, &grid, &got), "floor %d: no open cell, no entrance", floor);
    }
    const fe_grid_t tiny = { 2, 2, cells };
    fe_entry_t got;
    CHECK(!fe_entry_in(1, &tiny, &got), "an entrance outside the saved grid is none");
}

static void test_floors(void) {
    files_t f = { { 0 }, 0, 0 };
    const ob_files_t files = { files_exist, &f, NULL, NULL };
    CHECK(ob_visited_floors(&files) == 0 && f.asked == NAV_LEVELS - 1, "a new game: no floor saved, every floor asked about");
    save(&f, 15);
    save(&f, 2);
    CHECK(ob_visited_floors(&files) == ((1u << 15) | (1u << 2)), "level01a.SAV and level02.SAV");
    CHECK(!strcmp(ob_floor_file(15), "level01a") && !strcmp(ob_floor_file(4), "level04a") && !ob_floor_file(NAV_LEVELS),
          "the game's file names");
    CHECK(ob_visited_floors(NULL) == 0, "no files");

    CHECK(ob_next_floor(15, 4) == 1 && ob_next_floor(1, 4) == 2 && ob_next_floor(2, 4) == 4, "the chain of stairways down");
    CHECK(ob_next_floor(4, 1) == 2 && ob_next_floor(15, 15) == -1 && ob_next_floor(13, 16) == 16,
          "back up, the same floor, and the palace portal");
    CHECK(ob_next_floor(8, 11) == 9 && ob_next_floor(11, 12) == 9 && ob_next_floor(12, 14) == 13,
          "faerie and pits connections on the campaign path");
    CHECK(ob_floor_change_proven(15, 1, 3, 3) && ob_floor_change_proven(15, 1, 4, 4) && !ob_floor_change_proven(15, 1, 10, 10),
          "arriving where a stairway leads, a step or two out");
    CHECK(ob_floor_change_proven(1, 15, 20, 20), "a stairway whose arrival is not proven accepts any cell");
    CHECK(!ob_floor_change_proven(15, 4, 32, 19), "no stairway between the floors");
    CHECK(ob_floor_change_proven(18, 19, 10, 7) && ob_floor_change_proven(19, 20, 6, 6) && !ob_floor_change_proven(18, 19, 1, 1),
          "where a proven warp to another floor leaves the party is play too");

    const uint32_t b15 = 1u << 15, b1 = 1u << 1;
    CHECK(ob_change_is_play(15, 1, 3, 3, 0, b15), "down the entrance's stairway: the entrance saved");
    CHECK(ob_change_is_play(1, 15, 3, 3, b15, b15 | b1), "and back");
    CHECK(!ob_change_is_play(15, 1, 3, 3, 0, b15 | (1u << 2)), "another floor saved as well: a load");
    CHECK(!ob_change_is_play(1, 2, 2, 7, b15 | b1, b1 | (1u << 1)), "a floor's save gone: a load");
    CHECK(!ob_change_is_play(15, 1, 12, 12, 0, b15), "arriving away from any stairway: a load");
    CHECK(!ob_change_is_play(-1, 1, 3, 3, 0, 0), "no floor before: the start");
}

/* ---- the table */

static void test_table(void) {
    int stages = 0;
    CHECK(ob_count() > 20 && ob_count() <= OB_OBJECTIVES_MAX, "the table: %d objectives", ob_count());
    for (int i = 0; i < ob_count(); i++) {
        const ob_objective_t* o = ob_at(i);
        CHECK(ob_index_of(o->id) == i, "%s: a unique id", o->id);
        CHECK(i == 0 || o->stage >= ob_at(i - 1)->stage, "%s: stages in order", o->id);
        CHECK(o->level >= 0 && o->level < NAV_LEVELS, "%s: a floor", o->id);
        CHECK(o->done[0].kind != OB_TEST_NONE, "%s: done by the game's state", o->id);
        CHECK(!((o->flags & OB_EXIT) && (o->flags & OB_KEEP)), "%s: an exit is never kept", o->id);
        if (o->flags & OB_EXIT)
            CHECK(o->done[0].kind == OB_TEST_VISITED && o->done[0].value[0] == o->level && o->place[0].kind == OB_PLACE_NONE,
                  "%s: an exit is the floor reached, its stairways the places", o->id);
        for (int p = 0; p < OB_PLACES_MAX; p++)
            CHECK(o->place[p].kind == OB_PLACE_NONE || (o->place[p].x >= 0 && o->place[p].y >= 0 && o->place[p].x < NAV_SIDE_MAX &&
                                                         o->place[p].y < NAV_SIDE_MAX),
                  "%s: places on the grid", o->id);
        if (o->stage + 1 > stages) stages = o->stage + 1;
    }
    for (int s = 0; s + 1 < stages; s++) {
        int exits = 0;
        for (int i = 0; i < ob_count(); i++) exits += ob_at(i)->stage == s && (ob_at(i)->flags & OB_EXIT);
        CHECK(exits == 1, "stage %d: one exit (%d)", s, exits);
    }
    CHECK(ob_at(-1) == NULL && ob_at(ob_count()) == NULL && ob_index_of("nope") < 0 && ob_index_of(NULL) < 0, "out of the table");
    CHECK(!ob_type_needed(41) && ob_type_needed(186) && !ob_type_needed(0) && !ob_type_needed(175),
          "the types party_has is asked: not the diary, which the game never holds");
    CHECK(ob_type_needed(232) && ob_type_needed(71), "and the ankh and the hammer the warps and the struck wall ask for");
    CHECK(ob_entry(ix("tower3.circle")) == 18 && ob_entry(ix("tower2.cross")) < 0 && ob_entry(-1) < 0,
          "the circle is entered from level13b only");
    for (int i = 0; i < ob_stairway_count(); i++) {
        const ob_stairway_t* w = ob_stairway_at(i);
        CHECK(w->from != w->to && w->from >= 0 && w->to >= 0 && w->from < NAV_LEVELS && w->to < NAV_LEVELS && w->facing >= 0 &&
                  w->facing < 4 && (w->arrive_x < 0) == (w->arrive_y < 0),
              "stairway %d", i);
    }
    for (int i = 0; i < ob_count(); i++) {
        const ob_objective_t* o = ob_at(i);
        int reachable = 0;
        for (int from = 15; from <= 17; from += 2) reachable |= o->level == from || ob_next_floor(from, o->level) >= 0;
        CHECK(reachable || o->evidence != OB_PROVEN, "%s: its floor reached by stairways, or not marked proven", o->id);
    }
}

/* ---- which objective is current */

static void test_select(void) {
    CHECK(ob_select(0, 15) == ix("entrance.descend"), "a new game: down into the ruins");
    const uint64_t s0 = bit("entrance.descend");
    CHECK(ob_select(s0, 1) == ix("ruins.journal"), "in the ruins: the journal");
    CHECK(ob_select(s0 | bit("ruins.journal"), 1) == ix("ruins.afri_orb"), "then the orb");
    CHECK(ob_select(s0 | bit("ruins.journal") | bit("ruins.afri_orb"), 1) == ix("ruins.descend"), "then further down");
    const uint64_t left_orb = s0 | bit("ruins.journal") | bit("ruins.descend");
    CHECK(ob_select(left_orb, 2) == ix("ruins2.runecaster"), "the orb left behind does not hold the way down");
    CHECK(ob_select(left_orb, 1) == ix("ruins.afri_orb"), "but it is current again on its own floor");
    CHECK(ob_select(bit("ruins2.mines"), 4) == ix("mines.aquila_orb"), "out of order: a later exit ends every stage before it");
    CHECK(ob_select(bit("ruins2.mines") | bit("mines.aquila_orb"), 4) == ix("mines.descend"), "the mines' orb already held");
    uint64_t all = 0;
    for (int i = 0; i < ob_count(); i++) all |= (uint64_t)1 << i;
    CHECK(ob_select(all, 22) == -1, "everything done: no objective");
    const uint64_t before_portal = all & ~(bit("tower4.portal") | bit("final.altar"));
    CHECK(ob_select(before_portal & ~(bit("tower4.arm") | bit("tower4.khull")), 20) == ix("tower4.arm"),
          "the cage comes before the confrontation");
    CHECK(ob_select(before_portal & ~bit("tower4.khull"), 19) == ix("tower4.khull"), "on another floor too, when its stage is the open one");
    CHECK(ob_select(before_portal & ~bit("tower4.capture"), 20) == ix("tower4.capture"), "finish the cage before the portal");
    CHECK(ob_select(bit("temple.descend"), 7) == ix("temple.azrael"), "recover the temple orb before leaving");
    const uint64_t towers = bit("tower1.ankh") - 1;
    CHECK(ob_select(towers & ~bit("tower1.gatekeeper"), 17) == ix("tower1.gatekeeper"), "the Gatekeeper comes before the ankh");
    CHECK(ob_select(towers, 17) == ix("tower1.ankh"), "the first tower: the ankh before the climb");
    CHECK(ob_select(towers | bit("tower1.ankh"), 17) == ix("tower1.climb"), "the ankh held: the climb");
}

static void facts(ob_facts_t* f, int level, uint32_t visited) {
    memset(f, 0, sizeof *f);
    f->level = level;
    f->visited = visited;
}

static void test_done(void) {
    static const char* const symbols[] = { "tower1.ankh", "tower2.crescent", "tower2.cross", "tower3.circle" };
    ob_facts_t f;
    for (int i = 0; i < 4; i++) {
        facts(&f, 19, 1u << 17 | 1u << 18);
        CHECK(!ob_done(ix(symbols[i]), &f), "%s: below level13d the symbol is still to be held", symbols[i]);
        facts(&f, 20, 0);
        CHECK(ob_done(ix(symbols[i]), &f), "%s: level13d is entered with the symbol, which a pedestal takes", symbols[i]);
        facts(&f, 12, 1u << 20);
        CHECK(ob_done(ix(symbols[i]), &f), "%s: backtracking does not reopen it", symbols[i]);
    }
    facts(&f, 15, 0);
    CHECK(!ob_done(ix("entrance.descend"), &f), "on the entrance");
    f.level = 1;
    CHECK(ob_done(ix("entrance.descend"), &f), "standing on the ruins");
    f.level = 15;
    f.visited = 1u << 1;
    CHECK(ob_done(ix("entrance.descend"), &f), "the ruins saved on leaving them");
    f.has[127] = 1;
    CHECK(!ob_done(ix("sewers.cylinders"), &f) && !ob_done(ix("sewers.statue"), &f), "one cylinder does not drain the sewers");
    memset(f.has, 0, sizeof f.has);
    f.flag[OB_FLAG_SEWERS_DRAINED] = 1;
    CHECK(ob_done(ix("sewers.cylinders"), &f), "both cylinders installed even though the items were consumed");
    f.has[236] = 1;
    CHECK(ob_done(ix("sewers.cylinders"), &f) && ob_done(ix("sewers.statue"), &f), "the statuette: the cylinders are behind");
    memset(f.has, 0, sizeof f.has);
    f.has[182] = 1;
    CHECK(!ob_done(ix("tower4.khull"), &f), "jupi is not one of Khull's needs");
    f.has[180] = 1;
    CHECK(!ob_done(ix("tower4.khull"), &f), "one of the two Khull needs");
    f.has[186] = 1;
    CHECK(ob_done(ix("tower4.khull"), &f), "both");
    CHECK(!ob_done(ix("tower4.orbs"), &f), "nine orbs, two held");
    for (int t = 178; t <= 186; t++) f.has[t] = 1;
    CHECK(ob_done(ix("tower4.orbs"), &f), "all nine");
    CHECK(!ob_done(ix("final.altar"), &f), "inventory is a portal prerequisite; victory has its own condition");
    CHECK(!ob_done(-1, &f) && !ob_done(ob_count(), &f), "out of the table");
}

/* ---- the tracker */

static void test_tracker(void) {
    ob_tracker_t t;
    ob_facts_t f;
    ob_tracker_reset(&t);
    CHECK(!t.ready && t.current == -1, "nothing before the first facts");
    facts(&f, 15, 0);
    CHECK(ob_track(&t, &f, 0) && t.ready && t.current == ix("entrance.descend") && !t.notice_serial,
          "the first facts: the current objective, nothing announced");
    CHECK(!ob_track(&t, &f, 0), "the same facts: no change");

    f.level = 1;
    CHECK(ob_track(&t, &f, 0) && t.current == ix("ruins.journal") && t.notice_serial == 1 &&
              t.notice[0] == OB_NOTICE_COMPLETED && t.notice[1] == OB_NOTICE_UPDATED && t.completed == ix("entrance.descend"),
          "down the stairs: completed, then the next");
    CHECK(t.recent_count == 1 && t.recent[0] == ix("entrance.descend"), "the completed list");

    f.has[183] = 1;
    const uint32_t serial = t.notice_serial;
    CHECK(ob_track(&t, &f, 0) && t.current == ix("ruins.journal") && t.notice_serial == serial,
          "a later objective done first: no notice, the current one stays");
    f.has[41] = 1;
    CHECK(!ob_track(&t, &f, 0) && t.current == ix("ruins.journal"), "a held type 41 does not do it: only the flag");
    f.has[41] = 0;
    f.flag[OB_FLAG_JOURNAL] = 1;
    CHECK(ob_track(&t, &f, 0) && t.current == ix("ruins.descend") && t.notice[0] == OB_NOTICE_COMPLETED &&
              t.notice[1] == OB_NOTICE_UPDATED && t.completed == ix("ruins.journal"),
          "the journal flag: completed, on to the way down, the orb already held");
    CHECK(!ob_track(&t, &f, 0) && (t.done & bit("ruins.journal")), "the flag stays: still done");

    /* Standing beside the journal, or its item vanishing, never did it: only the flag. */
    ob_tracker_reset(&t);
    facts(&f, 1, 1u << 15);
    ob_track(&t, &f, 0);
    CHECK(t.current == ix("ruins.journal"), "near it or not, the journal is not done until its flag is set");

    /* The journal alone on its floor: completed, then Afri's Orb is current with its own notice. */
    ob_tracker_reset(&t);
    facts(&f, 1, 1u << 15);
    ob_track(&t, &f, 0);
    f.flag[OB_FLAG_JOURNAL] = 1;
    CHECK(ob_track(&t, &f, 0) && t.completed == ix("ruins.journal") && t.current == ix("ruins.afri_orb") &&
              t.notice[0] == OB_NOTICE_COMPLETED && t.notice[1] == OB_NOTICE_UPDATED,
          "the journal alone: completed, then Afri's Orb");

    /* Coming back to a floor whose kept objective is not done makes it current, without a completed notice. */
    ob_tracker_reset(&t);
    facts(&f, 2, (1u << 15) | (1u << 1));
    f.flag[OB_FLAG_JOURNAL] = 1;
    ob_track(&t, &f, 0);
    CHECK(t.current == ix("ruins2.runecaster"), "on the lower ruins");
    int pending[OB_PENDING];
    CHECK(ob_pending(&t, pending, OB_PENDING) == 1 && pending[0] == ix("ruins.afri_orb"), "the orb still needed");
    const uint32_t before = t.notice_serial;
    f.level = 1;
    f.visited |= 1u << 2;
    CHECK(ob_track(&t, &f, 0) && t.current == ix("ruins.afri_orb") && t.notice_serial == before + 1 &&
              t.notice[0] == OB_NOTICE_UPDATED && t.notice[1] == OB_NOTICE_NONE,
          "back up: the orb, updated");
    CHECK(ob_pending(&t, pending, OB_PENDING) == 0, "the current one is not listed as pending");

    /* A load: everything from the game's state again, nothing announced, nothing carried over. */
    const uint32_t notices = t.notice_serial;
    facts(&f, 15, 0);
    CHECK(ob_track(&t, &f, 1) && t.current == ix("entrance.descend") && t.done == 0 && t.recent_count == 0 &&
              t.notice_serial == notices,
          "a new game after progress: back to the start, quietly");
    facts(&f, 4, (1u << 15) | (1u << 1) | (1u << 2));
    f.has[179] = 1;
    CHECK(ob_track(&t, &f, 1) && t.current == ix("mines.descend") && t.notice_serial == notices,
          "a load deep in the mines with the orb held: the way on, quietly");
    CHECK(t.recent_count == OB_RECENT, "the completed list rebuilt from the state");
}

/* ---- goals */

static const uint8_t k_bit[4] = { 0x08, 0x02, 0x04, 0x01 };

static void floor_of(nav_snapshot_t* s, int level, int w, int h) {
    memset(s, 0, sizeof *s);
    s->valid = 1;
    s->level = level;
    s->width = w;
    s->height = h;
    s->map_serial = 77;
    s->cells_serial = 1;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            nav_cell_t* c = &s->cells[y * w + x];
            const int inside = x >= 1 && y >= 1 && x <= w - 2 && y <= h - 2;
            c->flags = inside ? NAV_CELL_VISITED : NAV_CELL_VOID;
            if (!inside) continue;
            if (y == 1) c->walls |= k_bit[NAV_NORTH];
            if (y == h - 2) c->walls |= k_bit[NAV_SOUTH];
            if (x == 1) c->walls |= k_bit[NAV_WEST];
            if (x == w - 2) c->walls |= k_bit[NAV_EAST];
        }
}

static void test_goals(void) {
    static nav_snapshot_t s;
    static wp_state_t w;
    ob_goal_t g;
    floor_of(&s, 1, 30, 30);
    s.x = 3;
    s.y = 3;
    ob_goal(ix("ruins.journal"), &s, NULL, &g);
    CHECK(g.kind == OB_GOAL_HERE && g.goals.count == 4 && g.marker_x == 10 && g.marker_y == 5 && !g.live &&
              g.how == OB_HOW_CREATED && g.reason == OB_REASON_NONE,
          "the journal: four cells beside where the level creates it");
    for (int i = 0; i < g.goals.count; i++) {
        int fx, fy;
        nav_neighbour(g.goals.x[i], g.goals.y[i], g.goals.facing[i], &fx, &fy);
        CHECK(!(g.goals.x[i] == 10 && g.goals.y[i] == 5) && fx == 10 && fy == 5, "never its own cell, each facing it");
    }
    s.cells[5 * 30 + 9].walls |= k_bit[NAV_EAST];
    s.cells[5 * 30 + 10].walls |= k_bit[NAV_WEST];
    ob_goal(ix("ruins.journal"), &s, NULL, &g);
    CHECK(g.goals.count == 3, "not through a wall");

    /* Where the item table says the items are, read for this objective on this map. */
    ob_live_t live = { .state = OB_LIVE_ON_FLOOR, .objective = ix("ruins.journal"), .level = 1,
                       .map_serial = 77, .count = 1, .x = { 20 }, .y = { 12 } };
    ob_goal(ix("ruins.journal"), &s, &live, &g);
    CHECK(g.kind == OB_GOAL_HERE && g.live && g.marker_x == 20 && g.marker_y == 12 && g.goals.count == 4 && g.how == OB_HOW_FLOOR,
          "the journal moved: found where it lies now");
    live.map_serial = 78;
    ob_goal(ix("ruins.journal"), &s, &live, &g);
    CHECK(!g.live && g.marker_x == 10, "read on another map: not used");
    live.map_serial = 77;
    live.objective = ix("ruins.afri_orb");
    ob_goal(ix("ruins.journal"), &s, &live, &g);
    CHECK(!g.live && g.marker_x == 10, "read for another objective: not used");
    live.objective = ix("ruins.journal");
    live.state = OB_LIVE_ABSENT;
    live.count = 0;
    ob_goal(ix("ruins.journal"), &s, &live, &g);
    CHECK(g.kind == OB_GOAL_UNKNOWN && !g.goals.count && g.reason == OB_REASON_NOT_ON_FLOOR,
          "not on this floor: never shown as there");
    live.state = OB_LIVE_OFF_CELLS;
    ob_goal(ix("ruins.journal"), &s, &live, &g);
    CHECK(g.kind == OB_GOAL_UNKNOWN && g.reason == OB_REASON_HIDDEN, "off the cells: its creation cell no longer holds it");
    live.objective = ix("ruins.afri_orb");
    ob_goal(ix("ruins.afri_orb"), &s, &live, &g);
    CHECK(g.kind == OB_GOAL_HERE && !g.live && g.how == OB_HOW_CARRIED && g.marker_x == 14 && g.marker_y == 13,
          "carried: where its carrier starts");
    live.state = OB_LIVE_ON_FLOOR;
    live.count = 2;
    live.x[1] = 3;
    live.y[1] = 3;
    ob_goal(ix("ruins.afri_orb"), &s, &live, &g);
    CHECK(g.kind == OB_GOAL_HERE && g.live && g.goals.count >= 6, "dropped by its carrier: both cells it lies on");
    wp_reset(&w);
    wp_why_t why;
    wp_aim(&w, &s, &g.goals, g.marker_x, g.marker_y);
    wp_update(&w, &s, &why);
    CHECK(wp_status(&w, &s) == WP_STATUS_ROUTE && !(w.route.x[w.route.count - 1] == 10 && w.route.y[w.route.count - 1] == 5),
          "the route ends beside the journal");

    ob_goal(ix("ruins.descend"), &s, NULL, &g);
    CHECK(g.kind == OB_GOAL_STAIRS && g.via == 2 && g.goals.count == 2 && g.marker_x == 5 && g.marker_y == 10,
          "the way down: both stairways to the lower ruins, marked in the first stairwell");
    for (int i = 0; i < g.goals.count; i++) CHECK(g.goals.facing[i] >= 0, "each faces its stairwell");
    ob_goal(ix("mines.aquila_orb"), &s, NULL, &g);
    CHECK(g.kind == OB_GOAL_STAIRS && g.via == 2, "two floors away: the first stairway");

    floor_of(&s, 13, 40, 40);
    ob_goal(ix("gate.palace"), &s, NULL, &g);
    CHECK(g.kind == OB_GOAL_UNKNOWN && g.goals.count == 0 && g.via == 16, "the gate planner resolves the palace portal");
    floor_of(&s, 20, 20, 20);
    ob_goal(ix("tower4.orbs"), &s, NULL, &g);
    CHECK(g.kind == OB_GOAL_UNKNOWN && g.goals.count == 0 && g.reason == OB_REASON_NO_PLACE, "the orbs' place is not known");
    floor_of(&s, 1, 8, 8);
    ob_goal(ix("ruins.journal"), &s, NULL, &g);
    CHECK(g.kind == OB_GOAL_UNKNOWN && g.reason == OB_REASON_NO_STAND, "a grid without its place: nothing to stand on");
    ob_goal(-1, &s, NULL, &g);
    CHECK(g.kind == OB_GOAL_NONE && g.reason == OB_REASON_NO_OBJECTIVE, "no objective");
    s.valid = 0;
    ob_goal(ix("tower4.khull"), &s, NULL, &g);
    CHECK(g.kind == OB_GOAL_NONE, "no floor");
    for (int r = 0; r < OB_REASON_COUNT; r++) CHECK(ob_reason_text((ob_reason_t)r)[0], "reason %d has a text", r);
}

/* ---- the objective's items in the game's item table */

static void test_locate(void) {
    static guest_t g;
    static nav_snapshot_t s;
    const nav_memory_t m = { guest_map, &g };
    ob_facts_t f;
    ob_live_t live;
    ob_goal_t goal;
    const int journal = ix("ruins.journal");
    memset(&f, 0, sizeof f);
    empty(&g);
    no_floor_items(&g);
    floor_of(&s, 1, 29, 26);
    for (int i = 0; i < 60; i++) item(&g, i, 97, -1);
    ob_locate(&m, &s, &f, journal, &live);
    CHECK(live.state == OB_LIVE_ABSENT && live.objective == journal && live.level == 1 && live.map_serial == 77,
          "not created yet: absent");
    lay(&g, 29, 49, 41, 10, 5);
    lay(&g, 29, 50, 97, 10, 5);
    const uint64_t sum = checksum(&g);
    ob_locate(&m, &s, &f, journal, &live);
    CHECK(live.state == OB_LIVE_ON_FLOOR && live.count == 1 && live.x[0] == 10 && live.y[0] == 5,
          "created by the level at (10, 5): found, second in its cell's list");
    CHECK(checksum(&g) == sum, "looking writes nothing");
    put16(&g, item_va(49) + OB_ITEM_X, 11);
    ob_locate(&m, &s, &f, journal, &live);
    CHECK(live.state == OB_LIVE_OFF_CELLS, "a record whose cell's list does not hold it is not taken on trust");
    put16(&g, item_va(49) + OB_ITEM_X, 10);
    f.flag[OB_FLAG_JOURNAL] = 1;
    ob_locate(&m, &s, &f, journal, &live);
    CHECK(live.state == OB_LIVE_UNKNOWN, "taken: nothing to look for");
    f.flag[OB_FLAG_JOURNAL] = 0;
    take_journal(&g, 29, 49, 10, 5);
    put16(&g, OB_JOURNAL_VA, 0);
    ob_locate(&m, &s, &f, journal, &live);
    CHECK(live.state == OB_LIVE_ABSENT && !ob_done(journal, &f),
          "the record gone and no flag: absent, and not done because an item disappeared");
    lay(&g, 29, 49, 41, 10, 5);
    off_cells(&g, 51, 183);
    ob_locate(&m, &s, &f, ix("ruins.afri_orb"), &live);
    CHECK(live.state == OB_LIVE_OFF_CELLS && !live.carried, "Afri's Orb carried: on the floor, on no cell");
    {
        // The creature that holds it: its carried list (creature +0x36) leads to the item, and its cell is where the item is.
        const uint32_t creature = OB_CREATURES_VA + 19u * OB_CREATURE_BYTES;
        put16(&g, creature, 8);
        put16(&g, creature + 0x46, 65);
        put16(&g, creature + 0x12, 14);
        put16(&g, creature + 0x10, 13);
        put16(&g, creature + OB_CREATURE_ITEMS, 50);
        item(&g, 50, 59, 51);
        const uint64_t placed = checksum(&g);
        ob_locate(&m, &s, &f, ix("ruins.afri_orb"), &live);
        CHECK(live.state == OB_LIVE_ON_FLOOR && live.carried && live.count == 1 && live.x[0] == 14 && live.y[0] == 13,
              "the carrier's cell, second in its list");
        CHECK(checksum(&g) == placed, "looking for the carrier writes nothing");
        put16(&g, creature + 0x12, 20);
        put16(&g, creature + 0x10, 7);
        ob_locate(&m, &s, &f, ix("ruins.afri_orb"), &live);
        CHECK(live.state == OB_LIVE_ON_FLOOR && live.x[0] == 20 && live.y[0] == 7, "the carrier walked: the goal follows it");
        ob_goal(ix("ruins.afri_orb"), &s, &live, &goal);
        CHECK(goal.kind == OB_GOAL_HERE && goal.live && goal.how == OB_HOW_CARRIED && goal.marker_x == 20 && goal.marker_y == 7,
              "the waypoint is marked at the carrier's cell and says it is carried");
        put16(&g, creature + 0x46, 0);
        ob_locate(&m, &s, &f, ix("ruins.afri_orb"), &live);
        CHECK(live.state == OB_LIVE_OFF_CELLS && !live.carried, "a dead creature is not followed: the table's place stands");
        put16(&g, creature + 0x46, 65);
        put16(&g, creature + OB_CREATURE_ITEMS, 60);
        item(&g, 60, 97, -1);
        ob_locate(&m, &s, &f, ix("ruins.afri_orb"), &live);
        CHECK(live.state == OB_LIVE_OFF_CELLS, "a creature that carries something else is not the carrier");
        put16(&g, creature + OB_CREATURE_ITEMS, 50);
        put16(&g, creature + 0x12, 99);
        ob_locate(&m, &s, &f, ix("ruins.afri_orb"), &live);
        CHECK(live.state == OB_LIVE_OFF_CELLS, "a cell outside the floor is never trusted");
        put16(&g, creature + OB_CREATURE_ITEMS, -1);
        put16(&g, creature + 0x12, 14);
    }
    lay(&g, 29, 52, 183, 15, 13);
    ob_locate(&m, &s, &f, ix("ruins.afri_orb"), &live);
    CHECK(live.state == OB_LIVE_ON_FLOOR && live.x[0] == 15 && live.y[0] == 13, "dropped: where it lies");
    ob_locate(&m, &s, &f, ix("entrance.descend"), &live);
    CHECK(live.state == OB_LIVE_UNKNOWN, "an objective without items");
    floor_of(&s, 2, 29, 26);
    ob_locate(&m, &s, &f, journal, &live);
    CHECK(live.state == OB_LIVE_UNKNOWN, "another floor's objective is not looked for here");
    floor_of(&s, 1, 29, 26);
    g.refuse = 1;
    ob_locate(&m, &s, &f, journal, &live);
    CHECK(live.state == OB_LIVE_UNKNOWN, "memory that cannot be read");
}

typedef struct {
    files_t floors;
    uint8_t data[11 + 4 * NAV_CELL_BYTES + 0x12C0 + 2 + 0x16C8 + 2 + 2 * OB_OBJECT_BYTES +
                 2 + 25 * 6 + 50 * 4 + 8 * 6 + OB_CREATURES * OB_CREATURE_BYTES + 4];
    uint32_t size;
} item_save_t;

static uint32_t read_item_save(void* user, const char* name, uint8_t* data, uint32_t capacity) {
    const item_save_t* save = (const item_save_t*)user;
    if (strcmp(name, "level02.SAV") || capacity < save->size) return 0;
    memcpy(data, save->data, save->size);
    return save->size;
}

static int read_test_mms(void* user, int level, const char* name, uint8_t header[7]) {
    static const uint8_t script[] = { 0x2A, 8, 2, 0, 8, 3, 0 };
    (void)user;
    if (level != 2 || strcmp(name, "TEST.MMS")) return 0;
    memcpy(header, script, sizeof script);
    return 1;
}

static void test_keyring_storage(void) {
    static guest_t g;
    static nav_snapshot_t nav;
    const nav_memory_t memory = { guest_map, &g };
    const ob_facts_t facts = { 0 };
    ob_live_t live;
    const int temple = ix("mines2.temple");
    empty(&g);
    no_floor_items(&g);
    floor_of(&nav, 6, 36, 34);
    const uint32_t chest = OB_OBJECTS_VA + OB_OBJECT_BYTES;
    put16(&g, chest, 27);
    put16(&g, chest + OB_OBJECT_NEXT, -100);
    put16(&g, chest + OB_OBJECT_ITEMS, 50);
    off_cells(&g, 50, OB_KEYRING_TYPE);
    put16(&g, OB_KEY_MASKS_LOW_VA + 2u * 163, 0x0008);
    put16(&g, GRID_VA + (9 * nav.width + 8) * NAV_CELL_BYTES + OB_CELL_OBJECTS, 1);
    ob_locate(&memory, &nav, &facts, temple, &live);
    CHECK(!live.count, "a keyring without the key's bit is not the key");
    put16(&g, item_va(50) + 0x2B, 0x0008);
    ob_locate(&memory, &nav, &facts, temple, &live);
    CHECK(live.container && live.count == 1 && live.x[0] == 8 && live.y[0] == 9,
          "a key on a stored keyring points at the container that holds the ring");
}

static void test_item_storage(void) {
    static guest_t g;
    static nav_snapshot_t nav;
    static ob_source_t source;
    const nav_memory_t memory = { guest_map, &g };
    ob_facts_t facts = { 0 };
    ob_live_t live;
    ob_goal_t goal;
    const int afri = ix("ruins.afri_orb");
    empty(&g);
    no_floor_items(&g);
    floor_of(&nav, 1, 29, 26);
    off_cells(&g, 51, 183);
    const uint32_t chest = OB_OBJECTS_VA + OB_OBJECT_BYTES;
    put16(&g, chest, 27);
    put16(&g, chest + OB_OBJECT_NEXT, -100);
    put16(&g, chest + OB_OBJECT_ITEMS, 50);
    item(&g, 50, 59, 51);
    put16(&g, GRID_VA + (9 * nav.width + 8) * NAV_CELL_BYTES + OB_CELL_OBJECTS, 1);
    const uint64_t before = checksum(&g);
    ob_locate(&memory, &nav, &facts, afri, &live);
    ob_goal(afri, &nav, &live, &goal);
    CHECK(live.container && live.count == 1 && goal.how == OB_HOW_CONTAINER &&
              goal.marker_x == 8 && goal.marker_y == 9 && checksum(&g) == before,
          "a chest overrides the original carrier without modifying the item list");

    static item_save_t stored;
    stored = (item_save_t){ 0 };
    const uint32_t count = 11 + 4 * NAV_CELL_BYTES + 0x12C0 + 2 + 0x16C8;
    stored.size = count + 2 + 2 * OB_OBJECT_BYTES;
    save(&stored.floors, 2);
    const ob_files_t files = { files_exist, &stored, read_item_save, read_test_mms };
    memcpy(stored.data, "\002\0001.05\000\002\000\002\000", 11);
    stored.data[11 + OB_CELL_OBJECTS] = 1;
    stored.data[count] = 2;
    memcpy(stored.data + count + 2, g.objects, 2 * OB_OBJECT_BYTES);
    memset(g.objects, 0xFF, sizeof g.objects);
    put16(&g, OB_JOURNAL_VA, 1);
    ob_source_reset(&source);
    ob_source_update(&source, &nav, &memory, &files, NULL);
    ob_goal(afri, &nav, &source.live, &goal);
    CHECK(source.track.current == afri && source.live.saved_floor == 2 &&
              goal.kind == OB_GOAL_STAIRS && goal.via == 2,
          "an orb stored on another floor changes the route away from its original source");

    stored.size--;
    nav.map_serial++;
    ob_source_update(&source, &nav, &memory, &files, NULL);
    CHECK(source.live.saved_floor == 0, "a truncated object table cannot identify a saved item");

    stored.size++;
    stored.data[11 + OB_CELL_ITEMS] = 51;
    put16(&g, item_va(51) + OB_ITEM_X, 0);
    put16(&g, item_va(51) + OB_ITEM_Y, 0);
    memset(stored.data + count + 2, 0xFF, 2 * OB_OBJECT_BYTES);
    nav.map_serial++;
    ob_source_update(&source, &nav, &memory, &files, NULL);
    CHECK(source.live.saved_floor == 2, "a loose item on a saved floor is found through its cell list");

    stored.data[11 + OB_CELL_ITEMS] = 0xFF;
    stored.data[11 + OB_CELL_ITEMS + 1] = 0xFF;
    uint8_t* section = stored.data + stored.size;
    section[0] = 25;
    section += 2 + 25 * 6;
    for (int type = 0; type < 50; type++) {
        memcpy(g.scripts + type * 0x52, "TEST", 5);
        if (type == 8) section[0] = 1;
        section += 4;
        if (type == 8 || (type >= 13 && type <= 19)) section += 6;
    }
    for (int actor = 0; actor < OB_CREATURES - 1; actor++, section += OB_CREATURE_BYTES) {
        section[0] = 0xFF;
        section[1] = 0xFF;
    }
    section[0] = 8;
    section[0x10] = 1;
    section[0x12] = 1;
    section[0x46] = 1;
    section[OB_CREATURE_ITEMS] = 50;
    stored.size = sizeof stored.data;
    nav.map_serial++;
    ob_source_update(&source, &nav, &memory, &files, NULL);
    CHECK(source.live.saved_floor == 2 && source.live.saved_x == 1 && source.live.saved_y == 1,
          "the carrier after variable script state can be found through its item list");
    stored.size--;
    nav.map_serial++;
    ob_source_update(&source, &nav, &memory, &files, NULL);
    CHECK(!source.live.saved_floor, "a truncated actor script tail invalidates the saved carrier");
}

/* ---- the source: the tracker fed from guest memory and the saved floors */

static void test_source(void) {
    static guest_t g;
    static nav_snapshot_t s;
    static ob_source_t src;
    const nav_memory_t m = { guest_map, &g };
    files_t f = { { 0 }, 0, 0 };
    const ob_files_t files = { files_exist, &f, NULL, NULL };
    ob_why_t why = OB_WHY_PLAY;
    empty(&g);
    ob_source_reset(&src);
    floor_of(&s, 15, 30, 30);
    s.map_serial = 1;
    s.cells_serial = 10;
    s.x = 3;
    s.y = 3;
    CHECK(ob_source_update(&src, &s, &m, &files, &why) && why == OB_WHY_START && src.track.current == ix("entrance.descend"),
          "the start");
    for (int i = 0; i < 20; i++) CHECK(!ob_source_update(&src, &s, &m, &files, &why), "nothing changes");
    CHECK(src.stats.reads <= 3, "party_has read every %d retraces only (%u reads)", OB_READ_INTERVAL, src.stats.reads);

    floor_of(&s, 1, 30, 30);
    s.map_serial = 2;
    s.cells_serial = 20;
    s.x = 3;
    s.y = 3;
    save(&f, 15);
    const uint32_t notices = src.track.notice_serial;
    CHECK(ob_source_update(&src, &s, &m, &files, &why) && why == OB_WHY_FLOOR && src.track.notice_serial == notices + 1 &&
              src.track.current == ix("ruins.journal"),
          "down the stairway: completed and updated");

    put16(&g, OB_JOURNAL_VA, 1);
    int changed = 0;
    for (int i = 0; i < OB_READ_INTERVAL && !changed; i++) changed = ob_source_update(&src, &s, &m, &files, &why);
    CHECK(changed && why == OB_WHY_PLAY && src.track.current == ix("ruins.afri_orb") && src.track.notice_serial == notices + 2,
          "the journal picked up: its flag, no item anywhere");

    /* A save of the same floor loaded: fewer visited marks. */
    s.cells[3 * 30 + 3].flags = 0;
    s.cells_serial++;
    put16(&g, OB_JOURNAL_VA, 0);
    CHECK(ob_source_update(&src, &s, &m, &files, &why) && why == OB_WHY_LOAD && src.track.current == ix("ruins.journal") &&
              src.track.notice_serial == notices + 2,
          "a load on the same floor: back to the journal, quietly");

    /* Another floor not reached by a stairway: a load. */
    floor_of(&s, 4, 40, 40);
    s.map_serial = 3;
    s.cells_serial = 30;
    s.x = 20;
    s.y = 20;
    save(&f, 1);
    save(&f, 2);
    CHECK(ob_source_update(&src, &s, &m, &files, &why) && why == OB_WHY_LOAD && src.track.current == ix("mines.aquila_orb") &&
              src.track.notice_serial == notices + 2,
          "a load in the mines");
    CHECK(src.stats.loads == 2, "two loads counted (%u)", src.stats.loads);

    /* A new game on the same floor index: the files go, the periodic check sees it. */
    f.count = 0;
    floor_of(&s, 4, 40, 40);
    s.map_serial = 3;
    s.cells_serial = 30;
    s.x = 20;
    s.y = 20;
    changed = 0;
    for (int i = 0; i < OB_FILES_INTERVAL + OB_READ_INTERVAL && !changed; i++) changed = ob_source_update(&src, &s, &m, &files, &why);
    CHECK(changed && why == OB_WHY_LOAD && src.track.done == bit("ruins2.mines") && src.track.current == ix("mines.aquila_orb") &&
              src.track.notice_serial == notices + 2,
          "the saved floors gone: rebuilt quietly, only standing on the mines counts");

    ob_view_t view, back;
    ob_view_from(&src, &view);
    ob_publish(&view);
    ob_acquire(&back);
    CHECK(!memcmp(&view, &back, sizeof view) && back.current == src.track.current, "the published view");
    s.valid = 0;
    CHECK(!ob_source_update(&src, &s, &m, &files, &why), "no floor: nothing");
}

/* Log 091: down the entrance's stairway the floor word becomes 1 over the entrance's grid, whose floor file is written next;
 * then level01's grid and items replace it in the same buffer. The same floor change, and the journal found once there. */
static void test_source_rewrite(void) {
    static guest_t g;
    static nav_snapshot_t s;
    static ob_source_t src;
    const nav_memory_t m = { guest_map, &g };
    files_t f = { { 0 }, 0, 0 };
    const ob_files_t files = { files_exist, &f, NULL, NULL };
    ob_why_t why = OB_WHY_PLAY;
    empty(&g);
    no_floor_items(&g);
    ob_source_reset(&src);
    floor_of(&s, 15, 29, 26);
    s.map_serial = 1;
    s.x = 3;
    s.y = 22;
    ob_source_update(&src, &s, &m, &files, &why);
    s.level = 1;
    s.map_serial = 2;
    CHECK(ob_source_update(&src, &s, &m, &files, &why) && why == OB_WHY_FLOOR && src.track.current == ix("ruins.journal"),
          "the floor word: the journal is current");
    CHECK(src.live.state == OB_LIVE_ABSENT, "the entrance's items are still there: no journal yet");
    const uint32_t live = src.live_serial;
    save(&f, 15);
    lay(&g, 29, 49, 41, 10, 5);
    floor_of(&s, 1, 29, 26);
    s.map_serial = 3;
    s.rewritten = 1;
    s.x = 3;
    s.y = 22;
    for (int i = 0; i < 4; i++) ob_source_update(&src, &s, &m, &files, &why);
    CHECK(src.stats.loads == 0 && src.track.ready && src.track.current == ix("ruins.journal"),
          "the grid rewritten and the entrance saved: no load (%u)", src.stats.loads);
    CHECK(src.live_serial != live && src.live.state == OB_LIVE_ON_FLOOR && src.live.x[0] == 10 && src.live.y[0] == 5 &&
              src.live.map_serial == 3,
          "the journal found on level01's grid");
    const uint32_t locates = src.stats.locates;
    for (int i = 0; i < OB_FILES_INTERVAL + 1; i++) ob_source_update(&src, &s, &m, &files, &why);
    CHECK(src.stats.loads == 0 && src.stats.locates - locates <= OB_FILES_INTERVAL / (OB_READ_INTERVAL * OB_LOCATE_READS) + 1,
          "the saved floors checked again: still play; looked for every %d reads only (%u)", OB_LOCATE_READS,
          src.stats.locates - locates);
    save(&f, 3);
    for (int i = 0; i < OB_FILES_INTERVAL + 1; i++) ob_source_update(&src, &s, &m, &files, &why);
    CHECK(src.stats.loads == 1, "a floor file play cannot write: a load");

    take_journal(&g, 29, 49, 10, 5);
    int changed = 0;
    for (int i = 0; i < OB_READ_INTERVAL && !changed; i++) changed = ob_source_update(&src, &s, &m, &files, &why);
    CHECK(changed && src.track.current == ix("ruins.afri_orb") && src.live.objective == ix("ruins.afri_orb"),
          "the journal taken: the next objective, looked for at once");
}

/* The diary lies on level01 and is picked up: the next objective follows at once. A save from before the pickup brings the
 * flag down and the objective back, quietly. */
static void test_journal_sequence(void) {
    static guest_t g;
    static nav_snapshot_t s;
    static ob_source_t src;
    static ob_view_t view;
    static ob_aim_t aim;
    static wp_state_t w;
    const nav_memory_t m = { guest_map, &g };
    files_t f = { { 0 }, 0, 0 };
    const ob_files_t files = { files_exist, &f, NULL, NULL };
    ob_why_t why = OB_WHY_PLAY;
    empty(&g);
    no_floor_items(&g);
    for (int i = 0; i < 60; i++) item(&g, i, 97, -1);
    lay(&g, 29, 49, 41, 10, 5);
    off_cells(&g, 51, 183);
    save(&f, 15);
    floor_of(&s, 1, 29, 26);
    s.map_serial = 1;
    s.cells_serial = 10;
    s.x = 11;
    s.y = 5;
    ob_source_reset(&src);
    wp_reset(&w);
    ob_aim_reset(&aim);
    CHECK(ob_source_update(&src, &s, &m, &files, &why) && why == OB_WHY_START && src.track.current == ix("ruins.journal") &&
              src.live.state == OB_LIVE_ON_FLOOR,
          "the journal current, found at (10, 5)");
    ob_view_from(&src, &view);
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.kind == OB_GOAL_HERE && aim.goal.live && aim.goal.marker_x == 10 && aim.goal.marker_y == 5,
          "the waypoint is aimed at the journal");

    take_journal(&g, 29, 49, 10, 5);
    int changed = 0;
    for (int i = 0; i < OB_READ_INTERVAL && !changed; i++) changed = ob_source_update(&src, &s, &m, &files, &why);
    ob_view_from(&src, &view);
    CHECK(changed && why == OB_WHY_PLAY && src.track.completed == ix("ruins.journal") && src.track.current == ix("ruins.afri_orb") &&
              view.notice[0] == OB_NOTICE_COMPLETED && view.notice[1] == OB_NOTICE_UPDATED,
          "the journal taken: completed and Afri's Orb current, by themselves");
    CHECK(src.live.state == OB_LIVE_OFF_CELLS && src.live.objective == ix("ruins.afri_orb"), "Afri's Orb looked for at once: carried");
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.kind == OB_GOAL_HERE && aim.goal.how == OB_HOW_CARRIED && aim.goal.marker_x == 14 && aim.goal.marker_y == 13 &&
              aim.goal.goals.count > 0,
          "the waypoint moves to Afri's Orb's carrier: the player is never left without a destination");
    for (int i = 0; i < 40; i++) CHECK(!ob_source_update(&src, &s, &m, &files, &why), "nothing more changes");

    /* A save from before the pickup: the flag is down, the diary lies again. */
    lay(&g, 29, 49, 41, 10, 5);
    put16(&g, OB_JOURNAL_VA, 0);
    changed = 0;
    for (int i = 0; i < OB_READ_INTERVAL && !changed; i++) changed = ob_source_update(&src, &s, &m, &files, &why);
    ob_view_from(&src, &view);
    CHECK(changed && why == OB_WHY_LOAD && src.track.current == ix("ruins.journal") && view.notice_serial == 1,
          "the flag fell: a load, the journal current again, nothing announced");

    /* A save from after it: the flag up and no record, rebuilt from the state and quiet. */
    take_journal(&g, 29, 49, 10, 5);
    s.map_serial = 2;
    s.rewritten = 0;
    save(&f, 1);
    changed = 0;
    for (int i = 0; i < OB_READ_INTERVAL + 2 && !changed; i++) changed = ob_source_update(&src, &s, &m, &files, &why);
    CHECK(src.track.current == ix("ruins.afri_orb") && (src.track.done & bit("ruins.journal")), "a save from after it: Afri's Orb");
    CHECK(src.stats.loads >= 1, "taken as a load");
}

/* ---- the unreadable flag */

static void test_flag_unreadable(void) {
    static guest_t g;
    static nav_snapshot_t s;
    static ob_source_t src;
    const nav_memory_t m = { guest_map, &g };
    files_t f = { { 0 }, 0, 0 };
    const ob_files_t files = { files_exist, &f, NULL, NULL };
    ob_why_t why = OB_WHY_PLAY;
    empty(&g);
    ob_source_reset(&src);
    floor_of(&s, 1, 29, 26);
    g.refuse = 1;
    CHECK(!ob_source_update(&src, &s, &m, &files, &why) && !src.track.ready, "memory that cannot be read: nothing decided");
    CHECK(!ob_test_passes(&(ob_test_t){ OB_TEST_FLAG, { OB_FLAG_COUNT } }, &(ob_facts_t){ 0 }) &&
              !ob_test_passes(&(ob_test_t){ OB_TEST_FLAG, { 0 } }, &(ob_facts_t){ 0 }),
          "a flag out of range is never set");
}

/* ---- a campaign replayed: guest memory dumps made from the installed game by tests/objectives_progression.py, each read for
 * some retraces by the runtime's own navigation source, objectives, item lookup, aim, route search and HUD fields */

static const char* g_saved_names[NAV_LEVELS];

static int saved_exists(void* user, const char* name) {
    (void)user;
    for (int i = 0; i < NAV_LEVELS; i++)
        if (g_saved_names[i] && !strcmp(g_saved_names[i], name)) return 1;
    return 0;
}

static void print_frame(const char* label, const nav_source_t* nav, const ob_source_t* src, const ob_aim_t* aim, const wp_state_t* w,
                        const op_hud_t* hud) {
    static const char* const kKind[] = { "none", "here", "stairs", "unknown" };
    static const char* const kLive[] = { "unknown", "on_floor", "off_cells", "absent" };
    static const char* const kStatus[] = { "none", "other floor", "route", "no route" };
    const nav_snapshot_t* s = &nav->snap;
    const ob_objective_t* o = ob_at(src->track.current);
    const route_t* r = &w->route;
    const wp_status_t status = wp_status(w, s);
    printf("{\"frame\":\"%s\",\"valid\":%d,\"level\":%d,\"x\":%d,\"y\":%d,\"maps\":%u,\"rewrites\":%u,\"loads\":%u,"
           "\"current\":\"%s\",\"done\":[",
           label, s->valid, s->level, s->x, s->y, nav->stats.map_changes, nav->stats.rewrites, src->stats.loads, o ? o->id : "");
    for (int i = 0, n = 0; i < ob_count(); i++)
        if (src->track.done >> i & 1u) printf("%s\"%s\"", n++ ? "," : "", ob_at(i)->id);
    printf("],\"notices\":%u,\"live\":\"%s\",\"live_cells\":[", src->track.notice_serial, kLive[src->live.state]);
    for (int i = 0; i < src->live.count; i++) printf("%s[%d,%d]", i ? "," : "", src->live.x[i], src->live.y[i]);
    printf("],\"goal\":\"%s\",\"reason\":\"%s\",\"from_items\":%d,\"how\":%d,\"via\":%d,\"marker\":[%d,%d],\"goals\":[",
           kKind[aim->goal.kind], ob_reason_text(aim->goal.reason), aim->goal.live, aim->goal.how, aim->goal.via, aim->goal.marker_x,
           aim->goal.marker_y);
    for (int i = 0; i < aim->goal.goals.count; i++)
        printf("%s[%d,%d,%d]", i ? "," : "", aim->goal.goals.x[i], aim->goal.goals.y[i], aim->goal.goals.facing[i]);
    printf("],\"status\":\"%s\",\"steps\":%d,\"tier\":%d,\"doors\":%d,\"unproven\":%d,\"locked\":%d,\"cells\":[", kStatus[status],
           status == WP_STATUS_ROUTE ? r->steps : -1, r->tier, r->doors, r->unproven, r->locked);
    for (int i = 0; status == WP_STATUS_ROUTE && i < r->count; i++) printf("%s[%d,%d]", i ? "," : "", r->x[i], r->y[i]);
    printf("],\"hud_waypoint\":%d,\"hud_path\":%d,\"hud_distance\":\"%s\"}\n", hud->waypoint, hud->path != NULL, hud->distance);
}

static void test_progression_retail(void) {
    const char* dir = getenv("STONEKEEP_PROGRESSION");
    char path[1024], file[256], label[64], saved[128];
    int retraces;
    static nav_source_t nav;
    static ob_source_t src;
    static ob_aim_t aim;
    static wp_state_t w;
    static dump_t dump;
    if (!dir) {
        printf("objectives: STONEKEEP_PROGRESSION not set, the campaign replay skipped\n");
        return;
    }
    snprintf(path, sizeof path, "%s/frames.txt", dir);
    FILE* list = fopen(path, "r");
    CHECK(list != NULL, "the frames of %s", dir);
    if (!list) return;
    nav_source_reset(&nav);
    ob_source_reset(&src);
    ob_aim_reset(&aim);
    wp_reset(&w);
    const ob_files_t files = { saved_exists, NULL, NULL, NULL };
    while (fscanf(list, "%255s %d %63s %127s", file, &retraces, label, saved) == 4) {
        static char names[NAV_LEVELS][32];
        memset(g_saved_names, 0, sizeof g_saved_names);
        for (char* p = strtok(saved, ","); p; p = strtok(NULL, ",")) {
            const int level = atoi(p);
            if (level <= 0 || level >= NAV_LEVELS) continue;
            snprintf(names[level], sizeof names[level], "%s.SAV", ob_floor_file(level));
            g_saved_names[level] = names[level];
        }
        snprintf(path, sizeof path, "%s/%s", dir, file);
        CHECK(dump_load(&dump, path), "frame %s", file);
        const nav_memory_t m = { dump_map, &dump };
        op_hud_t hud;
        memset(&hud, 0, sizeof hud);
        for (int i = 0; i < retraces; i++) {
            ob_why_t why;
            ob_view_t view;
            nav_source_update(&nav, &m);
            ob_source_update(&src, &nav.snap, &m, &files, &why);
            ob_view_from(&src, &view);
            ob_aim(&aim, &view, &nav.snap, &w);
            wp_update(&w, &nav.snap, NULL);
        }
        op_hud_set_waypoint(&hud, &w, &nav.snap, 1, ob_text(OB_TEXT_NO_ROUTE, OB_LANG_EN), ob_text(OB_TEXT_HERE, OB_LANG_EN),
                            ob_text(OB_TEXT_STEP, OB_LANG_EN), ob_text(OB_TEXT_STEPS, OB_LANG_EN));
        print_frame(label, &nav, &src, &aim, &w, &hud);
        dump_free(&dump);
    }
    fclose(list);
}

/* ---- texts */

static int utf8_valid(const char* s) {
    const unsigned char* p = (const unsigned char*)s;
    while (*p) {
        int n = *p < 0x80 ? 0 : (*p & 0xE0) == 0xC0 ? 1 : (*p & 0xF0) == 0xE0 ? 2 : (*p & 0xF8) == 0xF0 ? 3 : -1;
        if (n < 0) return 0;
        p++;
        while (n--)
            if ((*p++ & 0xC0) != 0x80) return 0;
    }
    return 1;
}

static void test_texts(void) {
    CHECK(ob_language("en-US") == OB_LANG_EN && ob_language("pt-BR") == OB_LANG_PT_BR && ob_language("fr-FR") == OB_LANG_FR &&
              ob_language("de-DE") == OB_LANG_DE && ob_language("es-ES") == OB_LANG_EN && ob_language(NULL) == OB_LANG_EN,
          "the languages of the game versions");
    CHECK(ob_language("en") == OB_LANG_EN && ob_language("pt-BR") == OB_LANG_PT_BR && ob_language("fr") == OB_LANG_FR &&
              ob_language("de") == OB_LANG_DE && ob_language("ru") == OB_LANG_EN && ob_language("es") == OB_LANG_EN &&
              ob_language("it") == OB_LANG_EN,
          "the objectives follow the text language setting (gameplay.language codes)");
    for (int l = 0; l < OB_LANG_COUNT; l++) {
        for (int t = 0; t < OB_TEXT_COUNT; t++)
            CHECK(ob_text((ob_text_t)t, (ob_lang_t)l)[0] && utf8_valid(ob_text((ob_text_t)t, (ob_lang_t)l)), "text %d in %d", t, l);
        for (int i = 0; i < ob_count(); i++) {
            const char *title = ob_title(i, (ob_lang_t)l), *what = ob_instruction(i, (ob_lang_t)l);
            CHECK(title[0] && what[0] && utf8_valid(title) && utf8_valid(what) && strlen(title) < 48 && strlen(what) < 256,
                  "%s in %d", ob_at(i)->id, l);
            CHECK(l == OB_LANG_EN || strcmp(what, ob_instruction(i, OB_LANG_EN)), "%s: translated into %d", ob_at(i)->id, l);
        }
    }
    char out[32];
    ob_format_steps(1, OB_LANG_EN, out, sizeof out);
    CHECK(!strcmp(out, "1 step"), "%s", out);
    ob_format_steps(12, OB_LANG_PT_BR, out, sizeof out);
    CHECK(!strcmp(out, "12 passos"), "%s", out);
    ob_format_steps(3, OB_LANG_DE, out, sizeof out);
    CHECK(!strcmp(out, "3 Schritte"), "%s", out);
    CHECK(ob_title(-1, OB_LANG_EN)[0] == 0 && ob_text(OB_TEXT_COUNT, OB_LANG_EN)[0] == 0 && ob_title(0, (ob_lang_t)9)[0],
          "out of range");
    char help[192];
    for (int l = 0; l < OB_LANG_COUNT; l++) {
        ob_goal_help(OB_REASON_NOT_ON_FLOOR, (ob_lang_t)l, 1, help, sizeof help);
        CHECK(!strcmp(help, ob_text(OB_TEXT_WHY_ABSENT, (ob_lang_t)l)), "the brief line says what is missing in %d", l);
        ob_goal_help(OB_REASON_HIDDEN, (ob_lang_t)l, 0, help, sizeof help);
        CHECK(strstr(help, ob_text(OB_TEXT_WHY_HELD, (ob_lang_t)l)) && strstr(help, ob_text(OB_TEXT_EXPLORE, (ob_lang_t)l)),
              "the panel line says what is missing, then to explore, in %d", l);
        ob_goal_help(OB_REASON_NO_STAND, (ob_lang_t)l, 1, help, sizeof help);
        CHECK(!strcmp(help, ob_text(OB_TEXT_WHY_STAND, (ob_lang_t)l)), "no open cell in %d", l);
        ob_goal_help(OB_REASON_NO_STAIRWAY, (ob_lang_t)l, 1, help, sizeof help);
        CHECK(!strcmp(help, ob_text(OB_TEXT_EXPLORE, (ob_lang_t)l)), "nothing more is known: explore, in %d", l);
    }
    ob_goal_help(OB_REASON_HIDDEN, OB_LANG_EN, 0, help, 8);
    CHECK(strlen(help) == 7, "cut to the buffer");
    ob_goal_help(OB_REASON_HIDDEN, OB_LANG_EN, 0, help, 0);
}

static void test_firebolt_guidance(void) {
    static guest_t g;
    static nav_snapshot_t s;
    static wp_state_t w;
    static ob_aim_t aim;
    ob_view_t view = { .current = ix("ruins2.runecaster") };
    const nav_memory_t memory = { guest_map, &g };
    const uint32_t learned = 0x69C188u + 21 * 2, mana = 0x69C806u, inscription = 0x69C863u;
    empty(&g);
    wp_reset(&w);
    ob_aim_reset(&aim);
    floor_of(&s, 2, 27, 27);
    s.x = 10;
    s.y = 18;
    view.has[105] = 1;
    view.firebolt = ob_read_firebolt(&memory, view.has);
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_FIND_FIREBOLT && aim.goal.marker_x == 11 && aim.goal.marker_y == 18,
          "the unlearned rune points to the proven shelf");
    put16(&g, OB_HAND_VA, 7);
    item(&g, 7, 220, -5);
    put16(&g, item_va(7) + 4, 0x8041);
    view.firebolt = ob_read_firebolt(&memory, view.has);
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_READ_FIREBOLT, "either scroll ID is recognized even with a read mark");
    put16(&g, learned, 1);
    view.firebolt = ob_read_firebolt(&memory, view.has);
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_CHARGE_RUNECASTER && aim.goal.marker_x == 11 && aim.goal.marker_y == 14,
          "learning a rune points to mana when the held runecaster is empty");
    put16(&g, mana, 1);
    put16(&g, inscription, 0x6015);
    view.firebolt = ob_read_firebolt(&memory, view.has);
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_INSCRIBE_FIREBOLT, "one mana can cast the base rune, so suggest it instead of the metarunes");
    put16(&g, inscription, 21);
    view.firebolt = ob_read_firebolt(&memory, view.has);
    ob_aim(&aim, &view, &s, &w);
    CHECK(view.firebolt.ready && aim.goal.kind == OB_GOAL_HERE, "a castable inscription restores the route to the objective");
    put16(&g, inscription, 0);
    view.firebolt = ob_read_firebolt(&memory, view.has);
    view.current = ix("ice.gate");
    ob_aim(&aim, &view, &s, &w);
    CHECK(!view.firebolt.ready && aim.goal.action != GT_ACTION_INSCRIBE_FIREBOLT && aim.goal.kind == OB_GOAL_STAIRS,
          "the ice exit opens with the Ice Queen's death, so it asks for no rune");
}

static void test_yoth_live_guidance(void) {
    static nav_snapshot_t s;
    static wp_state_t w;
    static ob_aim_t aim;
    ob_view_t view = { .current = ix("faerie.yoth_orb") };
    floor_of(&s, 11, 41, 33);
    s.x = 11;
    s.y = 11;
    wp_reset(&w);
    ob_aim_reset(&aim);
    view.faerie.chain = (ob_live_t){ .count = 1, .x = { 10 }, .y = { 11 } };
    view.faerie.clover = (ob_live_t){ .count = 1, .x = { 29 }, .y = { 4 }, .carried = 1 };
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_TAKE_DAISY_CHAIN, "follow the chain first");
    view.has[129] = 1;
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_TRADE_FOR_CLOVER && aim.goal.marker_x == 29, "follow Sweetie's live cell with the chain held");
    view.has[129] = 0;
    view.faerie.chain = view.faerie.clover;
    view.live_serial++;
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_TAKE_CLOVER, "once Sweetie has both items, take the clover");
    view.live = (ob_live_t){ .state = OB_LIVE_ON_FLOOR, .objective = view.current, .level = 11, .map_serial = s.map_serial,
                            .count = 1, .x = { 16 }, .y = { 25 }, .carried = 1 };
    view.faerie.reveal_troll = 1;
    view.live_serial++;
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.kind == OB_GOAL_HERE && aim.goal.how == OB_HOW_CARRIED && aim.goal.marker_x == 16,
          "with the reveal active, follow the moving orb carrier");
    view.faerie.reveal_troll = 0;
    view.live.carried = 0;
    view.live.x[0] = 17;
    view.live_serial++;
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.kind == OB_GOAL_HERE && aim.goal.how == OB_HOW_FLOOR && aim.goal.marker_x == 17,
          "after the drop, aim at the orb even if no clover is held");
}

static void test_shrink_guidance(void) {
    static nav_snapshot_t s;
    static wp_state_t w;
    static ob_aim_t aim;
    ob_view_t view = { .current = ix("palace.marif"), .has = { [105] = 1 } };
    floor_of(&s, 16, 35, 38);
    s.x = 12;
    s.y = 26;
    wp_reset(&w);
    ob_aim_reset(&aim);
    view.shrink.spell.known = 1;
    view.shrink.scroll = (ob_live_t){ .level = 16, .map_serial = s.map_serial, .count = 1, .x = { 11 }, .y = { 26 } };
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_LEARN_SHRINK && aim.goal.marker_x == 11 && aim.goal.marker_y == 26,
          "a moved Shrink scroll overrides the stock chest");
    view.shrink.spell.has_scroll = 1;
    view.live_serial++;
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_LEARN_SHRINK && aim.goal.marker_x == s.x && aim.goal.marker_y == s.y,
          "the held scroll is read in place");
    view.shrink.spell = (ob_spell_t){ .known = 1, .learned = 1, .has_caster = 1, .charged = 1 };
    view.live_serial++;
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_INSCRIBE_SHRINK, "learning the scroll leads to inscription");
    view.has[105] = 0;
    view.shrink.spell.has_caster = view.shrink.spell.charged = 0;
    view.caster = (ob_live_t){ .objective = ix("ruins2.runecaster"), .state = OB_LIVE_ON_FLOOR, .level = 16,
                               .map_serial = s.map_serial, .count = 1, .x = { 14 }, .y = { 26 } };
    view.live_serial++;
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.marker_x == 14 && aim.goal.marker_y == 26, "a Runecaster left behind is pointed to where it lies");
}

static void test_smith_guidance(void) {
    static nav_snapshot_t s;
    static wp_state_t w;
    static ob_aim_t aim;
    const int smith = ix("clanhall.smith_key");
    ob_view_t view = { .current = smith };
    floor_of(&s, 10, 32, 32);
    s.x = 3;
    s.y = 7;
    wp_reset(&w);
    ob_aim_reset(&aim);
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_ASK_CHISEL, "Sardin is the source of the chisel");
    floor_of(&s, 9, 41, 33);
    s.x = 26;
    s.y = 12;
    view.has[123] = 1;
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_CHISEL_FLINT && aim.goal.goals.facing[0] == NAV_EAST,
          "the held chisel points to the flint wall");
    view.smith.part = (ob_live_t){ .count = 1, .level = 9, .map_serial = s.map_serial, .x = { 27 }, .y = { 13 } };
    view.live_serial++;
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_TAKE_FLINT && aim.goal.marker_y == 13, "the freed flint becomes the target");
    memset(&view.smith.part, 0, sizeof view.smith.part);
    floor_of(&s, 10, 32, 32);
    s.x = 3;
    s.y = 7;
    view.has[177] = 1;
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_TRADE_FLINT, "the held flint is offered to Sardin");
    view.has[177] = 0;
    view.has[170] = 1;
    view.smith.flint = 1;
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_OFFER_KEY_HALF, "the held half is offered next");
    view.has[170] = 0;
    view.smith.halves = 3;
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_GET_REPAIRED_KEY, "two accepted halves lead to the repaired key");
    ob_tracker_t tracker;
    ob_tracker_reset(&tracker);
    ob_facts_t facts = { .level = 9, .visited = (1u << 10) | (1u << 8), .has = { [123] = 1 } };
    ob_track(&tracker, &facts, 1);
    CHECK(tracker.current == smith, "the active smith quest survives a return to the upper feeding grounds");
    facts.has[169] = 1;
    ob_track(&tracker, &facts, 0);
    CHECK(ob_done(smith, &facts) && tracker.current == ix("faerie.yoth_orb"), "the repaired key advances the objective");
}

static void test_intermediate_campaign(void) {
    ob_tracker_t t;
    ob_tracker_reset(&t);
    ob_facts_t f = { .level = 9, .visited = 1u << 8 };
    ob_track(&t, &f, 1);
    CHECK(t.current == ix("faerie.yoth_orb"), "the faerie orb comes before the ice caves");
    f.level = 11;
    f.visited |= 1u << 9;
    CHECK(!ob_done(ix("faerie.yoth_orb"), &f), "entering the faerie realm does not award the orb");
    f.has[185] = 1;
    ob_track(&t, &f, 0);
    CHECK(t.current == ix("fg2.ice"), "taking Yoth-Soggoth's Orb advances to the ice caves");
    f.level = 9;
    f.visited |= 1u << 11;
    ob_track(&t, &f, 0);
    CHECK(t.current == ix("fg2.ice"), "the return portal preserves the next objective");
    f.level = 12;
    f.has[178] = 1;
    ob_track(&t, &f, 0);
    CHECK(t.current == ix("ice.gate"), "Helion acquired, the stairs still have to be taken");
    f.level = 13;
    f.visited |= 1u << 12;
    ob_track(&t, &f, 0);
    CHECK(t.current == ix("pits.saffrini_orb"), "the stairs advance the campaign to Saffrini");
    f.level = 14;
    f.visited |= 1u << 13;
    ob_track(&t, &f, 0);
    CHECK(t.current == ix("pits.saffrini_orb"), "the first descent alone does not award Saffrini's Orb");
    f.has[184] = 1;
    ob_track(&t, &f, 0);
    CHECK(t.current == ix("gate.palace"), "Saffrini acquired and the next objective selected");
    f.level = 13;
    f.visited |= 1u << 14;
    f.has[173] = 1;
    CHECK(!ob_done(ix("gate.palace"), &f), "holding the key does not count as entering");
    f.level = 16;
    ob_track(&t, &f, 0);
    CHECK(t.current == ix("palace.symbols"), "actually entering the palace advances the campaign");
    f.level = 14;
    f.visited &= ~(1u << 14);
    f.has[184] = f.has[173] = 0;
    ob_track(&t, &f, 1);
    CHECK(t.current == ix("pits.saffrini_orb"), "loading before the pickup reinstates the orb objective");
    memset(&f, 0, sizeof f);
    f.level = 15;
    ob_track(&t, &f, 1);
    CHECK(t.current == ix("entrance.descend") && !t.done, "a new game leaves those objectives pending again");
}

static void test_cage_progress(void) {
    static guest_t g;
    static nav_snapshot_t s;
    static ob_source_t source;
    static ob_aim_t aim;
    static wp_state_t w;
    const nav_memory_t memory = { guest_map, &g };
    files_t f = { { 0 }, 0, 0 };
    const ob_files_t files = { files_exist, &f, NULL, NULL };
    ob_view_t view;
    empty(&g);
    floor_of(&s, 20, 11, 16);
    save(&f, 19);
    s.x = 5;
    s.y = 9;
    nav_cell_t* center = &s.cells[10 * s.width + 5];
    center->code = 516;
    ob_source_reset(&source);
    ob_aim_reset(&aim);
    wp_reset(&w);
    ob_source_update(&source, &s, &memory, &files, NULL);
    ob_view_from(&source, &view);
    ob_aim(&aim, &view, &s, &w);
    CHECK(view.current == ix("tower4.arm") && aim.goal.action == GT_ACTION_ARM_CAGE &&
              aim.goal.marker_x == 6 && aim.goal.marker_y == 10,
          "the empty cage first points to the east pedestal");

    s.silver_pedestals = 7;
    center->auxiliary = 3;
    s.cells_serial++;
    ob_source_update(&source, &s, &memory, &files, NULL);
    ob_view_from(&source, &view);
    ob_aim(&aim, &view, &s, &w);
    CHECK(view.current == ix("tower4.khull") && aim.goal.marker_x == 5 && aim.goal.marker_y == 10,
          "the third symbol opens the approach from the last pedestal");

    s.khull_ready = 1;
    s.cells_serial++;
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_FACE_SHADOWKING, "the encounter still asks for the two orbs before capture");
    s.khull_ready = 0;
    s.cage_reset = 1;
    s.cells_serial++;
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_WAIT_CAGE_RESET && aim.goal.marker_x == s.x && aim.goal.marker_y == s.y,
          "wait while the native reset returns the symbols");
    s.cage_reset = 0;
    s.cells_serial++;
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_FACE_SHADOWKING, "approach again when the native reset ends");

    s.y = 10;
    s.khull_ready = 1;
    s.cells_serial++;
    put16(&g, OB_BACKPACK_VA, 1);
    for (int i = 0; i < 9; i++) item(&g, i + 1, 178 + i, i == 8 ? -4 : i + 2);
    ob_source_update(&source, &s, &memory, &files, NULL);
    ob_view_from(&source, &view);
    ob_aim(&aim, &view, &s, &w);
    CHECK(view.current == ix("tower4.capture") && aim.goal.action == GT_ACTION_CAPTURE_SHADOWKING &&
              aim.goal.marker_x == 5 && aim.goal.marker_y == 9,
          "taking both orbs redirects the player to the remaining pedestal");
    center->lock = 1;
    s.silver_pedestals = 15;
    s.cells[2 * s.width + 2].lock = 1;
    ob_source_update(&source, &s, &memory, &files, NULL);
    CHECK(source.track.current == ix("tower4.portal"), "the captured king and nine orbs advance to the portal");
}

static void test_statue_wing_guidance(void) {
    static nav_snapshot_t s;
    static ob_aim_t a;
    static wp_state_t w;
    const ob_view_t v = { .current = ix("sewers.statue") };
    wp_reset(&w);
    ob_aim_reset(&a);
    floor_of(&s, 2, 27, 30);
    s.x = 18;
    s.y = 10;
    ob_aim(&a, &v, &s, &w);
    CHECK(a.goal.action == GT_ACTION_WARP && a.goal.goals.x[0] == 23 && a.goal.goals.y[0] == 16 &&
              a.goal.goals.facing[0] == NAV_NORTH,
          "only one stairway of the lower ruins enters the statue's sewer wing");
    floor_of(&s, 3, 33, 33);
    s.x = 25;
    s.y = 17;
    s.cells[17 * s.width + 24].walls = 0x0E;
    s.cells[17 * s.width + 25].walls = 0x0D;
    ob_aim(&a, &v, &s, &w);
    CHECK(a.goal.kind == OB_GOAL_STAIRS && a.goal.via == 2, "another wing leads back up to the lower ruins");
}

static void test_early_exit_guidance(void) {
    static nav_snapshot_t s;
    static ob_aim_t a;
    static wp_state_t w;
    ob_view_t v = { .current = ix("sewers.cylinders") };
    wp_reset(&w);
    ob_aim_reset(&a);
    floor_of(&s, 2, 27, 30);
    s.x = 19;
    s.y = 19;
    s.cells[19 * s.width + 19].code = 140;
    s.cells[22 * s.width + 19].code = 141;
    v.has[127] = 1;
    ob_aim(&a, &v, &s, &w);
    CHECK(a.goal.action == GT_ACTION_INSTALL_CYLINDER && a.goal.marker_y == 19, "install at the first unrepaired switch");
    s.sewer_switches = 1;
    s.cells_serial++;
    ob_aim(&a, &v, &s, &w);
    CHECK(a.goal.action == GT_ACTION_INSTALL_CYLINDER && a.goal.marker_y == 22, "a repaired switch is skipped");
    s.sewer_switches = 3;
    s.cells_serial++;
    v.has[127] = 0;
    ob_aim(&a, &v, &s, &w);
    CHECK(a.goal.action == GT_ACTION_DRAIN_SEWERS, "operate the drain after both cylinder items were consumed");

    v.current = ix("ruins2.mines");
    v.has[236] = 1;
    s.cells[24 * s.width + 23].code = 142;
    ob_aim(&a, &v, &s, &w);
    CHECK(a.goal.action == GT_ACTION_PLACE_SEWER_STATUE, "the pedestal precedes the mines exit");
    v.current = ix("mines2.temple");
    floor_of(&s, 5, 39, 32);
    s.x = 3;
    s.y = 10;
    s.cells[10 * s.width + 2] = (nav_cell_t){ .code = 191, .lock = -1, .auxiliary = 163 };
    v.has[163] = 1;
    ob_aim(&a, &v, &s, &w);
    CHECK(a.goal.action == GT_ACTION_USE_THROGGI_KEY && a.goal.goals.facing[0] == NAV_WEST,
          "apply the chest key at the west-facing temple stairs");
    wp_set_unlock_doors(&w, 1);
    ob_aim(&a, &v, &s, &w);
    CHECK(a.current == v.current && a.goal.kind == OB_GOAL_STAIRS, "Unlock All Doors keeps the objective and skips the key");

    v.current = ix("throggi.descend");
    floor_of(&s, 7, 34, 34);
    s.x = 13;
    s.y = 20;
    s.cells[30 * s.width + 5].code = 231;
    ob_aim(&a, &v, &s, &w);
    CHECK(a.goal.action == GT_ACTION_OPEN_DOMBUR_GATE, "free Dombur before attempting the stairs");
    s.dombur_gate = 1;
    s.cells_serial++;
    ob_aim(&a, &v, &s, &w);
    CHECK(a.goal.action == GT_ACTION_RESCUE_DOMBUR, "the open cage leads to Dombur");
}

static void test_altar_progress(void) {
    static guest_t g;
    static nav_snapshot_t s;
    static ob_source_t source;
    static ob_aim_t aim;
    static wp_state_t w;
    const nav_memory_t memory = { guest_map, &g };
    ob_view_t view;
    empty(&g);
    no_floor_items(&g);
    floor_of(&s, 22, 17, 17);
    s.x = 8;
    s.y = 9;
    ob_source_reset(&source);
    ob_aim_reset(&aim);
    wp_reset(&w);
    put16(&g, OB_BACKPACK_VA, 1);
    item(&g, 1, 179, -4);
    put16(&g, 0x69C2D8u, 178);
    put16(&g, 0x69C6D8u, 1);
    ob_source_update(&source, &s, &memory, NULL, NULL);
    ob_view_from(&source, &view);
    ob_aim(&aim, &view, &s, &w);
    CHECK(view.current == ix("final.altar") && aim.goal.action == GT_ACTION_PLACE_ORB && aim.goal.item == 179 &&
              aim.goal.marker_x == 8 && aim.goal.marker_y == 9 && view.pending_count == 0,
          "a load after placing Mercury continues with Venus and does not reopen collection");

    put16(&g, OB_BACKPACK_VA, -4);
    lay(&g, 17, 1, 179, 10, 9);
    ob_source_update(&source, &s, &memory, NULL, NULL);
    ob_view_from(&source, &view);
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_FIND_ORB && aim.goal.item == 179 && aim.goal.marker_x == 10 && aim.goal.marker_y == 9,
          "a dropped Venus redirects to the orb on the final floor");
    put16(&g, OB_BACKPACK_VA, 1);
    item(&g, 1, 179, -4);

    const uint32_t serial = view.live_serial;
    put16(&g, 0x69C2DAu, 181);
    put16(&g, 0x69C6D8u, 2);
    ob_source_update(&source, &s, &memory, NULL, NULL);
    ob_view_from(&source, &view);
    ob_aim(&aim, &view, &s, &w);
    CHECK(view.live_serial != serial && aim.goal.action == GT_ACTION_TAKE_BACK_ORB, "a wrong orb asks for the last placement back");

    for (int i = 0; i < 7; i++) put16(&g, 0x69C2D8u + (uint32_t)i * 2u, 178 + i);
    put16(&g, 0x69C2E6u, 186);
    put16(&g, 0x69C6D8u, 8);
    item(&g, 1, 185, -4);
    ob_source_update(&source, &s, &memory, NULL, NULL);
    ob_view_from(&source, &view);
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_PLACE_ORB && aim.goal.item == 185, "Pluto already placed: Neptune is next");

    put16(&g, 0x69C2E8u, 185);
    put16(&g, 0x69C6D8u, 9);
    ob_source_update(&source, &s, &memory, NULL, NULL);
    CHECK(source.track.current == ix("final.altar"), "the ending has not fired yet");
    put16(&g, 0x69CAF7u, 1);
    ob_source_update(&source, &s, &memory, NULL, NULL);
    CHECK(source.track.current == -1 && source.track.completed == ix("final.altar"), "the original ending completes the campaign");

    put16(&g, 0x69CAF7u, 0);
    put16(&g, 0x69C6D8u, 8);
    ob_source_update(&source, &s, &memory, NULL, NULL);
    CHECK(source.track.current == ix("final.altar") && !source.altar.victory, "a load clears the previous ending");
}

typedef struct {
    files_t floors;
    uint8_t data[64 * 1024];
    uint32_t size;
} dwarf_save_t;

static uint32_t read_dwarf_save(void* user, const char* name, uint8_t* data, uint32_t capacity) {
    const dwarf_save_t* save = (const dwarf_save_t*)user;
    if (strcmp(name, "level07.SAV") || capacity < save->size) return 0;
    memcpy(data, save->data, save->size);
    return save->size;
}

static int read_dwarf_mms(void* user, int level, const char* name, uint8_t header[7]) {
    static const uint8_t script[] = { 0x2A, 8, 2, 0, 8, 0x74, 0 };
    (void)user;
    if (level != 10 || strcmp(name, "DWARF.MMS")) return 0;
    memcpy(header, script, sizeof script);
    return 1;
}

static void test_smith_state_from_dwarves(void) {
    static guest_t g;
    static nav_snapshot_t s;
    static ob_source_t source;
    static ob_aim_t aim;
    static wp_state_t w;
    static dwarf_save_t stored;
    const nav_memory_t memory = { guest_map, &g };
    ob_view_t view;
    const uint32_t shared_va = GRID_VA + GRID_SIZE - 0x200;

    empty(&g);
    no_floor_items(&g);
    memset(g.objects, 0xFF, sizeof g.objects);
    item(&g, 60, 177, -100);
    put16(&g, OB_CREATURES_VA, 29);
    put16(&g, OB_CREATURES_VA + OB_CREATURE_ITEMS, -100);
    put16(&g, OB_CREATURES_VA + OB_CREATURE_BYTES, 29);
    put16(&g, OB_CREATURES_VA + OB_CREATURE_BYTES + OB_CREATURE_ITEMS, 60);
    put16(&g, 0x4F0E26u + 29 * 0x52 + 0x2F, (int)(shared_va & 0xFFFF));
    put16(&g, 0x4F0E26u + 29 * 0x52 + 0x31, (int)(shared_va >> 16));
    put16(&g, shared_va + 0x46 * 2, -1);
    put16(&g, shared_va + 0x47 * 2, 0);
    floor_of(&s, 10, 32, 32);
    s.map_serial = 1;
    ob_source_reset(&source);
    ob_source_update(&source, &s, &memory, NULL, NULL);
    CHECK(source.smith.flint && source.smith.halves == 1,
          "the flint of any dwarf and the half marked in their shared words are read");

    empty(&g);
    no_floor_items(&g);
    memset(g.objects, 0xFF, sizeof g.objects);
    put16(&g, OB_BACKPACK_VA, 61);
    item(&g, 61, 123, -4);
    off_cells(&g, 60, 177);
    off_cells(&g, 62, 169);
    put16(&g, item_va(60) + OB_ITEM_NEXT, 62);
    for (int type = 0; type < 50; type++) memcpy(g.scripts + type * 0x52, "DWARF", 6);

    stored = (dwarf_save_t){ 0 };
    memcpy(stored.data, "\002\0001.05\000\002\000\002\000", 11);
    for (int cell = 0; cell < 4; cell++) {
        memset(stored.data + 11 + cell * NAV_CELL_BYTES + OB_CELL_ITEMS, 0xFF, 2);
        memset(stored.data + 11 + cell * NAV_CELL_BYTES + OB_CELL_OBJECTS, 0xFF, 2);
    }
    uint8_t* section = stored.data + 11 + 4 * NAV_CELL_BYTES + 0x12C0 + 2 + 0x16C8 + 2;
    section[0] = 25;
    section += 2 + 25 * 6;
    for (int type = 0; type < 50; type++) {
        if (type == 29) section[0] = 1;
        section += 4;
        if (type != 29 && (type < 13 || type > 19)) continue;
        if (type == 29) memset(section + 0x47 * 2, 0xFF, 2);
        section += 0x74 * 2;
    }
    for (int actor = 0; actor < OB_CREATURES - 1; actor++, section += OB_CREATURE_BYTES) memset(section, 0xFF, 2);
    section[0] = 29;
    section[0x10] = 1;
    section[0x12] = 1;
    section[0x46] = 1;
    section[OB_CREATURE_ITEMS] = 60;
    stored.size = (uint32_t)(section + OB_CREATURE_BYTES + 4 - stored.data);
    save(&stored.floors, 9);
    save(&stored.floors, 10);
    const ob_files_t files = { files_exist, &stored, read_dwarf_save, read_dwarf_mms };

    floor_of(&s, 8, 32, 32);
    s.x = 20;
    s.y = 27;
    s.map_serial = 1;
    ob_source_reset(&source);
    ob_source_update(&source, &s, &memory, &files, NULL);
    CHECK(source.smith.flint && source.smith.halves == 2, "the saved clan hall keeps the trade's progress");
    CHECK(source.track.current == ix("clanhall.smith_key") && source.live.saved_floor == 10 && source.live.carried,
          "Sardin's saved key is known to be held by a creature");
    ob_view_from(&source, &view);
    wp_reset(&w);
    ob_aim_reset(&aim);
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_GET_KEY_HALF && aim.goal.item == 170,
          "the missing half is asked for instead of returning for the key Sardin holds");
}

static void test_nook_and_scroll_recovery(void) {
    static guest_t g;
    static nav_snapshot_t s;
    static ob_source_t source;
    static ob_aim_t aim;
    static wp_state_t w;
    const nav_memory_t memory = { guest_map, &g };
    ob_view_t view;

    empty(&g);
    floor_of(&s, 17, 25, 21);
    for (int i = 0; i < s.width * s.height; i++) s.cells[i].walls = 0x0F;
    s.cells[5 * s.width + 17].walls = 0x0B; /* N walled (barrier), S open to (17, 6) */
    s.cells[6 * s.width + 17].walls = 0x07; /* N open to (17, 5) */
    s.cells[4 * s.width + 17].walls = 0x04; /* S walled (barrier), open to rest of floor */
    for (int x = 6; x < 17; x++) s.cells[4 * s.width + x].walls = 0x0C;
    s.x = 17;
    s.y = 6;
    wp_reset(&w);
    ob_aim_reset(&aim);
    view = (ob_view_t){ .current = ix("tower1.ankh"), .farli = 1 };
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.action == GT_ACTION_ASK_FARLI_BARRIER, "in the nook with Farli: ask for the barrier");
    view.farli = 0;
    view.live_serial++;
    ob_aim(&aim, &view, &s, &w);
    CHECK(aim.goal.kind == OB_GOAL_UNKNOWN && !aim.goal.goals.count,
          "without Farli no action is promised for the barrier");

    empty(&g);
    floor_of(&s, 16, 35, 42);
    s.x = 17;
    s.y = 12;
    s.cells[5 * s.width + 14] = (nav_cell_t){ .code = 432, .north_side = 33 };
    put16(&g, OB_BACKPACK_VA, 1);
    item(&g, 1, 220, -4);
    put16(&g, item_va(1) + 4, 14);
    ob_source_reset(&source);
    ob_source_update(&source, &s, &memory, NULL, NULL);
    CHECK(source.shrink.spell.known && source.shrink.spell.has_scroll, "scroll 014 is recognized as a Shrink scroll");
}

int main(void) {
    test_party_has();
    test_party_has_retail();
    test_floor_entries();
    test_floor_entry_in_grid();
    test_floors();
    test_table();
    test_select();
    test_done();
    test_tracker();
    test_goals();
    test_locate();
    test_keyring_storage();
    test_item_storage();
    test_source();
    test_source_rewrite();
    test_journal_sequence();
    test_flag_unreadable();
    test_texts();
    test_firebolt_guidance();
    test_shrink_guidance();
    test_smith_guidance();
    test_yoth_live_guidance();
    test_intermediate_campaign();
    test_cage_progress();
    test_statue_wing_guidance();
    test_early_exit_guidance();
    test_altar_progress();
    test_nook_and_scroll_recovery();
    test_smith_state_from_dwarves();
    test_progression_retail();
    printf("objectives: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
