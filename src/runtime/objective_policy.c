#include "objective_policy.h"

#include "gates.h"

#include <stdio.h>
#include <string.h>

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* Item types: OBJTYPE.DEF in GROUP24, a record's index. */
enum {
    T_DIARY = 41, T_RC01 = 105, T_CYLN = 127, T_FETH = 133, T_KY18 = 169,
    T_MERC = 178, T_VENU = 179, T_EART = 180, T_MARS = 181, T_JUPI = 182, T_SATU = 183, T_URAN = 184, T_NEPT = 185, T_PLUT = 186,
    T_ANKH = 232, T_CIRC = 233, T_CRES = 234, T_CROS = 235, T_STAT = 236
};
enum { N = NAV_NORTH, W = NAV_WEST, S = NAV_SOUTH, E = NAV_EAST };

#define HAS(...) { OB_TEST_HAS_ANY, { __VA_ARGS__ } }
#define ALL(...) { OB_TEST_HAS_ALL, { __VA_ARGS__ } }
#define VISITED(l) { OB_TEST_VISITED, { l } }
#define FLAG(f) { OB_TEST_FLAG, { f } }
#define LIES(t) { OB_TEST_LIES, { t } }
#define FLOOR(x, y) { OB_PLACE_BESIDE, OB_HOW_FLOOR, x, y, -1 }
#define CREATED(x, y) { OB_PLACE_BESIDE, OB_HOW_CREATED, x, y, -1 }
#define CHEST(x, y) { OB_PLACE_BESIDE, OB_HOW_CONTAINER, x, y, -1 }
#define CARRIER(x, y) { OB_PLACE_BESIDE, OB_HOW_CARRIED, x, y, -1 }

/* Floors are the game's own level indexes (0x69C6A0). Items and carriers are the MAZ files' (or the level init's, for the
 * journal and the ankh); a floor's exit has no places: the stairways below lead there. The journal is never held: taking it
 * sets its flag and frees its record. docs/reverse-engineering.md has the evidence. */
static const ob_objective_t k_objectives[] = {
    { "entrance.descend", 0, 1, OB_EXIT, OB_PROVEN, { VISITED(1) }, { { 0 } } },
    { "ruins.journal", 1, 1, 0, OB_PROVEN, { FLAG(OB_FLAG_JOURNAL), LIES(T_DIARY) }, { CREATED(10, 5) } },
    { "ruins.afri_orb", 1, 1, OB_KEEP, OB_PARTIAL, { HAS(T_SATU) }, { CARRIER(14, 13) } },
    { "ruins.descend", 1, 2, OB_EXIT, OB_PROVEN, { VISITED(2) }, { { 0 } } },
    { "ruins2.runecaster", 2, 2, 0, OB_PROVEN, { HAS(T_RC01) }, { FLOOR(11, 14) } },
    { "sewers.cylinders", 2, 3, 0, OB_PARTIAL, { HAS(T_CYLN, T_STAT) }, { FLOOR(3, 16), FLOOR(14, 30) } },
    { "sewers.statue", 2, 3, 0, OB_PARTIAL, { HAS(T_STAT) }, { CARRIER(23, 21) } },
    { "ruins2.mines", 2, 4, OB_EXIT, OB_PARTIAL, { VISITED(4) }, { { 0 } } },
    { "mines.aquila_orb", 3, 4, OB_KEEP, OB_PROVEN, { HAS(T_VENU) }, { CHEST(18, 28) } },
    { "mines.descend", 3, 5, OB_EXIT, OB_PROVEN, { VISITED(5) }, { { 0 } } },
    { "mines2.temple", 4, 6, OB_EXIT, OB_PARTIAL, { VISITED(6) }, { { 0 } } },
    { "temple.descend", 5, 7, OB_EXIT, OB_PROVEN, { VISITED(7) }, { { 0 } } },
    { "throggi.descend", 6, 8, OB_EXIT, OB_PARTIAL, { VISITED(8) }, { { 0 } } },
    { "fg1.feather", 7, 8, 0, OB_PARTIAL, { HAS(T_FETH) }, { FLOOR(27, 27), CARRIER(27, 27) } },
    { "clanhall.smith_key", 7, 10, 0, OB_PARTIAL, { HAS(T_KY18) }, { CARRIER(2, 7) } },
    { "fg1.onward", 7, 9, OB_EXIT, OB_PROVEN, { VISITED(9) }, { { 0 } } },
    { "faerie.yoth_orb", 8, 11, OB_KEEP, OB_PARTIAL, { HAS(T_NEPT) }, { CARRIER(15, 26) } },
    { "fg2.ice", 8, 12, OB_EXIT, OB_PROVEN, { VISITED(12) }, { { 0 } } },
    { "ice.helion_orb", 9, 12, OB_KEEP, OB_PROVEN, { HAS(T_MERC) }, { CARRIER(31, 3) } },
    { "ice.gate", 9, 13, OB_EXIT, OB_PROVEN, { VISITED(13) }, { { 0 } } },
    { "pits.saffrini_orb", 10, 14, OB_KEEP, OB_PARTIAL, { HAS(T_URAN) }, { FLOOR(19, 4) } },
    { "gate.palace", 10, 16, OB_EXIT, OB_UNKNOWN, { VISITED(16) }, { { 0 } } },
    { "palace.towers", 11, 17, OB_EXIT, OB_UNKNOWN, { VISITED(17) }, { { 0 } } },
    { "tower1.ankh", 12, 17, OB_KEEP, OB_PROVEN, { HAS(T_ANKH) }, { CREATED(6, 4) } },
    { "tower1.climb", 12, 18, OB_EXIT, OB_PROVEN, { VISITED(18) }, { { 0 } } },
    { "tower2.crescent", 13, 18, OB_KEEP, OB_PROVEN, { HAS(T_CRES) }, { FLOOR(14, 5) } },
    { "tower2.cross", 13, 18, OB_KEEP, OB_PROVEN, { HAS(T_CROS) }, { FLOOR(4, 12) } },
    { "tower2.climb", 13, 19, OB_EXIT, OB_PROVEN, { VISITED(19) }, { { 0 } } },
    { "tower3.circle", 14, 19, OB_KEEP, OB_PROVEN, { HAS(T_CIRC) }, { FLOOR(1, 5) } },
    { "tower3.climb", 14, 20, OB_EXIT, OB_PROVEN, { VISITED(20) }, { { 0 } } },
    { "tower4.khull", 15, 20, OB_KEEP, OB_PROVEN, { ALL(T_EART, T_PLUT) }, { CARRIER(5, 10) } },
    { "tower4.orbs", 15, 20, 0, OB_PARTIAL,
      { ALL(T_MERC, T_VENU, T_MARS, T_JUPI, T_EART, T_SATU, T_URAN, T_NEPT, T_PLUT) }, { { 0 } } },
};

