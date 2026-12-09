/* The gate planner (src/runtime/gates.c) on small floors shaped like level02 (a lock, its key's carrier behind a pushed
 * wall), level09 (the ice wall and the hammer's wall) and level13b (warps and the portal up). The planner never writes the
 * snapshot. Headless, no game files. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gates.h"
#include "navigation.h"
#include "route.h"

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

static const uint8_t k_bit[4] = { 0x08, 0x02, 0x04, 0x01 };
static const int k_dx[4] = { 0, -1, 0, 1 }, k_dy[4] = { -1, 0, 1, 0 };

static nav_snapshot_t g_floor;
static gt_work_t g_work;

static nav_cell_t* at(int x, int y) { return &g_floor.cells[y * g_floor.width + x]; }

static void link_cells(int x, int y, int d) {
    at(x, y)->walls &= (uint8_t)~k_bit[d];
    at(x + k_dx[d], y + k_dy[d])->walls &= (uint8_t)~k_bit[(d + 2) & 3];
}

static void run(int x0, int y0, int d, int n) {
    for (int i = 0; i < n; i++) link_cells(x0 + i * k_dx[d], y0 + i * k_dy[d], d);
}

static void open_wall(int x, int y, int d) { link_cells(x, y, d); }

static void blank(int level, int width, int height) {
    memset(&g_floor, 0, sizeof g_floor);
    g_floor.valid = 1;
    g_floor.level = level;
    g_floor.width = width;
    g_floor.height = height;
    g_floor.map_serial = 7;
    g_floor.cells_serial = 1;
    for (int i = 0; i < width * height; i++) {
        g_floor.cells[i].flags = NAV_CELL_VISITED;
        g_floor.cells[i].walls = 0x0F;
    }
}

/* level02's shape in miniature: the party's corridor, the lock at (6, 19) for the wall between (4, 19) and (5, 19), the
 * pushed wall between (10, 4) and (10, 5), and the key carrier's row. */
static void build(int party_x, int party_y) {
    blank(2, 27, 30);
    run(2, 4, NAV_EAST, 8);   /* (2..10, 4) */
    run(6, 4, NAV_SOUTH, 15); /* (6, 4..19) */
    run(5, 19, NAV_EAST, 1);  /* (5, 19)-(6, 19) */
    run(3, 19, NAV_EAST, 1);  /* the runecaster's side: (3, 19)-(4, 19) */
    run(10, 5, NAV_EAST, 12); /* (10..22, 5): behind the pushed wall */
    at(10, 4)->code = 54;     /* pushes south */
    at(10, 5)->code = 53;     /* pushes north */
    g_floor.x = party_x;
    g_floor.y = party_y;
}

static void goal_at(route_goals_t* g, int x, int y) {
    memset(g, 0, sizeof *g);
    route_goals_add(g, &g_floor, x, y, -1);
}

static int stands_on(const gt_plan_t* p, int x, int y, int facing) {
    for (int i = 0; i < p->goals.count; i++)
        if (p->goals.x[i] == x && p->goals.y[i] == y && p->goals.facing[i] == facing) return 1;
    return 0;
}

