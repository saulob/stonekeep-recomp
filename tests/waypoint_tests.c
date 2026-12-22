/* The objective's waypoint, routes and the Map & Objectives panel, headless: breadth-first routes through walls, doors that
 * open and doors that may be locked, scripted cells and the fog of war, goals beside an object, when a route is searched
 * again, the floor a waypoint belongs to, the settings, the markers on the compass and the rotating minimap, and the panel's
 * keys, pad and pointer, none of which places a waypoint. With STONEKEEP_SCENE_CAPTURES the routes run over level01a as the
 * Alt+F8 captures hold it. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "compass_policy.h"
#include "minimap.h"
#include "nav_dump.h"
#include "navigation.h"
#include "route.h"
#include "settings_menu.h"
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

#define CX 200.0f
#define CY 800.0f
#define RADIUS 135.0f

static int near(float a, float b, float eps) { return fabsf(a - b) <= eps; }

static const uint8_t k_bit[4] = { 0x08, 0x02, 0x04, 0x01 };
static const int k_dx[4] = { 0, -1, 0, 1 }, k_dy[4] = { -1, 0, 1, 0 };

/* ---- floors of our own */

static nav_cell_t* at(nav_snapshot_t* s, int x, int y) { return &s->cells[y * s->width + x]; }

static void blank(nav_snapshot_t* s, int w, int h, int level) {
    memset(s, 0, sizeof *s);
    s->valid = 1;
    s->width = w;
    s->height = h;
    s->level = level;
    s->map_serial = 1000u + (uint32_t)level;
    s->cells_serial = 1;
    for (int i = 0; i < w * h; i++) s->cells[i].flags = NAV_CELL_VOID;
}

/* Open floor from (x0, y0) to (x1, y1), walled around. */
static void room(nav_snapshot_t* s, int x0, int y0, int x1, int y1, int visited) {
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            nav_cell_t* c = at(s, x, y);
            c->flags = visited ? NAV_CELL_VISITED : 0;
            c->walls = 0;
            if (y == y0) c->walls |= k_bit[NAV_NORTH];
            if (y == y1) c->walls |= k_bit[NAV_SOUTH];
            if (x == x0) c->walls |= k_bit[NAV_WEST];
            if (x == x1) c->walls |= k_bit[NAV_EAST];
        }
}

static void side(nav_snapshot_t* s, int x, int y, int d, uint8_t bits) {
    at(s, x, y)->walls = (uint8_t)((at(s, x, y)->walls & ~(k_bit[d] | k_bit[d] << 4)) | bits);
}

/* Both sides of an edge: 0 open, 1 wall, 2 closed door, 3 open door. */
static void edge(nav_snapshot_t* s, int x, int y, int d, int kind) {
    const uint8_t mine = kind == 0 ? 0 : kind == 1 ? k_bit[d] : kind == 2 ? (uint8_t)(k_bit[d] | k_bit[d] << 4) : (uint8_t)(k_bit[d] << 4);
    const int o = (d + 2) & 3;
    const uint8_t theirs = kind == 0 ? 0 : kind == 1 ? k_bit[o] : kind == 2 ? (uint8_t)(k_bit[o] | k_bit[o] << 4) : (uint8_t)(k_bit[o] << 4);
    side(s, x, y, d, mine);
    side(s, x + k_dx[d], y + k_dy[d], o, theirs);
    s->cells_serial++;
}

static void place(nav_snapshot_t* s, int x, int y, int direction) {
    s->x = x;
    s->y = y;
    s->direction = direction;
    s->heading = (float)cp_direction_heading(direction);
}

/* Every step of the route is between neighbours, through neither wall, into open cells inside the maze. */
static int route_legal(const nav_snapshot_t* s, const route_t* r) {
    for (int i = 1; i < r->count; i++) {
        int d = -1;
        for (int k = 0; k < 4; k++)
            if (r->x[i - 1] + k_dx[k] == r->x[i] && r->y[i - 1] + k_dy[k] == r->y[i]) d = k;
        if (d < 0) return 0;
        const nav_cell_t* a = nav_cell(s, r->x[i - 1], r->y[i - 1]);
        const nav_cell_t* b = nav_cell(s, r->x[i], r->y[i]);
        if (!a || !b || !nav_cell_open(*b) || nav_edge(a->walls, d) == NAV_EDGE_WALL || nav_edge(b->walls, (d + 2) & 3) == NAV_EDGE_WALL)
            return 0;
    }
    return 1;
}

static route_t g_route;
static route_scratch_t g_scratch;
static route_doors_t g_doors;
static wp_state_t g_wp;

static int find(const nav_snapshot_t* s, int tx, int ty, int reveal, const route_doors_t* doors) {
    return route_find(s, s->x, s->y, tx, ty, reveal, doors, &g_scratch, &g_route);
}

/* A 12 x 7 floor: a corridor along y = 1 from x = 1 to 10 and another along y = 5, joined at x = 1 and x = 10; a closed door
 * across the top corridor at x = 5 | 6. The bottom loop is the long way round. */
static void loop_floor(nav_snapshot_t* s, int visited) {
    blank(s, 12, 7, 4);
    room(s, 1, 1, 10, 1, visited);
    room(s, 1, 5, 10, 5, visited);
    room(s, 1, 2, 1, 4, visited);
    room(s, 10, 2, 10, 4, visited);
    edge(s, 1, 1, NAV_SOUTH, 0);
    edge(s, 1, 4, NAV_SOUTH, 0);
    edge(s, 10, 1, NAV_SOUTH, 0);
    edge(s, 10, 4, NAV_SOUTH, 0);
    edge(s, 5, 1, NAV_EAST, 2);
    place(s, 2, 1, NAV_EAST);
}

static void test_routes(void) {
    static nav_snapshot_t s;
    blank(&s, 8, 3, 1);
    room(&s, 1, 1, 6, 1, 1);
    place(&s, 1, 1, NAV_EAST);
    CHECK(find(&s, 6, 1, 0, NULL) && g_route.steps == 5 && g_route.count == 6 && g_route.tier == 1 && !g_route.flags,
          "a straight corridor: five steps, tier 1 (%d, %d)", g_route.steps, g_route.tier);
    CHECK(g_route.x[0] == 1 && g_route.y[0] == 1 && g_route.x[5] == 6 && route_legal(&s, &g_route),
          "it starts where the party stands and ends on the target");
    edge(&s, 3, 1, NAV_EAST, 1);
    CHECK(!find(&s, 6, 1, 0, NULL) && !g_route.found && g_route.steps == 0, "a wall across it: no route");

    /* An L: turns cost nothing, only cells moved through count. */
    blank(&s, 6, 6, 1);
    room(&s, 1, 1, 4, 1, 1);
    room(&s, 4, 2, 4, 4, 1);
    edge(&s, 4, 1, NAV_SOUTH, 0);
    place(&s, 1, 1, NAV_NORTH);
    CHECK(find(&s, 4, 4, 0, NULL) && g_route.steps == 6 && route_legal(&s, &g_route), "around a corner: six steps (%d)",
          g_route.steps);
    CHECK(g_route.x[3] == 4 && g_route.y[3] == 1 && g_route.x[4] == 4 && g_route.y[4] == 2,
          "the route turns in the corner cell, never across it");

    /* One side walled, the other not: the step reads only the cell it leaves (0x4726E3). */
    blank(&s, 5, 3, 1);
    room(&s, 1, 1, 3, 1, 1);
    place(&s, 1, 1, NAV_EAST);
    side(&s, 2, 1, NAV_WEST, k_bit[NAV_WEST]);
    CHECK(find(&s, 3, 1, 0, NULL) && g_route.steps == 2, "a wall only on the far side does not stop the step");
    CHECK(route_edge(&s, 2, 1, NAV_WEST, NULL) == ROUTE_EDGE_BLOCKED, "but there is no step back");
    side(&s, 2, 1, NAV_WEST, 0);
    side(&s, 1, 1, NAV_EAST, k_bit[NAV_EAST]);
    CHECK(!find(&s, 3, 1, 0, NULL), "and on the near side");
    side(&s, 1, 1, NAV_EAST, 0);
    CHECK(find(&s, 3, 1, 0, NULL) && g_route.steps == 2, "both open: through");

    /* No wall but nothing to stand on: void and pillars. */
    blank(&s, 5, 3, 1);
    room(&s, 1, 1, 3, 1, 1);
    place(&s, 1, 1, NAV_EAST);
    side(&s, 1, 1, NAV_NORTH, 0);
    CHECK(route_edge(&s, 1, 1, NAV_NORTH, NULL) == ROUTE_EDGE_BLOCKED, "an open side into the void is no step");
    at(&s, 2, 1)->walls = 0x0F;
    CHECK(!nav_cell_open(*at(&s, 2, 1)) && !find(&s, 3, 1, 0, NULL), "a pillar is never entered");
    CHECK(route_edge(&s, 0, 0, NAV_EAST, NULL) == ROUTE_EDGE_BLOCKED && route_edge(&s, -1, 4, NAV_EAST, NULL) == ROUTE_EDGE_BLOCKED,
          "outside the grid: nothing");
}