_Static_assert(COUNT(k_objectives) <= OB_OBJECTIVES_MAX, "the done bits are one 64-bit word");

int ob_count(void) { return COUNT(k_objectives); }

const ob_objective_t* ob_at(int index) { return index >= 0 && index < COUNT(k_objectives) ? &k_objectives[index] : NULL; }

int ob_index_of(const char* id) {
    for (int i = 0; id && i < COUNT(k_objectives); i++)
        if (!strcmp(k_objectives[i].id, id)) return i;
    return -1;
}

/* The circle's region on level13c is entered only where level13b's crescent warp arrives (tools/objective_regions.py). */
static const struct { const char* id; int8_t floor; } k_entries[] = {
    { "tower3.circle", 18 },
};

int ob_entry(int index) {
    const ob_objective_t* o = ob_at(index);
    for (int i = 0; o && i < COUNT(k_entries); i++)
        if (!strcmp(k_entries[i].id, o->id)) return k_entries[i].floor;
    return -1;
}

int ob_type_needed(int type) {
    if (gt_item_needed(type)) return 1;
    for (int i = 0; i < COUNT(k_objectives); i++)
        for (int t = 0; t < 2; t++) {
            const ob_test_t* test = &k_objectives[i].done[t];
            if (test->kind != OB_TEST_HAS_ANY && test->kind != OB_TEST_HAS_ALL) continue;
            for (int k = 0; k < OB_TYPES_PER_TEST && test->value[k]; k++)
                if (test->value[k] == type) return 1;
        }
    return 0;
}

int ob_test_passes(const ob_test_t* t, const ob_facts_t* f) {
    switch (t->kind) {
    case OB_TEST_HAS_ANY:
    case OB_TEST_HAS_ALL: {
        int any = 0, all = 1;
        for (int k = 0; k < OB_TYPES_PER_TEST && t->value[k]; k++) {
            const int held = t->value[k] > 0 && t->value[k] < OB_TYPES && f->has[t->value[k]];
            any |= held;
            all &= held;
        }
        return t->kind == OB_TEST_HAS_ANY ? any : all && t->value[0];
    }
    case OB_TEST_VISITED: {
        const int level = t->value[0];
        return level == f->level || (level >= 0 && level < 32 && (f->visited >> level & 1u));
    }
    case OB_TEST_FLAG: return t->value[0] > 0 && t->value[0] < OB_FLAG_COUNT && f->flag[t->value[0]];
    default: return 0;
    }
}

int ob_done(int index, const ob_facts_t* f) {
    const ob_objective_t* o = ob_at(index);
    return o && (ob_test_passes(&o->done[0], f) || ob_test_passes(&o->done[1], f));
}

/* ---- floors */

/* SK.EXE's floor-change callbacks (0x42CFEE) decoded from the cell scripts each level init sets, and run under Unicorn on
 * the MAZ grids; tests/objectives_retail.py decodes them again. */
