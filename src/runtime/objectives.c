#include "objectives.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
static SRWLOCK g_lock = SRWLOCK_INIT;
#define LOCK() AcquireSRWLockExclusive(&g_lock)
#define UNLOCK() ReleaseSRWLockExclusive(&g_lock)
#else
#include <pthread.h>
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
#define LOCK() pthread_mutex_lock(&g_lock)
#define UNLOCK() pthread_mutex_unlock(&g_lock)
#endif

#define HAND_NONE (-5)
#define LIST_END (-4)
#define MEMBER_ABSENT (-1)

static int word_at(const nav_memory_t* m, uint32_t va, int* out) {
    const uint8_t* p = m->map(m->user, va, 2);
    if (!p) return 0;
    *out = (int16_t)(uint16_t)(p[0] | p[1] << 8);
    return 1;
}

/* An item's word as the game reads it: its index times 0x2F from the table, wrapping like the 32-bit address does. */
static int item_word(const nav_memory_t* m, int item, uint32_t offset, int* out) {
    return word_at(m, OB_ITEMS_VA + (uint32_t)((int32_t)item * OB_ITEM_BYTES) + offset, out);
}

static int is_type(const nav_memory_t* m, int item, int type) {
    int t;
    return item_word(m, item, 0, &t) && (int16_t)t == (int16_t)type;
}

/* 0x417D8D: a key held as a bit of a keyring. */
static int on_keyring(const nav_memory_t* m, int item, int type) {
    int t, mask, bits;
    if (!item_word(m, item, 0, &t) || t != OB_KEYRING_TYPE || type < OB_KEY_FIRST || type > OB_KEY_LAST) return 0;
    const int low = type < OB_KEY_HIGH;
    if (!word_at(m, (low ? OB_KEY_MASKS_LOW_VA : OB_KEY_MASKS_HIGH_VA) + (uint32_t)type * 2u, &mask) ||
        !item_word(m, item, low ? 0x2Bu : 0x2Du, &bits))
        return 0;
    return (mask & bits & 0xFFFF) != 0;
}

int ob_party_has(const nav_memory_t* m, int type) {
    int hand, item;
    if (!m || !m->map || !word_at(m, OB_HAND_VA, &hand) || !word_at(m, OB_BACKPACK_VA, &item)) return -1;
    if (hand != HAND_NONE && (is_type(m, hand, type) || on_keyring(m, hand, type))) return 1;
    for (int steps = 0; item != LIST_END; steps++) {
        if (steps >= 2000) return -1; /* the game would never come back: not a list play makes */
        if (is_type(m, item, type) || on_keyring(m, item, type)) return 1;
        if (!item_word(m, item, OB_ITEM_NEXT, &item)) return -1;
    }
    for (int i = 0; i < OB_MEMBERS; i++) {
        const uint32_t member = OB_PARTY_VA + (uint32_t)i * OB_MEMBER_BYTES;
        int present, slot;
        if (!word_at(m, member, &present)) return -1;
        if (present == MEMBER_ABSENT) continue;
        static const uint32_t k_slots[] = { 0x63, 0x65, 0x33, 0x35, 0x37, 0x39 };
        for (int k = 0; k < (int)(sizeof k_slots / sizeof k_slots[0]); k++) {
            if (!word_at(m, member + k_slots[k], &slot)) return -1;
            if (is_type(m, slot, type)) return 1;
        }
    }
    return 0;
}

/* The cell's floor list holds the item: its record's cell is not taken on trust. */
static int on_cell(const nav_memory_t* m, uint32_t cell, int item) {
    int at;
    if (!word_at(m, cell + OB_CELL_ITEMS, &at)) return 0;
    for (int steps = 0; at >= 0 && at < OB_ITEMS_MAX && steps < OB_ITEMS_MAX; steps++) {
        if (at == item) return 1;
        if (!item_word(m, at, OB_ITEM_NEXT, &at)) return 0;
    }
    return 0;
}

static void add_live(ob_live_t* out, int x, int y) {
    for (int i = 0; i < out->count; i++)
        if (out->x[i] == x && out->y[i] == y) return;
    if (out->count >= OB_PLACES_MAX) return;
    out->x[out->count] = (int8_t)x;
    out->y[out->count] = (int8_t)y;
    out->count++;
}

