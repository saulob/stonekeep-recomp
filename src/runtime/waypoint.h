/* The objective's waypoint and the Map & Objectives panel, without windows or the guest: the goal cells the objective gives on
 * the floor they belong to, the route kept up to date only when something it depends on changed, and the panel's layout,
 * view, keys, pad and pointer. The player never places a waypoint. The game's memory and the navigation snapshot are only
 * read. */
#ifndef SK_WAYPOINT_H
#define SK_WAYPOINT_H

#include <stdint.h>

#include "navigation.h"
#include "route.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int set;
    int level, width, height; /* the floor it belongs to: never read against another */
    route_goals_t goals;
    int x, y;                 /* where the marker stands: the object, or the stairway, it leads to */
} wp_target_t;

/* Why a route was searched again. */
typedef enum { WP_WHY_TARGET, WP_WHY_MOVED, WP_WHY_CELLS, WP_WHY_MAP, WP_WHY_UNLOCK, WP_WHY_COUNT } wp_why_t;

typedef struct {
    uint32_t aimed, cleared;
    uint32_t searches, found, missing;
    uint32_t why[WP_WHY_COUNT];
    uint64_t examined;
    uint32_t examined_max;
} wp_stats_t;

typedef struct {
    wp_target_t target;
    uint32_t target_version;
    /* What the route was searched from. */
    int have_route;
    uint32_t key_target, key_map, key_cells, key_doors;
    int key_unlock;
    int key_x, key_y;
    route_t route;
    route_scratch_t scratch;
    route_doors_t doors;
    uint32_t doors_version, doors_cells;
    wp_stats_t stats;
} wp_state_t;

void wp_reset(wp_state_t* w);

/* The objective's goal on the snapshot's floor; 1 when it differs from the one held. */
int wp_aim(wp_state_t* w, const nav_snapshot_t* s, const route_goals_t* goals, int marker_x, int marker_y);
/* No goal on this floor; 1 when one was held. */
int wp_clear(wp_state_t* w);
/* Unlock All Doors, for the doors the route may use: a change searches again. */
void wp_set_unlock_doors(wp_state_t* w, int on);
/* The target belongs to the floor the snapshot holds. */
int wp_active(const wp_state_t* w, const nav_snapshot_t* s);

enum { WP_EVENT_SEARCHED = 1 };
/* After each snapshot: notes doors seen open and searches again when the target, the party's cell, the cells, the doors seen
 * or the floor changed. WP_EVENT_* bits. */
int wp_update(wp_state_t* w, const nav_snapshot_t* s, wp_why_t* why);

typedef enum { WP_STATUS_NONE, WP_STATUS_OTHER_FLOOR, WP_STATUS_ROUTE, WP_STATUS_NO_ROUTE } wp_status_t;
wp_status_t wp_status(const wp_state_t* w, const nav_snapshot_t* s);
/* On a goal cell: the route has no step left. */
int wp_arrived(const wp_state_t* w, const nav_snapshot_t* s);

/* The way to turn from the party's facing for the first step, or once there to face the goal: 0 ahead, 1 left, 2 behind,
 * 3 right; -1 without a route or nothing to face. */
int wp_next_turn(const wp_state_t* w, const nav_snapshot_t* s);

/* ---- the Map & Objectives panel */

#define WP_ZOOMS 4

typedef struct {
    int open;
    int zoom;                 /* 0 fits the floor; higher shows fewer cells */
    float centre_x, centre_y; /* the view's centre in cells */
} wp_map_t;

typedef struct {
    float x, y, w, h;
} wp_rect_t;

typedef struct {
    wp_rect_t panel, title, close, map, footer;
    float title_px, text_px, line_px;
} wp_map_layout_t;

/* The panel over the game's picture (x, y, w, h in the window's pixels): 0 when it has no room. */
int wp_map_layout(float x, float y, float w, float h, wp_map_layout_t* out);

typedef struct {
    float x0, y0; /* where cell (0, 0)'s top-left corner lands */
    float cell;   /* pixels per cell */
} wp_map_view_t;

/* The view's centre kept over the floor: after a pan or a zoom, before drawing. */
void wp_map_follow(wp_map_t* m, const wp_map_layout_t* l, int width, int height);
void wp_map_view(const wp_map_t* m, const wp_map_layout_t* l, int width, int height, wp_map_view_t* out);
/* The cell under a point of the map area; 0 outside it or the floor. */
int wp_map_cell_at(const wp_map_view_t* v, const wp_map_layout_t* l, int width, int height, float px, float py, int* x,
                   int* y);

void wp_map_open(wp_map_t* m, const nav_snapshot_t* s);
void wp_map_close(wp_map_t* m);

enum { WP_MAP_NOTHING, WP_MAP_MOVED, WP_MAP_ZOOMED, WP_MAP_CLOSED };

/* Windows' virtual keys the panel reads. */
enum { WP_VK_ESCAPE = 0x1B, WP_VK_PRIOR = 0x21, WP_VK_NEXT = 0x22, WP_VK_HOME = 0x24, WP_VK_LEFT = 0x25, WP_VK_UP = 0x26,
       WP_VK_RIGHT = 0x27, WP_VK_DOWN = 0x28, WP_VK_ADD = 0x6B, WP_VK_SUBTRACT = 0x6D, WP_VK_F1 = 0x70, WP_VK_F10 = 0x79,
       WP_VK_OEM_PLUS = 0xBB, WP_VK_OEM_MINUS = 0xBD };
/* XInput's buttons (present.h). */
enum { WP_PAD_UP = 1, WP_PAD_DOWN = 2, WP_PAD_LEFT = 4, WP_PAD_RIGHT = 8, WP_PAD_BACK = 0x20, WP_PAD_LB = 0x100,
       WP_PAD_RB = 0x200, WP_PAD_A = 0x1000, WP_PAD_B = 0x2000, WP_PAD_X = 0x4000, WP_PAD_Y = 0x8000 };
enum { WP_POINTER_MOVE, WP_POINTER_LEFT, WP_POINTER_RIGHT, WP_POINTER_WHEEL_UP, WP_POINTER_WHEEL_DOWN };

/* Arrows pan (auto-repeat too), Page Up/Down and +/- zoom, Home centres on the party, Esc, F1 and F10 close. Only presses
 * act. */
int wp_map_key(wp_map_t* m, const nav_snapshot_t* s, unsigned vk, int down, int repeat);
/* Buttons just pressed: the d-pad pans, LB and RB zoom, Y centres on the party, B and View close. */
int wp_map_pad(wp_map_t* m, const nav_snapshot_t* s, unsigned pressed);
/* The pointer in the window's pixels: a left click closes on the close box and centres the view on a cell of the map, the
 * wheel zooms. */
int wp_map_pointer(wp_map_t* m, const nav_snapshot_t* s, const wp_map_layout_t* l, int event, float px, float py);

#ifdef __cplusplus
}
#endif

#endif