static void test_doors(void) {
    static nav_snapshot_t s;
    loop_floor(&s, 1);
    route_doors_reset(&g_doors);
    route_doors_observe(&g_doors, &s);
    CHECK(route_edge(&s, 5, 1, NAV_EAST, &g_doors) == ROUTE_EDGE_DOOR,
          "a closed door with no cell script on either side opens for the party (SK.EXE's door probes)");
    CHECK(find(&s, 9, 1, 0, &g_doors) && g_route.tier == 1 && !g_route.doors && route_legal(&s, &g_route),
          "an open way round is still preferred to opening a door (%d steps)", g_route.steps);
    const int around = g_route.steps;
    CHECK(around == 1 + 4 + 9 + 4 + 1, "round the loop (%d)", around);

    edge(&s, 5, 1, NAV_EAST, 3);
    CHECK(route_doors_observe(&g_doors, &s), "the door is seen open");
    CHECK(find(&s, 9, 1, 0, &g_doors) && g_route.steps == 7 && g_route.tier == 1 && !g_route.doors,
          "an open door is an open passage (%d steps)", g_route.steps);

    edge(&s, 5, 1, NAV_EAST, 2);
    CHECK(!route_doors_observe(&g_doors, &s), "closing it adds nothing");
    edge(&s, 1, 4, NAV_SOUTH, 1);
    CHECK(find(&s, 9, 1, 0, &g_doors) && g_route.steps == 7 && g_route.tier == 2 && g_route.doors == 1 &&
              (g_route.flags & ROUTE_STEP_DOOR) && (g_route.step[4] & ROUTE_STEP_DOOR) && !g_route.locked,
          "the way round walled off: through the door, marked as a door to open");
    CHECK(find(&s, 9, 1, 0, NULL) && g_route.tier == 2 && g_route.doors == 1, "a plain door opens without having been seen open");

    /* A door on a scripted cell: SK.EXE refused such doors in the probes, so it is conditional until seen open. */
    at(&s, 6, 1)->code = 415;
    CHECK(route_edge(&s, 5, 1, NAV_EAST, NULL) == ROUTE_EDGE_LOCKED, "a closed door beside a cell script may be locked");
    CHECK(find(&s, 9, 1, 0, NULL) && g_route.tier == 3 && g_route.locked == 1 && (g_route.flags & ROUTE_STEP_LOCKED),
          "the last tier goes through it, flagged as possibly locked");
    CHECK(route_edge(&s, 5, 1, NAV_EAST, &g_doors) == ROUTE_EDGE_DOOR && find(&s, 9, 1, 0, &g_doors) && g_route.tier == 2 &&
              !g_route.locked,
          "seen open before: a door that opens");
    {
        static route_doors_t other;
        route_doors_reset(&other);
        CHECK(find(&s, 9, 1, 0, &other) && g_route.locked == 1, "the doors of an earlier level are not this one's");
        s.map_serial++;
        CHECK(find(&s, 9, 1, 0, &g_doors) && g_route.locked == 1, "another floor forgets the doors seen");
        s.map_serial--;
        memcpy(&other, &g_doors, sizeof other);
        at(&s, 7, 5)->flags &= (uint8_t)~NAV_CELL_VISITED;
        CHECK(route_doors_observe(&other, &s) && find(&s, 9, 1, 0, &other) && g_route.locked == 1,
              "a save loaded on the same floor (a visited mark cleared) forgets them too");
        at(&s, 7, 5)->flags |= NAV_CELL_VISITED;
        CHECK(!route_doors_observe(&g_doors, &s) && find(&s, 9, 1, 0, &g_doors) && !g_route.locked,
              "marks only added: the doors stay known");
    }
    at(&s, 6, 1)->code = 0;
    side(&s, 5, 1, NAV_EAST, (uint8_t)(k_bit[NAV_EAST] << 4 | k_bit[NAV_EAST]));
    side(&s, 6, 1, NAV_WEST, k_bit[NAV_WEST]);
    CHECK(find(&s, 9, 1, 0, &g_doors) && route_edge(&s, 6, 1, NAV_WEST, &g_doors) == ROUTE_EDGE_BLOCKED,
          "a door marked on the side left is a door, walled on the other side: one way only");
}

static route_goals_t one_goal(const nav_snapshot_t* s, int x, int y, int facing);

/* Unlock All Doors: a door whose party-side cell is a proven lock-word code opens; every other scripted door keeps its tier. */
static void test_unlock_doors(void) {
    static nav_snapshot_t s;
    static route_doors_t doors;
    wp_why_t why;
    loop_floor(&s, 1);
    edge(&s, 1, 4, NAV_SOUTH, 1);
    at(&s, 5, 1)->code = 100;
    at(&s, 6, 1)->code = 101;
    route_doors_reset(&doors);
    route_doors_observe(&doors, &s);
    CHECK(route_edge(&s, 5, 1, NAV_EAST, &doors) == ROUTE_EDGE_LOCKED && find(&s, 9, 1, 0, &doors) && g_route.tier == 3 &&
              g_route.locked == 1 && g_route.unproven == 1 && !g_route.unlocked,
          "off: level01's key door is conditional, maybe locked");
    doors.unlock = 1;
    CHECK(route_edge(&s, 5, 1, NAV_EAST, &doors) == ROUTE_EDGE_DOOR && find(&s, 9, 1, 0, &doors) && g_route.tier == 2 &&
              !g_route.locked && !g_route.unproven && g_route.unlocked == 1 && (g_route.step[4] & ROUTE_STEP_UNLOCKED) &&
              (g_route.step[4] & ROUTE_STEP_DOOR) && !(g_route.flags & ROUTE_STEP_UNPROVEN) && route_legal(&s, &g_route),
          "on: the route through it is confirmed, the door flagged as opened by the cheat (tier %d)", g_route.tier);
    CHECK(route_edge(&s, 6, 1, NAV_WEST, &doors) == ROUTE_EDGE_DOOR, "from the other side its own lock code answers");
    at(&s, 6, 1)->code = 97;
    CHECK(route_edge(&s, 6, 1, NAV_WEST, &doors) == ROUTE_EDGE_LOCKED, "a door that never opens by hand stays maybe locked");
    at(&s, 5, 1)->code = 87;
    CHECK(route_edge(&s, 5, 1, NAV_EAST, &doors) == ROUTE_EDGE_LOCKED && find(&s, 9, 1, 0, &doors) && g_route.locked == 1 &&
              !g_route.unlocked,
          "a story door is not counted as opened");
    at(&s, 5, 1)->code = 0;
    at(&s, 6, 1)->code = 100;
    CHECK(route_edge(&s, 5, 1, NAV_EAST, &doors) == ROUTE_EDGE_LOCKED,
          "a lock code on the far cell is not the one the door routine asks from here");
    CHECK(at(&s, 5, 1)->walls == (uint8_t)(k_bit[NAV_EAST] << 4 | k_bit[NAV_EAST] | k_bit[NAV_NORTH] | k_bit[NAV_SOUTH]),
          "the route only reads the walls");

    at(&s, 5, 1)->code = 100;
    wp_reset(&g_wp);
    route_goals_t g = one_goal(&s, 9, 1, NAV_NORTH);
    wp_aim(&g_wp, &s, &g, 9, 0);
    CHECK(wp_update(&g_wp, &s, &why) == WP_EVENT_SEARCHED && g_wp.route.locked == 1, "off: the waypoint's route may be locked");
    CHECK(wp_update(&g_wp, &s, &why) == 0, "nothing changed");
    wp_set_unlock_doors(&g_wp, 1);
    CHECK(wp_update(&g_wp, &s, &why) == WP_EVENT_SEARCHED && why == WP_WHY_UNLOCK && g_wp.route.unlocked == 1 &&
              !g_wp.route.unproven,
          "turned on during play: searched again at once, now confirmed");
    CHECK(wp_update(&g_wp, &s, &why) == 0 && g_wp.stats.why[WP_WHY_UNLOCK] == 1, "searched once for the change");
    wp_set_unlock_doors(&g_wp, 0);
    CHECK(wp_update(&g_wp, &s, &why) == WP_EVENT_SEARCHED && why == WP_WHY_UNLOCK && g_wp.route.locked == 1 &&
              !g_wp.route.unlocked,
          "turned off: conditional again");
    edge(&s, 5, 1, NAV_EAST, 3);
    CHECK(wp_update(&g_wp, &s, &why) == WP_EVENT_SEARCHED && why == WP_WHY_CELLS && !g_wp.route.locked && !g_wp.route.doors,
          "a door the party really opened is an open passage whatever the setting");
}

