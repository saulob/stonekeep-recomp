/* The dungeon as the running game holds it, for the compass, the minimap and later route features: the player's place and
 * facing, the level's cells with their walls, doors and visited marks. Read from guest memory on the game thread at a
 * retrace, never written; published as one consistent snapshot to the presenter. No Windows or Direct3D. */
#ifndef SK_NAVIGATION_H
#define SK_NAVIGATION_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { NAV_NORTH, NAV_WEST, NAV_SOUTH, NAV_EAST };

#define NAV_LEVELS 23
#define NAV_SIDE_MAX 54
#define NAV_CELLS_MAX (NAV_SIDE_MAX * NAV_SIDE_MAX)
#define NAV_CELL_BYTES 21

#define NAV_CELL_VISITED 0x01u
/* Outside the walkable maze: the level's padding and its solid areas. */
#define NAV_CELL_VOID 0x10u

/* Guest addresses (words unless noted). */
#define NAV_PLAYER_X_VA 0x69C69Au
#define NAV_PLAYER_Y_VA 0x69C698u
#define NAV_PLAYER_DIR_VA 0x69C6AEu
#define NAV_PLAYER_LEVEL_VA 0x69C6A0u
#define NAV_TURN_DELTA_VA 0x69C40Au
#define NAV_TURN_PHASE_VA 0x69C448u
#define NAV_MAP_HEIGHT_VA 0x69C4F2u
#define NAV_MAP_WIDTH_VA 0x69C4F4u
#define NAV_GRID_POINTER_VA 0x4ECD0Du /* dword */

/* Retraces between grid scans while the player stands still (doors opened by a click). */
#define NAV_SCAN_INTERVAL 4
/* Retraces a valid pose is kept while the player is momentarily off the grid or in a void cell. */
#define NAV_HOLD_RETRACES 8
/* A floor change stores the floor word before it overwrites the grid of a floor of the same size, in the same buffer: a
 * scan in which more than one cell in NAV_REWRITE_SHARE changed its walls or left or joined the maze is that grid. */
#define NAV_REWRITE_SHARE 4

typedef struct {
    uint8_t flags; /* cell +0 */
    uint8_t walls; /* cell +2: the low nibble blocks a side, the bit four above it marks a door there */
    int16_t code;  /* cell +7: the behaviour script (an index into the callback table 0x4EF16A), 0 for none */
    int16_t lock;  /* cell +9: -1 on the locked side of a keyed door */
    int16_t auxiliary; /* cell +11 */
    uint8_t north_side;
} nav_cell_t;

typedef enum { NAV_EDGE_OPEN, NAV_EDGE_WALL, NAV_EDGE_DOOR_CLOSED, NAV_EDGE_DOOR_OPEN } nav_edge_t;
typedef enum { NAV_PORTCULLIS_WAIT, NAV_PORTCULLIS_OPENING, NAV_PORTCULLIS_STEADY } nav_portcullis_t;
enum { NAV_PORTCULLIS_WEST, NAV_PORTCULLIS_EAST, NAV_PORTCULLIS_EAGLE, NAV_PORTCULLIS_COUNT };

nav_edge_t nav_edge(uint8_t walls, int direction);
/* A cell the party can occupy, including the pit landing with a pushed wall. */
int nav_cell_open(nav_cell_t cell);
int nav_neighbour(int x, int y, int direction, int* nx, int* ny);

typedef enum {
    NAV_VALID,
    NAV_INVALID_MEMORY,   /* an address is outside guest memory */
    NAV_INVALID_SIZE,     /* no level is loaded */
    NAV_INVALID_PLAYER,   /* the player is not on the grid */
    NAV_INVALID_VOID,     /* the player's cell is outside the walkable maze */
    NAV_INVALID_SETTLING, /* another level or grid appeared and has not been seen twice yet */
    NAV_INVALID_OFF,      /* neither compass nor minimap wants the state */
    NAV_INVALID_COUNT
} nav_invalid_t;

typedef struct {
    int valid;
    nav_invalid_t reason;
    int level; /* the game's own level index, not a name */
    int x, y, direction;
    float heading; /* degrees clockwise from north, following the turn animation */
    int turning;
    int width, height;
    uint32_t map_serial;   /* changes when another level or grid is loaded, or the grid is rewritten in place */
    uint32_t cells_serial; /* changes when any cell's flags or walls changed */
    int rewritten;         /* the latest map change rewrote the grid in place, on the same floor word */
    uint8_t portcullis[NAV_PORTCULLIS_COUNT];
    uint8_t silver_pedestals; /* east, south, west, north */
    uint8_t palace_return;
    uint8_t sewer_switches;
    uint8_t dombur_gate;
    uint8_t cage_reset, khull_ready;
    nav_cell_t cells[NAV_CELLS_MAX]; /* row major, width x height */
} nav_snapshot_t;

const nav_cell_t* nav_cell(const nav_snapshot_t* s, int x, int y);

/* Guest memory as the reader sees it: [va, va + size) as host bytes, or NULL when any of it is outside. */
typedef const uint8_t* (*nav_map_fn)(void* user, uint32_t va, uint32_t size);
typedef struct {
    nav_map_fn map;
    void* user;
} nav_memory_t;

typedef struct {
    uint32_t updates, scans, cell_changes, map_changes, rewrites, publishes;
    uint32_t invalid[NAV_INVALID_COUNT];
} nav_stats_t;

typedef struct {
    nav_snapshot_t snap;
    int have_identity;
    int level, width, height;
    uint32_t grid;
    int settled;
    int turn_from, in_turn;
    int held;
    uint32_t since_scan;
    nav_stats_t stats;
} nav_source_t;

void nav_source_reset(nav_source_t* s);
/* One retrace: 1 when the snapshot changed and should be published. */
int nav_source_update(nav_source_t* s, const nav_memory_t* memory);
/* The state is not wanted: the snapshot becomes invalid (1 when that changed it). */
int nav_source_off(nav_source_t* s);

/* The newest published snapshot. The cells are copied only when `out` holds other cells than the published ones. */
void nav_publish(const nav_snapshot_t* s);
void nav_acquire(nav_snapshot_t* out);

#ifdef __cplusplus
}
#endif

#endif
