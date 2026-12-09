#include "gates.h"

#include <stdio.h>
#include <string.h>

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

enum { N = NAV_NORTH, W = NAV_WEST, S = NAV_SOUTH, E = NAV_EAST };
enum {
    HAM3 = 71, DAISY_CHAIN = 129, PRIMROSE = 137, CLOVER = 140, RUINS_KEY_FIRST = 154, RUINS_KEY_SECOND = 155,
    EAGLE_KEY = 156, KEY_KY07 = 158,
    WOLF_KEY = 168, PALACE_KEY = 173, MARIF = 182, SAFFRINI = 184, MIRROR_SHARD = 225,
    ANKH = 232, CIRC = 233, CRES = 234, CROS = 235, YIN = 239, YANG = 240
};
enum { ICE_EXIT_GATE = 3, FAERIE_ENTRANCE_GATE, PALACE_DOOR, WOLF_DOOR, EAGLE_DOOR, WOLF_RETURN_GATE };

static const uint8_t k_wall_bit[4] = { 0x08, 0x02, 0x04, 0x01 };

/* Level 2: the lock is cell 121 at (6, 19); the key's type in hand with phase 0x13 makes 0x45B392 clear the east wall of
 * (4, 19) and the west wall of (5, 19). Level 12: phase 0x12C is the melee routine's strike at the wall ahead (0x437AB7).
 * Code 339 at (21, 27) takes the damage from its field 5 (5 at the floor's first init) and opens at 0 whatever the weapon;
 * code 340 at (24, 16) opens only for HAM3 in the attacker's hand. */
static const gt_gate_t k_gates[] = {
    { 2, GT_ACTION_USE_KEY, 4, 19, E, { 6, -1 }, { 19, -1 }, { S, -1 }, KEY_KY07 },
    { 12, GT_ACTION_STRIKE, 21, 27, W, { 21, -1 }, { 27, -1 }, { W, -1 }, 0 },
    { 12, GT_ACTION_STRIKE, 24, 16, N, { 24, -1 }, { 16, -1 }, { N, -1 }, HAM3 },
    [ICE_EXIT_GATE] = { 12, GT_ACTION_DEFEAT_ICE_QUEEN, 31, 11, S, { 31, -1 }, { 4, -1 }, { N, -1 }, 0 },
    [FAERIE_ENTRANCE_GATE] = { 9, GT_ACTION_DROP_PRIMROSE, 28, 10, E, { 27, -1 }, { 10, -1 }, { E, -1 }, PRIMROSE },
    [PALACE_DOOR] = { 13, GT_ACTION_USE_KEY, 13, 17, N, { 13, -1 }, { 17, -1 }, { N, -1 }, PALACE_KEY },
    [WOLF_DOOR] = { 13, GT_ACTION_USE_KEY, 19, 20, E, { 19, 20 }, { 20, 20 }, { E, W }, WOLF_KEY },
    [EAGLE_DOOR] = { 13, GT_ACTION_USE_KEY, 16, 5, E, { 16, 17 }, { 5, 5 }, { E, W }, EAGLE_KEY },
    [WOLF_RETURN_GATE] = { 13, GT_ACTION_PALACE_BUTTON, 8, 21, N, { 9, -1 }, { 22, -1 }, { N, -1 }, 0 },
    { 16, GT_ACTION_PALACE_BUTTON, 15, 18, W, { 16, -1 }, { 18, -1 }, { N, -1 }, 0 },
    { 16, GT_ACTION_PALACE_BUTTON, 19, 18, E, { 18, -1 }, { 18, -1 }, { N, -1 }, 0 },
    { 16, GT_ACTION_PALACE_BUTTON, 11, 27, W, { 11, -1 }, { 31, -1 }, { W, -1 }, 0 },
    { 16, GT_ACTION_PALACE_BUTTON, 23, 27, E, { 23, -1 }, { 31, -1 }, { E, -1 }, 0 },
    { 17, GT_ACTION_ASK_FARLI_BARRIER, 17, 5, N, { 17, 17 }, { 5, 4 }, { N, S }, 0 },
    { 1, GT_ACTION_USE_KEY, 11, 6, S, { 11, 11 }, { 6, 7 }, { S, N }, RUINS_KEY_FIRST },
    { 1, GT_ACTION_USE_KEY, 14, 10, S, { 14, 14 }, { 10, 11 }, { S, N }, RUINS_KEY_SECOND },
    { 1, GT_ACTION_USE_KEY, 14, 15, S, { 14, 14 }, { 15, 16 }, { S, N }, RUINS_KEY_SECOND },
    { 1, GT_ACTION_USE_KEY, 14, 21, S, { 14, -1 }, { 21, -1 }, { S, -1 }, RUINS_KEY_SECOND },
    { 1, GT_ACTION_USE_KEY, 20, 13, S, { 20, 20 }, { 13, 14 }, { S, N }, RUINS_KEY_SECOND },
    { 1, GT_ACTION_USE_KEY, 3, 12, E, { 4, -1 }, { 12, -1 }, { W, -1 }, RUINS_KEY_SECOND },
    { 1, GT_ACTION_USE_KEY, 9, 12, E, { 9, 10 }, { 12, 12 }, { E, W }, RUINS_KEY_SECOND },
};