static void test_scripted(void) {
    static nav_snapshot_t s;
    loop_floor(&s, 1);
    edge(&s, 5, 1, NAV_EAST, 3);
    at(&s, 7, 1)->code = 411;
    CHECK(find(&s, 9, 1, 0, NULL) && g_route.tier == 1 && !g_route.scripted && g_route.steps == 19,
          "a cell with a behaviour script is avoided while there is another way (%d)", g_route.steps);
    edge(&s, 1, 4, NAV_SOUTH, 1);
    CHECK(find(&s, 9, 1, 0, NULL) && g_route.tier == 2 && g_route.scripted == 1 && (g_route.flags & ROUTE_STEP_SCRIPTED),
          "and crossed, flagged, when there is none");
    CHECK(find(&s, 7, 1, 0, NULL) && g_route.tier == 1, "it can be the target itself");
}

static void test_fog(void) {
    static nav_snapshot_t s;
    loop_floor(&s, 0);
    edge(&s, 5, 1, NAV_EAST, 3);
    for (int x = 1; x <= 4; x++) at(&s, x, 1)->flags |= NAV_CELL_VISITED;
    CHECK(route_cell_known(&s, 4, 1, 0) && !route_cell_known(&s, 6, 1, 0) && route_cell_known(&s, 6, 1, 1),
          "unexplored cells are known only with Reveal Full Map");
    CHECK(!find(&s, 9, 1, 0, NULL), "Reveal off: an unexplored target has no route of known cells");
    for (int x = 6; x <= 9; x++) at(&s, x, 1)->flags |= NAV_CELL_VISITED;
    CHECK(!find(&s, 9, 1, 0, NULL), "nor one behind an unexplored cell");
    at(&s, 5, 1)->flags |= NAV_CELL_VISITED;
    CHECK(find(&s, 9, 1, 0, NULL) && !g_route.unexplored, "explored all the way: a known route");
    at(&s, 5, 1)->flags &= (uint8_t)~NAV_CELL_VISITED;
    CHECK(find(&s, 9, 1, 1, NULL) && g_route.tier == 3 && g_route.unexplored == 1 && (g_route.step[3] & ROUTE_STEP_UNEXPLORED),
          "Reveal on: through the unexplored cell, flagged as such");
    {
        route_goals_t g = { 0 };
        route_goals_add(&g, &s, 9, 1, -1);
        CHECK(route_find_goals(&s, s.x, s.y, &g, NULL, &g_scratch, &g_route) && g_route.unexplored == 1 && g_route.tier == 3,
              "an objective's route may cross the fog, flagged: the drawing shows only what the map shows");
        for (int i = 0; i < g_route.count; i++)
            if (!minimap_cell_shown(&s, g_route.x[i], g_route.y[i], 0))
                CHECK(g_route.step[i] & ROUTE_STEP_UNEXPLORED, "every hidden cell of it is flagged (%d)", i);
    }
    for (int x = 1; x <= 10; x++) at(&s, x, 1)->flags &= (uint8_t)~NAV_CELL_VISITED;
    at(&s, 2, 1)->flags |= NAV_CELL_VISITED;
    for (int y = 1; y <= 5; y++) at(&s, 1, y)->flags |= NAV_CELL_VISITED;
    CHECK(find(&s, 1, 5, 0, NULL) && g_route.tier == 1 && route_legal(&s, &g_route), "explored detour: tier 1");
    for (int i = 0; i < g_route.count; i++)
        CHECK(minimap_cell_look(&s, g_route.x[i], g_route.y[i], 0) == MM_CELL_EXPLORED, "Reveal off: only explored cells (%d)", i);
    {
        nav_snapshot_t copy;
        memcpy(&copy, &s, sizeof s);
        find(&s, 9, 1, 1, NULL);
        route_doors_observe(&g_doors, &s);
        CHECK(!memcmp(&copy, &s, sizeof s), "searching changes nothing in the snapshot (flags, walls, visited marks)");
    }
}

/* Goals: the nearest of several, reached from beside an object, never by stepping into it. */
static void test_goals(void) {
    static nav_snapshot_t s;
    route_goals_t g;
    loop_floor(&s, 1);
    edge(&s, 5, 1, NAV_EAST, 3);
    memset(&g, 0, sizeof g);
    CHECK(route_goals_add(&g, &s, 9, 1, NAV_EAST) && route_goals_add(&g, &s, 1, 5, NAV_SOUTH) && !route_goals_add(&g, &s, 9, 1, NAV_EAST),
          "two stairways, a repeated one ignored");
    CHECK(!route_goals_add(&g, &s, 0, 0, -1) && !route_goals_add(&g, &s, 40, 1, -1), "void and off-grid cells are no goal");
    CHECK(route_find_goals(&s, s.x, s.y, &g, NULL, &g_scratch, &g_route) && g_route.goal == 1 && g_route.steps == 5,
          "the nearer one wins (%d steps to goal %d)", g_route.steps, g_route.goal);
    place(&s, 7, 1, NAV_EAST);
    CHECK(route_find_goals(&s, s.x, s.y, &g, NULL, &g_scratch, &g_route) && g_route.goal == 0 && g_route.steps == 2,
          "from elsewhere the other (%d steps to goal %d)", g_route.steps, g_route.goal);
    place(&s, 2, 1, NAV_EAST);

    /* A chest in the corridor's cell (4, 1): stand at (3, 1) facing east or at (5, 1) facing west. */
    memset(&g, 0, sizeof g);
    CHECK(route_goals_beside(&g, &s, 4, 1) == 2, "two open sides: two places to stand (%d)", g.count);
    for (int i = 0; i < g.count; i++)
        CHECK(!(g.x[i] == 4 && g.y[i] == 1) && g.facing[i] >= 0, "never the object's own cell, always a way to face (%d)", i);
    CHECK(route_find_goals(&s, s.x, s.y, &g, NULL, &g_scratch, &g_route) && g_route.steps == 1 && g_route.x[1] == 3 &&
              g.facing[g_route.goal] == NAV_EAST,
          "one step to stand before it, facing east");
    for (int i = 0; i < g_route.count; i++) CHECK(!(g_route.x[i] == 4 && g_route.y[i] == 1), "the route never enters it (%d)", i);
    edge(&s, 3, 1, NAV_EAST, 1);
    memset(&g, 0, sizeof g);
    route_goals_beside(&g, &s, 4, 1);
    CHECK(g.count == 1 && g.x[0] == 5 && g.facing[0] == NAV_WEST, "a wall between: not faced from that side");
    CHECK(route_find_goals(&s, s.x, s.y, &g, NULL, &g_scratch, &g_route) && g_route.steps == 1 + 4 + 9 + 4 + 5,
          "so the route goes round (%d)", g_route.steps);
    edge(&s, 3, 1, NAV_EAST, 2);
    memset(&g, 0, sizeof g);
    route_goals_beside(&g, &s, 4, 1);
    CHECK(g.count == 2, "a door between: faced through it");
    memset(&g, 0, sizeof g);
    CHECK(!route_find_goals(&s, s.x, s.y, &g, NULL, &g_scratch, &g_route) && !g_route.found, "no goals: no route");
    route_goals_add(&g, &s, 9, 5, -1);
    edge(&s, 10, 4, NAV_SOUTH, 1);
    edge(&s, 1, 4, NAV_SOUTH, 1);
    CHECK(!route_find_goals(&s, s.x, s.y, &g, NULL, &g_scratch, &g_route), "walled off on both sides: no route, never through a wall");
}

