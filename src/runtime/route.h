/* Routes over the navigation snapshot's cell grid: breadth-first, one step per cell, turns not counted, to the nearest of a
 * set of goal cells. A step needs both cells inside the maze and open, and no wall on the side of the cell it leaves (the
 * original step, 0x4726E3, reads only that side) unless it is a proven pushed-wall passage. What the route may use widens in
 * tiers, the first that reaches a goal wins: explored cells through open passages; then also closed
 * doors likely to open (one seen open, or a plain door) and cells with a behaviour script; then (with `reveal`) the same over
 * unexplored cells; last, closed doors on scripted cells that may be locked. No Windows, no guest. */
#ifndef SK_ROUTE_H
#define SK_ROUTE_H

#include <stdint.h>

#include "navigation.h"

#ifdef __cplusplus
extern "C" {
#endif

/* What a step goes through, beyond an open passage between explored cells. */
#define ROUTE_STEP_UNEXPLORED 0x01u /* into a cell not explored yet */
#define ROUTE_STEP_DOOR 0x02u       /* through a closed door: it has to be opened */
#define ROUTE_STEP_SCRIPTED 0x04u   /* into a cell with a behaviour script, which may move or stop the party */
#define ROUTE_STEP_LOCKED 0x08u     /* through a closed door on a scripted cell, never seen open: it may stay shut */
/* Through a closed door never seen open. No script by it is no proof that it opens: the original opened every such door it
 * could decide but left most undecided (docs/reverse-engineering.md), so a route through one is conditional. */
#define ROUTE_STEP_UNPROVEN 0x10u
/* Through a closed door whose only lock is its cell's lock word (door_policy.h): Unlock All Doors opens it. */
#define ROUTE_STEP_UNLOCKED 0x20u
/* Through a pushed wall the forward key crosses (gt_passage): the wall stays where it was. */
#define ROUTE_STEP_PASSAGE 0x40u

typedef enum { ROUTE_EDGE_BLOCKED, ROUTE_EDGE_OPEN, ROUTE_EDGE_DOOR, ROUTE_EDGE_LOCKED, ROUTE_EDGE_PASSAGE } route_edge_t;

/* Doors seen open since the level was loaded: four bits a cell, NAV_NORTH first. */
typedef struct {
    uint32_t map_serial;
    uint8_t sides[NAV_CELLS_MAX];
    uint8_t visited[NAV_CELLS_MAX]; /* play never clears a visited mark: one cleared means a save was loaded */
    int unlock;                     /* Unlock All Doors is on */
} route_doors_t;

void route_doors_reset(route_doors_t* d);
/* Notes every door side open in the snapshot; forgets them all when another map or a save is loaded. 1 when what it
 * knows changed. */
int route_doors_observe(route_doors_t* d, const nav_snapshot_t* s);

/* The step from (x, y) towards `direction`. A closed door is ROUTE_EDGE_DOOR when it was seen open, when Unlock All Doors opens
 * it from (x, y), or when neither of its cells has a behaviour script (likely to open, not proven: ROUTE_STEP_UNPROVEN), else
 * ROUTE_EDGE_LOCKED. */
route_edge_t route_edge(const nav_snapshot_t* s, int x, int y, int direction, const route_doors_t* doors);
/* A cell the route may be asked to reach: open, inside the maze, and known (explored, or shown by Reveal Full Map). */
int route_cell_known(const nav_snapshot_t* s, int x, int y, int reveal);
int route_cell_walkable(const nav_snapshot_t* s, int x, int y);

#define ROUTE_GOALS_MAX 24

/* Where the party may stand to be done: each cell with the way to face there (NAV_NORTH ...), -1 for any. */
typedef struct {
    int count;
    int16_t x[ROUTE_GOALS_MAX], y[ROUTE_GOALS_MAX];
    int8_t facing[ROUTE_GOALS_MAX];
} route_goals_t;

/* Adds a goal; 0 when full, off the floor or already there. */
int route_goals_add(route_goals_t* g, const nav_snapshot_t* s, int x, int y, int facing);
/* The open cells next to (x, y) from which it can be faced without a wall between, each facing it: a chest, a creature, a
 * lever or a door is reached from beside it, never by stepping into it. The number added. */
int route_goals_beside(route_goals_t* g, const nav_snapshot_t* s, int x, int y);

typedef struct {
    int found;
    int goal;    /* the index of the goal reached */
    int steps;   /* cells moved through; count - 1 */
    int count;   /* cells on the route, start and goal included */
    int tier;    /* 1..5, the first that reached a goal; 0 when none did */
    unsigned flags;     /* ROUTE_STEP_* over the whole route */
    int doors, unexplored, scripted, locked;
    int unproven;       /* doors never seen open, locked ones included: the route is confirmed only without them */
    int unlocked;       /* doors Unlock All Doors opens */
    int passages;       /* pushed walls walked through */
    int examined;       /* cells taken from the queue over every tier tried */
    int16_t x[NAV_CELLS_MAX], y[NAV_CELLS_MAX];
    uint8_t step[NAV_CELLS_MAX]; /* ROUTE_STEP_* of the step into cell i; 0 for the start */
} route_t;

typedef struct {
    int16_t from[NAV_CELLS_MAX];
    int16_t queue[NAV_CELLS_MAX];
    int8_t goal[NAV_CELLS_MAX]; /* the goal's index + 1, 0 for none */
} route_scratch_t;

/* The shortest route from (fx, fy) to the nearest goal as the tiers allow; 1 when found. Unexplored cells are searched after
 * the explored ones whatever Reveal Full Map says: drawing decides what is shown. `doors` may be NULL. Never allocates. */
int route_find_goals(const nav_snapshot_t* s, int fx, int fy, const route_goals_t* goals, const route_doors_t* doors,
                     route_scratch_t* scratch, route_t* out);
/* route_find_goals follows a way the game itself shows (a guide) instead of the shortest when it costs at most this many
 * more steps, crosses no door that may be locked and never walks back over itself. */
#define ROUTE_GUIDE_SLACK 2
int route_guide_count(void);
/* One goal, reached only through known cells (explored, or every cell with `reveal`). */
int route_find(const nav_snapshot_t* s, int fx, int fy, int tx, int ty, int reveal, const route_doors_t* doors,
               route_scratch_t* scratch, route_t* out);

/* Where the route's first step goes, as the game's direction (NAV_NORTH ...); -1 when there is none. */
int route_first_direction(const route_t* r);

#ifdef __cplusplus
}
#endif

#endif