/* The living creatures that carry one of the wanted items, where they stand now. */
static void add_carriers(const nav_memory_t* m, const nav_snapshot_t* nav, const int* wanted, int count, ob_live_t* out) {
    for (int a = 0; a < OB_CREATURES; a++) {
        const uint32_t base = OB_CREATURES_VA + (uint32_t)a * OB_CREATURE_BYTES;
        int health, x, y, item;
        if (!word_at(m, base + 0x46, &health) || !word_at(m, base + 0x12, &x) || !word_at(m, base + 0x10, &y) ||
            !word_at(m, base + OB_CREATURE_ITEMS, &item))
            return;
        if (health <= 0 || x < 0 || y < 0 || x >= nav->width || y >= nav->height) continue;
        for (int steps = 0; item >= 0 && item < OB_ITEMS_MAX && steps < OB_ITEMS_MAX; steps++) {
            int type;
            if (!item_word(m, item, 0, &type)) return;
            int match = 0;
            for (int k = 0; k < count; k++) match |= type == wanted[k];
            if (match) {
                add_live(out, x, y);
                break;
            }
            if (!item_word(m, item, OB_ITEM_NEXT, &item)) return;
        }
    }
}

void ob_locate(const nav_memory_t* m, const nav_snapshot_t* nav, const ob_facts_t* f, int index, ob_live_t* out) {
    const ob_objective_t* o = ob_at(index);
    int wanted[OB_TYPES_PER_TEST], count = 0, present = 0;
    uint32_t grid_va = 0;
    memset(out, 0, sizeof *out);
    out->objective = index;
    out->level = nav ? nav->level : -1;
    out->map_serial = nav ? nav->map_serial : 0;
    if (!o || !nav || !nav->valid || o->level != nav->level || !m || !m->map) return;
    const int finished = ob_done(index, f);
    for (int t = 0; t < 2; t++) {
        const ob_test_t* test = &o->done[t];
        if (test->kind != OB_TEST_HAS_ANY && test->kind != OB_TEST_HAS_ALL && test->kind != OB_TEST_LIES) continue;
        for (int k = 0; k < OB_TYPES_PER_TEST && test->value[k] && count < OB_TYPES_PER_TEST; k++)
            if (test->value[k] > 0 && test->value[k] < OB_TYPES && !(test->kind == OB_TEST_LIES ? finished : f->has[test->value[k]]))
                wanted[count++] = test->value[k];
    }
    if (!count) return;
    const uint8_t* pointer = m->map(m->user, NAV_GRID_POINTER_VA, 4);
    if (pointer) grid_va = (uint32_t)pointer[0] | (uint32_t)pointer[1] << 8 | (uint32_t)pointer[2] << 16 | (uint32_t)pointer[3] << 24;
    if (!grid_va || !m->map(m->user, grid_va, (uint32_t)(nav->width * nav->height * NAV_CELL_BYTES))) return;
    for (int i = 0; i < OB_ITEMS_MAX; i++) {
        int type, x, y, match = 0;
        if (!item_word(m, i, 0, &type)) return;
        for (int k = 0; k < count; k++) match |= type == wanted[k];
        if (!match) continue;
        present = 1;
        if (!item_word(m, i, OB_ITEM_X, &x) || !item_word(m, i, OB_ITEM_Y, &y)) return;
        if (x < 0 || y < 0 || x >= nav->width || y >= nav->height) continue;
        if (on_cell(m, grid_va + (uint32_t)((y * nav->width + x) * NAV_CELL_BYTES), i)) add_live(out, x, y);
    }
    if (!out->count && present) {
        add_carriers(m, nav, wanted, count, out);
        out->carried = out->count > 0;
    }
    out->state = out->count ? OB_LIVE_ON_FLOOR : present ? OB_LIVE_OFF_CELLS : OB_LIVE_ABSENT;
}

uint32_t ob_visited_floors(const ob_files_t* files) {
    uint32_t bits = 0;
    char name[32];
    if (!files || !files->exists) return 0;
    for (int level = 1; level < NAV_LEVELS; level++) {
        snprintf(name, sizeof name, "%s.SAV", ob_floor_file(level));
        if (files->exists(files->user, name)) bits |= 1u << level;
    }
    return bits;
}

int ob_change_is_play(int from, int to, int x, int y, uint32_t visited_before, uint32_t visited_after) {
    if (from < 0 || from >= NAV_LEVELS || from == to || !ob_floor_change_proven(from, to, x, y)) return 0;
    const uint32_t expected = visited_before | 1u << from;
    return (visited_after & ~expected) == 0 && (visited_before & ~visited_after) == 0;
}

void ob_source_reset(ob_source_t* s) {
    memset(s, 0, sizeof *s);
    ob_tracker_reset(&s->track);
    s->visited_cells = -1;
    s->left = -1;
    s->live.objective = -1;
}

