#include "noclip.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "dos32.h"
#include "noclip_policy.h"
#include "recomp_types.h"

static const char k_directions[] = "NWSE";
static const int k_step_x[4] = { 0, -1, 0, 1 };
static const int k_step_y[4] = { -1, 0, 1, 0 };

static void (*g_log)(const char* line);
static int g_detailed;

/* Written and read by the game thread only. */
static struct {
    int active;
    int old_x, old_y, one_x, one_y, target_x, target_y;
    int direction, cells, floor;
} g_pending;
static struct {
    int active, old_x, old_y;
} g_open;
static int g_bypassed_objects;
static int g_last_floor = -1;
static int g_in_recovery;
static struct {
    int floor, x, y, direction, kind;
} g_last_line = { -1, -1, -1, -1, -1 };

void sk_noclip_set_log(void (*log)(const char* line), int detailed) {
    g_log = log;
    g_detailed = detailed;
}

void sk_noclip_reset(void) {
    memset(&g_pending, 0, sizeof g_pending);
    memset(&g_open, 0, sizeof g_open);
    g_bypassed_objects = 0;
    g_in_recovery = 0;
    g_last_floor = -1;
    g_last_line.floor = g_last_line.kind = -1;
}

static int16_t word(uint32_t va) { return *(const int16_t*)dos32_mem(va); }
static void put_word(uint32_t va, int value) { *(int16_t*)dos32_mem(va) = (int16_t)value; }

typedef struct {
    uint32_t grid;
    int width;
} grid_t;

static int cell_flags(void* context, int x, int y) {
    const grid_t* g = (const grid_t*)context;
    return *dos32_mem(g->grid + (uint32_t)(y * g->width + x) * SK_NC_CELL_BYTES);
}

/* The game's accessor (0x42C14D) indexes the grid by the row table; the floors keep it as rows of `width`. */
static int rows_match(int width, int height) {
    for (int y = 0; y < height; y++)
        if (word(SK_NC_ROW_OFFSETS_VA + 2u * (uint32_t)y) != y * width) return 0;
    return 1;
}

typedef struct {
    nc_map_t map;
    grid_t grid;
    int x, y, facing, floor;
} state_t;

static void line(int kind, const state_t* s, int direction, const char* what) {
    if (!g_log) return;
    if (g_last_line.kind == kind && g_last_line.floor == s->floor && g_last_line.x == s->x && g_last_line.y == s->y &&
        g_last_line.direction == direction)
        return;
    g_last_line.kind = kind;
    g_last_line.floor = s->floor;
    g_last_line.x = s->x;
    g_last_line.y = s->y;
    g_last_line.direction = direction;
    char text[256];
    snprintf(text, sizeof text, "noclip: level %d (%d, %d) facing %c: %s", s->floor, s->x, s->y,
             direction >= 0 && direction < 4 ? k_directions[direction] : '?', what);
    g_log(text);
}

/* The party and the floor as the game keeps them; 0 when they are not a floor the cheat can reason about. */
static int read_state(state_t* s) {
    s->floor = word(SK_NC_FLOOR_VA);
    if (s->floor != g_last_floor) {
        memset(&g_pending, 0, sizeof g_pending);
        memset(&g_open, 0, sizeof g_open);
        g_bypassed_objects = 0;
        g_in_recovery = 0;
        g_last_line.kind = -1;
        g_last_floor = s->floor;
    }
    s->x = word(SK_NC_PARTY_X_VA);
    s->y = word(SK_NC_PARTY_Y_VA);
    s->facing = word(SK_NC_FACING_VA);
    s->grid.grid = *(const uint32_t*)dos32_mem(SK_NC_GRID_POINTER_VA);
    s->map.width = word(SK_NC_MAP_WIDTH_VA);
    s->map.height = word(SK_NC_MAP_HEIGHT_VA);
    s->grid.width = s->map.width;
    s->map.flags = cell_flags;
    s->map.context = &s->grid;
    const int sane = s->grid.grid && s->map.width > 0 && s->map.height > 0 && s->map.width * s->map.height <= SK_NC_CELLS_MAX &&
                     rows_match(s->map.width, s->map.height) && s->facing >= 0 && s->facing < 4 && word(SK_NC_STEP_X_VA + 2u * (uint32_t)s->facing) == k_step_x[s->facing] &&
                     word(SK_NC_STEP_Y_VA + 2u * (uint32_t)s->facing) == k_step_y[s->facing];
    if (!sane && nc_enabled()) {
        char what[128];
        snprintf(what, sizeof what, "the floor state is unreadable (width %d, height %d): the game's own tests stand",
                 s->map.width, s->map.height);
        line(0, s, s->facing, what);
    }
    return sane;
}

static void note_recovery(int valid) {
    if (valid && g_in_recovery) {
        g_in_recovery = 0;
        if (g_log) g_log("noclip: the party is on a valid cell again");
    } else if (!valid) {
        g_in_recovery = 1;
    }
}

/* What 0x40338B stores when no wall is within five cells. The step's slide animation indexes its tables by the wall's
 * distance and runs only for distances of one or more; a step through a wall would otherwise start it at zero. */
static void view_without_wall(void) {
    put_word(SK_NC_VIEW_DEPTH_VA, -1);
    put_word(SK_NC_VIEW_LIMIT_VA, 0x3E8);
    put_word(SK_NC_VIEW_SLIDE_VA, -8);
    put_word(SK_NC_WALL_KIND_VA, 0);
}