static route_goals_t one_goal(const nav_snapshot_t* s, int x, int y, int facing) {
    route_goals_t g;
    memset(&g, 0, sizeof g);
    route_goals_add(&g, s, x, y, facing);
    return g;
}

static void test_waypoint_state(void) {
    static nav_snapshot_t s;
    wp_why_t why;
    loop_floor(&s, 1);
    edge(&s, 5, 1, NAV_EAST, 3);
    wp_reset(&g_wp);
    CHECK(wp_status(&g_wp, &s) == WP_STATUS_NONE && wp_next_turn(&g_wp, &s) == -1, "no objective, no waypoint");
    {
        route_goals_t none;
        memset(&none, 0, sizeof none);
        CHECK(!wp_aim(&g_wp, &s, &none, 0, 0) && !g_wp.target.set, "no goal cells: nothing to aim at");
    }
    route_goals_t g = one_goal(&s, 9, 1, NAV_NORTH);
    CHECK(wp_aim(&g_wp, &s, &g, 9, 0) && g_wp.target.set && g_wp.target.level == 4 && g_wp.target.x == 9 && g_wp.target.y == 0,
          "aimed by the objective: goal (9, 1), marker on the object beyond it");
    CHECK(!wp_aim(&g_wp, &s, &g, 9, 0), "the same goal again changes nothing");
    CHECK(wp_update(&g_wp, &s, &why) == WP_EVENT_SEARCHED && why == WP_WHY_TARGET && wp_status(&g_wp, &s) == WP_STATUS_ROUTE,
          "a new goal: searched");
    CHECK(g_wp.route.steps == 7, "seven steps through the open door (%d)", g_wp.route.steps);
    for (int i = 0; i < 100; i++) CHECK(wp_update(&g_wp, &s, &why) == 0, "nothing changed: not searched again (%d)", i);
    CHECK(g_wp.stats.searches == 1, "one search for a hundred frames");
    CHECK(wp_next_turn(&g_wp, &s) == 0, "facing east, the first step east: ahead");
    s.direction = NAV_NORTH;
    CHECK(wp_next_turn(&g_wp, &s) == 3, "facing north: to the right");
    s.direction = NAV_SOUTH;
    CHECK(wp_next_turn(&g_wp, &s) == 1, "facing south: to the left");
    s.direction = NAV_WEST;
    CHECK(wp_next_turn(&g_wp, &s) == 2, "facing west: behind");
    place(&s, 3, 1, NAV_EAST);
    CHECK(wp_update(&g_wp, &s, &why) == WP_EVENT_SEARCHED && why == WP_WHY_MOVED && g_wp.route.steps == 6 && g_wp.route.x[0] == 3,
          "the party moved: searched from where it stands now");
    s.x = 1;
    s.y = 3;
    CHECK(wp_update(&g_wp, &s, &why) == WP_EVENT_SEARCHED && why == WP_WHY_MOVED && g_wp.route.x[0] == 1 && g_wp.route.y[0] == 3 &&
              g_wp.route.steps == 2 + 8,
          "off the route: a new one from the new cell (%d)", g_wp.route.steps);
    place(&s, 3, 1, NAV_EAST);
    wp_update(&g_wp, &s, &why);
    edge(&s, 5, 1, NAV_EAST, 2);
    CHECK(wp_update(&g_wp, &s, &why) == WP_EVENT_SEARCHED && why == WP_WHY_CELLS && g_wp.route.steps == 2 + 4 + 9 + 4 + 1,
          "the door closed: the way round (%d)", g_wp.route.steps);
    edge(&s, 1, 4, NAV_SOUTH, 1);
    CHECK(wp_update(&g_wp, &s, &why) == WP_EVENT_SEARCHED && g_wp.route.doors == 1 && g_wp.route.steps == 6,
          "and walled off: through the door, which opens");
    edge(&s, 10, 1, NAV_SOUTH, 1);
    edge(&s, 5, 1, NAV_EAST, 1);
    CHECK(wp_update(&g_wp, &s, &why) == WP_EVENT_SEARCHED && wp_status(&g_wp, &s) == WP_STATUS_NO_ROUTE && g_wp.target.set &&
              wp_next_turn(&g_wp, &s) == -1,
          "no way left: no known route, the objective's waypoint stays");
    edge(&s, 5, 1, NAV_EAST, 0);
    CHECK(wp_update(&g_wp, &s, &why) == WP_EVENT_SEARCHED && wp_status(&g_wp, &s) == WP_STATUS_ROUTE, "a way again: found");

    /* Standing on the goal ends nothing: the objective does, from the game's state. */
    place(&s, 8, 1, NAV_EAST);
    wp_update(&g_wp, &s, &why);
    CHECK(g_wp.target.set && g_wp.route.steps == 1 && !wp_arrived(&g_wp, &s), "next to it: one step left");
    place(&s, 9, 1, NAV_EAST);
    CHECK(wp_update(&g_wp, &s, &why) == WP_EVENT_SEARCHED && g_wp.target.set && wp_arrived(&g_wp, &s) &&
              wp_status(&g_wp, &s) == WP_STATUS_ROUTE,
          "on the goal: arrived, the waypoint stays");
    CHECK(wp_next_turn(&g_wp, &s) == 1, "facing east, the goal's north: turn left");
    s.direction = NAV_NORTH;
    CHECK(wp_next_turn(&g_wp, &s) == 0, "facing it: ahead");
    CHECK(wp_clear(&g_wp) && !g_wp.target.set && !wp_clear(&g_wp) && wp_status(&g_wp, &s) == WP_STATUS_NONE,
          "cleared when the objective has no goal here, once");
    CHECK(g_wp.stats.aimed == 1 && g_wp.stats.cleared == 1, "counted (%u aimed, %u cleared)", g_wp.stats.aimed, g_wp.stats.cleared);
    {
        nav_snapshot_t none;
        memset(&none, 0, sizeof none);
        CHECK(!wp_aim(&g_wp, &none, &g, 9, 0) && !g_wp.target.set, "no valid snapshot: nothing");
    }
}

static void test_floors(void) {
    static nav_snapshot_t a, b;
    wp_why_t why;
    loop_floor(&a, 1);
    edge(&a, 5, 1, NAV_EAST, 3);
    memcpy(&b, &a, sizeof a);
    b.level = 7;
    b.map_serial = 5000;
    wp_reset(&g_wp);
    route_goals_t g = one_goal(&a, 9, 1, -1);
    CHECK(wp_aim(&g_wp, &a, &g, 9, 1), "a goal on floor 4");
    wp_update(&g_wp, &a, &why);
    CHECK(wp_update(&g_wp, &b, &why) == 0 && !wp_active(&g_wp, &b) && wp_status(&g_wp, &b) == WP_STATUS_OTHER_FLOOR,
          "another floor of the same size: the coordinates are never read against it");
    CHECK(!g_wp.route.found && wp_next_turn(&g_wp, &b) == -1, "and nothing of the route is kept for it");
    b.level = 4;
    b.width = 13;
    CHECK(!wp_active(&g_wp, &b), "the same level number with another size is another map");
    a.map_serial = 6000;
    CHECK(wp_update(&g_wp, &a, &why) == WP_EVENT_SEARCHED && why == WP_WHY_MAP && wp_status(&g_wp, &a) == WP_STATUS_ROUTE,
          "back on floor 4, or the same floor loaded again: searched afresh");
    a.valid = 0;
    CHECK(wp_update(&g_wp, &a, &why) == 0 && g_wp.target.set, "no valid state (a load, a movie): nothing changes");
}

