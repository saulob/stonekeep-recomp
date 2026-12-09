#include "navigation.h"

#include <stddef.h>
#include <string.h>

#include "compass_policy.h"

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

/* Serials are unique for the process, so a reader never mistakes another source's cells for its own. */
static uint32_t g_serial;

static const uint8_t k_wall_bit[4] = { 0x08, 0x02, 0x04, 0x01 };
static const int k_dx[4] = { 0, -1, 0, 1 };
static const int k_dy[4] = { -1, 0, 1, 0 };

nav_edge_t nav_edge(uint8_t walls, int direction) {
    if (direction < 0 || direction > 3) return NAV_EDGE_OPEN;
    const uint8_t blocked = walls & k_wall_bit[direction], door = walls & (uint8_t)(k_wall_bit[direction] << 4);
    if (door) return blocked ? NAV_EDGE_DOOR_CLOSED : NAV_EDGE_DOOR_OPEN;
    return blocked ? NAV_EDGE_WALL : NAV_EDGE_OPEN;
}

int nav_cell_open(nav_cell_t cell) {
    if (cell.flags & NAV_CELL_VOID) return 0;
    return (cell.walls & 0x0F) != 0x0F || (cell.walls & 0xF0) != 0 || cell.code == 389;
}

int nav_neighbour(int x, int y, int direction, int* nx, int* ny) {
    if (direction < 0 || direction > 3) return 0;
    *nx = x + k_dx[direction];
    *ny = y + k_dy[direction];
    return 1;
}

const nav_cell_t* nav_cell(const nav_snapshot_t* s, int x, int y) {
    if (!s || x < 0 || y < 0 || x >= s->width || y >= s->height) return NULL;
    return &s->cells[y * s->width + x];
}

void nav_source_reset(nav_source_t* s) {
    memset(s, 0, sizeof *s);
    s->snap.reason = NAV_INVALID_OFF;
}

static int read_word(const nav_memory_t* m, uint32_t va, int* out) {
    const uint8_t* p = m->map(m->user, va, 2);
    if (!p) return 0;
    *out = (int16_t)(uint16_t)(p[0] | p[1] << 8);
    return 1;
}

static int read_dword(const nav_memory_t* m, uint32_t va, uint32_t* out) {
    const uint8_t* p = m->map(m->user, va, 4);
    if (!p) return 0;
    *out = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
    return 1;
}

static uint32_t object_at(const nav_memory_t* m, const nav_snapshot_t* n, const uint8_t* grid, int x, int y, int want) {
    if (!nav_cell(n, x, y)) return 0;
    const uint8_t* head = grid + (size_t)(y * n->width + x) * NAV_CELL_BYTES + 17;
    int object = (int16_t)(head[0] | head[1] << 8);
    for (int count = 0; object >= 0 && object < 250 && count < 250; count++) {
        const uint32_t record = 0x695210u + 0x30u * (uint32_t)object;
        int type;
        if (!read_word(m, record, &type)) break;
        if (type == want) return record;
        if (!read_word(m, record + 0x10, &object)) break;
    }
    return 0;
}

static uint8_t portcullis_at(const nav_memory_t* m, const nav_snapshot_t* n, const uint8_t* grid, int x, int y) {
    const uint32_t record = object_at(m, n, grid, x, y, 47);
    int phase, frame;
    if (record && read_word(m, record + 0x2A, &phase) && read_word(m, record + 0x2E, &frame)) {
        if (phase == 1) return NAV_PORTCULLIS_STEADY;
        if (phase == 2 && frame >= 15) return NAV_PORTCULLIS_OPENING;
    }
    return NAV_PORTCULLIS_WAIT;
}