/* The wall test of one step. `sign` is +1 forward, -1 backward; AL holds the wall byte the game is about to test. */
static void wall(int sign, uint32_t mask_table) {
    const int objects = g_bypassed_objects;
    g_bypassed_objects = 0;
    memset(&g_pending, 0, sizeof g_pending);
    memset(&g_open, 0, sizeof g_open);
    state_t s;
    if (!read_state(&s)) return;
    note_recovery(nc_cell_valid(&s.map, s.x, s.y));
    const int mask = *dos32_mem(mask_table + (uint32_t)s.facing);
    const int walled = (g_eax & (uint32_t)mask) != 0;
    const int refused = objects || walled;
    const int direction = sign > 0 ? s.facing : (s.facing + 2) & 3;
    const nc_plan_t plan = nc_plan(&s.map, nc_enabled(), s.x, s.y, direction, refused);
    if (plan.action == NC_ORIGINAL && plan.why != NC_WHY_LIMIT) return;
    nc_count(&plan);
    const int target_x = s.x + k_step_x[direction] * plan.cells, target_y = s.y + k_step_y[direction] * plan.cells;
    char what[128];
    switch (plan.why) {
    case NC_WHY_LIMIT:
        line(1, &s, direction, "refused by the floor's limits: no valid cell within reach, the game's wall stands");
        return;
    case NC_WHY_STUCK:
        g_eax = 0xFFu;
        line(2, &s, direction, "on an invalid cell with no valid cell in this direction: turn and step another way");
        return;
    case NC_WHY_RECOVER:
        snprintf(what, sizeof what, "the party is on an invalid cell, leaving it across %d cell(s) to (%d, %d)", plan.cells, target_x,
                 target_y);
        line(3, &s, direction, what);
        break;
    case NC_WHY_SOLID:
        snprintf(what, sizeof what, "crossing %d solid cell(s) to (%d, %d)", plan.cells - 1, target_x, target_y);
        if (g_detailed) line(4, &s, direction, what);
        break;
    case NC_WHY_WALL:
        snprintf(what, sizeof what, "stepping through a wall to (%d, %d)", target_x, target_y);
        if (g_detailed) line(5, &s, direction, what);
        break;
    default: return;
    }
    g_eax = 0;
    if (sign > 0 && walled) view_without_wall();
    g_open.active = 1;
    g_open.old_x = s.x;
    g_open.old_y = s.y;
    g_pending.active = 1;
    g_pending.old_x = s.x;
    g_pending.old_y = s.y;
    g_pending.one_x = s.x + sign * k_step_x[s.facing];
    g_pending.one_y = s.y + sign * k_step_y[s.facing];
    g_pending.target_x = target_x;
    g_pending.target_y = target_y;
    g_pending.direction = direction;
    g_pending.cells = plan.cells;
    g_pending.floor = s.floor;
}

void sk_noclip_wall_ahead(void) { wall(1, SK_NC_AHEAD_MASK_VA); }
void sk_noclip_wall_behind(void) { wall(-1, SK_NC_BEHIND_MASK_VA); }

/* An object on that side refused the step: it is let through only where the wall test would be opened too. */
static void objects(int sign) {
    g_bypassed_objects = 0;
    if ((g_eax & 0xFFFFu) != 0) return;
    state_t s;
    if (!read_state(&s)) return;
    const int direction = sign > 0 ? s.facing : (s.facing + 2) & 3;
    const nc_plan_t plan = nc_plan(&s.map, nc_enabled(), s.x, s.y, direction, 1);
    if (plan.action != NC_OPEN) return;
    g_eax = (g_eax & 0xFFFF0000u) | 1u;
    g_bypassed_objects = 1;
}

void sk_noclip_objects_ahead(void) { objects(1); }
void sk_noclip_objects_behind(void) { objects(-1); }

static void settle(void) {
    if (g_pending.active && g_pending.cells > 1) {
        const int x = word(SK_NC_PARTY_X_VA), y = word(SK_NC_PARTY_Y_VA);
        state_t s;
        if (x == g_pending.one_x && y == g_pending.one_y && word(SK_NC_FLOOR_VA) == g_pending.floor && read_state(&s) &&
            nc_cell_valid(&s.map, g_pending.target_x, g_pending.target_y)) {
            put_word(SK_NC_PARTY_X_VA, g_pending.target_x);
            put_word(SK_NC_PARTY_Y_VA, g_pending.target_y);
            g_pending.active = 0;
        } else if (x != g_pending.old_x || y != g_pending.old_y) {
            g_pending.active = 0;
            if (g_log) g_log("noclip: the party moved elsewhere than planned: the step stays as the game made it");
        }
    } else if (g_pending.active && (word(SK_NC_PARTY_X_VA) != g_pending.old_x || word(SK_NC_PARTY_Y_VA) != g_pending.old_y)) {
        g_pending.active = 0;
    }
}

void sk_noclip_arrived(void (*lifted)(void)) {
    settle();
    lifted();
}

void sk_noclip_viewed(void (*lifted)(void)) {
    settle();
    if (g_open.active && (word(SK_NC_PARTY_X_VA) != g_open.old_x || word(SK_NC_PARTY_Y_VA) != g_open.old_y)) {
        view_without_wall();
        g_open.active = 0;
    }
    lifted();
}

void sk_noclip_door_gate(void) {
    if (!nc_enabled() || word(SK_NC_VIEW_DEPTH_VA) != 0 || word(SK_NC_WALL_KIND_VA) == 0) return;
    state_t s;
    if (!read_state(&s)) return;
    if (nc_plan(&s.map, 1, s.x, s.y, s.facing, 1).action == NC_OPEN) put_word(SK_NC_WALL_KIND_VA, 0);
}
