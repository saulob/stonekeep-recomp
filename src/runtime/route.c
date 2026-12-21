#include "route.h"

#include <string.h>

#include "door_policy.h"
#include "gates.h"
#include "minimap.h"

static int opposite(int direction) { return (direction + 2) & 3; }

void route_doors_reset(route_doors_t* d) { memset(d, 0, sizeof *d); }

int route_doors_observe(route_doors_t* d, const nav_snapshot_t* s) {
    const int count = s->width * s->height;
    int seen = 0, forget = d->map_serial != s->map_serial;
    for (int i = 0; i < count && !forget; i++) forget = d->visited[i] && !(s->cells[i].flags & NAV_CELL_VISITED);
    if (forget) {
        seen = d->map_serial == s->map_serial;
        memset(d->sides, 0, sizeof d->sides);
        d->map_serial = s->map_serial;
    }
    for (int i = 0; i < count; i++) d->visited[i] = (uint8_t)(s->cells[i].flags & NAV_CELL_VISITED);
    for (int i = 0; i < count; i++)
        for (int direction = 0; direction < 4; direction++)
            if (nav_edge(s->cells[i].walls, direction) == NAV_EDGE_DOOR_OPEN && !(d->sides[i] & (1u << direction))) {
                d->sides[i] |= (uint8_t)(1u << direction);
                seen = 1;
            }
    return seen;
}

static int door_seen(const route_doors_t* d, const nav_snapshot_t* s, int x, int y, int direction) {
    return d && d->map_serial == s->map_serial && (d->sides[y * s->width + x] & (1u << direction));
}

int route_cell_walkable(const nav_snapshot_t* s, int x, int y) {
    const nav_cell_t* c = nav_cell(s, x, y);
    return c && nav_cell_open(*c);
}

/* The door routine asks only the party's own cell, so the side the party stands on decides. */
static int cheat_opens(const nav_snapshot_t* s, int x, int y, const route_doors_t* doors) {
    return doors && doors->unlock && door_lock_code(nav_cell(s, x, y)->code);
}

route_edge_t route_edge(const nav_snapshot_t* s, int x, int y, int direction, const route_doors_t* doors) {
    int nx, ny;
    if (!route_cell_walkable(s, x, y) || !nav_neighbour(x, y, direction, &nx, &ny) || !route_cell_walkable(s, nx, ny))
        return ROUTE_EDGE_BLOCKED;
    const nav_cell_t* a = nav_cell(s, x, y);
    const nav_edge_t here = nav_edge(a->walls, direction);
    if (here == NAV_EDGE_WALL) return gt_passage(s->level, x, y, direction, a->code) ? ROUTE_EDGE_PASSAGE : ROUTE_EDGE_BLOCKED;
    if (here != NAV_EDGE_DOOR_CLOSED) return ROUTE_EDGE_OPEN;
    if (s->level == 1 && a->code == 97) return ROUTE_EDGE_BLOCKED;
    if (gt_key_door(s, x, y, direction) || (s->level == 1 && door_lock_code(a->code)) ||
        (s->level == 2 && a->code == 147 && direction == NAV_SOUTH))
        return a->lock != -1 || cheat_opens(s, x, y, doors) ? ROUTE_EDGE_DOOR : ROUTE_EDGE_BLOCKED;
    if (door_seen(doors, s, x, y, direction) || door_seen(doors, s, nx, ny, opposite(direction))) return ROUTE_EDGE_DOOR;
    if (cheat_opens(s, x, y, doors)) return ROUTE_EDGE_DOOR;
    return a->code || nav_cell(s, nx, ny)->code ? ROUTE_EDGE_LOCKED : ROUTE_EDGE_DOOR;
}

static int unproven(const nav_snapshot_t* s, int x, int y, int direction, const route_doors_t* doors) {
    int nx, ny;
    nav_neighbour(x, y, direction, &nx, &ny);
    return !door_seen(doors, s, x, y, direction) && !door_seen(doors, s, nx, ny, opposite(direction));
}

