#include "gates.h"

#include <stdio.h>
#include <string.h>

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

enum { N = NAV_NORTH, W = NAV_WEST, S = NAV_SOUTH, E = NAV_EAST };
enum { HAM3 = 71, KEY_KY07 = 158, ANKH = 232, CIRC = 233, CRES = 234, CROS = 235 };

static const uint8_t k_wall_bit[4] = { 0x08, 0x02, 0x04, 0x01 };

/* Level 2: the lock is cell 121 at (6, 19); the key's type in hand with phase 0x13 makes 0x45B392 clear the east wall of
 * (4, 19) and the west wall of (5, 19). Level 12: phase 0x12C is the melee routine's strike at the wall ahead (0x437AB7).
 * Code 339 at (21, 27) takes the damage from its field 5 (5 at the floor's first init) and opens at 0 whatever the weapon;
 * code 340 at (24, 16) opens only for HAM3 in the attacker's hand. */
static const gt_gate_t k_gates[] = {
    { 2, GT_ACTION_USE_KEY, 4, 19, E, { 6, -1 }, { 19, -1 }, { S, -1 }, KEY_KY07 },
    { 12, GT_ACTION_STRIKE, 21, 27, W, { 21, -1 }, { 27, -1 }, { W, -1 }, 0 },
    { 12, GT_ACTION_STRIKE, 24, 16, N, { 24, -1 }, { 16, -1 }, { N, -1 }, HAM3 },
};

/* Pushed walls (cell codes 53-59, 161 around 0x42C7E5): the forward key's phase 3 clears the party's side, the step goes
 * through and phase 2 of the cell reached sets it again. Only floors whose level handler leaves the walls alone are here:
 * level02's and level13a's are a bare `ret`, level03's starts an ambient sound. */
static const struct { int8_t level, x, y, dir; } k_passages[] = {
    { 2, 10, 4, S }, { 2, 10, 5, N }, { 2, 10, 11, S }, { 2, 10, 12, N }, { 2, 22, 13, S }, { 2, 22, 14, N },
    { 3, 24, 20, E }, { 3, 25, 20, W }, { 3, 27, 29, S }, { 3, 27, 30, N },
    { 17, 6, 4, E }, { 17, 7, 4, W }, { 17, 11, 4, E }, { 17, 12, 4, W }, { 17, 16, 3, E }, { 17, 17, 3, W },
    { 17, 4, 7, E }, { 17, 5, 7, W }, { 17, 13, 7, S }, { 17, 13, 8, N }, { 17, 12, 8, S }, { 17, 12, 9, N },
    { 17, 18, 9, E }, { 17, 19, 9, W }, { 17, 4, 11, E }, { 17, 5, 11, W }, { 17, 11, 18, N },
};

/* Code 161 is 53's callback; 162 (level03's (24, 20)) speaks once, then is 55's. */
static int passage_code(int code, int direction) {
    static const uint8_t mask[7] = { 0x8, 0x4, 0x1, 0x2, 0xC, 0x3, 0xF };
    const int m = code == 161 ? 0x8 : code == 162 ? 0x1 : code >= 53 && code <= 59 ? mask[code - 53] : 0;
    return (m & k_wall_bit[direction]) != 0;
}

int gt_passage(int level, int x, int y, int direction, int code) {
    if (direction < 0 || direction > 3 || !passage_code(code, direction)) return 0;
    for (int i = 0; i < COUNT(k_passages); i++)
        if (k_passages[i].level == level && k_passages[i].x == x && k_passages[i].y == y && k_passages[i].dir == direction) return 1;
    return 0;
}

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
};

/* The MAZ's chest contents and creatures: the record's cell is where the item is, or where its carrier starts. */
static const struct { int8_t level, x, y; int16_t item; int8_t how; } k_sources[] = {
    { 2, 21, 5, KEY_KY07, GT_SOURCE_CARRIER },
    { 12, 20, 27, HAM3, GT_SOURCE_CHEST },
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
    return nav_edge(nav_cell(s, g->edge_x, g->edge_y)->walls, g->edge_dir) == NAV_EDGE_WALL ||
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
    return route_find_goals(&w->snap, x, y, goals, NULL, &w->scratch, &w->route);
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
    int x, y;
    memset(where, 0, sizeof *where);
    if (!gt_item_source(s->level, item, &x, &y, source)) return 0;
    route_goals_beside(where, s, x, y);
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

/* The action on the shortest chain to the target, the nearest of those, that can be done from where the party is: nothing is
 * suggested for a gate or a warp the party cannot get to yet, nor a gate the chain does not need. */
static int solve(gt_work_t* w, const nav_snapshot_t* s, const route_goals_t* target, const uint8_t* has, gt_plan_t* out) {
    candidate_t best, c;
    memset(&best, 0, sizeof best);
    for (int i = 0; i < COUNT(k_gates); i++) {
        const gt_gate_t* g = &k_gates[i];
        if (g->level != s->level || !edge_walled(&w->snap, g)) continue;
        memset(&c, 0, sizeof c);
        c.gate = i;
        c.warp = -1;
        c.item = g->item;
        if (g->item && !(has && has[g->item])) {
            if (!take_from(s, g->item, &c.goals, &c.source)) continue;
            c.action = GT_ACTION_TAKE_ITEM;
        } else {
            stands(s, g, &c.goals);
            c.action = g->kind;
        }
        if (!can_reach(w, s, &c)) continue;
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
    out->action = best.action;
    out->gate = best.gate;
    out->warp = best.warp;
    out->item = best.item;
    out->source = best.source;
    out->goals = best.goals;
    marker_of(&out->goals, &out->marker_x, &out->marker_y);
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
    int best = -1, best_steps = 0;
    route_goals_t stand;
    for (int i = 0; i < COUNT(k_warps); i++) {
        const gt_warp_t* v = &k_warps[i];
        if (v->level != s->level || v->to_level != level || missing_item(v, has) != 0) continue;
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
        if (v->level != s->level || v->to_level != level || missing_item(v, has) != 0) continue;
        warp_stand(s, v, &stand);
        if (stand.count && solve(w, s, &stand, has, out)) return 1;
    }
    return 0;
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
