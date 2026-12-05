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
    return (cell.walls & 0x0F) != 0x0F || (cell.walls & 0xF0) != 0;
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

/* Flags, walls and script of every cell against the copy: 1 when any changed. */
static int scan(nav_source_t* s, const uint8_t* grid, int full) {
    nav_snapshot_t* n = &s->snap;
    const int count = n->width * n->height;
    int changed = full, layout = 0;
    s->stats.scans++;
    for (int i = 0; i < count; i++) {
        const uint8_t* c = grid + (size_t)i * NAV_CELL_BYTES;
        const int16_t code = (int16_t)(uint16_t)(c[7] | c[8] << 8);
        if (!full && n->cells[i].flags == c[0] && n->cells[i].walls == c[2] && n->cells[i].code == code) continue;
        layout += (n->cells[i].walls & 0x0F) != (c[2] & 0x0F) || ((n->cells[i].flags ^ c[0]) & NAV_CELL_VOID);
        n->cells[i].flags = c[0];
        n->cells[i].walls = c[2];
        n->cells[i].code = code;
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
