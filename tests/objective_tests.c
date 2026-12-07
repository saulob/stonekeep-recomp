/* The campaign's objectives, headless (Trespasser's objective tests adapted): the table, which objective is current from the
 * game's own state, progress in and out of order, loads and new games taken quietly from the state, the notices, the goals
 * beside an object or at a stairway, SK.EXE's party_has ported over a guest memory of our own (keyrings included), the floors
 * saved on leaving them, and the texts in the four languages. Guest memory and the saved floors are only read. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

typedef struct {
    uint8_t low[LOW_SIZE], creatures[CREATURES_SIZE], high[HIGH_SIZE], grid[GRID_SIZE];
    int refuse; /* every read fails */
} guest_t;

static const uint8_t* guest_map(void* user, uint32_t va, uint32_t size) {
    guest_t* g = (guest_t*)user;
    if (g->refuse) return NULL;
    if (va >= LOW_VA && va + size <= LOW_VA + LOW_SIZE) return &g->low[va - LOW_VA];
    if (va >= CREATURES_VA && va + size <= CREATURES_VA + CREATURES_SIZE) return &g->creatures[va - CREATURES_VA];
    if (va >= HIGH_VA && va + size <= HIGH_VA + HIGH_SIZE) return &g->high[va - HIGH_VA];
    if (va >= GRID_VA && va + size <= GRID_VA + GRID_SIZE) return &g->grid[va - GRID_VA];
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

/* SK.EXE's own answers (tools/unicorn/party_has_cases.py): every type over each recorded inventory. */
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

static void test_floors(void) {
    files_t f = { { 0 }, 0, 0 };
    const ob_files_t files = { files_exist, &f };
    CHECK(ob_visited_floors(&files) == 0 && f.asked == NAV_LEVELS - 1, "a new game: no floor saved, every floor asked about");
    save(&f, 15);
    save(&f, 2);
    CHECK(ob_visited_floors(&files) == ((1u << 15) | (1u << 2)), "level01a.SAV and level02.SAV");
    CHECK(!strcmp(ob_floor_file(15), "level01a") && !strcmp(ob_floor_file(4), "level04a") && !ob_floor_file(NAV_LEVELS),
          "the game's file names");
    CHECK(ob_visited_floors(NULL) == 0, "no files");

    CHECK(ob_next_floor(15, 4) == 1 && ob_next_floor(1, 4) == 2 && ob_next_floor(2, 4) == 4, "the chain of stairways down");
    CHECK(ob_next_floor(4, 1) == 2 && ob_next_floor(15, 15) == -1 && ob_next_floor(13, 16) == -1,
          "back up, the same floor, and no known way to the palace");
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
    /* The palace's floor is where the unproven gap ends: the towers are reached from it. */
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
    CHECK(ob_select(all, 20) == -1, "everything done: no objective");
    CHECK(ob_select(all & ~bit("tower4.khull"), 20) == ix("tower4.khull"), "the last floor's first objective");
    CHECK(ob_select(all & ~bit("tower4.khull"), 19) == ix("tower4.khull"), "on another floor too, when its stage is the open one");
    const uint64_t towers = bit("tower1.ankh") - 1;
    CHECK(ob_select(towers, 17) == ix("tower1.ankh"), "the first tower: the ankh before the climb");
    CHECK(ob_select(towers | bit("tower1.ankh"), 17) == ix("tower1.climb"), "the ankh held: the climb");
}

static void facts(ob_facts_t* f, int level, uint32_t visited) {
    memset(f, 0, sizeof *f);
    f->level = level;
    f->visited = visited;
}

static void test_done(void) {
    ob_facts_t f;
    facts(&f, 15, 0);
    CHECK(!ob_done(ix("entrance.descend"), &f), "on the entrance");
    f.level = 1;
    CHECK(ob_done(ix("entrance.descend"), &f), "standing on the ruins");
    f.level = 15;
    f.visited = 1u << 1;
    CHECK(ob_done(ix("entrance.descend"), &f), "the ruins saved on leaving them");
    f.has[127] = 1;
    CHECK(ob_done(ix("sewers.cylinders"), &f) && !ob_done(ix("sewers.statue"), &f), "a cylinder");
    memset(f.has, 0, sizeof f.has);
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
    ob_live_t live = { OB_LIVE_ON_FLOOR, ix("ruins.journal"), 1, 77, 1, { 20 }, { 12 }, 0 };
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
    CHECK(g.kind == OB_GOAL_UNKNOWN && g.goals.count == 0 && g.reason == OB_REASON_NO_STAIRWAY, "no known way to the palace: explore");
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

/* ---- the source: the tracker fed from guest memory and the saved floors */

static void test_source(void) {
    static guest_t g;
    static nav_snapshot_t s;
    static ob_source_t src;
    const nav_memory_t m = { guest_map, &g };
    files_t f = { { 0 }, 0, 0 };
    const ob_files_t files = { files_exist, &f };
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
    const ob_files_t files = { files_exist, &f };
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
    const ob_files_t files = { files_exist, &f };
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
    const ob_files_t files = { files_exist, &f };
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
    const ob_files_t files = { saved_exists, NULL };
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

int main(void) {
    test_party_has();
    test_party_has_retail();
    test_floors();
    test_table();
    test_select();
    test_done();
    test_tracker();
    test_goals();
    test_locate();
    test_source();
    test_source_rewrite();
    test_journal_sequence();
    test_flag_unreadable();
    test_texts();
    test_progression_retail();
    printf("objectives: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
