#include "noclip_policy.h"

#include <stdatomic.h>

static const int k_step_x[4] = { 0, -1, 0, 1 };
static const int k_step_y[4] = { -1, 0, 1, 0 };

static atomic_int g_enabled;
static atomic_uint g_counts[5];

void nc_set(int on) { atomic_store(&g_enabled, on != 0); }
int nc_enabled(void) { return atomic_load(&g_enabled); }

static int inside(const nc_map_t* map, int x, int y) { return x >= 0 && y >= 0 && x < map->width && y < map->height; }

int nc_cell_valid(const nc_map_t* map, int x, int y) {
    return map && map->flags && inside(map, x, y) && !(map->flags(map->context, x, y) & NC_CELL_SOLID);
}

static nc_plan_t plan_of(nc_action_t action, nc_why_t why, int cells) {
    nc_plan_t p = { action, why, cells };
    return p;
}

nc_plan_t nc_plan(const nc_map_t* map, int enabled, int x, int y, int direction, int refused) {
    if (!map || !map->flags || map->width <= 0 || map->height <= 0 || direction < 0 || direction > 3)
        return plan_of(NC_ORIGINAL, NC_WHY_OFF, 0);
    const int recover = !nc_cell_valid(map, x, y);
    if (!recover && !enabled) return plan_of(NC_ORIGINAL, NC_WHY_OFF, 0);
    if (!recover && !refused) return plan_of(NC_ORIGINAL, NC_WHY_FREE, 0);
    const int reach = recover ? (map->width > map->height ? map->width : map->height) : NC_CROSS_MAX;
    for (int n = 1; n <= reach; n++) {
        const int nx = x + k_step_x[direction] * n, ny = y + k_step_y[direction] * n;
        if (!inside(map, nx, ny)) break;
        if (nc_cell_valid(map, nx, ny))
            return plan_of(NC_OPEN, recover ? NC_WHY_RECOVER : n == 1 ? NC_WHY_WALL : NC_WHY_SOLID, n);
    }
    return recover ? plan_of(NC_REFUSE, NC_WHY_STUCK, 0) : plan_of(NC_ORIGINAL, NC_WHY_LIMIT, 0);
}

void nc_count(const nc_plan_t* plan) {
    switch (plan->why) {
    case NC_WHY_WALL: atomic_fetch_add(&g_counts[0], 1u); break;
    case NC_WHY_SOLID: atomic_fetch_add(&g_counts[1], 1u); break;
    case NC_WHY_LIMIT: atomic_fetch_add(&g_counts[2], 1u); break;
    case NC_WHY_RECOVER: atomic_fetch_add(&g_counts[3], 1u); break;
    case NC_WHY_STUCK: atomic_fetch_add(&g_counts[4], 1u); break;
    default: break;
    }
}

nc_stats_t nc_stats(void) {
    nc_stats_t s;
    s.walls = atomic_load(&g_counts[0]);
    s.solids = atomic_load(&g_counts[1]);
    s.limits = atomic_load(&g_counts[2]);
    s.recoveries = atomic_load(&g_counts[3]);
    s.stuck = atomic_load(&g_counts[4]);
    return s;
}

void nc_stats_reset(void) {
    for (int i = 0; i < 5; i++) atomic_store(&g_counts[i], 0u);
}