/* Pushed walls clear on phase 3 and close again on phase 2. Entries need both cell callbacks to permit the crossing. */
static const struct { int8_t level, x, y, dir; } k_passages[] = {
    { 2, 10, 4, S }, { 2, 10, 5, N }, { 2, 10, 11, S }, { 2, 10, 12, N }, { 2, 22, 13, S }, { 2, 22, 14, N },
    { 3, 24, 20, E }, { 3, 25, 20, W }, { 3, 27, 29, S }, { 3, 27, 30, N },
    { 13, 11, 9, E }, { 13, 12, 9, W }, { 13, 13, 15, E }, { 13, 14, 15, W },
    { 13, 13, 16, E }, { 13, 14, 16, W }, { 13, 13, 25, S },
    { 17, 6, 4, E }, { 17, 7, 4, W }, { 17, 11, 4, E }, { 17, 12, 4, W }, { 17, 16, 3, E }, { 17, 17, 3, W },
    { 17, 4, 7, E }, { 17, 5, 7, W }, { 17, 13, 7, S }, { 17, 13, 8, N }, { 17, 12, 8, S }, { 17, 12, 9, N },
    { 17, 18, 9, E }, { 17, 19, 9, W }, { 17, 4, 11, E }, { 17, 5, 11, W }, { 17, 11, 18, N },
};

static int passage_code(int code, int direction) {
    static const uint8_t mask[7] = { 0x8, 0x4, 0x1, 0x2, 0xC, 0x3, 0xF };
    switch (code) {
    case 161: code = 53; break;
    case 389: code = 54; break;
    case 162:
    case 386: code = 55; break;
    case 384: code = 56; break;
    default: break;
    }
    return code >= 53 && code <= 59 && (mask[code - 53] & k_wall_bit[direction]) != 0;
}

int gt_passage(int level, int x, int y, int direction, int code) {
    if (direction < 0 || direction > 3 || !passage_code(code, direction)) return 0;
    for (int i = 0; i < COUNT(k_passages); i++)
        if (k_passages[i].level == level && k_passages[i].x == x && k_passages[i].y == y && k_passages[i].dir == direction) return 1;
    return 0;
}

int gt_key_door(const nav_snapshot_t* s, int x, int y, int direction) {
    const nav_cell_t* c = nav_cell(s, x, y);
    if (!c) return 0;
    if (s->level == 1) {
        if ((c->code == 98 && direction == S) || (c->code == 99 && direction == N)) return RUINS_KEY_FIRST;
        if ((c->code == 100 && direction == S) || (c->code == 101 && direction == N) ||
            (c->code == 102 && direction == E) || (c->code == 103 && direction == W)) return RUINS_KEY_SECOND;
        if (c->code == 104 && ((x == 14 && y == 22 && direction == N) || (x == 3 && y == 12 && direction == E)))
            return RUINS_KEY_SECOND;
    }
    if (s->level != 13) return 0;
    if (x == 13 && y == 17 && direction == N && c->code == 392) return PALACE_KEY;
    if (y == 20 && ((x == 19 && direction == E && c->code == 375) || (x == 20 && direction == W && c->code == 376)))
        return WOLF_KEY;
    if (y == 5 && ((x == 16 && direction == E && c->code == 373) || (x == 17 && direction == W && c->code == 374)))
        return EAGLE_KEY;
    return 0;
}

enum {
    PALACE_PORTAL = 13,
    PITS_WEST,
    PITS_PLATE,
    PITS_LADDER,
    PITS_EAST,
    PITS_RISE_ORB,
    PITS_RISE_PALACE,
    PITS_MIDDLE,
    PITS_WOLF_LADDER,
    PITS_WOLF,
    PALACE_TOWER_STAIRS
};

/* The forward key's phase 3 with the items carried (0x45B0D8) calls 0x42C643/0x42C766 (same floor) or 0x492BA6 (the floor in
 * its first stack word) and returns 0, so no step is taken. The four without items are a push that arms the closet ahead
 * (its field 4) and the step into it, whose phase 1 moves the party. */
static const gt_warp_t k_warps[] = {
    { 18, 14, 8, N, { ANKH }, 18, 3, 11, W },   { 18, 3, 11, E, { ANKH }, 18, 14, 8, S },
    { 18, 5, 4, W, { 0 }, 18, 7, 2, W },        { 18, 8, 2, W, { 0 }, 18, 4, 4, W },
    { 18, 14, 6, S, { 0 }, 18, 13, 9, S },      { 18, 13, 8, S, { 0 }, 18, 14, 7, S },
    { 18, 8, 5, S, { CRES }, 19, 10, 7, S },    { 18, 10, 10, N, { CROS }, 17, 11, 17, S },
    { 19, 10, 7, N, { CRES }, 18, 8, 5, E },    { 19, 6, 1, E, { ANKH, CIRC, CRES, CROS }, 20, 6, 6, E },
    { 17, 11, 17, N, { CROS }, 18, 10, 10, S },
    { 9, 28, 10, E, { 0 }, 11, 39, 1, S },  { 11, 39, 2, N, { 0 }, 9, 29, 10, W },
    [PALACE_PORTAL] = { 13, 13, 16, N, { 0 }, 16, 17, 12, N },
    [PITS_WEST] = { 13, 9, 10, S, { 0 }, 14, 9, 11, S },
    [PITS_PLATE] = { 13, 19, 8, W, { 0 }, 14, 18, 8, W },
    [PITS_LADDER] = { 14, 16, 11, E, { 0 }, 13, 17, 11, E },
    [PITS_EAST] = { 13, 22, 11, S, { 0 }, 14, 22, 12, S },
    [PITS_RISE_ORB] = { 14, 19, 4, W, { SAFFRINI }, 13, 19, 4, W },
    [PITS_RISE_PALACE] = { 14, 13, 25, S, { SAFFRINI }, 13, 13, 25, S },
    [PITS_MIDDLE] = { 13, 20, 13, S, { 0 }, 14, 20, 14, S },
    [PITS_WOLF_LADDER] = { 14, 7, 15, W, { 0 }, 13, 6, 15, W },
    [PITS_WOLF] = { 13, 7, 19, W, { 0 }, 14, 6, 19, W },
    [PALACE_TOWER_STAIRS] = { 16, 20, 29, E, { 0 }, 17, 13, 19, N },
    { 17, 13, 18, S, { 0 }, 16, 21, 29, W },
    { 16, 14, 11, E, { 0 }, 16, 20, 11, E }, { 16, 20, 11, W, { 0 }, 16, 14, 11, W },
    { 16, 15, 29, E, { 0 }, 16, 19, 29, E }, { 16, 19, 29, W, { 0 }, 16, 15, 29, W },
    { 16, 15, 36, E, { 0 }, 16, 19, 36, E }, { 16, 19, 36, W, { 0 }, 16, 15, 36, W },
    { 16, 4, 15, S, { 0 }, 16, 11, 25, E },  { 16, 30, 15, S, { 0 }, 16, 23, 25, W },
    { 16, 10, 27, W, { 0 }, 14, 19, 5, W }, { 14, 19, 5, E, { 0 }, 16, 10, 27, E },
    { 16, 24, 27, E, { 0 }, 7, 1, 28, E },  { 7, 1, 28, W, { 0 }, 16, 24, 27, W },
    { 20, 5, 14, S, { 0 }, 22, 8, 9, N },
};