static void test_tables(void) {
    CHECK(gt_gate_at(0)->kind == GT_ACTION_USE_KEY && gt_gate_at(1)->kind == GT_ACTION_STRIKE &&
              gt_gate_at(2)->kind == GT_ACTION_STRIKE && gt_gate_at(2)->item == 71 && gt_gate_at(3)->kind == GT_ACTION_DEFEAT_ICE_QUEEN,
          "the key lock on level02, the ice wall and the hammer's wall on level09");
    CHECK(gt_item_needed(158) && gt_item_needed(71) && !gt_item_needed(159) && !gt_item_needed(105) && !gt_item_needed(0),
          "only the lock's key and the hammer are asked for by gates");
    CHECK(gt_item_needed(232) && gt_item_needed(233) && gt_item_needed(234) && gt_item_needed(235), "and the warps' symbols");
    int x = 0, y = 0, how = -1;
    CHECK(gt_item_source(2, 158, &x, &y, &how) && x == 21 && y == 5 && how == GT_SOURCE_CARRIER, "the key's carrier starts at (21, 5)");
    CHECK(gt_item_source(12, 71, &x, &y, &how) && x == 20 && y == 27 && how == GT_SOURCE_CHEST, "the hammer's chest is at (20, 27)");
    CHECK(!gt_item_source(3, 158, &x, &y, NULL) && !gt_item_source(2, 159, &x, &y, NULL) && !gt_item_source(18, 232, &x, &y, NULL),
          "no source is invented for other floors or items");
    CHECK(gt_warp_count() == 38 && !gt_warp_at(gt_warp_count()), "tower, faerie, pits, palace and altar transitions");
    CHECK(gt_warp_arrives(18, 19, 10, 7) && gt_warp_arrives(19, 20, 6, 6) && gt_warp_arrives(17, 18, 10, 10) &&
              !gt_warp_arrives(18, 19, 1, 1) && !gt_warp_arrives(19, 18, 10, 7),
          "a floor change is explained only where a warp puts the party");
    static const int k_crossed[6][3] = { { 10, 4, NAV_SOUTH }, { 10, 5, NAV_NORTH }, { 10, 11, NAV_SOUTH },
                                          { 10, 12, NAV_NORTH }, { 22, 13, NAV_SOUTH }, { 22, 14, NAV_NORTH } };
    for (int i = 0; i < 6; i++) {
        const int code = k_crossed[i][2] == NAV_SOUTH ? 54 : 53;
        CHECK(gt_passage(2, k_crossed[i][0], k_crossed[i][1], k_crossed[i][2], code), "passage %d is proven", i);
        CHECK(!gt_passage(2, k_crossed[i][0], k_crossed[i][1], (k_crossed[i][2] + 1) & 3, code), "only along its mask %d", i);
        CHECK(!gt_passage(2, k_crossed[i][0], k_crossed[i][1], k_crossed[i][2], 0), "only on a pushed-wall cell %d", i);
        CHECK(!gt_passage(3, k_crossed[i][0], k_crossed[i][1], k_crossed[i][2], code), "only on its own floor %d", i);
    }
    CHECK(gt_passage(3, 24, 20, NAV_EAST, 162) && gt_passage(3, 25, 20, NAV_WEST, 56), "the sewers' statue passage");
    CHECK(!gt_passage(3, 24, 20, NAV_WEST, 162), "code 162 pushes east only");
    CHECK(!gt_passage(4, 24, 20, NAV_EAST, 162), "no passage on a floor whose handler was not read");
}

/* The original step 0x4726E3 reads the wall bit of the cell it leaves and nothing else (tools/unicorn/sk_gates.py). */
static void test_one_sided_walls(void) {
    build(2, 4);
    at(3, 4)->walls |= k_bit[NAV_WEST];
    CHECK(route_edge(&g_floor, 2, 4, NAV_EAST, NULL) == ROUTE_EDGE_OPEN, "the side left open lets the party out");
    CHECK(route_edge(&g_floor, 3, 4, NAV_WEST, NULL) == ROUTE_EDGE_BLOCKED, "the walled side keeps it from coming back");
    route_goals_t target;
    goal_at(&target, 3, 4);
    CHECK(route_find_goals(&g_floor, 2, 4, &target, NULL, &g_work.scratch, &g_work.route), "a one-way step is a route forwards");
    goal_at(&target, 2, 4);
    g_floor.x = 3;
    CHECK(!route_find_goals(&g_floor, 3, 4, &target, NULL, &g_work.scratch, &g_work.route), "and no step back through the wall");
}

static void test_pushed_wall_is_a_passage(void) {
    route_goals_t target;
    build(2, 4);
    CHECK(route_edge(&g_floor, 10, 4, NAV_SOUTH, NULL) == ROUTE_EDGE_PASSAGE &&
              route_edge(&g_floor, 10, 5, NAV_NORTH, NULL) == ROUTE_EDGE_PASSAGE,
          "both sides of the pushed wall are walked through");
    CHECK(route_edge(&g_floor, 10, 4, NAV_EAST, NULL) == ROUTE_EDGE_BLOCKED, "its other walls stay walls");
    goal_at(&target, 20, 5);
    CHECK(route_find_goals(&g_floor, 2, 4, &target, NULL, &g_work.scratch, &g_work.route) && g_work.route.passages == 1 &&
              (g_work.route.flags & ROUTE_STEP_PASSAGE),
          "the carrier's row is reached through it (%d passages)", g_work.route.passages);
    g_floor.level = 3;
    CHECK(!route_find_goals(&g_floor, 2, 4, &target, NULL, &g_work.scratch, &g_work.route), "not on a floor where it is not proven");
}