static void test_settings(void) {
    cp_configure(0, 0, 0);
    cp_configure_waypoints(0, 0);
    cp_configure_objective_text(0);
    CHECK(!cp_waypoints_enabled() && !cp_route_enabled() && !cp_objective_text_enabled(), "all off by default");
    cp_configure_waypoints(1, 0);
    CHECK(cp_waypoints_enabled() && !cp_compass_enabled() && !cp_minimap_enabled() && !cp_objective_text_enabled(),
          "Waypoints alone: the compass, minimap and objective text stay off");
    cp_configure_waypoints(0, 1);
    CHECK(!cp_waypoints_enabled() && cp_route_enabled(), "Show Waypoint Route alone");
    cp_configure_objective_text(1);
    CHECK(cp_objective_text_enabled() && !cp_waypoints_enabled() && cp_route_enabled(), "Show Objective Text changes only itself");
    {
        cp_scene_t play = { 1, 0, 0, 0, 1, 0 };
        cp_configure(0, 0, 0);
        cp_configure_waypoints(0, 0);
        cp_configure_objective_text(0);
        CHECK(cp_hud_allowed(&play), "the Map & Objectives panel follows gameplay alone, every HUD setting off");
        cp_scene_t s = play;
        s.dialogue = 1;
        CHECK(!cp_hud_allowed(&s), "hidden during a dialogue");
        s = play;
        s.dungeon = 0;
        CHECK(!cp_hud_allowed(&s), "during movies, loading and the main menu");
        s = play;
        s.game_menu = 1;
        CHECK(!cp_hud_allowed(&s), "over the game's menus");
        s = play;
        s.settings_menu = 1;
        CHECK(cp_hud_allowed(&s), "under F10: previewed");
    }
    cp_configure(0, 0, 0);
    cp_configure_waypoints(0, 0);
    cp_configure_objective_text(0);
    {
        sm_state_t st = { 0, 0 };
        sm_values_t v;
        sm_row_t rows[SM_ROWS_MAX];
        int n, reveal = -1, waypoints = -1, route = -1, text = -1;
        memset(&v, 0, sizeof v);
        sm_open(&st);
        n = sm_rows(&st, &v, rows, SM_ROWS_MAX);
        for (int i = 0; i < n; i++) {
            if (rows[i].item == SM_REVEAL_MAP) reveal = i;
            if (rows[i].item == SM_WAYPOINTS) waypoints = i;
            if (rows[i].item == SM_WAYPOINT_ROUTE) route = i;
            if (rows[i].item == SM_OBJECTIVE_TEXT) text = i;
        }
        CHECK(n <= SM_ROWS_MAX && reveal >= 0 && reveal < waypoints && waypoints < route && route < text,
              "Gameplay: Reveal Full Map, Enable Waypoints, Show Waypoint Route, Show Objective Text (%d rows)", n);
        CHECK(waypoints >= 0 && !strcmp(rows[waypoints].text, "Enable Waypoints") && !strcmp(rows[waypoints].value, "Off") &&
                  route >= 0 && !strcmp(rows[route].text, "Show Waypoint Route") && !strcmp(rows[route].value, "Off") &&
                  text >= 0 && !strcmp(rows[text].text, "Show Objective Text") && !strcmp(rows[text].value, "Off"),
              "labels, Off by default");
        CHECK(sm_click(&st, &v, SM_WAYPOINTS) == SM_CHANGED && v.waypoints && !v.waypoint_route && !v.objective_text && !v.compass &&
                  !v.minimap && !v.reveal_map,
              "Enable Waypoints changes only itself");
        CHECK(sm_click(&st, &v, SM_WAYPOINT_ROUTE) == SM_CHANGED && v.waypoint_route && v.waypoints && !v.objective_text,
              "Show Waypoint Route only itself");
        CHECK(sm_click(&st, &v, SM_OBJECTIVE_TEXT) == SM_CHANGED && v.objective_text && v.waypoint_route && v.waypoints,
              "Show Objective Text only itself");
        st.cursor = SM_WAYPOINTS;
        CHECK(sm_key(&st, &v, 0x25, 1, 0) == SM_CHANGED && !v.waypoints && v.waypoint_route && v.objective_text,
              "with the keys, the others kept");
    }
}

/* ---- markers: Trespasser's minimap waypoint checks on Stonekeep's cells */

static void test_markers(void) {
    minimap_frame_t f;
    minimap_marker_t m;
    const float reach = RADIUS / (2.0f * RADIUS * MM_ZOOM / MM_VIEW_CELLS);
    minimap_frame(&f, CX, CY, RADIUS, 10.5f, -20.5f, MM_ZOOM);
    minimap_waypoint(&f, 10.5f + reach * 0.4f, -20.5f + reach * 0.3f, &m);
    CHECK(m.inside && m.icon == MM_ICON_DIAMOND, "a waypoint within the circle is shown at its own place");
    CHECK(near(m.x, CX + reach * 0.4f * f.scale, 1e-2f) && near(m.y, CY - reach * 0.3f * f.scale, 1e-2f),
          "relative to the player, north up");
    {
        const float dirs[4][2] = { { 0.0f, 1.0f }, { 1.0f, 0.0f }, { 0.0f, -1.0f }, { -1.0f, 0.0f } };
        const float want[4][2] = { { 0.0f, -1.0f }, { 1.0f, 0.0f }, { 0.0f, 1.0f }, { -1.0f, 0.0f } };
        for (int i = 0; i < 4; i++) {
            minimap_waypoint(&f, 10.5f + dirs[i][0] * reach * 5.0f, -20.5f + dirs[i][1] * reach * 5.0f, &m);
            CHECK(!m.inside && m.icon == MM_ICON_ARROW, "far away (%d): an arrow on the edge", i);
            CHECK(near(m.dir_x, want[i][0], 1e-4f) && near(m.dir_y, want[i][1], 1e-4f), "pointing its way (%d)", i);
            CHECK(near(hypotf(m.x - CX, m.y - CY), RADIUS * MM_EDGE_ANCHOR, 1e-2f) &&
                      hypotf(m.x - CX, m.y - CY) + RADIUS * MM_EDGE_ARROW_K < RADIUS,
                  "on the edge anchor, inside the circle (%d)", i);
        }
    }
    minimap_waypoint(&f, 11.5f, -20.5f, &m);
    CHECK(m.inside && hypotf(m.x - CX, m.y - CY) >= RADIUS * MM_WAYPOINT_CLEAR - 1e-3f && m.dir_x > 0.99f,
          "the next cell: clear of the player marker, in its true direction");
    CHECK(MM_WAYPOINT_CLEAR > MM_PLAYER_K + MM_WAYPOINT_K, "the clearance separates the two markers");

    /* Player-up: the minimap turns, the waypoint turns with it. */
    for (int d = 0; d < 4; d++) {
        const float heading = (float)cp_direction_heading(d);
        float wx, wy;
        minimap_frame(&f, CX, CY, RADIUS, 10.5f, -20.5f, MM_ZOOM);
        minimap_face(&f, heading);
        /* The cell straight ahead of a party facing d, three cells away. */
        minimap_cell_centre(10 + k_dx[d] * 3, 20 + k_dy[d] * 3, &wx, &wy);
        minimap_waypoint(&f, wx, wy, &m);
        CHECK(m.inside && near(m.x, CX, 1e-2f) && m.y < CY, "facing %d: a waypoint ahead is drawn above the player", d);
        minimap_cell_centre(10 + k_dx[(d + 1) & 3] * 30, 20 + k_dy[(d + 1) & 3] * 30, &wx, &wy);
        minimap_waypoint(&f, wx, wy, &m);
        CHECK(!m.inside && near(m.dir_x, -1.0f, 1e-3f), "facing %d: one far to the left is an arrow on the left edge", d);
    }

    /* The route's segments are cut to the circle. */
    minimap_frame(&f, CX, CY, RADIUS, 0.0f, 0.0f, MM_ZOOM);
    {
        minimap_point_t a = { CX - 10.0f, CY }, b = { CX + 10.0f, CY };
        CHECK(minimap_clip_segment(&f, 1.0f, &a, &b) && near(a.x, CX - 10.0f, 1e-3f) && near(b.x, CX + 10.0f, 1e-3f),
              "inside: kept whole");
        a = (minimap_point_t){ CX, CY };
        b = (minimap_point_t){ CX + 1000.0f, CY };
        CHECK(minimap_clip_segment(&f, MM_ROUTE_INSET, &a, &b) && near(b.x, CX + RADIUS * MM_ROUTE_INSET, 1e-2f) && near(a.x, CX, 1e-3f),
              "leaving the circle: cut at the inset rim");
        a = (minimap_point_t){ CX - 1000.0f, CY + 30.0f };
        b = (minimap_point_t){ CX + 1000.0f, CY + 30.0f };
        CHECK(minimap_clip_segment(&f, 1.0f, &a, &b) && hypotf(a.x - CX, a.y - CY) <= RADIUS + 1e-2f &&
                  hypotf(b.x - CX, b.y - CY) <= RADIUS + 1e-2f,
              "across it: both ends on the rim");
        a = (minimap_point_t){ CX + 500.0f, CY };
        b = (minimap_point_t){ CX + 600.0f, CY + 10.0f };
        CHECK(!minimap_clip_segment(&f, 1.0f, &a, &b), "outside: nothing");
        a = b = (minimap_point_t){ CX + 1.0f, CY };
        CHECK(minimap_clip_segment(&f, 1.0f, &a, &b), "a point inside");
    }

    /* The compass: bearings between cells, steps, the strip's ends. */
    CHECK(near(cp_bearing_cells(5, 5, 5, 1), 0.0f, 1e-4f) && near(cp_bearing_cells(5, 5, 9, 5), 90.0f, 1e-4f) &&
              near(cp_bearing_cells(5, 5, 5, 9), 180.0f, 1e-4f) && near(cp_bearing_cells(5, 5, 1, 5), 270.0f, 1e-4f),
          "north is up the grid (y falls), east is x");
    CHECK(near(cp_bearing_cells(0, 2, 2, 0), 45.0f, 1e-3f), "north-east");
    CHECK(near(cp_relative(cp_bearing_cells(5, 5, 9, 5), (float)cp_direction_heading(NAV_EAST)), 0.0f, 1e-4f) &&
              near(cp_relative(cp_bearing_cells(5, 5, 9, 5), (float)cp_direction_heading(NAV_NORTH)), 90.0f, 1e-4f),
          "relative to the facing: ahead, to the right");
    {
        char text[32];
        CHECK(cp_format_steps(1, text, sizeof text) && !strcmp(text, "1 step"), "1 step");
        CHECK(cp_format_steps(5, text, sizeof text) && !strcmp(text, "5 steps"), "5 steps");
        CHECK(cp_format_steps(12, text, sizeof text) && !strcmp(text, "12 steps"), "12 steps");
        CHECK(!cp_format_steps(12, text, 4), "too small a buffer is reported");
    }
    {
        cp_layout_t l;
        int side;
        cp_layout_in(100.0f, 50.0f, 1440.0f, 1080.0f, &l);
        CHECK(l.text_y > l.top + l.height && l.text_y < l.top + l.height * 2.0f, "the distance sits just under the strip");
        cp_strip_x(&l, 150.0f, &side);
        CHECK(side == 1, "a waypoint behind on the right is pinned to the right end");
        cp_strip_x(&l, -150.0f, &side);
        CHECK(side == -1, "and on the left to the left end");
    }
}