/* Play saves only the floor it leaves and removes none. */
static int files_by_play(const ob_source_t* s, uint32_t visited) {
    const uint32_t allowed = s->visited | (s->left >= 0 && s->left < 32 ? 1u << s->left : 0u);
    return (visited & ~allowed) == 0 && (s->visited & ~visited) == 0;
}

static void locate(ob_source_t* s, const nav_snapshot_t* nav, const nav_memory_t* m, const ob_facts_t* f) {
    ob_live_t live;
    ob_locate(m, nav, f, s->track.current, &live);
    s->since_locate = 0;
    s->stats.locates++;
    if (!memcmp(&live, &s->live, sizeof live)) return;
    s->live = live;
    s->live_serial++;
    s->stats.moves++;
}

static int count_visited(const nav_snapshot_t* nav) {
    int n = 0;
    for (int i = 0; i < nav->width * nav->height; i++) n += (nav->cells[i].flags & NAV_CELL_VISITED) != 0;
    return n;
}

static uint8_t g_needed[OB_TYPES];
static int g_needed_ready;

static int read_facts(const nav_snapshot_t* nav, const nav_memory_t* m, uint32_t visited, ob_facts_t* f) {
    if (!g_needed_ready) {
        for (int t = 0; t < OB_TYPES; t++) g_needed[t] = (uint8_t)ob_type_needed(t);
        g_needed_ready = 1;
    }
    memset(f, 0, sizeof *f);
    f->level = nav->level;
    f->visited = visited;
    for (int t = 1; t < OB_TYPES; t++) {
        if (!g_needed[t]) continue;
        const int held = ob_party_has(m, t);
        if (held < 0) return 0;
        f->has[t] = (uint8_t)held;
    }
    int journal;
    if (!word_at(m, OB_JOURNAL_VA, &journal)) return 0;
    f->flag[OB_FLAG_JOURNAL] = journal != 0;
    return 1;
}

int ob_source_update(ob_source_t* s, const nav_snapshot_t* nav, const nav_memory_t* m, const ob_files_t* files, ob_why_t* why) {
    if (!nav || !nav->valid) return 0;
    int quiet = 0, floor = 0, read = 0;
    if (nav->map_serial != s->map_serial) {
        const uint32_t visited = ob_visited_floors(files);
        const int same = s->have && nav->rewritten && nav->level == s->level;
        s->stats.file_checks++;
        if (same ? !files_by_play(s, visited) : !s->have || !ob_change_is_play(s->level, nav->level, nav->x, nav->y, s->visited, visited))
            quiet = 1;
        s->left = quiet ? -1 : same ? s->left : s->level;
        floor = read = 1;
        s->visited = visited;
        s->since_files = 0;
        s->map_serial = nav->map_serial;
        s->visited_cells = -1;
        s->level = nav->level;
    }
    if (nav->cells_serial != s->cells_serial) {
        const int count = count_visited(nav);
        /* Play never clears a visited mark: fewer of them on the same floor means a save of it was loaded. */
        if (s->visited_cells >= 0 && count < s->visited_cells) quiet = read = 1;
        s->visited_cells = count;
        s->cells_serial = nav->cells_serial;
    }
    if (++s->since_files >= OB_FILES_INTERVAL || (quiet && !floor)) {
        const uint32_t visited = ob_visited_floors(files);
        s->stats.file_checks++;
        s->since_files = 0;
        if (visited != s->visited && !files_by_play(s, visited)) quiet = read = 1;
        if (quiet) s->left = -1;
        s->visited = visited;
    }
    if (++s->since_read >= OB_READ_INTERVAL) read = 1;
    s->x = nav->x;
    s->y = nav->y;
    s->track.ready &= !quiet;
    if (!read) return 0;
    ob_facts_t f;
    if (!read_facts(nav, m, s->visited, &f)) return 0;
    s->since_read = 0;
    s->stats.reads++;
    /* Play never clears a flag: one that fell means a load or a new game. */
    for (int k = 1; k < OB_FLAG_COUNT; k++)
        if (s->have && s->flag[k] && !f.flag[k]) s->track.ready = 0;
    const int first = !s->have, load = !s->track.ready && s->have;
    s->have = 1;
    if (load) s->stats.loads++;
    const int changed = ob_track(&s->track, &f, !s->track.ready);
    const int items = memcmp(f.has, s->has, sizeof f.has) != 0 || memcmp(f.flag, s->flag, sizeof f.flag) != 0;
    memcpy(s->has, f.has, sizeof s->has);
    memcpy(s->flag, f.flag, sizeof s->flag);
    if (items) s->live_serial++;
    if (changed || floor || items || ++s->since_locate >= OB_LOCATE_READS) locate(s, nav, m, &f);
    if (!changed) return 0;
    s->stats.changes++;
    if (why) *why = first ? OB_WHY_START : load ? OB_WHY_LOAD : floor ? OB_WHY_FLOOR : OB_WHY_PLAY;
    return 1;
}