static int palace_timers(nav_snapshot_t* n, const nav_memory_t* m, const uint8_t* grid) {
    uint8_t gates[NAV_PORTCULLIS_COUNT] = { 0 };
    if (n->level == 13) {
        gates[NAV_PORTCULLIS_WEST] = portcullis_at(m, n, grid, 12, 37);
        gates[NAV_PORTCULLIS_EAST] = portcullis_at(m, n, grid, 14, 37);
        gates[NAV_PORTCULLIS_EAGLE] = portcullis_at(m, n, grid, 24, 9);
    }
    if (!memcmp(n->portcullis, gates, sizeof gates)) return 0;
    memcpy(n->portcullis, gates, sizeof gates);
    n->cells_serial = ++g_serial;
    return 1;
}

static uint8_t silver_placements(const nav_snapshot_t* n, const nav_memory_t* m, const uint8_t* grid) {
    static const int positions[4][2] = { { 6, 10 }, { 5, 11 }, { 4, 10 }, { 5, 9 } };
    uint8_t mask = 0;
    if (n->level != 20) return mask;
    for (int i = 0; i < 4; i++) {
        const int x = positions[i][0], y = positions[i][1];
        if (!nav_cell(n, x, y)) continue;
        const uint8_t* head = grid + (size_t)(y * n->width + x) * NAV_CELL_BYTES + 17;
        int object = (int16_t)(head[0] | head[1] << 8);
        for (int count = 0; object >= 0 && object < 250 && count < 250; count++) {
            const uint32_t record = 0x695210u + 0x30u * (uint32_t)object;
            int type, active;
            if (!read_word(m, record, &type) || !read_word(m, record + 2, &active)) break;
            if (type >= 160 && type <= 163 && active == 1) {
                mask |= (uint8_t)(1u << i);
                break;
            }
            if (!read_word(m, record + 0x10, &object)) break;
        }
    }
    return mask;
}

static int cage_timer(const nav_memory_t* m, unsigned timer) {
    const uint32_t offset = timer * 2u;
    int active, x, y;
    return read_word(m, 0x69B51Cu + offset, &active) && active == 1 &&
           read_word(m, 0x69A1CCu + offset, &x) && x == 5 &&
           read_word(m, 0x69A1B8u + offset, &y) && y == 10;
}

static int cage_actor_ready(const nav_memory_t* m, const nav_snapshot_t* n, const uint8_t* grid) {
    const uint8_t* head = grid + (10 * n->width + 5) * NAV_CELL_BYTES + 15;
    int actor = (int16_t)(head[0] | head[1] << 8);
    for (int step = 0; actor >= 0 && actor < 96 && step < 96; step++) {
        const uint32_t record = 0x6771F8u + (uint32_t)actor * 0x111u;
        int eligible;
        if (!read_word(m, record + 0x2C, &eligible)) return 0;
        if (eligible == 1) return 1;
        if (!read_word(m, record + 0x3A, &actor)) return 0;
    }
    return 0;
}

static int campaign_state(nav_snapshot_t* n, const nav_memory_t* m, const uint8_t* grid) {
    const uint8_t silver = silver_placements(n, m, grid);
    uint8_t sewers = 0;
    if (n->level == 2 && n->width > 19 && n->height > 22) {
        const uint8_t north = grid[(19 * n->width + 19) * NAV_CELL_BYTES + 4];
        const uint8_t south = grid[(22 * n->width + 19) * NAV_CELL_BYTES + 4];
        if (north == 11 || north == 12) sewers |= 1u;
        if (south == 11 || south == 12) sewers |= 2u;
    }
    int armed;
    const uint8_t returning = n->level == 14 && read_word(m, 0x69C70Cu, &armed) && armed == 1;
    const uint32_t dombur_gate = n->level == 7 ? object_at(m, n, grid, 12, 7, 47) : 0;
    int phase;
    const uint8_t opening = dombur_gate && read_word(m, dombur_gate + 0x2A, &phase) && (phase == 1 || phase == 2);
    const nav_cell_t* center = n->level == 20 ? nav_cell(n, 5, 10) : NULL;
    const uint8_t reset = center && center->code == 516 && center->lock != 1 &&
                          ((silver == 15 && center->auxiliary == 3) || cage_timer(m, 7) || cage_timer(m, 6));
    const uint8_t ready = center && center->code == 516 && center->auxiliary == 3 && cage_actor_ready(m, n, grid);
    if (n->silver_pedestals == silver && n->palace_return == returning && n->sewer_switches == sewers &&
        n->dombur_gate == opening && n->cage_reset == reset && n->khull_ready == ready) return 0;
    n->silver_pedestals = silver;
    n->palace_return = returning;
    n->sewer_switches = sewers;
    n->dombur_gate = opening;
    n->cage_reset = reset;
    n->khull_ready = ready;
    n->cells_serial = ++g_serial;
    return 1;
}