/* The MAZ's chest contents and creatures: the record's cell is where the item is, or where its carrier starts. */
static const struct { int8_t level, x, y; int16_t item; int8_t how; } k_sources[] = {
    { 1, 26, 13, RUINS_KEY_FIRST, GT_SOURCE_CARRIER },
    { 1, 5, 18, RUINS_KEY_FIRST, GT_SOURCE_CARRIER },
    { 1, 22, 8, RUINS_KEY_SECOND, GT_SOURCE_FLOOR },
    { 2, 21, 5, KEY_KY07, GT_SOURCE_CARRIER },
    { 12, 20, 27, HAM3, GT_SOURCE_CHEST },
    { 9, 26, 20, PRIMROSE, GT_SOURCE_FLOOR },
    { 11, 10, 11, DAISY_CHAIN, GT_SOURCE_FLOOR },
    { 11, 31, 3, CLOVER, GT_SOURCE_CARRIER },
    { 13, 25, 13, PALACE_KEY, GT_SOURCE_FLOOR },
    { 13, 22, 14, EAGLE_KEY, GT_SOURCE_FLOOR },
    { 14, 13, 19, WOLF_KEY, GT_SOURCE_FLOOR },
};

int gt_gate_count(void) { return COUNT(k_gates); }

const gt_gate_t* gt_gate_at(int index) { return index >= 0 && index < COUNT(k_gates) ? &k_gates[index] : NULL; }

int gt_warp_count(void) { return COUNT(k_warps); }

const gt_warp_t* gt_warp_at(int index) { return index >= 0 && index < COUNT(k_warps) ? &k_warps[index] : NULL; }

int gt_warp_arrives(int from, int to, int x, int y) {
    for (int i = 0; i < COUNT(k_warps); i++)
        if (k_warps[i].level == from && k_warps[i].to_level == to && k_warps[i].to_x == x && k_warps[i].to_y == y) return 1;
    return 0;
}

int gt_item_needed(int type) {
    if (type <= 0) return 0;
    if (type == YIN || type == YANG || type == MIRROR_SHARD) return 1;
    for (int i = 0; i < COUNT(k_sources); i++)
        if (k_sources[i].item == type) return 1;
    for (int i = 0; i < COUNT(k_gates); i++)
        if (k_gates[i].item == type) return 1;
    for (int i = 0; i < COUNT(k_warps); i++)
        for (int k = 0; k < GT_WARP_ITEMS; k++)
            if (k_warps[i].item[k] == type) return 1;
    return 0;
}

int gt_item_source(int level, int item, int* x, int* y, int* how) {
    for (int i = 0; i < COUNT(k_sources); i++)
        if (k_sources[i].level == level && k_sources[i].item == item) {
            *x = k_sources[i].x;
            *y = k_sources[i].y;
            if (how) *how = k_sources[i].how;
            return 1;
        }
    return 0;
}

static int in_grid(const nav_snapshot_t* s, int x, int y) { return x >= 0 && y >= 0 && x < s->width && y < s->height; }

static int edge_walled(const nav_snapshot_t* s, const gt_gate_t* g) {
    int nx, ny;
    if (!in_grid(s, g->edge_x, g->edge_y) || !nav_neighbour(g->edge_x, g->edge_y, g->edge_dir, &nx, &ny) || !in_grid(s, nx, ny))
        return 0;
    const nav_edge_t edge = nav_edge(nav_cell(s, g->edge_x, g->edge_y)->walls, g->edge_dir);
    if (gt_key_door(s, g->edge_x, g->edge_y, g->edge_dir))
        return edge == NAV_EDGE_DOOR_CLOSED && nav_cell(s, g->edge_x, g->edge_y)->lock == -1;
    return edge == NAV_EDGE_WALL ||
           nav_edge(nav_cell(s, nx, ny)->walls, (g->edge_dir + 2) & 3) == NAV_EDGE_WALL;
}

/* A copy of the walls on both sides cleared, and what was there. */
typedef struct {
    uint8_t a, b;
    nav_cell_t *ca, *cb;
} saved_t;