void ob_view_from(const ob_source_t* s, ob_view_t* out) {
    const ob_tracker_t* t = &s->track;
    memset(out, 0, sizeof *out);
    out->ready = t->ready;
    out->serial = t->serial;
    out->notice_serial = t->notice_serial;
    out->level = s->level;
    out->current = t->current;
    out->notice[0] = t->notice[0];
    out->notice[1] = t->notice[1];
    out->completed = t->completed;
    out->recent_count = t->recent_count;
    memcpy(out->recent, t->recent, sizeof out->recent);
    out->pending_count = ob_pending(t, out->pending, OB_PENDING);
    out->live = s->live;
    out->live_serial = s->live_serial;
    memcpy(out->has, s->has, sizeof out->has);
}

static ob_view_t g_published;

void ob_publish(const ob_view_t* v) {
    LOCK();
    g_published = *v;
    UNLOCK();
}

void ob_acquire(ob_view_t* out) {
    LOCK();
    *out = g_published;
    UNLOCK();
}

void ob_aim_reset(ob_aim_t* a) {
    memset(a, 0, sizeof *a);
    a->current = -2;
    a->goal.via = -1;
    a->goal.marker_x = a->goal.marker_y = -1;
}

static int same_goal(const ob_goal_t* a, const ob_goal_t* b) {
    return a->kind == b->kind && a->reason == b->reason && a->via == b->via && a->live == b->live && a->how == b->how &&
           a->action == b->action && a->item == b->item &&
           a->marker_x == b->marker_x && a->marker_y == b->marker_y && a->goals.count == b->goals.count;
}

static void act(ob_goal_t* g, const gt_plan_t* p) {
    g->kind = OB_GOAL_ACTION;
    g->action = p->action;
    g->item = p->item;
    if (p->action == GT_ACTION_TAKE_ITEM) g->how = p->source == GT_SOURCE_CHEST ? OB_HOW_CONTAINER : OB_HOW_CARRIED;
    g->goals = p->goals;
    g->marker_x = p->marker_x;
    g->marker_y = p->marker_y;
}

static int unreachable(ob_aim_t* a, const nav_snapshot_t* s, const route_goals_t* goals) {
    return goals->count && !route_find_goals(s, s->x, s->y, goals, NULL, &a->work.scratch, &a->work.route);
}

/* The places, or the stairways, have no route: the first proven action towards them. An objective entered only by a warp
 * from another floor is reached through that floor: its stairways first, then the warp. */
static void plan(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s) {
    gt_plan_t p;
    const int entry = ob_entry(v->current);
    if (a->goal.kind == OB_GOAL_STAIRS && entry == s->level) {
        if (gt_plan_floor(&a->work, s, ob_at(v->current)->level, v->has, &p)) act(&a->goal, &p);
        return;
    }
    if (a->goal.kind == OB_GOAL_HERE) {
        if (gt_plan(&a->work, s, &a->goal.goals, v->has, &p)) {
            act(&a->goal, &p);
            return;
        }
        if (entry < 0 || !unreachable(a, s, &a->goal.goals)) return;
        ob_goal_floor(entry, s, &a->goal);
    }
    if (a->goal.kind == OB_GOAL_STAIRS && unreachable(a, s, &a->goal.goals) &&
        (gt_plan(&a->work, s, &a->goal.goals, v->has, &p) || gt_plan_floor(&a->work, s, a->goal.via, v->has, &p)))
        act(&a->goal, &p);
}

int ob_aim(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s, wp_state_t* w) {
    if (!s || !s->valid) return 0;
    const int first = v->serial != a->serial || s->map_serial != a->map_serial || v->current != a->current;
    if (!first && s->cells_serial == a->cells_serial && v->live_serial == a->live_serial && !memcmp(v->has, a->has, sizeof a->has))
        return 0;
    const ob_goal_t before = a->goal;
    a->serial = v->serial;
    a->map_serial = s->map_serial;
    a->cells_serial = s->cells_serial;
    a->live_serial = v->live_serial;
    a->current = v->current;
    memcpy(a->has, v->has, sizeof a->has);
    ob_goal(v->current, s, &v->live, &a->goal);
    plan(a, v, s);
    if (a->goal.goals.count) wp_aim(w, s, &a->goal.goals, a->goal.marker_x, a->goal.marker_y);
    else wp_clear(w);
    return first || !same_goal(&before, &a->goal);
}