static void test_runecaster_chain(void) {
    route_goals_t target;
    gt_plan_t plan;
    build(2, 4);
    goal_at(&target, 3, 19);
    const nav_snapshot_t before = g_floor;
    CHECK(!route_find_goals(&g_floor, 2, 4, &target, NULL, &g_work.scratch, &g_work.route), "no route before any action");

    /* Without the key, from the party's corridor: its carrier, through the pushed wall. */
    CHECK(gt_plan(&g_work, &g_floor, &target, NULL, &plan) && plan.action == GT_ACTION_TAKE_ITEM && plan.item == 158,
          "take the key from its carrier first (action %d)", plan.action);
    CHECK(stands_on(&plan, 20, 5, NAV_EAST) && stands_on(&plan, 22, 5, NAV_WEST), "beside the carrier's cell");
    CHECK(plan.marker_x == 21 && plan.marker_y == 5, "the marker is the carrier's cell");
    CHECK(!memcmp(&before, &g_floor, sizeof g_floor), "planning writes nothing to the snapshot");

    /* The key held, in the carrier's row: use it on the lock, back through the pushed wall. */
    uint8_t has[256] = { 0 };
    has[158] = 1;
    g_floor.x = 12;
    g_floor.y = 5;
    CHECK(gt_plan(&g_work, &g_floor, &target, has, &plan) && plan.action == GT_ACTION_USE_KEY && plan.gate == 0,
          "use the key (action %d gate %d)", plan.action, plan.gate);
    CHECK(stands_on(&plan, 6, 19, NAV_SOUTH), "at the lock, facing south");

    /* The lock opened: the target is reachable and no action is asked. */
    build(2, 4);
    open_wall(4, 19, NAV_EAST);
    CHECK(!gt_plan(&g_work, &g_floor, &target, has, &plan) && plan.action == GT_ACTION_NONE, "nothing to do once it is open");
    CHECK(route_find_goals(&g_floor, 2, 4, &target, NULL, &g_work.scratch, &g_work.route), "and there is a route");
}

/* level09's (floor 12) shape in miniature: the party's corridor (21..25, 27) and (24, 16..27), the ice wall west of (21, 27) with the
 * hammer's chest behind it at (20, 27), and the hammer's wall north of (24, 16) before the target's corridor (24, 10..15). */
static void build_ice(void) {
    blank(12, 32, 32);
    run(21, 27, NAV_EAST, 4);
    run(24, 16, NAV_SOUTH, 11);
    run(18, 27, NAV_EAST, 2);
    run(24, 10, NAV_SOUTH, 5);
    g_floor.x = 25;
    g_floor.y = 27;
}

static void test_ice_chain(void) {
    route_goals_t target;
    gt_plan_t plan;
    uint8_t has[256] = { 0 };
    build_ice();
    goal_at(&target, 24, 12);
    CHECK(gt_plan(&g_work, &g_floor, &target, has, &plan) && plan.action == GT_ACTION_STRIKE && plan.gate == 1 && plan.item == 0,
          "strike the ice wall first: the hammer is behind it (action %d gate %d)", plan.action, plan.gate);
    CHECK(stands_on(&plan, 21, 27, NAV_WEST) && plan.marker_x == 20 && plan.marker_y == 27, "at the ice wall, facing west");

    open_wall(21, 27, NAV_WEST);
    CHECK(gt_plan(&g_work, &g_floor, &target, has, &plan) && plan.action == GT_ACTION_TAKE_ITEM && plan.item == 71 &&
              plan.source == GT_SOURCE_CHEST && plan.gate == 2,
          "the ice broken: take the hammer from its chest (action %d item %d)", plan.action, plan.item);
    CHECK(stands_on(&plan, 21, 27, NAV_WEST) && plan.marker_x == 20 && plan.marker_y == 27, "beside the chest");

    has[71] = 1;
    CHECK(gt_plan(&g_work, &g_floor, &target, has, &plan) && plan.action == GT_ACTION_STRIKE && plan.gate == 2 && plan.item == 71,
          "the hammer held: strike its wall with it (action %d gate %d)", plan.action, plan.gate);
    CHECK(stands_on(&plan, 24, 16, NAV_NORTH), "facing north at (24, 16)");

    build_ice();
    CHECK(gt_plan(&g_work, &g_floor, &target, has, &plan) && plan.action == GT_ACTION_STRIKE && plan.gate == 2,
          "a hammer already held: the ice wall, though nearer, is not asked for (gate %d)", plan.gate);

    open_wall(24, 16, NAV_NORTH);
    CHECK(!gt_plan(&g_work, &g_floor, &target, has, &plan) && plan.action == GT_ACTION_NONE, "nothing to do once it is open");

    build_ice();
    g_floor.level = 11;
    CHECK(!gt_plan(&g_work, &g_floor, &target, has, &plan), "the walls belong to their own floor");
}