static void open_edge(nav_snapshot_t* s, const gt_gate_t* g, saved_t* keep) {
    int nx, ny;
    nav_neighbour(g->edge_x, g->edge_y, g->edge_dir, &nx, &ny);
    keep->ca = &s->cells[g->edge_y * s->width + g->edge_x];
    keep->cb = &s->cells[ny * s->width + nx];
    keep->a = keep->ca->walls;
    keep->b = keep->cb->walls;
    keep->ca->walls &= (uint8_t)~k_wall_bit[g->edge_dir];
    keep->cb->walls &= (uint8_t)~k_wall_bit[(g->edge_dir + 2) & 3];
}

static void close_edge(const saved_t* keep) {
    keep->ca->walls = keep->a;
    keep->cb->walls = keep->b;
}

static int reachable(gt_work_t* w, int x, int y, const route_goals_t* goals) {
    return route_find_goals(&w->snap, x, y, goals, w->doors, &w->scratch, &w->route);
}

static int steps_to(gt_work_t* w, int x, int y, const route_goals_t* goals) {
    return reachable(w, x, y, goals) ? w->route.steps : -1;
}

static void stands(const nav_snapshot_t* s, const gt_gate_t* g, route_goals_t* out) {
    memset(out, 0, sizeof *out);
    for (int i = 0; i < GT_STANDS; i++)
        if (g->stand_x[i] >= 0) route_goals_add(out, s, g->stand_x[i], g->stand_y[i], g->stand_dir[i]);
}

static void warp_stand(const nav_snapshot_t* s, const gt_warp_t* v, route_goals_t* out) {
    memset(out, 0, sizeof *out);
    route_goals_add(out, s, v->x, v->y, v->dir);
}

static int same_floor_warp(const nav_snapshot_t* s, const gt_warp_t* v) {
    return v->level == s->level && v->to_level == s->level && route_cell_walkable(s, v->to_x, v->to_y);
}

/* The one item of the warp the party lacks, 0 when it carries them all, -1 when it lacks more than one. */
static int missing_item(const gt_warp_t* v, const uint8_t* has) {
    int missing = 0;
    for (int k = 0; k < GT_WARP_ITEMS && v->item[k]; k++) {
        if (has && has[v->item[k]]) continue;
        if (missing) return -1;
        missing = v->item[k];
    }
    return missing;
}

static int floor_warp_ready(const nav_snapshot_t* s, const gt_warp_t* v, const uint8_t* has) {
    if (missing_item(v, has)) return 0;
    if (v == &k_warps[PALACE_TOWER_STAIRS]) {
        const nav_cell_t* exit = nav_cell(s, v->x, v->y);
        return exit && exit->code == 424 && exit->lock == 2;
    }
    if (v->level == 14 && v->to_level == 16) return s->palace_return;
    if (v->level != 20 || v->to_level != 22) return 1;
    const nav_cell_t* portal = nav_cell(s, 5, 14);
    const nav_cell_t* latch = nav_cell(s, 2, 2);
    if (!portal || (portal->lock != 0 && (!latch || latch->lock != 1))) return 0;
    for (int orb = 178; orb <= 186; orb++) if (!has || !has[orb]) return 0;
    return 1;
}

static void marker_of(const route_goals_t* g, int* x, int* y) {
    if (g->count && g->facing[0] >= 0) nav_neighbour(g->x[0], g->y[0], g->facing[0], x, y);
}

#define GT_DEPTH 3

/* From (x, y), with the edge of every gate opened in `w->snap` as the recursion goes and every warp on the floor taken: some
 * chain of at most `depth` more actions makes the target reachable. Items are not asked here; the first action checks them. */
static int feasible(gt_work_t* w, const nav_snapshot_t* s, int x, int y, const route_goals_t* target, int depth) {
    if (reachable(w, x, y, target)) return 1;
    if (depth <= 0) return 0;
    for (int i = 0; i < COUNT(k_gates); i++) {
        const gt_gate_t* g = &k_gates[i];
        if (g->level != s->level || !edge_walled(&w->snap, g)) continue;
        saved_t keep;
        open_edge(&w->snap, g, &keep);
        const int ok = feasible(w, s, x, y, target, depth - 1);
        close_edge(&keep);
        if (ok) return 1;
    }
    for (int i = 0; i < COUNT(k_warps); i++) {
        const gt_warp_t* v = &k_warps[i];
        route_goals_t stand;
        if (!same_floor_warp(s, v)) continue;
        warp_stand(&w->snap, v, &stand);
        if (stand.count && reachable(w, x, y, &stand) && feasible(w, s, v->to_x, v->to_y, target, depth - 1)) return 1;
    }
    return 0;
}

/* The fewest further actions after which the target is reachable from (x, y); -1 when more than GT_DEPTH - 1 are needed. */
static int need_after(gt_work_t* w, const nav_snapshot_t* s, int x, int y, const route_goals_t* target) {
    for (int d = 0; d < GT_DEPTH; d++)
        if (feasible(w, s, x, y, target, d)) return d;
    return -1;
}

typedef struct {
    int need, steps, action, gate, warp, item, source;
    route_goals_t goals;
} candidate_t;

/* Where the party takes `item` on this floor; 0 when no source is proven or nothing beside it is open yet. */
static int take_from(const nav_snapshot_t* s, int item, route_goals_t* where, int* source) {
    memset(where, 0, sizeof *where);
    for (int i = 0; i < COUNT(k_sources); i++) {
        if (k_sources[i].level == s->level && k_sources[i].item == item) {
            route_goals_beside(where, s, k_sources[i].x, k_sources[i].y);
            *source = k_sources[i].how;
        }
    }
    return where->count > 0;
}

static int can_reach(gt_work_t* w, const nav_snapshot_t* s, candidate_t* c) {
    c->steps = c->goals.count ? steps_to(w, s->x, s->y, &c->goals) : -1;
    return c->steps >= 0;
}