static const ob_stairway_t k_stairways[] = {
    { 15, 3, 2, S, 1, 3, 3, OB_PROVEN },     { 15, 25, 2, S, 1, 25, 3, OB_PROVEN },   { 15, 3, 23, N, 1, 3, 22, OB_PROVEN },
    { 15, 25, 23, N, 1, 25, 22, OB_PROVEN }, { 1, 3, 2, S, 15, -1, -1, OB_PROVEN },   { 1, 3, 23, N, 15, -1, -1, OB_PROVEN },
    { 1, 25, 23, N, 15, -1, -1, OB_PROVEN }, { 1, 5, 11, N, 2, 2, 7, OB_PROVEN },     { 1, 25, 7, W, 2, 18, 2, OB_PROVEN },
    { 2, 2, 6, S, 1, 5, 10, OB_PROVEN },     { 2, 17, 2, E, 1, 24, 7, OB_PROVEN },    { 2, 17, 10, E, 3, 23, 17, OB_PROVEN },
    { 2, 23, 16, N, 3, 28, 22, OB_PROVEN },  { 2, 25, 4, N, 3, 30, 10, OB_PROVEN },   { 2, 23, 25, S, 4, 32, 19, OB_PROVEN },
    { 3, 24, 17, W, 2, 18, 10, OB_PROVEN },  { 3, 28, 21, S, 2, 23, 15, OB_PROVEN },  { 3, 30, 9, S, 2, 25, 3, OB_PROVEN },
    { 4, 14, 3, N, 5, 16, 20, OB_PROVEN },   { 4, 32, 18, S, 2, 23, 25, OB_PROVEN },  { 5, 16, 19, S, 4, 14, 2, OB_PROVEN },
    { 5, 2, 10, W, 6, -1, -1, OB_PARTIAL },  { 6, 2, 8, S, 7, 2, 6, OB_PROVEN },      { 6, 32, 5, N, 5, 1, 10, OB_PROVEN },
    { 7, 2, 7, N, 6, 2, 9, OB_PROVEN },      { 7, 5, 30, S, 8, -1, -1, OB_PARTIAL },  { 8, 5, 17, W, 9, 4, 17, OB_PROVEN },
    { 8, 7, 3, N, 9, 7, 2, OB_PROVEN },      { 8, 12, 23, W, 10, 8, 4, OB_PROVEN },   { 8, 27, 13, E, 7, 5, 31, OB_PROVEN },
    { 9, 5, 17, W, 8, -1, -1, OB_PROVEN },   { 9, 5, 27, E, 12, 17, 11, OB_PROVEN },  { 9, 7, 3, N, 8, -1, -1, OB_PROVEN },
    { 10, 8, 5, N, 8, 11, 23, OB_PROVEN },   { 12, 17, 12, N, 9, 6, 27, OB_PROVEN },  { 12, 31, 12, S, 13, 13, 32, OB_PROVEN },
    { 13, 13, 31, S, 12, 31, 13, OB_PROVEN }, { 17, 9, 15, W, 18, 1, 13, OB_PROVEN }, { 17, 13, 12, N, 18, 7, 9, OB_PROVEN },
    { 17, 17, 5, S, 21, 8, 1, OB_PROVEN },   { 18, 2, 13, W, 17, 8, 15, OB_PROVEN },  { 18, 7, 8, N, 19, 5, 7, OB_PROVEN },
    { 18, 7, 8, S, 17, 13, 11, OB_PROVEN },  { 18, 15, 3, W, 19, 11, 5, OB_PROVEN },  { 19, 5, 6, N, 20, 5, 3, OB_PROVEN },
    { 19, 5, 6, S, 18, 7, 7, OB_PROVEN },    { 19, 12, 5, W, 18, 14, 3, OB_PROVEN },  { 20, 5, 2, S, 19, 5, 5, OB_PROVEN },
    { 21, 8, 2, N, 17, 17, 6, OB_PROVEN },
};

int ob_stairway_count(void) { return COUNT(k_stairways); }

const ob_stairway_t* ob_stairway_at(int index) { return index >= 0 && index < COUNT(k_stairways) ? &k_stairways[index] : NULL; }

int ob_next_floor(int from, int to) {
    int previous[NAV_LEVELS], queue[NAV_LEVELS], head = 0, tail = 0;
    if (from < 0 || to < 0 || from >= NAV_LEVELS || to >= NAV_LEVELS || from == to) return -1;
    for (int i = 0; i < NAV_LEVELS; i++) previous[i] = -1;
    previous[from] = from;
    queue[tail++] = from;
    while (head < tail) {
        const int at = queue[head++];
        if (at == to) break;
        for (int i = 0; i < COUNT(k_stairways); i++) {
            const int next = k_stairways[i].to;
            if (k_stairways[i].from != at || previous[next] >= 0) continue;
            previous[next] = at;
            queue[tail++] = next;
        }
    }
    if (previous[to] < 0) return -1;
    int step = to;
    while (previous[step] != from) step = previous[step];
    return step;
}

/* The party may already have stepped out of the stairwell when the new floor has settled. */
#define OB_ARRIVAL_SLACK 2

int ob_floor_change_proven(int from, int to, int x, int y) {
    for (int i = 0; i < COUNT(k_stairways); i++) {
        const ob_stairway_t* s = &k_stairways[i];
        if (s->from != from || s->to != to) continue;
        if (s->arrive_x < 0) return 1;
        const int dx = x - s->arrive_x, dy = y - s->arrive_y;
        if ((dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy) <= OB_ARRIVAL_SLACK) return 1;
    }
    return gt_warp_arrives(from, to, x, y);
}

static const char* const k_floor_files[NAV_LEVELS] = {
    "level00", "level01", "level02", "level03", "level04a", "level04b", "level05a", "level05b", "level06a", "level06b",
    "level07", "level08", "level09", "level10a", "level10b", "level01a", "level12", "level13a", "level13b", "level13c",
    "level13d", "level13e", "end_game",
};

const char* ob_floor_file(int level) { return level >= 0 && level < NAV_LEVELS ? k_floor_files[level] : NULL; }

/* ---- progress */

void ob_tracker_reset(ob_tracker_t* t) {
    memset(t, 0, sizeof *t);
    t->current = -1;
    t->completed = -1;
}

static int is_done(uint64_t done, int i) { return (int)(done >> i & 1u); }

int ob_select(uint64_t done, int level) {
    int stages = 0, open = -1;
    for (int i = 0; i < COUNT(k_objectives); i++)
        if (k_objectives[i].stage + 1 > stages) stages = k_objectives[i].stage + 1;
    /* A stage ends when its exit, or any later one, is done: progress out of order still counts. */
    for (int s = stages - 1; s >= 0 && open < 0; s--)
        for (int i = 0; i < COUNT(k_objectives); i++)
            if (k_objectives[i].stage == s && (k_objectives[i].flags & OB_EXIT) && is_done(done, i)) open = s + 1;
    if (open < 0) open = 0;
    for (int i = 0; i < COUNT(k_objectives); i++) {
        const ob_objective_t* o = &k_objectives[i];
        if (o->stage < open && (o->flags & OB_KEEP) && o->level == level && !is_done(done, i)) return i;
    }
    for (int i = 0; i < COUNT(k_objectives); i++)
        if (k_objectives[i].stage == open && !is_done(done, i)) return i;
    return -1;
}

static uint64_t evaluate(const ob_facts_t* f) {
    uint64_t bits = 0;
    for (int i = 0; i < COUNT(k_objectives); i++)
        if (ob_done(i, f)) bits |= (uint64_t)1 << i;
    return bits;
}