/* level13b in miniature: the party's row (10..14, 8) with the ankh warp at (14, 8) facing north, which puts it at (3, 11)
 * in a region that leads to the crescent portal at (8, 5). */
static void build_tower(void) {
    blank(18, 20, 20);
    run(10, 8, NAV_EAST, 4);
    run(1, 11, NAV_EAST, 4);
    run(3, 5, NAV_SOUTH, 6);
    run(3, 5, NAV_EAST, 5);
    g_floor.x = 10;
    g_floor.y = 8;
}

static void test_tower_warps(void) {
    route_goals_t target;
    gt_plan_t plan;
    uint8_t has[256] = { 0 };
    build_tower();
    goal_at(&target, 1, 11);
    CHECK(!gt_plan(&g_work, &g_floor, &target, has, &plan), "without the ankh no warp is offered, and no source is invented for it");
    has[232] = 1;
    CHECK(gt_plan(&g_work, &g_floor, &target, has, &plan) && plan.action == GT_ACTION_WARP && plan.warp == 0 && plan.item == 232,
          "with the ankh: walk into the warp (action %d warp %d)", plan.action, plan.warp);
    CHECK(stands_on(&plan, 14, 8, NAV_NORTH) && plan.marker_x == 14 && plan.marker_y == 7, "at (14, 8) facing north");

    CHECK(!gt_plan_floor(&g_work, &g_floor, 19, has, &plan), "the crescent portal needs the crescent");
    has[234] = 1;
    CHECK(gt_plan_floor(&g_work, &g_floor, 19, has, &plan) && plan.action == GT_ACTION_WARP && plan.warp == 0,
          "up to level13c: first the ankh warp to the portal's region (action %d warp %d)", plan.action, plan.warp);
    g_floor.x = 3;
    g_floor.y = 11;
    CHECK(gt_plan_floor(&g_work, &g_floor, 19, has, &plan) && plan.action == GT_ACTION_WARP && plan.warp == 6 && plan.item == 234 &&
              stands_on(&plan, 8, 5, NAV_SOUTH),
          "then the portal at (8, 5) facing south (warp %d)", plan.warp);
    CHECK(!gt_plan_floor(&g_work, &g_floor, 17, has, &plan), "down to level13a needs the cross");

    /* A closet: pushed, then stepped into, with nothing carried. */
    blank(18, 20, 20);
    run(5, 4, NAV_SOUTH, 2);
    run(6, 2, NAV_EAST, 2);
    g_floor.x = 5;
    g_floor.y = 6;
    goal_at(&target, 6, 2);
    CHECK(gt_plan(&g_work, &g_floor, &target, NULL, &plan) && plan.action == GT_ACTION_WARP && plan.warp == 2 && plan.item == 0 &&
              stands_on(&plan, 5, 4, NAV_WEST),
          "the closet at (5, 4) facing west puts the party at (7, 2) (action %d warp %d)", plan.action, plan.warp);
}