static int better(const candidate_t* best, const candidate_t* c) {
    return c->need >= 0 &&
           (best->action == GT_ACTION_NONE || c->need < best->need || (c->need == best->need && c->steps < best->steps));
}

static int take_action(const nav_snapshot_t* s, int item) {
    if (item == PALACE_KEY) return GT_ACTION_TAKE_PALACE_KEY;
    if (item == WOLF_KEY) return GT_ACTION_TAKE_WOLF_KEY;
    if (item == EAGLE_KEY) {
        const nav_cell_t* fire = nav_cell(s, 22, 14);
        if (fire && fire->code == 382 && !fire->lock) return GT_ACTION_EXTINGUISH_EAGLE_FIRE;
        return GT_ACTION_TAKE_EAGLE_KEY;
    }
    return GT_ACTION_TAKE_ITEM;
}

static int gate_action(gt_work_t* w, const nav_snapshot_t* s, int gate, const uint8_t* has, candidate_t* c) {
    const gt_gate_t* g = &k_gates[gate];
    memset(c, 0, sizeof *c);
    c->gate = gate;
    c->warp = -1;
    c->item = g->item;
    if (g->item && !(has && has[g->item])) {
        if (!take_from(s, g->item, &c->goals, &c->source)) return 0;
        c->action = take_action(s, g->item);
    } else {
        stands(s, g, &c->goals);
        c->action = g->kind;
    }
    if (!can_reach(w, s, c)) return 0;
    const int goal = w->route.goal;
    if (goal > 0 && goal < c->goals.count && c->action == GT_ACTION_TAKE_ITEM) {
        const int x = c->goals.x[goal], y = c->goals.y[goal], facing = c->goals.facing[goal];
        c->goals.x[goal] = c->goals.x[0];
        c->goals.y[goal] = c->goals.y[0];
        c->goals.facing[goal] = c->goals.facing[0];
        c->goals.x[0] = (int16_t)x;
        c->goals.y[0] = (int16_t)y;
        c->goals.facing[0] = (int8_t)facing;
    }
    return 1;
}

static void show_action(gt_plan_t* out, const candidate_t* c) {
    out->action = c->action;
    out->gate = c->gate;
    out->warp = c->warp;
    out->item = c->item;
    out->source = c->source;
    out->goals = c->goals;
    if (c->action == GT_ACTION_RISE_WITH_ORB) {
        out->marker_x = c->goals.x[0];
        out->marker_y = c->goals.y[0];
    } else {
        marker_of(&out->goals, &out->marker_x, &out->marker_y);
    }
}

/* The action on the shortest chain to the target, the nearest of those, that can be done from where the party is: nothing is
 * suggested for a gate or a warp the party cannot get to yet, nor a gate the chain does not need. */
static int solve(gt_work_t* w, const nav_snapshot_t* s, const route_goals_t* target, const uint8_t* has, gt_plan_t* out) {
    candidate_t best, c;
    memset(&best, 0, sizeof best);
    for (int i = 0; i < COUNT(k_gates); i++) {
        const gt_gate_t* g = &k_gates[i];
        if (g->level != s->level || !edge_walled(&w->snap, g)) continue;
        if (!gate_action(w, s, i, has, &c)) continue;
        saved_t keep;
        open_edge(&w->snap, g, &keep);
        c.need = need_after(w, s, s->x, s->y, target);
        close_edge(&keep);
        if (better(&best, &c)) best = c;
    }
    for (int i = 0; i < COUNT(k_warps); i++) {
        const gt_warp_t* v = &k_warps[i];
        const int missing = missing_item(v, has);
        if (!same_floor_warp(s, v) || missing < 0) continue;
        memset(&c, 0, sizeof c);
        c.gate = -1;
        c.warp = i;
        c.item = missing ? missing : v->item[0];
        if (missing) {
            if (!take_from(s, missing, &c.goals, &c.source)) continue;
            c.action = GT_ACTION_TAKE_ITEM;
        } else {
            warp_stand(s, v, &c.goals);
            c.action = GT_ACTION_WARP;
        }
        if (!can_reach(w, s, &c)) continue;
        c.need = need_after(w, s, v->to_x, v->to_y, target);
        if (better(&best, &c)) best = c;
    }
    if (best.action == GT_ACTION_NONE) return 0;
    show_action(out, &best);
    return 1;
}

static void none(gt_plan_t* out) {
    memset(out, 0, sizeof *out);
    out->gate = out->warp = -1;
    out->marker_x = out->marker_y = -1;
}

static int start(gt_work_t* w, const nav_snapshot_t* s, gt_plan_t* out) {
    none(out);
    if (!s || !s->valid || !route_cell_walkable(s, s->x, s->y)) return 0;
    w->snap = *s;
    return 1;
}

int gt_plan(gt_work_t* w, const nav_snapshot_t* s, const route_goals_t* target, const uint8_t* has, gt_plan_t* out) {
    if (!start(w, s, out) || !target || !target->count || reachable(w, s->x, s->y, target)) return 0;
    const int found = solve(w, s, target, has, out);
    if (!found) none(out);
    return found;
}

