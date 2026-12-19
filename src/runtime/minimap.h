/* The minimap without the guest or the window (Trespasser's minimap): the player-centred, player-up transform, clipping to
 * the circle and the markers, over Stonekeep's cell grid. World x grows east and world y north: a cell (x, y) of the game,
 * whose y grows south, covers world [x, x + 1] x [-y - 1, -y]. One world unit is one cell. */
#ifndef SK_MINIMAP_H
#define SK_MINIMAP_H

#include <stdint.h>

#include "navigation.h"

#ifdef __cplusplus
extern "C" {
#endif

/* At zoom 1 the minimap's diameter covers MM_VIEW_CELLS cells. */
#define MM_VIEW_CELLS 11.0f
#define MM_ZOOM_MIN 0.5f
#define MM_ZOOM_MAX 3.0f
#define MM_ZOOM 1.0f

/* Marker sizes and the edge anchor, as fractions of the minimap radius. */
#define MM_PLAYER_K 0.105f
#define MM_WAYPOINT_K 0.07f
#define MM_EDGE_ARROW_K 0.10f
#define MM_WAYPOINT_CLEAR 0.26f
#define MM_EDGE_ANCHOR 0.84f
#define MM_NORTH_ANCHOR 0.84f
/* The route stays this far inside the rim. */
#define MM_ROUTE_INSET 0.95f

/* Placement in the gameplay picture: bottom-left, diameter a fraction of the picture height. */
#define MM_HEIGHT_FRACTION 0.25f
#define MM_MARGIN_FRACTION 0.0225f
#define MM_DIAMETER_MIN 96.0f

/* Wall and door thickness as fractions of a cell, never thinner than the pixel minimums. */
#define MM_WALL_K 0.10f
#define MM_DOOR_K 0.16f
#define MM_WALL_MIN_PX 2.0f
#define MM_DOOR_MIN_PX 3.0f
/* An open door is drawn as its two jambs: each this share of the edge. */
#define MM_JAMB_K 0.22f

#define MM_COLOR_FLOOR 0.36f, 0.33f, 0.27f
#define MM_COLOR_WALL 0.86f, 0.86f, 0.89f
#define MM_COLOR_DOOR 0.86f, 0.55f, 0.20f
/* What Reveal Full Map adds, drawn down from the explored colours. */
#define MM_COLOR_FLOOR_UNKNOWN 0.15f, 0.15f, 0.15f
#define MM_COLOR_WALL_UNKNOWN 0.50f, 0.51f, 0.54f
#define MM_COLOR_DOOR_UNKNOWN 0.52f, 0.38f, 0.22f
#define MM_COLOR_PLAYER 1.0f, 1.0f, 1.0f
#define MM_COLOR_WAYPOINT 1.0f, 0.84f, 0.22f
#define MM_COLOR_NORTH 0.95f, 0.30f, 0.25f

#define MM_CLIP_SIDES 160
#define MM_CLIP_MAX (MM_CLIP_SIDES + 8)

typedef struct {
    float cx, cy, radius;
    float scale; /* screen pixels per cell */
    float player_x, player_y;
    float up_x, up_y; /* the world direction drawn straight up */
} minimap_frame_t;

typedef struct {
    float x, y;
} minimap_point_t;

typedef struct {
    float x, y, w, h;
} minimap_rect_t;

typedef enum { MM_ICON_DIAMOND, MM_ICON_ARROW } minimap_icon_t;

typedef struct {
    minimap_icon_t icon; /* diamond on the map, arrow on the edge */
    int inside;          /* the waypoint lies within the visible circle */
    float x, y;          /* marker anchor on screen */
    float dir_x, dir_y;  /* unit screen direction from the player to the waypoint */
} minimap_marker_t;

/* The centre of a cell in world units. */
void minimap_cell_centre(int x, int y, float* wx, float* wy);
/* The frame for a gameplay picture and the live player position; 0 when the picture is too small. */
int minimap_place(const minimap_rect_t* picture, float player_x, float player_y, float zoom, minimap_frame_t* out);
void minimap_frame(minimap_frame_t* f, float cx, float cy, float radius, float player_x, float player_y, float zoom);
/* Player-up: the heading (degrees clockwise from north) points straight up. */
void minimap_face(minimap_frame_t* f, float heading_deg);
int minimap_place_facing(const minimap_rect_t* picture, float player_x, float player_y, float heading_deg, float zoom,
                         minimap_frame_t* out);
/* World to screen: the player lands on (cx, cy), the facing direction grows up. */
void minimap_to_screen(const minimap_frame_t* f, float x, float y, float* sx, float* sy);
/* Convex screen polygon clipped to the circle; the point count, 0 when nothing is visible. */
int minimap_clip_polygon(const minimap_frame_t* f, const minimap_point_t* in, int count, minimap_point_t out[MM_CLIP_MAX]);
int minimap_clip_rect(const minimap_frame_t* f, float x0, float y0, float x1, float y1, minimap_point_t out[MM_CLIP_MAX]);
/* Unit screen direction of a heading in degrees (0 = north = up, 90 = east = right). */
void minimap_heading_dir(float heading_deg, float* dx, float* dy);
/* Triangle pointing along (dx, dy) around (cx, cy) with tip distance k; out[0] is the tip. */
void minimap_arrow(float cx, float cy, float dx, float dy, float k, minimap_point_t out[3]);
/* The waypoint at world (x, y): its own position inside the circle, else an anchor on the edge pointing toward it. Never
 * closer to the player than the marker clearance. */
void minimap_waypoint(const minimap_frame_t* f, float x, float y, minimap_marker_t* out);
/* A screen segment cut to the circle shrunk by `inset` (0..1): 0 when none of it is inside. */
int minimap_clip_segment(const minimap_frame_t* f, float inset, minimap_point_t* a, minimap_point_t* b);
/* The player's arrowhead: tip, left wing, rear notch, right wing, its centroid exactly on (cx, cy). */
void minimap_player_shape(float cx, float cy, float dx, float dy, float k, minimap_point_t out[4]);
/* Where the north mark sits on the rim, on screen. */
void minimap_north(const minimap_frame_t* f, float* sx, float* sy);

/* The cells a frame can show: an inclusive range clamped to the grid; 0 when none. */
int minimap_visible_cells(const minimap_frame_t* f, int width, int height, int* x0, int* y0, int* x1, int* y1);
/* A cell's floor clipped to the circle. */
int minimap_cell_polygon(const minimap_frame_t* f, int x, int y, minimap_point_t out[MM_CLIP_MAX]);
/* A stretch of a cell's side (from..to along it, 0..1 clockwise as seen from the cell) of `thickness` cells inwards, clipped
 * to the circle. */
int minimap_edge_polygon(const minimap_frame_t* f, int x, int y, int direction, float from, float to, float thickness,
                         minimap_point_t out[MM_CLIP_MAX]);
/* A thickness in cells that is at least `min_px` on screen. */
float minimap_thickness(const minimap_frame_t* f, float k, float min_px);

/* What the minimap may show of the snapshot. Without Reveal Full Map only cells the game marks visited and the one the player
 * stands in are drawn, and only their own sides; with it every open cell of the maze, the unexplored ones subdued. */
typedef enum { MM_CELL_HIDDEN, MM_CELL_UNEXPLORED, MM_CELL_EXPLORED } minimap_cell_look_t;
minimap_cell_look_t minimap_cell_look(const nav_snapshot_t* s, int x, int y, int reveal);
int minimap_cell_shown(const nav_snapshot_t* s, int x, int y, int reveal);
nav_edge_t minimap_side(const nav_snapshot_t* s, int x, int y, int direction, int reveal);

/* A seen floor item's dot: the cell's centre on screen and the dot's radius. A seen item is known whether or not the party has
 * stepped on its cell, so only a cell outside the maze or beyond the circle gets none. */
#define MM_ITEM_K 0.34f
#define MM_ITEM_MIN_PX 3.0f
int minimap_item_marker(const minimap_frame_t* f, const nav_snapshot_t* s, int x, int y, minimap_point_t* at, float* radius);

#ifdef __cplusplus
}
#endif

#endif