static void test_palace_tower_progression(void) {
    uint8_t has[256] = { 0 };
    gt_plan_t plan;
    blank(16, 35, 42);
    run(14, 5, NAV_EAST, 6);
    g_floor.x = 14;
    g_floor.y = 5;
    at(14, 5)->code = 432;
    at(14, 5)->north_side = 31;
    at(20, 5)->code = 433;
    at(20, 5)->north_side = 32;
    CHECK(gt_plan_palace(&g_work, &g_floor, has, GT_PALACE_SYMBOLS, 1, &plan) &&
              plan.action == GT_ACTION_TAKE_PALACE_SYMBOL && plan.item == 239 && stands_on(&plan, 14, 5, NAV_NORTH),
          "the west frame supplies Yin");
    has[239] = 1;
    at(14, 5)->north_side = 30;
    CHECK(gt_plan_palace(&g_work, &g_floor, has, GT_PALACE_SYMBOLS, 1, &plan) &&
              plan.action == GT_ACTION_PLACE_PALACE_SYMBOL && plan.item == 239 && stands_on(&plan, 20, 5, NAV_NORTH),
          "the held symbol belongs in the east frame");
    at(20, 5)->north_side = 33;
    CHECK(gt_palace_symbol_done(&g_floor) && !gt_plan_palace(&g_work, &g_floor, has, GT_PALACE_SYMBOLS, 1, &plan),
          "the joined frame completes this action even after its item leaves the hand");

    run(17, 17, NAV_SOUTH, 1);
    g_floor.x = 17;
    g_floor.y = 17;
    CHECK(gt_plan_palace(&g_work, &g_floor, has, GT_PALACE_MARIF, 1, &plan) &&
              plan.action == GT_ACTION_SHRINK_MARIF && stands_on(&plan, 17, 17, NAV_SOUTH), "aim the rune at the Marif pedestal");

    run(19, 29, NAV_EAST, 2);
    g_floor.x = 19;
    g_floor.y = 29;
    at(20, 29)->code = 424;
    CHECK(gt_plan_palace(&g_work, &g_floor, has, GT_PALACE_TOWER, 1, &plan) && plan.action == GT_ACTION_OPEN_TOWER &&
              stands_on(&plan, 19, 29, NAV_EAST), "cast into the cold passage while the door is hidden");
    CHECK(gt_plan_floor(&g_work, &g_floor, 17, has, &plan) && plan.action == GT_ACTION_OPEN_TOWER &&
              stands_on(&plan, 19, 29, NAV_EAST), "stairway routing asks to reveal the door before crossing it");
    at(20, 29)->lock = 2;
    CHECK(gt_plan_palace(&g_work, &g_floor, has, GT_PALACE_TOWER, 1, &plan) && plan.action == GT_ACTION_TOWER_STAIRS &&
              stands_on(&plan, 20, 29, NAV_EAST) && gt_warp_arrives(16, 17, 13, 19), "the exposed door leads to the real stairs");

    blank(17, 25, 21);
    run(13, 18, NAV_SOUTH, 1);
    g_floor.x = 13;
    g_floor.y = 19;
    at(13, 18)->code = 472;
    at(13, 18)->lock = 2;
    at(13, 18)->auxiliary = -1;
    CHECK(gt_plan_palace(&g_work, &g_floor, has, GT_PALACE_GATEKEEPER, 0, &plan) &&
              plan.action == GT_ACTION_FIND_ORB && plan.item == 178, "the gatekeeper first asks for a missing orb");
    has[178] = has[179] = has[181] = has[182] = has[183] = has[184] = has[185] = 1;
    CHECK(gt_plan_palace(&g_work, &g_floor, has, GT_PALACE_GATEKEEPER, 0, &plan) && plan.action == GT_ACTION_GATEKEEPER_NO,
          "answer the first question once all seven orbs are held");
    at(13, 18)->lock = 3;
    CHECK(gt_plan_palace(&g_work, &g_floor, has, GT_PALACE_GATEKEEPER, 0, &plan) && plan.action == GT_ACTION_GATEKEEPER_YES,
          "answer the second question after the first");
    at(13, 18)->lock = 1;
    at(13, 18)->auxiliary = 1;
    CHECK(gt_palace_gatekeeper_done(&g_floor) && !gt_plan_palace(&g_work, &g_floor, has, GT_PALACE_GATEKEEPER, 0, &plan),
          "the unlocked door persists across a prompt reset");
}

static void test_no_proven_action(void) {
    route_goals_t target;
    gt_plan_t plan;
    build(2, 4);
    run(24, 24, NAV_SOUTH, 1);
    goal_at(&target, 24, 24);
    CHECK(!gt_plan(&g_work, &g_floor, &target, NULL, &plan) && plan.action == GT_ACTION_NONE,
          "a region no gate opens gets no invented action");
    char why[256];
    gt_diagnose(&g_work, &g_floor, &target, why, sizeof why);
    CHECK(strstr(why, "regions") && strstr(why, "no proven action"), "the diagnostic names what it found: %s", why);

    build(2, 4);
    g_floor.level = 3;
    goal_at(&target, 3, 19);
    CHECK(!gt_plan(&g_work, &g_floor, &target, NULL, &plan), "gates belong to their own floor");
}