int gt_plan_floor(gt_work_t* w, const nav_snapshot_t* s, int level, const uint8_t* has, gt_plan_t* out) {
    if (!start(w, s, out)) return 0;
    if (s->level == 14 && level == 16 && !s->palace_return) return gt_plan_pits(w, s, level, has, out);
    if (s->level == 16 && level == 17) {
        const nav_cell_t* exit = nav_cell(s, 20, 29);
        if (exit && exit->code == 424 && exit->lock != 2) return gt_plan_palace(w, s, has, GT_PALACE_TOWER, 0, out);
    }
    if (s->level == 9 && level == 11 && edge_walled(s, &k_gates[FAERIE_ENTRANCE_GATE])) {
        candidate_t c;
        if (!gate_action(w, s, FAERIE_ENTRANCE_GATE, has, &c)) return 0;
        show_action(out, &c);
        return 1;
    }
    int best = -1, best_steps = 0;
    route_goals_t stand;
    for (int i = 0; i < COUNT(k_warps); i++) {
        const gt_warp_t* v = &k_warps[i];
        if (v->level != s->level || v->to_level != level || !floor_warp_ready(s, v, has)) continue;
        warp_stand(s, v, &stand);
        const int steps = stand.count ? steps_to(w, s->x, s->y, &stand) : -1;
        if (steps >= 0 && (best < 0 || steps < best_steps)) {
            best = i;
            best_steps = steps;
        }
    }
    if (best >= 0) {
        out->action = GT_ACTION_WARP;
        out->warp = best;
        out->item = k_warps[best].item[0];
        warp_stand(s, &k_warps[best], &out->goals);
        marker_of(&out->goals, &out->marker_x, &out->marker_y);
        return 1;
    }
    for (int i = 0; i < COUNT(k_warps); i++) {
        const gt_warp_t* v = &k_warps[i];
        if (v->level != s->level || v->to_level != level || !floor_warp_ready(s, v, has)) continue;
        warp_stand(s, v, &stand);
        if (stand.count && solve(w, s, &stand, has, out)) return 1;
    }
    return 0;
}

static int pits_warp(gt_work_t* w, const nav_snapshot_t* s, const uint8_t* has, const uint8_t* steps, int count, gt_plan_t* out) {
    for (int i = 0; i < count; i++) {
        const int index = steps[i];
        const gt_warp_t* v = &k_warps[index];
        if (v->level != s->level || missing_item(v, has)) continue;
        candidate_t c = { .warp = index, .gate = -1, .item = v->item[0] };
        switch (index) {
        case PITS_WEST:
        case PITS_MIDDLE:
        case PITS_WOLF:
        case PITS_EAST: c.action = GT_ACTION_JUMP_PIT; break;
        case PITS_PLATE: c.action = GT_ACTION_FALL_PLATE; break;
        case PITS_WOLF_LADDER:
        case PITS_LADDER: c.action = GT_ACTION_CLIMB_LADDER; break;
        case PITS_RISE_ORB:
        case PITS_RISE_PALACE: c.action = GT_ACTION_RISE_WITH_ORB; break;
        default: c.action = GT_ACTION_WARP; break;
        }
        warp_stand(s, v, &c.goals);
        if (!can_reach(w, s, &c)) continue;
        show_action(out, &c);
        return 1;
    }
    return 0;
}

static int pits_key(gt_work_t* w, const nav_snapshot_t* s, const uint8_t* has, int item, gt_plan_t* out) {
    if (has && has[item]) return 0;
    candidate_t c = { .action = take_action(s, item), .gate = -1, .warp = -1, .item = item };
    if (!take_from(s, item, &c.goals, &c.source)) return 0;
    if (!can_reach(w, s, &c)) return solve(w, s, &c.goals, has, out);
    show_action(out, &c);
    return 1;
}

static int portcullis_passage(int x, int y, int nx, int ny) {
    if (y == 37 && ny == 37) {
        if ((x == 12 && nx == 13) || (x == 13 && nx == 12)) return NAV_PORTCULLIS_WEST;
        if ((x == 13 && nx == 14) || (x == 14 && nx == 13)) return NAV_PORTCULLIS_EAST;
    }
    if (x == 24 && nx == 24 && ((y == 9 && ny == 10) || (y == 10 && ny == 9))) return NAV_PORTCULLIS_EAGLE;
    return -1;
}

static int timed_path(gt_work_t* w, const nav_snapshot_t* s, gt_plan_t* out) {
    if (s->level != 13 || !route_find_goals(s, s->x, s->y, &out->goals, w->doors, &w->scratch, &w->route)) return 1;
    const route_t* r = &w->route;
    for (int i = 1; i < r->count; i++) {
        const int x = r->x[i - 1], y = r->y[i - 1], nx = r->x[i], ny = r->y[i];
        const int gate = portcullis_passage(x, y, nx, ny);
        if (gate < 0 || s->portcullis[gate] == NAV_PORTCULLIS_STEADY) continue;
        const int direction = x == nx ? (y < ny ? S : N) : (x < nx ? E : W);
        const int crossing = s->x == x && s->y == y && s->direction == direction && !s->turning &&
                             s->portcullis[gate] == NAV_PORTCULLIS_OPENING;
        candidate_t step = { .action = crossing ? GT_ACTION_CROSS_PORTCULLIS : GT_ACTION_WAIT_PORTCULLIS, .gate = -1, .warp = -1 };
        route_goals_add(&step.goals, s, x, y, direction);
        show_action(out, &step);
        break;
    }
    return 1;
}