/* ---- the Map & Objectives panel: it shows, pans and zooms; nothing in it places a waypoint */

static void test_map_panel(void) {
    static nav_snapshot_t s;
    wp_map_t m;
    wp_map_layout_t l;
    wp_map_view_t v;
    int x, y;
    loop_floor(&s, 1);
    edge(&s, 5, 1, NAV_EAST, 3);
    wp_reset(&g_wp);
    memset(&m, 0, sizeof m);
    CHECK(!wp_map_layout(0, 0, 100, 60, &l), "no room: no panel");
    CHECK(wp_map_layout(240.0f, 0.0f, 1440.0f, 1080.0f, &l), "a 4:3 picture in a wide window");
    CHECK(l.panel.x >= 240.0f && l.panel.x + l.panel.w <= 1680.0f && l.panel.y >= 0.0f && l.panel.y + l.panel.h <= 1080.0f,
          "the panel stays on the picture");
    CHECK(l.map.y > l.title.y + l.title.h - 1.0f && l.footer.y >= l.map.y + l.map.h && l.close.x + l.close.w <= l.panel.x + l.panel.w,
          "title, map and footer do not overlap");
    CHECK(l.footer.h >= l.text_px * 7.0f, "the footer holds the objective, its instruction, the route, the lists and the keys");
    CHECK(wp_map_key(&m, &s, WP_VK_HOME, 1, 0) == WP_MAP_NOTHING, "closed: keys do nothing");
    wp_map_open(&m, &s);
    CHECK(m.open && m.zoom == 0 && near(m.centre_x, s.x + 0.5f, 1e-4f) && near(m.centre_y, s.y + 0.5f, 1e-4f), "it opens on the party");
    wp_map_follow(&m, &l, s.width, s.height);
    wp_map_view(&m, &l, s.width, s.height, &v);
    CHECK(v.cell * s.width <= l.map.w + 0.01f && v.cell * s.height <= l.map.h + 0.01f, "zoom 0 fits the floor");
    CHECK(wp_map_cell_at(&v, &l, s.width, s.height, v.x0 + v.cell * 9.5f, v.y0 + v.cell * 1.5f, &x, &y) && x == 9 && y == 1,
          "the pointer finds the cell under it");
    CHECK(!wp_map_cell_at(&v, &l, s.width, s.height, l.map.x - 2.0f, l.map.y + 5.0f, &x, &y), "outside the map: no cell");

    /* Nothing that used to mark or remove a waypoint does anything now. */
    {
        static const unsigned keys[] = { 0x0D, 0x20, 0x2E, 0x08 };
        for (int k = 0; k < 4; k++)
            CHECK(wp_map_key(&m, &s, keys[k], 1, 0) == WP_MAP_NOTHING && !g_wp.target.set && m.open,
                  "Enter, Space, Delete and Backspace do nothing (%d)", k);
        CHECK(wp_map_pad(&m, &s, WP_PAD_A) == WP_MAP_NOTHING && wp_map_pad(&m, &s, WP_PAD_X) == WP_MAP_NOTHING && !g_wp.target.set,
              "nor A and X");
        CHECK(wp_map_pointer(&m, &s, &l, WP_POINTER_RIGHT, l.map.x + 4.0f, l.map.y + 4.0f) == WP_MAP_NOTHING && !g_wp.target.set,
              "nor a right click");
    }

    for (int z = 1; z < WP_ZOOMS; z++) CHECK(wp_map_key(&m, &s, WP_VK_PRIOR, 1, 0) == WP_MAP_ZOOMED, "zoom in (%d)", z);
    CHECK(wp_map_key(&m, &s, WP_VK_ADD, 1, 0) == WP_MAP_NOTHING && m.zoom == WP_ZOOMS - 1, "as far as it goes");
    {
        const float before = m.centre_x;
        CHECK(wp_map_key(&m, &s, WP_VK_RIGHT, 1, 0) == WP_MAP_MOVED && near(m.centre_x, before + 1.0f, 1e-4f), "arrows pan");
        CHECK(wp_map_key(&m, &s, WP_VK_RIGHT, 1, 1) == WP_MAP_MOVED && near(m.centre_x, before + 2.0f, 1e-4f), "and repeat while held");
        CHECK(wp_map_key(&m, &s, WP_VK_RIGHT, 0, 0) == WP_MAP_NOTHING, "releases do nothing");
    }
    for (int i = 0; i < 40; i++) wp_map_key(&m, &s, WP_VK_RIGHT, 1, 1);
    wp_map_follow(&m, &l, s.width, s.height);
    wp_map_view(&m, &l, s.width, s.height, &v);
    CHECK(v.x0 + v.cell * (float)s.width >= l.map.x + l.map.w - 0.01f || v.cell * (float)s.width <= l.map.w,
          "panned to the edge, the view stays over the floor");
    CHECK(wp_map_key(&m, &s, WP_VK_HOME, 1, 0) == WP_MAP_MOVED && near(m.centre_x, s.x + 0.5f, 1e-4f), "Home: back on the party");
    CHECK(wp_map_key(&m, &s, WP_VK_OEM_MINUS, 1, 0) == WP_MAP_ZOOMED && m.zoom == WP_ZOOMS - 2, "zoom out");

    /* The pad: presses only. */
    {
        const float before = m.centre_y;
        CHECK(wp_map_pad(&m, &s, WP_PAD_DOWN) == WP_MAP_MOVED && near(m.centre_y, before + 1.0f, 1e-4f), "the d-pad pans");
    }
    CHECK(wp_map_pad(&m, &s, WP_PAD_RB) == WP_MAP_ZOOMED && wp_map_pad(&m, &s, WP_PAD_LB) == WP_MAP_ZOOMED, "RB and LB zoom");
    CHECK(wp_map_pad(&m, &s, WP_PAD_Y) == WP_MAP_MOVED && near(m.centre_y, s.y + 0.5f, 1e-4f), "Y: back on the party");
    CHECK(wp_map_pad(&m, &s, 0) == WP_MAP_NOTHING, "nothing pressed, nothing done");

    /* The pointer. */
    wp_map_follow(&m, &l, s.width, s.height);
    wp_map_view(&m, &l, s.width, s.height, &v);
    CHECK(wp_map_pointer(&m, &s, &l, WP_POINTER_LEFT, v.x0 + v.cell * 7.5f, v.y0 + v.cell * 5.5f) == WP_MAP_MOVED &&
              near(m.centre_x, 7.5f, 1e-4f) && near(m.centre_y, 5.5f, 1e-4f) && !g_wp.target.set,
          "a left click centres the view there and sets nothing");
    CHECK(wp_map_pointer(&m, &s, &l, WP_POINTER_LEFT, 5.0f, 5.0f) == WP_MAP_NOTHING, "outside the map: nothing");
    CHECK(wp_map_pointer(&m, &s, &l, WP_POINTER_WHEEL_UP, l.map.x + 4.0f, l.map.y + 4.0f) == WP_MAP_ZOOMED &&
              wp_map_pointer(&m, &s, &l, WP_POINTER_WHEEL_DOWN, l.map.x + 4.0f, l.map.y + 4.0f) == WP_MAP_ZOOMED,
          "the wheel zooms");
    CHECK(wp_map_pointer(&m, &s, &l, WP_POINTER_LEFT, l.close.x + 2.0f, l.close.y + 2.0f) == WP_MAP_CLOSED && !m.open,
          "the close box closes it");
    for (int k = 0; k < 3; k++) {
        static const unsigned keys[3] = { WP_VK_ESCAPE, WP_VK_F1, WP_VK_F10 };
        wp_map_open(&m, &s);
        CHECK(wp_map_key(&m, &s, keys[k], 1, 1) == WP_MAP_NOTHING && m.open, "a held close key does nothing (%d)", k);
        CHECK(wp_map_key(&m, &s, keys[k], 1, 0) == WP_MAP_CLOSED && !m.open, "Esc, F1 and F10 close (%d)", k);
    }
    wp_map_open(&m, &s);
    CHECK(wp_map_pad(&m, &s, WP_PAD_B) == WP_MAP_CLOSED && !m.open, "B closes");
    wp_map_open(&m, &s);
    CHECK(wp_map_pad(&m, &s, WP_PAD_BACK) == WP_MAP_CLOSED && !m.open, "and View");
}