static int invalidate(nav_source_t* s, nav_invalid_t reason) {
    nav_snapshot_t* n = &s->snap;
    s->stats.invalid[reason]++;
    if (!n->valid && n->reason == reason) return 0;
    n->valid = 0;
    n->reason = reason;
    n->turning = 0;
    return 1;
}

int nav_source_off(nav_source_t* s) {
    s->held = 0;
    s->have_identity = 0;
    s->settled = 0;
    s->in_turn = 0;
    return invalidate(s, NAV_INVALID_OFF);
}

static void new_map(nav_source_t* s, int rewritten) {
    s->snap.map_serial = ++g_serial;
    s->snap.rewritten = rewritten;
    s->stats.map_changes++;
    s->stats.rewrites += (uint32_t)rewritten;
}

/* Read the fields used by routing and goal selection. */
static int scan(nav_source_t* s, const uint8_t* grid, int full) {
    nav_snapshot_t* n = &s->snap;
    const int count = n->width * n->height;
    int changed = full, layout = 0;
    s->stats.scans++;
    for (int i = 0; i < count; i++) {
        const uint8_t* c = grid + (size_t)i * NAV_CELL_BYTES;
        const int16_t code = (int16_t)(uint16_t)(c[7] | c[8] << 8);
        const int16_t lock = (int16_t)(uint16_t)(c[9] | c[10] << 8);
        const int16_t auxiliary = (int16_t)(uint16_t)(c[11] | c[12] << 8);
        if (!full && n->cells[i].flags == c[0] && n->cells[i].walls == c[2] && n->cells[i].code == code && n->cells[i].lock == lock &&
            n->cells[i].auxiliary == auxiliary && n->cells[i].north_side == c[3])
            continue;
        layout += (n->cells[i].walls & 0x0F) != (c[2] & 0x0F) || ((n->cells[i].flags ^ c[0]) & NAV_CELL_VOID);
        n->cells[i].flags = c[0];
        n->cells[i].walls = c[2];
        n->cells[i].code = code;
        n->cells[i].lock = lock;
        n->cells[i].auxiliary = auxiliary;
        n->cells[i].north_side = c[3];
        changed = 1;
    }
    if (!full && layout * NAV_REWRITE_SHARE > count) new_map(s, 1);
    if (changed) {
        n->cells_serial = ++g_serial;
        s->stats.cell_changes++;
    }
    return changed;
}

/* A floor change or a load can store the position before the grid: a valid pose survives a few retraces of that. */
static int hold(nav_source_t* s, nav_invalid_t reason) {
    if (s->snap.valid && s->held < NAV_HOLD_RETRACES) {
        s->held++;
        s->stats.invalid[reason]++;
        return 0;
    }
    return invalidate(s, reason);
}

static float heading(nav_source_t* s, int direction, int delta, int phase, int* turning) {
    float h = cp_turn_heading(direction, delta, phase, turning);
    if (!*turning) {
        s->in_turn = 0;
        return h;
    }
    if (!s->in_turn) {
        s->in_turn = 1;
        s->turn_from = direction;
    }
    /* The new direction is stored just before the phase is cleared: never show a frame past the turn. */
    if (direction != s->turn_from) {
        *turning = 0;
        return cp_turn_heading(direction, 0, 0, turning);
    }
    return h;
}