static int palace_keys(gt_work_t* w, const nav_snapshot_t* s, const uint8_t* has, gt_plan_t* out) {
    static const uint8_t seek_wolf[] = { PITS_WOLF, PITS_WOLF_LADDER, PITS_MIDDLE, PITS_LADDER, PITS_WEST };
    static const uint8_t leave_pits[] = { PITS_WOLF_LADDER, PITS_RISE_ORB, PITS_PLATE, PITS_LADDER, PITS_WEST };
    if (s->level == 13) {
        const nav_cell_t* timer_switch = nav_cell(s, 13, 34);
        if (s->x == 13 && s->y >= 34 && s->y <= 37 && timer_switch && timer_switch->code == 363 && timer_switch->north_side == 24) {
            candidate_t button = { .action = GT_ACTION_PALACE_BUTTON, .gate = -1, .warp = -1 };
            route_goals_add(&button.goals, s, 13, 34, N);
            if (can_reach(w, s, &button)) {
                show_action(out, &button);
                return 1;
            }
        }
        const nav_cell_t* fire_switch = nav_cell(s, 21, 35);
        if ((!has || !has[EAGLE_KEY]) && fire_switch && fire_switch->code == 390 && fire_switch->north_side == 24) {
            candidate_t button = { .action = GT_ACTION_PALACE_BUTTON, .gate = -1, .warp = -1 };
            route_goals_add(&button.goals, s, 21, 35, N);
            if (can_reach(w, s, &button)) {
                show_action(out, &button);
                return 1;
            }
        }
        if (pits_key(w, s, has, PALACE_KEY, out) || pits_key(w, s, has, EAGLE_KEY, out)) return 1;
        candidate_t lift;
        if ((!has || !has[WOLF_KEY]) && edge_walled(s, &k_gates[WOLF_RETURN_GATE]) && gate_action(w, s, WOLF_RETURN_GATE, has, &lift)) {
            show_action(out, &lift);
            return 1;
        }
    }
    if (s->level == 14) {
        const nav_cell_t* button = nav_cell(s, 7, 19);
        const nav_cell_t* passage = nav_cell(s, 7, 18);
        if (button && passage && nav_edge(button->walls, N) == NAV_EDGE_WALL && nav_edge(passage->walls, S) == NAV_EDGE_WALL) {
            candidate_t press = { .action = GT_ACTION_WOLF_BUTTON, .gate = -1, .warp = -1 };
            route_goals_add(&press.goals, s, 7, 19, S);
            if (can_reach(w, s, &press)) {
                show_action(out, &press);
                return 1;
            }
        }
        if (pits_key(w, s, has, WOLF_KEY, out)) return 1;
    }
    if (!has || !has[WOLF_KEY]) return pits_warp(w, s, has, seek_wolf, COUNT(seek_wolf), out);
    return pits_warp(w, s, has, leave_pits, COUNT(leave_pits), out);
}

int gt_plan_pits(gt_work_t* w, const nav_snapshot_t* s, int destination, const uint8_t* has, gt_plan_t* out) {
    static const uint8_t orb[] = { PITS_PLATE, PITS_LADDER, PITS_WEST };
    static const uint8_t palace[] = { PALACE_PORTAL, PITS_RISE_PALACE, PITS_EAST, PITS_LADDER, PITS_WEST, PITS_RISE_ORB };
    if (!start(w, s, out)) return 0;
    if (destination == 14) return pits_warp(w, s, has, orb, COUNT(orb), out);
    if (s->level == 13 && edge_walled(s, &k_gates[PALACE_DOOR]) && !(w->doors && w->doors->unlock)) {
        candidate_t c;
        if (gate_action(w, s, PALACE_DOOR, has, &c)) {
            show_action(out, &c);
            return timed_path(w, s, out);
        }
    }
    if ((!has || !has[PALACE_KEY]) && !(w->doors && w->doors->unlock) &&
        (s->level == 14 || edge_walled(s, &k_gates[PALACE_DOOR])))
        return palace_keys(w, s, has, out) && timed_path(w, s, out);
    return pits_warp(w, s, has, palace, COUNT(palace), out) && timed_path(w, s, out);
}

int gt_plan_faerie(gt_work_t* w, const nav_snapshot_t* s, const uint8_t* has, gt_plan_t* out) {
    if (!start(w, s, out) || s->level != 11 || (has && has[CLOVER])) return 0;
    const int trade = has && has[DAISY_CHAIN];
    candidate_t c = { .action = trade ? GT_ACTION_TRADE_FOR_CLOVER : GT_ACTION_TAKE_DAISY_CHAIN, .gate = -1, .warp = -1,
                      .item = trade ? CLOVER : DAISY_CHAIN };
    if (!take_from(s, c.item, &c.goals, &c.source) || !can_reach(w, s, &c)) return 0;
    show_action(out, &c);
    return 1;
}

int gt_palace_symbol_done(const nav_snapshot_t* s) {
    if (!s || s->level != 16) return 0;
    const nav_cell_t* west = nav_cell(s, 14, 5);
    const nav_cell_t* east = nav_cell(s, 20, 5);
    return (west && west->code == 432 && west->north_side == 33) || (east && east->code == 433 && east->north_side == 33);
}

int gt_palace_gatekeeper_done(const nav_snapshot_t* s) {
    if (!s || s->level != 17) return 0;
    const nav_cell_t* guardian = nav_cell(s, 13, 18);
    return guardian && guardian->code == 472 && guardian->auxiliary == 1;
}

static int palace_action(gt_work_t* w, const nav_snapshot_t* s, const uint8_t* has, int action, int item, int x, int y,
                         int face, gt_plan_t* out) {
    candidate_t c = { .action = action, .item = item, .gate = -1, .warp = -1 };
    if (face < 0) route_goals_beside(&c.goals, s, x, y);
    else route_goals_add(&c.goals, s, x, y, face);
    if (!can_reach(w, s, &c)) return c.goals.count && solve(w, s, &c.goals, has, out);
    show_action(out, &c);
    out->marker_x = x;
    out->marker_y = y;
    return 1;
}