static void test_timed_palace_route(void) {
    gt_plan_t plan;
    uint8_t has[256] = { 0 };
    blank(13, 27, 40);
    run(24, 9, NAV_SOUTH, 4);
    open_wall(24, 13, NAV_EAST);
    run(13, 16, NAV_SOUTH, 1);
    at(13, 17)->code = 392;
    at(13, 17)->lock = -1;
    at(13, 17)->walls |= 0x88;
    g_floor.x = 24;
    g_floor.y = 9;
    CHECK(gt_plan_pits(&g_work, &g_floor, 16, has, &plan) && plan.action == GT_ACTION_WAIT_PORTCULLIS &&
              stands_on(&plan, 24, 9, NAV_SOUTH), "the route waits on the near side of a moving gate");
    g_floor.portcullis[NAV_PORTCULLIS_EAGLE] = NAV_PORTCULLIS_OPENING;
    g_floor.direction = NAV_NORTH;
    CHECK(gt_plan_pits(&g_work, &g_floor, 16, has, &plan) && plan.action == GT_ACTION_WAIT_PORTCULLIS,
          "face the gate before the crossing instruction appears");
    g_floor.direction = NAV_SOUTH;
    CHECK(gt_plan_pits(&g_work, &g_floor, 16, has, &plan) && plan.action == GT_ACTION_CROSS_PORTCULLIS,
          "the same route prompts the step during the safe opening");
    g_floor.y = 10;
    CHECK(gt_plan_pits(&g_work, &g_floor, 16, has, &plan) && plan.action == GT_ACTION_TAKE_PALACE_KEY,
          "once across, guide directly to the sturdy key");
}

