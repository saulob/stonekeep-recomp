#include "floor_entry.h"

#include <stddef.h>

enum { N, W, S, E };

#define NO_ENTRY -1

/* arrive_* is where the stairway or portal of the normal progression puts the party (objective_policy.c's stairways,
 * gates.c's warps; SK.EXE's callbacks, 0x42CFEE and 0x492BA6) and where a new game starts (level01a, 0x49A33F). Most
 * arrivals are a one-cell stairwell closed on four sides whose only way out is the door the party faces, so the entrance
 * is the cell behind that door, or the closet turned toward its open side, where the view is free. */
static const struct {
    const char* file;
    int x, y, facing;
    int arrive_x, arrive_y, arrive_facing;
} k_floors[FE_FLOORS] = {
    { "level00", NO_ENTRY, NO_ENTRY, N, NO_ENTRY, NO_ENTRY, N },
    { "level01", 3, 2, N, 3, 3, N },
    { "level02", 2, 6, N, 2, 7, N },
    { "level03", 23, 17, E, 23, 17, E },
    { "level04a", 32, 19, N, 32, 19, N },
    { "level04b", 16, 19, N, 16, 20, N },
    { "level05a", 32, 5, S, 32, 4, S },
    { "level05b", 2, 7, S, 2, 6, S },
    { "level06a", 27, 13, W, 28, 13, W },
    { "level06b", 5, 17, E, 4, 17, E },
    { "level07", 8, 4, N, 8, 4, S },
    { "level08", 39, 1, S, 39, 1, S },
    { "level09", 17, 11, S, 17, 11, S },
    { "level10a", 13, 31, N, 13, 32, N },
    { "level10b", 9, 11, S, 9, 11, S },
    { "level01a", 3, 16, S, 3, 16, S },
    { "level12", 17, 12, N, 17, 12, N },
    { "level13a", 13, 19, N, 13, 19, N },
    { "level13b", 2, 13, E, 1, 13, E },
    { "level13c", 5, 6, E, 5, 7, N },
    { "level13d", 5, 2, N, 5, 3, N },
    { "level13e", 8, 2, S, 8, 1, S },
    { "end_game", 8, 9, N, 8, 9, N },
};

static const int k_progression[] = { 15, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 18, 19, 20, 21, 22 };

const char* fe_file(int floor) { return floor >= 0 && floor < FE_FLOORS ? k_floors[floor].file : NULL; }

int fe_entry(int floor, fe_entry_t* out) {
    if (floor < 0 || floor >= FE_FLOORS || k_floors[floor].x == NO_ENTRY) return 0;
    if (out) {
        out->x = k_floors[floor].x;
        out->y = k_floors[floor].y;
        out->facing = k_floors[floor].facing;
    }
    return 1;
}

int fe_arrival(int floor, fe_entry_t* out) {
    if (floor < 0 || floor >= FE_FLOORS || k_floors[floor].x == NO_ENTRY) return 0;
    if (out) {
        out->x = k_floors[floor].arrive_x;
        out->y = k_floors[floor].arrive_y;
        out->facing = k_floors[floor].arrive_facing;
    }
    return 1;
}

#define CELL_BYTES 21
#define CELL_BOUNDARY 0x10

static const unsigned char k_wall[4] = { 0x08, 0x02, 0x04, 0x01 };
static const int k_step_x[4] = { 0, -1, 0, 1 };
static const int k_step_y[4] = { -1, 0, 1, 0 };

static const unsigned char* open_cell(const fe_grid_t* grid, int x, int y) {
    if (x < 0 || y < 0 || x >= grid->width || y >= grid->height) return NULL;
    const unsigned char* cell = grid->cells + ((size_t)y * (size_t)grid->width + (size_t)x) * CELL_BYTES;
    return (cell[0] & CELL_BOUNDARY) ? NULL : cell;
}

static int fits(const fe_grid_t* grid, const fe_entry_t* at, int free_view) {
    const unsigned char* cell = open_cell(grid, at->x, at->y);
    if (!cell || at->facing < 0 || at->facing > 3) return 0;
    if (!free_view) return 1;
    return !(cell[2] & k_wall[at->facing]) && open_cell(grid, at->x + k_step_x[at->facing], at->y + k_step_y[at->facing]) != NULL;
}

int fe_entry_in(int floor, const fe_grid_t* grid, fe_entry_t* out) {
    fe_entry_t entry, arrival;
    if (!fe_entry(floor, &entry)) return 0;
    if (!grid || !grid->cells) {
        if (out) *out = entry;
        return 1;
    }
    fe_arrival(floor, &arrival);
    if (fits(grid, &entry, 1)) {
        if (out) *out = entry;
        return 1;
    }
    if (fits(grid, &arrival, 0)) {
        if (out) *out = arrival;
        return 1;
    }
    return 0;
}

int fe_progression_count(void) { return (int)(sizeof k_progression / sizeof k_progression[0]); }

int fe_progression_at(int position) {
    return position >= 0 && position < fe_progression_count() ? k_progression[position] : -1;
}