static void remember(ob_tracker_t* t, int index) {
    if (t->recent_count < OB_RECENT) t->recent_count++;
    memmove(&t->recent[1], &t->recent[0], sizeof t->recent[0] * (size_t)(t->recent_count - 1));
    t->recent[0] = index;
}

int ob_track(ob_tracker_t* t, const ob_facts_t* f, int quiet) {
    const uint64_t now = evaluate(f);
    if (!t->ready || quiet) {
        const uint64_t before = t->done;
        const int current = t->current;
        t->ready = 1;
        t->done = now;
        t->current = ob_select(now, f->level);
        t->recent_count = 0;
        for (int i = 0; i < COUNT(k_objectives); i++)
            if (is_done(now, i)) remember(t, i);
        const int changed = before != now || current != t->current;
        if (changed) t->serial++;
        return changed;
    }
    const uint64_t newly = now & ~t->done;
    t->done |= newly;
    const int current = ob_select(t->done, f->level);
    if (!newly && current == t->current) return 0;
    for (int i = 0; i < COUNT(k_objectives); i++)
        if (is_done(newly, i)) remember(t, i);
    int notice[2] = { OB_NOTICE_NONE, OB_NOTICE_NONE };
    if (t->current >= 0 && is_done(newly, t->current)) {
        notice[0] = OB_NOTICE_COMPLETED;
        if (current >= 0) notice[1] = OB_NOTICE_UPDATED;
        t->completed = t->current;
    } else if (current != t->current && current >= 0) {
        notice[0] = OB_NOTICE_UPDATED;
    }
    if (notice[0] != OB_NOTICE_NONE) {
        t->notice[0] = notice[0];
        t->notice[1] = notice[1];
        t->notice_serial++;
    }
    t->current = current;
    t->serial++;
    return 1;
}

int ob_pending(const ob_tracker_t* t, int* out, int max) {
    int n = 0;
    if (!t->ready) return 0;
    int open = 0;
    for (int i = 0; i < COUNT(k_objectives); i++)
        if ((k_objectives[i].flags & OB_EXIT) && is_done(t->done, i) && k_objectives[i].stage + 1 > open)
            open = k_objectives[i].stage + 1;
    for (int i = 0; i < COUNT(k_objectives) && n < max; i++) {
        const ob_objective_t* o = &k_objectives[i];
        if (o->stage < open && (o->flags & OB_KEEP) && !is_done(t->done, i) && i != t->current) out[n++] = i;
    }
    return n;
}

/* ---- where to go on this floor */

static void add_marker(ob_goal_t* g, int before, int x, int y) {
    if (g->goals.count > before && g->marker_x < 0) {
        g->marker_x = x;
        g->marker_y = y;
    }
}

/* An item not on the cells can only be where something holds it. */
static int may_hold(const ob_place_t* p) { return p->how == OB_HOW_CONTAINER || p->how == OB_HOW_CARRIED; }

static void goal_here(const ob_objective_t* o, const nav_snapshot_t* s, const ob_live_t* live, ob_goal_t* out) {
    int places = 0;
    if (live && live->state == OB_LIVE_ON_FLOOR) {
        out->live = 1;
        out->how = live->carried ? OB_HOW_CARRIED : OB_HOW_FLOOR;
        for (int i = 0; i < live->count && i < OB_PLACES_MAX; i++) {
            const int before = out->goals.count;
            places++;
            route_goals_beside(&out->goals, s, live->x[i], live->y[i]);
            add_marker(out, before, live->x[i], live->y[i]);
        }
    } else if (!live || live->state != OB_LIVE_ABSENT) {
        for (int i = 0; i < OB_PLACES_MAX; i++) {
            const ob_place_t* p = &o->place[i];
            if (p->kind == OB_PLACE_NONE || (live && live->state == OB_LIVE_OFF_CELLS && !may_hold(p))) continue;
            const int before = out->goals.count;
            places++;
            if (p->kind == OB_PLACE_STAND) route_goals_add(&out->goals, s, p->x, p->y, p->facing);
            else route_goals_beside(&out->goals, s, p->x, p->y);
            if (out->goals.count > before && out->marker_x < 0) out->how = p->how;
            add_marker(out, before, p->x, p->y);
        }
    }
    if (out->goals.count) {
        out->kind = OB_GOAL_HERE;
        return;
    }
    if (live && live->state == OB_LIVE_ABSENT) out->reason = OB_REASON_NOT_ON_FLOOR;
    else if (places) out->reason = OB_REASON_NO_STAND;
    else out->reason = live && live->state == OB_LIVE_OFF_CELLS ? OB_REASON_HIDDEN : OB_REASON_NO_PLACE;
}

static void clear_goal(ob_goal_t* out) {
    memset(out, 0, sizeof *out);
    out->via = -1;
    out->marker_x = out->marker_y = -1;
    out->reason = OB_REASON_NO_OBJECTIVE;
}

static void goal_stairs(int level, const nav_snapshot_t* s, ob_goal_t* out) {
    out->kind = OB_GOAL_UNKNOWN;
    const int via = ob_next_floor(s->level, level);
    out->reason = OB_REASON_NO_STAIRWAY;
    if (via < 0) return;
    out->reason = OB_REASON_NONE;
    for (int i = 0; i < COUNT(k_stairways); i++) {
        const ob_stairway_t* w = &k_stairways[i];
        if (w->from != s->level || w->to != via) continue;
        int mx, my;
        const int before = out->goals.count;
        route_goals_add(&out->goals, s, w->x, w->y, w->facing);
        nav_neighbour(w->x, w->y, w->facing, &mx, &my);
        add_marker(out, before, mx, my);
    }
    if (out->goals.count) {
        out->kind = OB_GOAL_STAIRS;
        out->via = via;
    } else {
        out->reason = OB_REASON_NO_STAND;
    }
}