static void test_campaign_actions(void) {
    static route_doors_t doors;
    gt_plan_t plan;
    route_goals_t target;
    uint8_t has[256] = { 0 };
    blank(12, 37, 36);
    run(31, 1, NAV_SOUTH, 10);
    run(31, 12, NAV_SOUTH, 1);
    g_floor.x = 31;
    g_floor.y = 3;
    goal_at(&target, 31, 12);
    CHECK(gt_plan(&g_work, &g_floor, &target, has, &plan) && plan.action == GT_ACTION_DEFEAT_ICE_QUEEN &&
              stands_on(&plan, 31, 4, NAV_NORTH), "the closed exit points at the Ice Queen, whose death opens it");
    open_wall(31, 11, NAV_SOUTH);
    CHECK(!gt_plan(&g_work, &g_floor, &target, has, &plan), "the stairway takes over when both sides open");

    blank(9, 31, 34);
    run(26, 10, NAV_EAST, 2);
    run(26, 10, NAV_SOUTH, 10);
    g_floor.x = 26;
    g_floor.y = 10;
    CHECK(gt_plan_floor(&g_work, &g_floor, 11, has, &plan) && plan.action == GT_ACTION_TAKE_ITEM && plan.item == 137 &&
              plan.marker_x == 26 && plan.marker_y == 20, "collect a primrose first");
    has[137] = 1;
    CHECK(gt_plan_floor(&g_work, &g_floor, 11, has, &plan) && plan.action == GT_ACTION_DROP_PRIMROSE &&
              stands_on(&plan, 27, 10, NAV_EAST), "place the held primrose at the hidden entrance");
    open_wall(28, 10, NAV_EAST);
    has[137] = 0;
    CHECK(gt_plan_floor(&g_work, &g_floor, 11, has, &plan) && plan.action == GT_ACTION_WARP &&
              stands_on(&plan, 28, 10, NAV_EAST), "enter after the real wall opens");

    blank(11, 41, 35);
    run(32, 3, NAV_SOUTH, 8);
    run(10, 11, NAV_EAST, 22);
    open_wall(32, 3, NAV_WEST);
    g_floor.x = 32;
    g_floor.y = 3;
    CHECK(gt_plan_faerie(&g_work, &g_floor, has, &plan) && plan.action == GT_ACTION_TAKE_DAISY_CHAIN,
          "take the daisy chain before asking for the clover");
    has[129] = 1;
    CHECK(gt_plan_faerie(&g_work, &g_floor, has, &plan) && plan.action == GT_ACTION_TRADE_FOR_CLOVER &&
              stands_on(&plan, 32, 3, NAV_WEST), "take the chain to Sweetie");
    has[140] = 1;
    CHECK(!gt_plan_faerie(&g_work, &g_floor, has, &plan), "the clover in inventory releases the route to Yoth's Orb");

    blank(14, 24, 39);
    run(9, 11, NAV_EAST, 8);
    g_floor.x = 9;
    g_floor.y = 11;
    CHECK(gt_plan_pits(&g_work, &g_floor, 14, has, &plan) && plan.action == GT_ACTION_CLIMB_LADDER &&
              stands_on(&plan, 16, 11, NAV_EAST), "the lower west region leads to the ladder");
    blank(13, 27, 40);
    run(17, 11, NAV_EAST, 2);
    run(19, 11, NAV_NORTH, 3);
    g_floor.x = 17;
    g_floor.y = 11;
    CHECK(gt_plan_pits(&g_work, &g_floor, 14, has, &plan) && plan.action == GT_ACTION_FALL_PLATE &&
              stands_on(&plan, 19, 8, NAV_WEST), "the upper region leads to the pressure plate");

    blank(13, 27, 40);
    run(13, 17, NAV_SOUTH, 2);
    run(13, 16, NAV_NORTH, 1);
    at(13, 17)->walls |= 0x80;
    at(13, 17)->code = 392;
    at(13, 17)->lock = -1;
    g_floor.x = 13;
    g_floor.y = 19;
    has[173] = 1;
    CHECK(gt_plan_pits(&g_work, &g_floor, 16, has, &plan) && plan.action == GT_ACTION_USE_KEY,
          "the palace lock requires its key in ordinary play");
    route_doors_reset(&doors);
    doors.unlock = 1;
    g_work.doors = &doors;
    CHECK(gt_plan_pits(&g_work, &g_floor, 16, has, &plan) && plan.action == GT_ACTION_WARP,
          "Unlock All Doors can authorize this door but the portal is still a separate step");
    g_work.doors = NULL;
    at(13, 17)->lock = 1;
    CHECK(gt_plan_pits(&g_work, &g_floor, 16, has, &plan) && plan.action == GT_ACTION_WARP,
          "the normal portal route is recalculated once the lock is open");

    static const int doors_at[2][4] = { { 19, 20, 375, 376 }, { 16, 5, 373, 374 } };
    for (int i = 0; i < 2; i++) {
        const int x = doors_at[i][0], y = doors_at[i][1];
        blank(13, 27, 40);
        run(x, y, NAV_EAST, 1);
        at(x, y)->walls |= 0x11;
        at(x + 1, y)->walls |= 0x22;
        at(x, y)->code = doors_at[i][2];
        at(x + 1, y)->code = doors_at[i][3];
        at(x, y)->lock = at(x + 1, y)->lock = -1;
        CHECK(route_edge(&g_floor, x, y, NAV_EAST, NULL) == ROUTE_EDGE_BLOCKED &&
                  route_edge(&g_floor, x + 1, y, NAV_WEST, NULL) == ROUTE_EDGE_BLOCKED,
              "a locked Wolf or Eagle door blocks its two sides in ordinary play");
        CHECK(route_edge(&g_floor, x, y, NAV_EAST, &doors) == ROUTE_EDGE_DOOR,
              "the recognized cheat side permits the door independently of ordinary routing");
        at(x, y)->lock = at(x + 1, y)->lock = 1;
        CHECK(route_edge(&g_floor, x, y, NAV_EAST, NULL) == ROUTE_EDGE_DOOR &&
                  route_edge(&g_floor, x + 1, y, NAV_WEST, NULL) == ROUTE_EDGE_DOOR,
              "after turning the matching key the ordinary route uses both sides");
    }
}

int main(void) {
    test_tables();
    test_one_sided_walls();
    test_pushed_wall_is_a_passage();
    test_runecaster_chain();
    test_ice_chain();
    test_tower_warps();
    test_campaign_actions();
    test_timed_palace_route();
    test_palace_tower_progression();
    test_no_proven_action();
    printf("gates: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