static int palace_symbol(gt_work_t* w, const nav_snapshot_t* s, const uint8_t* has, gt_plan_t* out) {
    static const int sides[2] = { 14, 20 };
    if (gt_palace_symbol_done(s)) return 0;
    for (int i = 0; i < COUNT(sides); i++) {
        const nav_cell_t* frame = nav_cell(s, sides[i], 5);
        if (!frame || frame->code != 432 + i) continue;
        const int fitting = frame->north_side == 31 ? YANG : frame->north_side == 32 ? YIN : 0;
        if (has && fitting && has[fitting] && palace_action(w, s, has, GT_ACTION_PLACE_PALACE_SYMBOL, fitting, sides[i], 5, N, out))
            return 1;
    }
    for (int i = 0; i < COUNT(sides); i++) {
        const nav_cell_t* frame = nav_cell(s, sides[i], 5);
        if (!frame || frame->code != 432 + i) continue;
        if (frame->north_side == 30 && has && has[YIN] && has[YANG] &&
            palace_action(w, s, has, GT_ACTION_PLACE_PALACE_SYMBOL, YIN, sides[i], 5, N, out))
            return 1;
        const int fitted = frame->north_side == 31 ? YIN : frame->north_side == 32 ? YANG : 0;
        if (fitted && (!has || !has[fitted]) && palace_action(w, s, has, GT_ACTION_TAKE_PALACE_SYMBOL, fitted, sides[i], 5, N, out))
            return 1;
    }
    return 0;
}

static int palace_guardian(gt_work_t* w, const nav_snapshot_t* s, const uint8_t* has, gt_plan_t* out) {
    static const int orbs[] = { 178, 179, 181, MARIF, 183, SAFFRINI, 185 };
    const nav_cell_t* guardian = nav_cell(s, 13, 18);
    if (!guardian || guardian->code != 472 || gt_palace_gatekeeper_done(s)) return 0;
    for (int i = 0; i < COUNT(orbs); i++)
        if (!has || !has[orbs[i]]) return palace_action(w, s, has, GT_ACTION_FIND_ORB, orbs[i], 13, 18, N, out);
    const int action = guardian->lock == 2 ? GT_ACTION_GATEKEEPER_NO :
                       guardian->lock == 3 ? GT_ACTION_GATEKEEPER_YES : GT_ACTION_GATEKEEPER_TALK;
    return palace_action(w, s, has, action, 0, 13, 18, N, out);
}

int gt_plan_palace(gt_work_t* w, const nav_snapshot_t* s, const uint8_t* has, gt_palace_step_t step, int firebolt_ready,
                   gt_plan_t* out) {
    if (!start(w, s, out)) return 0;
    if (step == GT_PALACE_GATEKEEPER) return s->level == 17 && palace_guardian(w, s, has, out);
    if (s->level != 16) return 0;
    if (step == GT_PALACE_SYMBOLS) return palace_symbol(w, s, has, out);
    if (step == GT_PALACE_MARIF) return palace_action(w, s, has, GT_ACTION_SHRINK_MARIF, MARIF, 17, 18, -1, out);
    const nav_cell_t* exit = nav_cell(s, 20, 29);
    if (!exit || exit->code != 424) return 0;
    const int shard = has && has[MIRROR_SHARD];
    if (exit->lock == 2) return palace_action(w, s, has, GT_ACTION_TOWER_STAIRS, 0, 20, 29, E, out);
    if (shard) return palace_action(w, s, has, GT_ACTION_OPEN_TOWER, MIRROR_SHARD, 20, 29, E, out);
    if (!firebolt_ready && palace_action(w, s, has, GT_ACTION_GET_MIRROR_SHARD, MIRROR_SHARD, 20, 21, W, out)) return 1;
    return palace_action(w, s, has, GT_ACTION_OPEN_TOWER, 0, 19, 29, E, out);
}

void gt_diagnose(gt_work_t* w, const nav_snapshot_t* s, const route_goals_t* target, char* out, int cap) {
    int party = 0, with_goal = 0, regions = 0, closed = 0;
    if (!s || !s->valid || !target || cap <= 0) {
        if (cap > 0) out[0] = 0;
        return;
    }
    const int count = s->width * s->height;
    int16_t* mark = w->scratch.from;
    for (int i = 0; i < count; i++) mark[i] = 0;
    for (int start = 0; start < count; start++) {
        if (mark[start] || !route_cell_walkable(s, start % s->width, start / s->width)) continue;
        int head = 0, tail = 0, size = 0, has_party = 0, has_goal = 0;
        regions++;
        w->scratch.queue[tail++] = (int16_t)start;
        mark[start] = (int16_t)regions;
        while (head < tail) {
            const int at = w->scratch.queue[head++], x = at % s->width, y = at / s->width;
            size++;
            has_party |= x == s->x && y == s->y;
            for (int g = 0; g < target->count; g++) has_goal |= x == target->x[g] && y == target->y[g];
            for (int d = 0; d < 4; d++) {
                int nx, ny;
                nav_neighbour(x, y, d, &nx, &ny);
                if (route_edge(s, x, y, d, NULL) == ROUTE_EDGE_BLOCKED || !in_grid(s, nx, ny)) continue;
                const int next = ny * s->width + nx;
                if (mark[next]) continue;
                mark[next] = (int16_t)regions;
                w->scratch.queue[tail++] = (int16_t)next;
            }
        }
        if (has_party) party = size;
        if (has_goal) with_goal = size;
    }
    for (int i = 0; i < COUNT(k_gates); i++)
        if (k_gates[i].level == s->level && edge_walled(s, &k_gates[i])) closed++;
    snprintf(out, (size_t)cap,
             "%d regions over doors and passages; the party's has %d cells; the target's has %d cells; %d proven gates closed on "
             "this floor; no proven action reaches it",
             regions, party, with_goal, closed);
}