/* ---- level01a as the captures hold it */

/* An independent breadth-first distance by the walls and doors of both cells, for comparison. */
static int reference_steps(const nav_snapshot_t* s, int fx, int fy, int tx, int ty, int reveal) {
    static int dist[NAV_CELLS_MAX];
    static int queue[NAV_CELLS_MAX];
    int head = 0, tail = 0;
    for (int i = 0; i < s->width * s->height; i++) dist[i] = -1;
    dist[fy * s->width + fx] = 0;
    queue[tail++] = fy * s->width + fx;
    while (head < tail) {
        const int i = queue[head++], x = i % s->width, y = i / s->width;
        for (int d = 0; d < 4; d++) {
            const int nx = x + k_dx[d], ny = y + k_dy[d];
            const nav_cell_t* b = nav_cell(s, nx, ny);
            if (!b || dist[ny * s->width + nx] >= 0 || (b->flags & NAV_CELL_VOID) || !nav_cell_open(*b)) continue;
            /* A wall bit without its door bit is a wall; a closed door is passable, as the route's last tier allows. */
            const int o = (d + 2) & 3;
            if ((s->cells[i].walls & k_bit[d] && !(s->cells[i].walls & k_bit[d] << 4)) || (b->walls & k_bit[o] && !(b->walls & k_bit[o] << 4)))
                continue;
            if (!minimap_cell_shown(s, nx, ny, reveal)) continue;
            dist[ny * s->width + nx] = dist[i] + 1;
            queue[tail++] = ny * s->width + nx;
        }
    }
    return dist[ty * s->width + tx];
}

static uint64_t dump_checksum(const dump_t* d) {
    uint64_t h = 1469598103934665603ull;
    for (int i = 0; i < d->count; i++)
        for (int k = 0; k < 4096; k++) h = (h ^ d->pages[i].bytes[k]) * 1099511628211ull;
    return h;
}

static void test_real_captures(void) {
    const char* root = getenv("STONEKEEP_SCENE_CAPTURES");
    int found = 0, other = 0, routes = 0, revealed = 0, shortest = 0;
    if (!root || !*root) {
        printf("waypoints: STONEKEEP_SCENE_CAPTURES not set, level01a skipped\n");
        return;
    }
    /* <root>/scene_capture_N (before the logs were numbered per session) and <root>/stonekeep_NNN/scene_capture_N. */
    for (int n = 1; n <= 64 + 200 * 16; n++) {
        static dump_t d;
        static nav_source_t src;
        char path[1024];
        nav_memory_t mem = { dump_map, &d };
        if (n <= 64) snprintf(path, sizeof path, "%s/scene_capture_%d/memory.bin", root, n);
        else snprintf(path, sizeof path, "%s/stonekeep_%03d/scene_capture_%d/memory.bin", root, (n - 65) / 16 + 1, (n - 65) % 16 + 1);
        if (!dump_load(&d, path)) continue;
        found++;
        const uint64_t before = dump_checksum(&d);
        nav_source_reset(&src);
        nav_source_update(&src, &mem);
        nav_source_update(&src, &mem);
        const nav_snapshot_t* s = &src.snap;
        if (s->valid && s->level != 15) {
            other++;
            dump_free(&d);
            continue;
        }
        CHECK(s->valid && s->level == 15, "capture %d: level01a", n);
        if (!s->valid) {
            dump_free(&d);
            continue;
        }
        route_doors_reset(&g_doors);
        CHECK(!route_doors_observe(&g_doors, s), "capture %d: every door is closed, none seen open", n);
        for (int y = 0; y < s->height; y++)
            for (int x = 0; x < s->width; x++)
                for (int reveal = 0; reveal < 2; reveal++) {
                    if (!route_cell_known(s, x, y, reveal) || (x == s->x && y == s->y)) continue;
                    const int want = reference_steps(s, s->x, s->y, x, y, reveal);
                    const int got = route_find(s, s->x, s->y, x, y, reveal, &g_doors, &g_scratch, &g_route);
                    CHECK(got == (want >= 0), "capture %d: (%d, %d) reveal %d: found %d, the reference %d steps", n, x, y, reveal, got,
                          want);
                    if (!got) continue;
                    routes++;
                    shortest += g_route.steps == want;
                    revealed += g_route.unexplored > 0;
                    CHECK(route_legal(s, &g_route) && g_route.steps >= want && (!g_route.doors || (g_route.flags & ROUTE_STEP_DOOR)),
                          "capture %d: (%d, %d) reveal %d: a legal route of %d steps, at least the reference's %d", n, x, y, reveal,
                          g_route.steps, want);
                    CHECK(g_route.steps == want || g_route.tier < (reveal ? 5 : 3),
                          "capture %d: only a detour round doors and scripted cells is longer than the shortest", n);
                    CHECK(reveal || !g_route.unexplored, "capture %d: Reveal off, explored cells only", n);
                    for (int i = 0; !reveal && i < g_route.count; i++)
                        CHECK(minimap_cell_look(s, g_route.x[i], g_route.y[i], 0) == MM_CELL_EXPLORED,
                              "capture %d: Reveal off, the route to (%d, %d) stays in explored cells", n, x, y);
                }
        CHECK(dump_checksum(&d) == before, "capture %d: the game's memory is never written", n);
        dump_free(&d);
    }
    printf("waypoints: %d captures of level01a, %d of other levels skipped, %d routes checked (%d the shortest, %d through revealed cells)\n",
           found - other, other, routes, shortest, revealed);
}

/* level01a's first stairway as the MAZ and its saved grid hold it: the walls of the ring round the stairs (3, 22), the cell
 * scripts at (3, 16), (5, 20), (5, 22) and (3, 23). The light was seen to take the ring's east side. */