void ob_goal(int index, const nav_snapshot_t* s, const ob_live_t* live, ob_goal_t* out) {
    clear_goal(out);
    const ob_objective_t* o = ob_at(index);
    if (!o || !s || !s->valid) return;
    out->kind = OB_GOAL_UNKNOWN;
    out->reason = OB_REASON_NONE;
    if (o->level != s->level) {
        goal_stairs(o->level, s, out);
        return;
    }
    const int fits = live && live->state != OB_LIVE_UNKNOWN && live->objective == index && live->level == s->level &&
                     live->map_serial == s->map_serial;
    goal_here(o, s, fits ? live : NULL, out);
}

void ob_goal_floor(int level, const nav_snapshot_t* s, ob_goal_t* out) {
    clear_goal(out);
    if (!s || !s->valid || level == s->level) return;
    goal_stairs(level, s, out);
}

const char* ob_reason_text(ob_reason_t reason) {
    static const char* const k_reasons[OB_REASON_COUNT] = {
        "resolved", "no objective", "the item is not on this floor (not created yet, or taken elsewhere)",
        "the item is on this floor in a container or carried, with no proven place", "no place is known",
        "no proven stairway leads to its floor", "no open cell to stand on at its places on this grid",
    };
    return reason >= 0 && reason < OB_REASON_COUNT ? k_reasons[reason] : "";
}

/* ---- texts */

ob_lang_t ob_language(const char* tag) {
    if (!tag) return OB_LANG_EN;
    if (!strncmp(tag, "pt", 2)) return OB_LANG_PT_BR;
    if (!strncmp(tag, "fr", 2)) return OB_LANG_FR;
    if (!strncmp(tag, "de", 2)) return OB_LANG_DE;
    return OB_LANG_EN;
}

static const char* const k_texts[OB_TEXT_COUNT][OB_LANG_COUNT] = {
    { "Objective updated", "Objetivo atualizado", "Objectif mis à jour", "Ziel aktualisiert" },
    { "Objective completed", "Objetivo concluído", "Objectif accompli", "Ziel erreicht" },
    { "Map & Objectives", "Mapa e Objetivos", "Carte et objectifs", "Karte und Ziele" },
    { "Objective", "Objetivo", "Objectif", "Ziel" },
    { "Completed", "Concluídos", "Accomplis", "Erledigt" },
    { "Still needed", "Ainda pendentes", "Encore requis", "Noch offen" },
    { "No known route", "Nenhuma rota conhecida", "Aucun chemin connu", "Kein bekannter Weg" },
    { "You are there", "Você chegou", "Vous y êtes", "Du bist da" },
    { "Stairway to another floor", "Escada para outro andar", "Escalier vers un autre étage", "Treppe zu einer anderen Ebene" },
    { "Explore to find the way on", "Explore para encontrar o caminho", "Explorez pour trouver le chemin",
      "Erkunde, um den Weg zu finden" },
    { "No further objective known", "Nenhum outro objetivo conhecido", "Aucun autre objectif connu", "Kein weiteres Ziel bekannt" },
    { "doors on the way", "portas no caminho", "portes sur le chemin", "Türen auf dem Weg" },
    { "a door may be locked", "uma porta pode estar trancada", "une porte peut être verrouillée", "eine Tür ist vielleicht verschlossen" },
    { "through unexplored areas", "por áreas inexploradas", "par des zones inexplorées", "durch unerforschte Gebiete" },
    { "step", "passo", "pas", "Schritt" },
    { "steps", "passos", "pas", "Schritte" },
    { "Arrows/D-pad pan   +/-, PgUp/PgDn, LB/RB, wheel zoom   Click centres   Home/Y you   Esc/B/F1/View close",
      "Setas/D-pad movem   +/-, PgUp/PgDn, LB/RB, roda: zoom   Clique centraliza   Home/Y você   Esc/B/F1/View fecha",
      "Flèches/croix : défiler   +/-, PgUp/PgDn, LB/RB, molette : zoom   Clic : centrer   Home/Y : vous   Esc/B/F1/View : fermer",
      "Pfeile/Steuerkreuz: verschieben   +/-, Bild auf/ab, LB/RB, Mausrad: Zoom   Klick: zentrieren   Pos1/Y: du   "
      "Esc/B/F1/View: schließen" },
    { "Not on this floor right now", "Fora deste andar no momento", "Pas à cet étage pour le moment",
      "Im Moment nicht auf dieser Ebene" },
    { "Held in a container or by a creature", "Em um recipiente ou com uma criatura", "Dans un coffre ou porté par une créature",
      "In einem Behälter oder bei einem Wesen" },
    { "No open cell known beside it yet", "Nenhuma célula livre conhecida ao lado ainda", "Aucune case libre connue à côté",
      "Noch kein freies Feld daneben bekannt" },
    { "Push the wall ahead to open a secret passage", "Empurre a parede à frente para abrir uma passagem secreta",
      "Poussez le mur devant vous pour ouvrir un passage secret", "Schiebe die Wand vor dir auf, um einen Geheimgang zu öffnen" },
    { "Use the key on the lock ahead", "Use a chave na fechadura à frente", "Utilisez la clé sur la serrure devant vous",
      "Benutze den Schlüssel am Schloss vor dir" },
    { "Defeat the creature that carries the key", "Derrote a criatura que carrega a chave",
      "Vainquez la créature qui porte la clé", "Besiege das Wesen, das den Schlüssel trägt" },
    { "Next step", "Próximo passo", "Prochaine étape", "Nächster Schritt" },
    { "Take what the chest ahead holds", "Pegue o que está no baú à frente", "Prenez ce que contient le coffre devant vous",
      "Nimm, was in der Truhe vor dir liegt" },
    { "Attack the wall ahead until it breaks", "Ataque a parede à frente até ela quebrar",
      "Frappez le mur devant vous jusqu'à ce qu'il cède", "Greif die Wand vor dir an, bis sie bricht" },
    { "Attack the wall ahead wielding the hammer", "Ataque a parede à frente empunhando o martelo",
      "Frappez le mur devant vous avec le marteau en main", "Greif die Wand vor dir mit dem Hammer in der Hand an" },
    { "Walk forward here: the way leads elsewhere", "Avance aqui: o caminho leva a outro lugar",
      "Avancez ici : le passage mène ailleurs", "Geh hier vorwärts: Der Weg führt woandershin" },
    { "Carry the symbols it asks for and walk forward against the wall ahead",
      "Leve os símbolos pedidos e avance contra a parede à frente",
      "Portez les symboles demandés et avancez contre le mur devant vous",
      "Trage die verlangten Symbole und geh gegen die Wand vor dir" },
};