int nav_source_update(nav_source_t* s, const nav_memory_t* m) {
    nav_snapshot_t* n = &s->snap;
    int level, width, height, x, y, direction, delta, phase, turning = 0;
    uint32_t grid;
    s->stats.updates++;
    if (!m || !m->map) return invalidate(s, NAV_INVALID_MEMORY);
    if (!read_word(m, NAV_MAP_WIDTH_VA, &width) || !read_word(m, NAV_MAP_HEIGHT_VA, &height) ||
        !read_word(m, NAV_PLAYER_LEVEL_VA, &level) || !read_word(m, NAV_PLAYER_X_VA, &x) ||
        !read_word(m, NAV_PLAYER_Y_VA, &y) || !read_word(m, NAV_PLAYER_DIR_VA, &direction) ||
        !read_word(m, NAV_TURN_DELTA_VA, &delta) || !read_word(m, NAV_TURN_PHASE_VA, &phase) ||
        !read_dword(m, NAV_GRID_POINTER_VA, &grid))
        return invalidate(s, NAV_INVALID_MEMORY);
    if (width <= 0 || height <= 0 || width > NAV_SIDE_MAX || height > NAV_SIDE_MAX) {
        s->have_identity = s->settled = 0;
        return invalidate(s, NAV_INVALID_SIZE);
    }
    const uint32_t bytes = (uint32_t)width * (uint32_t)height * NAV_CELL_BYTES;
    const uint8_t* cells = grid ? m->map(m->user, grid, bytes) : NULL;
    if (!cells) {
        s->have_identity = s->settled = 0;
        return invalidate(s, NAV_INVALID_MEMORY);
    }
    if (!s->have_identity || s->level != level || s->width != width || s->height != height || s->grid != grid) {
        s->have_identity = 1;
        s->settled = 0;
        s->level = level;
        s->width = width;
        s->height = height;
        s->grid = grid;
        return invalidate(s, NAV_INVALID_SETTLING);
    }
    int changed = 0;
    if (!s->settled) {
        s->settled = 1;
        n->width = width;
        n->height = height;
        n->level = level;
        new_map(s, 0);
        s->since_scan = 0;
        scan(s, cells, 1);
        changed = 1;
    }
    if (level < 0 || level >= NAV_LEVELS || x < 0 || y < 0 || x >= width || y >= height || direction < 0 || direction > 3)
        return hold(s, NAV_INVALID_PLAYER) | changed;
    const int moved = !n->valid || x != n->x || y != n->y;
    if (!changed && (moved || ++s->since_scan >= NAV_SCAN_INTERVAL)) {
        s->since_scan = 0;
        changed |= scan(s, cells, 0);
    }
    changed |= palace_timers(n, m, cells);
    changed |= campaign_state(n, m, cells);
    const nav_cell_t here = n->cells[y * width + x];
    if (here.flags & NAV_CELL_VOID) return hold(s, NAV_INVALID_VOID) | changed;
    s->held = 0;
    const float h = heading(s, direction, delta, phase, &turning);
    if (!changed && n->valid && n->x == x && n->y == y && n->direction == direction && n->heading == h &&
        n->turning == turning)
        return 0;
    n->valid = 1;
    n->reason = NAV_VALID;
    n->x = x;
    n->y = y;
    n->direction = direction;
    n->heading = h;
    n->turning = turning;
    return 1;
}

static nav_snapshot_t g_published;

void nav_publish(const nav_snapshot_t* s) {
    LOCK();
    const uint32_t serial = g_published.cells_serial, map = g_published.map_serial;
    const int cells = s->width * s->height;
    if (s->cells_serial != serial || s->map_serial != map) memcpy(g_published.cells, s->cells, (size_t)cells * sizeof s->cells[0]);
    memcpy(&g_published, s, offsetof(nav_snapshot_t, cells));
    UNLOCK();
}

void nav_acquire(nav_snapshot_t* out) {
    LOCK();
    const int cells = g_published.width * g_published.height;
    if (out->cells_serial != g_published.cells_serial || out->map_serial != g_published.map_serial)
        memcpy(out->cells, g_published.cells, (size_t)cells * sizeof out->cells[0]);
    memcpy(out, &g_published, offsetof(nav_snapshot_t, cells));
    UNLOCK();
}