static int explored(const nav_snapshot_t* s, int x, int y) { return minimap_cell_look(s, x, y, 0) == MM_CELL_EXPLORED; }

int route_cell_known(const nav_snapshot_t* s, int x, int y, int reveal) {
    return route_cell_walkable(s, x, y) && minimap_cell_shown(s, x, y, reveal);
}

int route_goals_add(route_goals_t* g, const nav_snapshot_t* s, int x, int y, int facing) {
    if (g->count >= ROUTE_GOALS_MAX || !route_cell_walkable(s, x, y)) return 0;
    for (int i = 0; i < g->count; i++)
        if (g->x[i] == x && g->y[i] == y && g->facing[i] == facing) return 0;
    g->x[g->count] = (int16_t)x;
    g->y[g->count] = (int16_t)y;
    g->facing[g->count] = (int8_t)(facing < 0 || facing > 3 ? -1 : facing);
    g->count++;
    return 1;
}

int route_goals_beside(route_goals_t* g, const nav_snapshot_t* s, int x, int y) {
    int added = 0;
    for (int direction = 0; direction < 4; direction++) {
        int nx, ny;
        nav_neighbour(x, y, direction, &nx, &ny);
        const nav_cell_t* c = nav_cell(s, nx, ny);
        if (!c || !nav_cell_open(*c) || nav_edge(c->walls, opposite(direction)) == NAV_EDGE_WALL) continue;
        added += route_goals_add(g, s, nx, ny, opposite(direction));
    }
    return added;
}

typedef struct {
    int unknown; /* unexplored cells may be used */
    int relaxed; /* doors that open and scripted cells may be used */
    int locked;  /* doors that may stay shut may be used */
} tier_t;

static unsigned step_flags(const nav_snapshot_t* s, int x, int y, route_edge_t edge) {
    unsigned f = edge == ROUTE_EDGE_DOOR      ? ROUTE_STEP_DOOR
               : edge == ROUTE_EDGE_LOCKED  ? ROUTE_STEP_LOCKED
               : edge == ROUTE_EDGE_PASSAGE ? ROUTE_STEP_PASSAGE
                                            : 0u;
    if (!explored(s, x, y)) f |= ROUTE_STEP_UNEXPLORED;
    if (nav_cell(s, x, y)->code) f |= ROUTE_STEP_SCRIPTED;
    return f;
}

static int search(const nav_snapshot_t* s, int start, tier_t t, const route_doors_t* doors, route_scratch_t* w,
                  int* examined) {
    const int count = s->width * s->height;
    int head = 0, tail = 0;
    for (int i = 0; i < count; i++) w->from[i] = -1;
    w->from[start] = (int16_t)start;
    w->queue[tail++] = (int16_t)start;
    while (head < tail) {
        const int at = w->queue[head++], x = at % s->width, y = at / s->width;
        ++*examined;
        if (w->goal[at]) return at;
        const int code = nav_cell(s, x, y)->code;
        if (at != start && s->level == 13 && (code == 61 || code == 389)) continue;
        for (int direction = 0; direction < 4; direction++) {
            int nx, ny;
            nav_neighbour(x, y, direction, &nx, &ny);
            const route_edge_t edge = route_edge(s, x, y, direction, doors);
            if (edge == ROUTE_EDGE_BLOCKED || (edge == ROUTE_EDGE_DOOR && !t.relaxed) || (edge == ROUTE_EDGE_LOCKED && !t.locked))
                continue;
            const int next = ny * s->width + nx;
            if (w->from[next] >= 0) continue;
            if (!(t.unknown ? route_cell_known(s, nx, ny, 1) : explored(s, nx, ny))) continue;
            const int next_code = nav_cell(s, nx, ny)->code;
            if (!w->goal[next] && next_code && (!t.relaxed || (s->level == 20 && next_code == 516)))
                continue;
            w->from[next] = (int16_t)at;
            w->queue[tail++] = (int16_t)next;
        }
    }
    return -1;
}