typedef struct {
    const char* title[OB_LANG_COUNT];
    const char* instruction[OB_LANG_COUNT];
} ob_words_t;

/* Our own short wording, in the order of k_objectives. */
static const ob_words_t k_words[] = {
    { { "Descend into the ruins", "Desça às ruínas", "Descendez dans les ruines", "Steige in die Ruinen hinab" },
      { "Take a tower stairway down into the ruins beneath the keep.",
        "Use a escada de uma das torres para descer às ruínas sob a fortaleza.",
        "Prenez l'escalier d'une tour pour descendre dans les ruines sous le donjon.",
        "Nimm die Treppe eines Turms hinunter in die Ruinen unter der Burg." } },
    { { "Find the journal", "Encontre o diário", "Trouvez le journal", "Finde das Tagebuch" },
      { "A journal lies in these ruins. Pick it up: it keeps your map and notes.",
        "Há um diário nestas ruínas. Pegue-o: ele guarda seu mapa e suas anotações.",
        "Un journal se trouve dans ces ruines. Ramassez-le : il conserve votre carte et vos notes.",
        "In diesen Ruinen liegt ein Tagebuch. Nimm es an dich: Es bewahrt deine Karte und Notizen." } },
    { { "Recover Afri's Orb", "Recupere o Orbe de Afri", "Récupérez l'Orbe d'Afri", "Hole Afris Kugel zurück" },
      { "A sharga in the council chamber holds Afri's Orb. Take it from them.",
        "Um sharga na sala do conselho guarda o Orbe de Afri. Tome-o dele.",
        "Un sharga de la salle du conseil détient l'Orbe d'Afri. Reprenez-le.",
        "Ein Sharga im Ratssaal hält Afris Kugel. Nimm sie ihm ab." } },
    { { "Go further down", "Desça mais", "Descendez plus bas", "Steige tiefer hinab" },
      { "Find a stairway leading to the lower ruins.", "Encontre uma escada que leve às ruínas inferiores.",
        "Trouvez un escalier menant aux ruines inférieures.", "Finde eine Treppe hinunter in die tieferen Ruinen." } },
    { { "Take the runecaster", "Pegue o lançador de runas", "Prenez le lance-runes", "Nimm den Runenwerfer" },
      { "A runecaster lies in these ruins. With it you can cast the runes you learn.",
        "Há um lançador de runas nestas ruínas. Com ele você usa as runas que aprender.",
        "Un lance-runes se trouve dans ces ruines. Il vous permet d'utiliser les runes apprises.",
        "In diesen Ruinen liegt ein Runenwerfer. Mit ihm wirkst du die Runen, die du lernst." } },
    { { "Find the cylinders", "Encontre os cilindros", "Trouvez les cylindres", "Finde die Zylinder" },
      { "Cylinders lie in the sewers. The switches by the drain in the ruins ask for them.",
        "Há cilindros nos esgotos. Os interruptores junto ao ralo nas ruínas pedem por eles.",
        "Des cylindres se trouvent dans les égouts. Les mécanismes près de l'écoulement, dans les ruines, les réclament.",
        "In der Kanalisation liegen Zylinder. Die Schalter am Abfluss in den Ruinen verlangen nach ihnen." } },
    { { "Recover the statue", "Recupere a estatueta", "Récupérez la statuette", "Hole die Statuette" },
      { "A tentacled beast in the sewers carries a small statue. Take it.",
        "Uma criatura com tentáculos nos esgotos carrega uma pequena estátua. Pegue-a.",
        "Une bête à tentacules des égouts porte une petite statue. Prenez-la.",
        "Ein Tentakelwesen in der Kanalisation trägt eine kleine Statue. Nimm sie an dich." } },
    { { "Open the way to the mines", "Abra o caminho para as minas", "Ouvrez la voie vers les mines", "Öffne den Weg zu den Minen" },
      { "The pedestal by the stairway to the mines asks for the statue. Then take the stairs.",
        "O pedestal junto à escada para as minas pede a estatueta. Depois use a escada.",
        "Le piédestal près de l'escalier des mines réclame la statuette. Ensuite, prenez l'escalier.",
        "Der Sockel an der Treppe zu den Minen verlangt nach der Statuette. Dann nimm die Treppe." } },
    { { "Recover Aquila's Orb", "Recupere o Orbe de Aquila", "Récupérez l'Orbe d'Aquila", "Hole Aquilas Kugel" },
      { "Aquila's Orb lies in a chest in the mines.", "O Orbe de Aquila está em um baú nas minas.",
        "L'Orbe d'Aquila se trouve dans un coffre des mines.", "Aquilas Kugel liegt in einer Truhe in den Minen." } },
    { { "Go deeper into the mines", "Avance pelas minas", "Enfoncez-vous dans les mines", "Dringe tiefer in die Minen vor" },
      { "Take the stairway that leads further on.", "Use a escada que leva adiante.", "Prenez l'escalier qui mène plus loin.",
        "Nimm die Treppe, die weiterführt." } },
    { { "Find the way to the temple", "Encontre o caminho para o templo", "Trouvez le chemin du temple", "Finde den Weg zum Tempel" },
      { "A passage on the western side of the mines leads on.", "Uma passagem no lado oeste das minas leva adiante.",
        "Un passage du côté ouest des mines mène plus loin.", "Ein Durchgang an der Westseite der Minen führt weiter." } },
    { { "Enter the temple", "Entre no templo", "Entrez dans le temple", "Betritt den Tempel" },
      { "Take the stairway into the temple.", "Use a escada para o templo.", "Prenez l'escalier vers le temple.",
        "Nimm die Treppe in den Tempel." } },
    { { "Leave the temple", "Saia do templo", "Quittez le temple", "Verlasse den Tempel" },
      { "A stairway in the south-west of the temple leads on.", "Uma escada no sudoeste do templo leva adiante.",
        "Un escalier au sud-ouest du temple mène plus loin.", "Eine Treppe im Südwesten des Tempels führt weiter." } },
    { { "Take the feather", "Pegue a pena", "Prenez la plume", "Nimm die Feder" },
      { "A shaman keeps a feather. A passage on this level asks for it.",
        "Um xamã guarda uma pena. Uma passagem neste nível pede por ela.",
        "Un chaman garde une plume. Un passage de ce niveau la réclame.",
        "Ein Schamane bewahrt eine Feder. Ein Durchgang auf dieser Ebene verlangt nach ihr." } },
    { { "Get the smith's key", "Obtenha a chave do ferreiro", "Obtenez la clé du forgeron", "Hol den Schlüssel des Schmieds" },
      { "The smith in the neighbouring hall keeps a key that a door on the next level asks for.",
        "O ferreiro do salão vizinho guarda uma chave pedida por uma porta do próximo nível.",
        "Le forgeron de la salle voisine garde une clé qu'une porte du niveau suivant réclame.",
        "Der Schmied in der Nachbarhalle hat einen Schlüssel, den eine Tür auf der nächsten Ebene verlangt." } },
    { { "Move on to the next level", "Siga para o próximo nível", "Passez au niveau suivant", "Weiter zur nächsten Ebene" },
      { "Take one of the stairways to the next level.", "Use uma das escadas para o próximo nível.",
        "Prenez l'un des escaliers vers le niveau suivant.", "Nimm eine der Treppen zur nächsten Ebene." } },
    { { "Recover Yoth-Soggoth's Orb", "Recupere o Orbe de Yoth-Soggoth", "Récupérez l'Orbe de Yoth-Soggoth",
        "Hole Yoth-Soggoths Kugel" },
      { "A troll shaman in the faerie realm carries Yoth-Soggoth's Orb.",
        "Um xamã troll no reino das fadas carrega o Orbe de Yoth-Soggoth.",
        "Un chaman troll du royaume des fées porte l'Orbe de Yoth-Soggoth.",
        "Ein Trollschamane im Feenreich trägt Yoth-Soggoths Kugel." } },
    { { "Head for the frozen caves", "Siga para as cavernas geladas", "Dirigez-vous vers les grottes gelées",
        "Auf zu den Eishöhlen" },
      { "A stairway in the south-west leads to the frozen caves.", "Uma escada no sudoeste leva às cavernas geladas.",
        "Un escalier au sud-ouest mène aux grottes gelées.", "Eine Treppe im Südwesten führt zu den Eishöhlen." } },
    { { "Recover Helion's Orb", "Recupere o Orbe de Helion", "Récupérez l'Orbe d'Hélion", "Hole Helions Kugel" },
      { "The Ice Queen holds Helion's Orb.", "A Rainha do Gelo guarda o Orbe de Helion.",
        "La Reine des Glaces détient l'Orbe d'Hélion.", "Die Eiskönigin hält Helions Kugel." } },
    { { "Go on to the gate", "Siga até o portão", "Rejoignez la porte", "Weiter zum Tor" },
      { "Take the stairway in the east of the caves.", "Use a escada no leste das cavernas.",
        "Prenez l'escalier à l'est des grottes.", "Nimm die Treppe im Osten der Höhlen." } },
    { { "Recover Saffrini's Orb", "Recupere o Orbe de Saffrini", "Récupérez l'Orbe de Saffrini", "Hole Saffrinis Kugel" },
      { "Saffrini's Orb lies in the pits beneath the gate.", "O Orbe de Saffrini está nos poços sob o portão.",
        "L'Orbe de Saffrini se trouve dans les fosses sous la porte.", "Saffrinis Kugel liegt in den Gruben unter dem Tor." } },
    { { "Find the way to the palace", "Encontre o caminho para o palácio", "Trouvez le chemin du palais",
        "Finde den Weg zum Palast" },
      { "The way on is not known yet: explore the gate.", "O caminho ainda não é conhecido: explore o portão.",
        "Le chemin n'est pas encore connu : explorez la porte.", "Der Weg ist noch nicht bekannt: Erkunde das Tor." } },
    { { "Find the way to the towers", "Encontre o caminho para as torres", "Trouvez le chemin des tours",
        "Finde den Weg zu den Türmen" },
      { "The way on is not known yet: explore the palace.", "O caminho ainda não é conhecido: explore o palácio.",
        "Le chemin n'est pas encore connu : explorez le palais.", "Der Weg ist noch nicht bekannt: Erkunde den Palast." } },
    { { "Take the ankh", "Pegue o ankh", "Prenez l'ankh", "Nimm das Ankh" },
      { "An ankh appears on this floor. A symbol on the next floor of the tower asks for it.",
        "Um ankh aparece neste andar. Um símbolo no próximo andar da torre pede por ele.",
        "Un ankh apparaît à cet étage. Un symbole à l'étage suivant de la tour le réclame.",
        "Auf diesem Stockwerk erscheint ein Ankh. Ein Symbol im nächsten Stockwerk des Turms verlangt nach ihm." } },
    { { "Continue through the tower", "Avance pela torre", "Progressez dans la tour", "Gehe weiter durch den Turm" },
      { "Take a stairway to the next floor of the tower.", "Use uma escada para o próximo andar da torre.",
        "Prenez un escalier vers l'étage suivant de la tour.", "Nimm eine Treppe zum nächsten Stockwerk des Turms." } },
    { { "Take the silver crescent", "Pegue o crescente de prata", "Prenez le croissant d'argent", "Nimm den silbernen Halbmond" },
      { "A silver crescent lies on this floor. Something further on asks for it.",
        "Um crescente de prata está neste andar. Algo mais adiante pede por ele.",
        "Un croissant d'argent se trouve à cet étage. Quelque chose plus loin le réclame.",
        "Auf diesem Stockwerk liegt ein silberner Halbmond. Etwas weiter vorn verlangt nach ihm." } },
    { { "Take the silver cross", "Pegue a cruz de prata", "Prenez la croix d'argent", "Nimm das silberne Kreuz" },
      { "A silver cross lies on this floor. Something further on asks for it.",
        "Uma cruz de prata está neste andar. Algo mais adiante pede por ela.",
        "Une croix d'argent se trouve à cet étage. Quelque chose plus loin la réclame.",
        "Auf diesem Stockwerk liegt ein silbernes Kreuz. Etwas weiter vorn verlangt nach ihm." } },
    { { "Continue through the tower", "Avance pela torre", "Progressez dans la tour", "Gehe weiter durch den Turm" },
      { "Take a stairway to the next floor of the tower.", "Use uma escada para o próximo andar da torre.",
        "Prenez un escalier vers l'étage suivant de la tour.", "Nimm eine Treppe zum nächsten Stockwerk des Turms." } },
    { { "Take the silver circle", "Pegue o círculo de prata", "Prenez le cercle d'argent", "Nimm den silbernen Kreis" },
      { "A silver circle lies on this floor. Something further on asks for it.",
        "Um círculo de prata está neste andar. Algo mais adiante pede por ele.",
        "Un cercle d'argent se trouve à cet étage. Quelque chose plus loin le réclame.",
        "Auf diesem Stockwerk liegt ein silberner Kreis. Etwas weiter vorn verlangt nach ihm." } },
    { { "Continue through the tower", "Avance pela torre", "Progressez dans la tour", "Gehe weiter durch den Turm" },
      { "Take a stairway to the next floor of the tower.", "Use uma escada para o próximo andar da torre.",
        "Prenez un escalier vers l'étage suivant de la tour.", "Nimm eine Treppe zum nächsten Stockwerk des Turms." } },
    { { "Defeat Khull-Khuum", "Derrote Khull-Khuum", "Vainquez Khull-Khuum", "Besiege Khull-Khuum" },
      { "Khull-Khuum carries two of the orbs of the gods.", "Khull-Khuum carrega dois dos orbes dos deuses.",
        "Khull-Khuum porte deux des orbes des dieux.", "Khull-Khuum trägt zwei der Kugeln der Götter." } },
    { { "Gather the nine orbs", "Reúna os nove orbes", "Rassemblez les neuf orbes", "Sammle die neun Kugeln" },
      { "This floor asks for all nine orbs of the gods. Find any that are still missing.",
        "Este andar pede todos os nove orbes dos deuses. Encontre os que ainda faltam.",
        "Cet étage réclame les neuf orbes des dieux. Trouvez ceux qui manquent encore.",
        "Dieses Stockwerk verlangt alle neun Kugeln der Götter. Finde die, die noch fehlen." } },
};