static void entrance_floor(nav_snapshot_t* s, int level) {
    static const struct {
        int8_t x, y;
        uint8_t walls;
        int16_t code;
    } cells[] = {
        { 2, 16, 0x0a, 0 },   { 3, 16, 0x09, 410 }, { 2, 17, 0x02, 0 },  { 3, 17, 0x05, 0 },  { 2, 18, 0x47, 0 },
        { 2, 19, 0x8b, 0 },   { 1, 20, 0x0a, 0 },   { 2, 20, 0x04, 0 },  { 3, 20, 0x0c, 0 },  { 4, 20, 0x0c, 0 },
        { 5, 20, 0x09, 23 },  { 1, 21, 0x03, 0 },   { 5, 21, 0x02, 0 },  { 6, 21, 0x1d, 0 },  { 7, 21, 0x2e, 0 },
        { 8, 21, 0x08, 0 },   { 9, 21, 0x09, 42 },  { 1, 22, 0x03, 0 },  { 3, 22, 0x4f, 85 }, { 5, 22, 0x03, 416 },
        { 8, 22, 0x06, 0 },   { 9, 22, 0x05, 0 },   { 1, 23, 0x03, 0 },  { 3, 23, 0x8b, 415 }, { 5, 23, 0x03, 0 },
        { 1, 24, 0x06, 0 },   { 2, 24, 0x0c, 0 },   { 3, 24, 0x04, 0 },  { 4, 24, 0x0c, 0 },  { 5, 24, 0x05, 0 },
    };
    blank(s, 29, 26, level);
    for (size_t i = 0; i < sizeof cells / sizeof cells[0]; i++) {
        nav_cell_t* c = at(s, cells[i].x, cells[i].y);
        c->flags = 0;
        c->walls = cells[i].walls;
        c->code = cells[i].code;
    }
    place(s, 3, 16, NAV_SOUTH);
}

static int route_through(const route_t* r, int x, int y) {
    for (int i = 0; i < r->count; i++)
        if (r->x[i] == x && r->y[i] == y) return 1;
    return 0;
}

static void test_entrance_guide(void) {
    static nav_snapshot_t s;
    entrance_floor(&s, 15);
    route_goals_t g = one_goal(&s, 3, 23, NAV_NORTH);
    CHECK(route_guide_count() == 1, "one guide");
    CHECK(route_find_goals(&s, s.x, s.y, &g, NULL, &g_scratch, &g_route) && route_legal(&s, &g_route) && g_route.steps == 15 &&
              route_through(&g_route, 5, 22) && route_through(&g_route, 3, 20) && !route_through(&g_route, 1, 22),
          "from the new game's cell: down the east side as the light shows, 15 steps not the west side's 13 (%d)", g_route.steps);
    CHECK(g_route.x[g_route.count - 1] == 3 && g_route.y[g_route.count - 1] == 23 && g_route.goal == 0 && g_route.tier == 4 &&
              g_route.doors == 1 && g_route.unexplored == g_route.steps,
          "it ends before the stairs, through the one door, every step new (tier %d, %d doors)", g_route.tier, g_route.doors);
    for (int i = 1; i < g_route.count; i++)
        for (int j = 0; j < i; j++) CHECK(g_route.x[i] != g_route.x[j] || g_route.y[i] != g_route.y[j], "no cell twice (%d)", i);
    place(&s, 3, 20, NAV_EAST);
    CHECK(route_find_goals(&s, s.x, s.y, &g, NULL, &g_scratch, &g_route) && g_route.steps == 9 && g_route.x[1] == 4 &&
              route_through(&g_route, 5, 22),
          "an even choice at the ring's top: the light's side, not the first direction in order");
    for (int i = 0; i < s.width * s.height; i++)
        if (!(s.cells[i].flags & NAV_CELL_VOID)) s.cells[i].flags |= NAV_CELL_VISITED;
    CHECK(route_find_goals(&s, s.x, s.y, &g, NULL, &g_scratch, &g_route) && g_route.steps == 9 && g_route.x[1] == 4 &&
              g_route.tier == 2 && route_through(&g_route, 5, 22),
          "the ring already explored: still the light's side (tier %d)", g_route.tier);
    entrance_floor(&s, 15);
    place(&s, 3, 20, NAV_EAST);
    edge(&s, 3, 20, NAV_EAST, 1);
    CHECK(route_find_goals(&s, s.x, s.y, &g, NULL, &g_scratch, &g_route) && route_legal(&s, &g_route) && g_route.steps == 9 &&
              g_route.x[1] == 2 && route_through(&g_route, 1, 22),
          "the light's side shut at the ring's top: the other side (%d)", g_route.steps);
    entrance_floor(&s, 15);
    place(&s, 5, 23, NAV_SOUTH);
    CHECK(route_find_goals(&s, s.x, s.y, &g, NULL, &g_scratch, &g_route) && g_route.steps == 4 && g_route.x[1] == 5 &&
              g_route.y[1] == 24,
          "past the light's cell: on to the stairs, never back to it");
    place(&s, 1, 21, NAV_SOUTH);
    CHECK(route_find_goals(&s, s.x, s.y, &g, NULL, &g_scratch, &g_route) && g_route.steps == 6 && !route_through(&g_route, 5, 22),
          "already on the west side: the short way, no detour");
    place(&s, 3, 16, NAV_SOUTH);
    edge(&s, 5, 21, NAV_SOUTH, 1);
    CHECK(route_find_goals(&s, s.x, s.y, &g, NULL, &g_scratch, &g_route) && route_legal(&s, &g_route) && g_route.steps == 13 &&
              route_through(&g_route, 1, 22),
          "the east side walled: the west side, still a route (%d)", g_route.steps);
    entrance_floor(&s, 4);
    g = one_goal(&s, 3, 23, NAV_NORTH);
    CHECK(route_find_goals(&s, s.x, s.y, &g, NULL, &g_scratch, &g_route) && g_route.steps == 13 && route_through(&g_route, 1, 22),
          "the same walls on another floor: no guide, the shortest");
}

/* No Clip never reaches the waypoints: the route starts where the party really stands and keeps to the game's own edges, whatever the
 * party crossed to get there, and a party on a cell outside the maze or in a pocket the walls close has no route, not a wrong one. */
static void test_party_through_walls(void) {
    static nav_snapshot_t s;
    wp_why_t why;
    loop_floor(&s, 1);
    edge(&s, 5, 1, NAV_EAST, 1);
    route_goals_t g = one_goal(&s, 9, 1, NAV_NORTH);
    wp_reset(&g_wp);
    CHECK(wp_aim(&g_wp, &s, &g, 9, 0), "the goal is aimed");
    place(&s, 5, 1, NAV_EAST);
    wp_update(&g_wp, &s, &why);
    CHECK(wp_status(&g_wp, &s) == WP_STATUS_ROUTE && g_wp.route.steps == 4 + 4 + 9 + 4 + 1 && route_legal(&s, &g_wp.route),
          "walled off from the goal: the long way round, through no wall (%d)", g_wp.route.steps);
    place(&s, 6, 1, NAV_EAST);
    CHECK(wp_update(&g_wp, &s, &why) == WP_EVENT_SEARCHED && why == WP_WHY_MOVED && g_wp.route.x[0] == 6 && g_wp.route.y[0] == 1 &&
              g_wp.route.steps == 3 && route_legal(&s, &g_wp.route),
          "the party stands beyond the wall: the route starts at its real cell (%d)", g_wp.route.steps);
    edge(&s, 6, 1, NAV_EAST, 1);
    edge(&s, 7, 1, NAV_EAST, 1);
    place(&s, 7, 1, NAV_EAST);
    wp_update(&g_wp, &s, &why);
    CHECK(wp_status(&g_wp, &s) == WP_STATUS_NO_ROUTE && !g_wp.route.found && wp_next_turn(&g_wp, &s) == -1,
          "in a pocket the walls close: no route, no turn");
    place(&s, 2, 5, NAV_EAST);
    wp_update(&g_wp, &s, &why);
    CHECK(wp_status(&g_wp, &s) == WP_STATUS_ROUTE && g_wp.route.steps == 8 + 4 + 1 && route_legal(&s, &g_wp.route),
          "back in the corridors the route is found again (%d)", g_wp.route.steps);
    s.cells[5 * s.width + 2].flags = NAV_CELL_VOID;
    s.cells_serial++;
    wp_update(&g_wp, &s, &why);
    CHECK(wp_status(&g_wp, &s) == WP_STATUS_NO_ROUTE && g_wp.route.count == 0 && route_first_direction(&g_wp.route) == -1 &&
              wp_next_turn(&g_wp, &s) == -1,
          "on a cell outside the maze: no route and no turn, nothing read beyond the floor");
    CHECK(!route_find(&s, 2, 5, 9, 1, 1, &g_wp.doors, &g_scratch, &g_route) && g_route.count == 0, "the single-goal search agrees");
}

int main(void) {
    test_routes();
    test_doors();
    test_unlock_doors();
    test_scripted();
    test_fog();
    test_goals();
    test_entrance_guide();
    test_waypoint_state();
    test_party_through_walls();
    test_floors();
    test_settings();
    test_markers();
    test_map_panel();
    test_real_captures();
    printf("waypoint tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