/* Writes the searched path after the first `base` cells of `out`; with a base, its first cell is the last one already there. */
static void trace(const nav_snapshot_t* s, int start, int goal, const route_doors_t* doors, const route_scratch_t* w,
                  route_t* out, int base) {
    const int first = base > 0 ? base - 1 : 0;
    int n = first;
    for (int at = goal;; at = w->from[at]) {
        out->x[n] = (int16_t)(at % s->width);
        out->y[n] = (int16_t)(at / s->width);
        n++;
        if (at == start) break;
    }
    for (int i = first, j = n - 1; i < j; i++, j--) {
        const int16_t x = out->x[i], y = out->y[i];
        out->x[i] = out->x[j];
        out->y[i] = out->y[j];
        out->x[j] = x;
        out->y[j] = y;
    }
    out->count = n;
    out->steps = n - 1;
    if (!base) out->step[0] = 0;
    for (int i = first + 1; i < n; i++) {
        int direction = 0;
        for (int d = 0; d < 4; d++) {
            int nx, ny;
            nav_neighbour(out->x[i - 1], out->y[i - 1], d, &nx, &ny);
            if (nx == out->x[i] && ny == out->y[i]) direction = d;
        }
        const route_edge_t edge = route_edge(s, out->x[i - 1], out->y[i - 1], direction, doors);
        unsigned f = step_flags(s, out->x[i], out->y[i], edge);
        if ((edge == ROUTE_EDGE_DOOR || edge == ROUTE_EDGE_LOCKED) && unproven(s, out->x[i - 1], out->y[i - 1], direction, doors))
            f |= cheat_opens(s, out->x[i - 1], out->y[i - 1], doors) ? ROUTE_STEP_UNLOCKED : ROUTE_STEP_UNPROVEN;
        out->step[i] = (uint8_t)f;
        out->flags |= f;
        out->doors += (f & ROUTE_STEP_DOOR) != 0;
        out->unexplored += (f & ROUTE_STEP_UNEXPLORED) != 0;
        out->scripted += (f & ROUTE_STEP_SCRIPTED) != 0;
        out->locked += (f & ROUTE_STEP_LOCKED) != 0;
        out->unproven += (f & ROUTE_STEP_UNPROVEN) != 0;
        out->unlocked += (f & ROUTE_STEP_UNLOCKED) != 0;
        out->passages += (f & ROUTE_STEP_PASSAGE) != 0;
    }
}

static void clear(route_t* out) {
    out->found = out->steps = out->count = out->tier = out->goal = 0;
    out->flags = 0;
    out->doors = out->unexplored = out->scripted = out->locked = out->unproven = out->unlocked = out->passages = out->examined = 0;
}

static int run_from(const nav_snapshot_t* s, int start, const tier_t* tiers, int tier_count, const route_doors_t* doors,
                    route_scratch_t* w, route_t* out, int base) {
    for (int i = 0; i < tier_count; i++) {
        const int at = search(s, start, tiers[i], doors, w, &out->examined);
        if (at < 0) continue;
        out->found = 1;
        if (out->tier < i + 1) out->tier = i + 1;
        out->goal = w->goal[at] - 1;
        trace(s, start, at, doors, w, out, base);
        return 1;
    }
    return 0;
}

static int run(const nav_snapshot_t* s, int start, const tier_t* tiers, int tier_count, const route_doors_t* doors,
               route_scratch_t* w, route_t* out) {
    return run_from(s, start, tiers, tier_count, doors, w, out, 0);
}

static const tier_t k_tiers[5] = { { 0, 0, 0 }, { 0, 1, 0 }, { 1, 0, 0 }, { 1, 1, 0 }, { 1, 1, 1 } };

static int mark_goals(const nav_snapshot_t* s, const route_goals_t* goals, int only, route_scratch_t* scratch) {
    int any = 0;
    memset(scratch->goal, 0, (size_t)(s->width * s->height));
    for (int i = goals->count - 1; i >= 0; i--)
        if ((only < 0 || only == i) && route_cell_walkable(s, goals->x[i], goals->y[i])) {
            scratch->goal[goals->y[i] * s->width + goals->x[i]] = (int8_t)(i + 1);
            any = 1;
        }
    return any;
}