_Static_assert(COUNT(k_words) == COUNT(k_objectives), "a title and an instruction for every objective");

static ob_lang_t lang_or_en(ob_lang_t lang) { return lang >= 0 && lang < OB_LANG_COUNT ? lang : OB_LANG_EN; }

const char* ob_text(ob_text_t text, ob_lang_t lang) {
    return text >= 0 && text < OB_TEXT_COUNT ? k_texts[text][lang_or_en(lang)] : "";
}

const char* ob_title(int index, ob_lang_t lang) { return ob_at(index) ? k_words[index].title[lang_or_en(lang)] : ""; }

const char* ob_instruction(int index, ob_lang_t lang) {
    return ob_at(index) ? k_words[index].instruction[lang_or_en(lang)] : "";
}

void ob_goal_help(ob_reason_t reason, ob_lang_t lang, int brief, char* out, int cap) {
    const ob_text_t why = reason == OB_REASON_NOT_ON_FLOOR ? OB_TEXT_WHY_ABSENT
                          : reason == OB_REASON_HIDDEN     ? OB_TEXT_WHY_HELD
                          : reason == OB_REASON_NO_STAND   ? OB_TEXT_WHY_STAND
                                                           : OB_TEXT_COUNT;
    if (cap <= 0) return;
    if (why == OB_TEXT_COUNT) snprintf(out, (size_t)cap, "%s", ob_text(OB_TEXT_EXPLORE, lang));
    else if (brief) snprintf(out, (size_t)cap, "%s", ob_text(why, lang));
    else snprintf(out, (size_t)cap, "%s. %s", ob_text(why, lang), ob_text(OB_TEXT_EXPLORE, lang));
}

void ob_format_steps(int steps, ob_lang_t lang, char* out, int cap) {
    if (cap <= 0) return;
    snprintf(out, (size_t)cap, "%d %s", steps, ob_text(steps == 1 ? OB_TEXT_STEP : OB_TEXT_STEPS, lang));
}