/* The side to take where two ways round a ring meet again: on level01a, the one its blue light was seen to take. */
typedef struct {
    int8_t level, goal_x, goal_y, via_x, via_y;
} guide_t;

static const guide_t k_guides[] = { { 15, 3, 23, 5, 22 } };

int route_guide_count(void) { return (int)(sizeof k_guides / sizeof k_guides[0]); }

static int guided(const nav_snapshot_t* s, int start, const guide_t* g, int tier, int goal, const route_goals_t* goals,
                  const route_doors_t* doors, route_scratch_t* w, route_t* out) {
    const int via = g->via_y * s->width + g->via_x;
    clear(out);
    if (start == via || !route_cell_walkable(s, g->via_x, g->via_y)) return 0;
    memset(w->goal, 0, (size_t)(s->width * s->height));
    w->goal[via] = 1;
    if (!run(s, start, &k_tiers[tier], 1, doors, w, out)) return 0;
    const int base = out->count;
    if (!mark_goals(s, goals, goal, w) || !run_from(s, via, &k_tiers[tier], 1, doors, w, out, base)) return 0;
    out->tier = tier + 1;
    for (int i = base; i < out->count; i++)
        for (int j = 0; j + 1 < base; j++)
            if (out->x[i] == out->x[j] && out->y[i] == out->y[j]) return 0; /* the way there and back crosses itself */
    return 1;
}

int route_find_goals(const nav_snapshot_t* s, int fx, int fy, const route_goals_t* goals, const route_doors_t* doors,
                     route_scratch_t* scratch, route_t* out) {
    clear(out);
    if (!s || !goals || !route_cell_walkable(s, fx, fy)) return 0;
    const int start = fy * s->width + fx;
    if (!mark_goals(s, goals, -1, scratch) || !run(s, start, k_tiers, 5, doors, scratch, out)) return 0;
    const int plain_steps = out->steps, reached = out->goal;
    for (int i = 0; i < route_guide_count(); i++) {
        const guide_t* g = &k_guides[i];
        if (g->level != s->level || goals->x[reached] != g->goal_x || goals->y[reached] != g->goal_y) continue;
        /* A narrow tier may reach the guide's cell only the wrong way round, so each is tried. */
        for (int tier = 0; tier < 5 && !k_tiers[tier].locked; tier++)
            if (guided(s, start, g, tier, reached, goals, doors, scratch, out) && out->steps <= plain_steps + ROUTE_GUIDE_SLACK)
                return 1;
        clear(out);
        mark_goals(s, goals, -1, scratch);
        return run(s, start, k_tiers, 5, doors, scratch, out);
    }
    return 1;
}

int route_find(const nav_snapshot_t* s, int fx, int fy, int tx, int ty, int reveal, const route_doors_t* doors,
               route_scratch_t* scratch, route_t* out) {
    static const tier_t known[3] = { { 0, 0, 0 }, { 0, 1, 0 }, { 0, 1, 1 } };
    clear(out);
    if (!s || !route_cell_walkable(s, fx, fy) || !route_cell_known(s, tx, ty, reveal)) return 0;
    memset(scratch->goal, 0, (size_t)(s->width * s->height));
    scratch->goal[ty * s->width + tx] = 1;
    return reveal ? run(s, fy * s->width + fx, k_tiers, 5, doors, scratch, out)
                  : run(s, fy * s->width + fx, known, 3, doors, scratch, out);
}

int route_first_direction(const route_t* r) {
    if (!r->found || r->count < 2) return -1;
    for (int d = 0; d < 4; d++) {
        int nx, ny;
        nav_neighbour(r->x[0], r->y[0], d, &nx, &ny);
        if (nx == r->x[1] && ny == r->y[1]) return d;
    }
    return -1;
}
