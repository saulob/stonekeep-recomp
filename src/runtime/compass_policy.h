/* The gameplay compass without windows or the guest (Trespasser's compass_policy): angles, the strip's layout and ticks,
 * the heading of Stonekeep's four directions and its turn animation, and when the modern HUD may be drawn. Headings are
 * degrees clockwise from north. */
#ifndef SK_COMPASS_POLICY_H
#define SK_COMPASS_POLICY_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CP_HALF_SPAN_DEG 100.0f
#define CP_TICK_DEG 15
#define CP_TICKS_MAX 16
#define CP_SCALE 1.1f

float cp_wrap360(float deg);
/* (-180, 180] */
float cp_wrap180(float deg);
/* Where a bearing is from the heading: negative left, positive right. */
float cp_relative(float bearing, float heading);
/* "N", "NE", ... for a multiple of 45 degrees; NULL otherwise. */
const char* cp_direction_name(int deg);
/* From one cell's centre to another's (the game's x east, y south). */
float cp_bearing_cells(int from_x, int from_y, int to_x, int to_y);
/* "1 step", "12 steps". */
int cp_format_steps(int steps, char* out, size_t cap);

/* The game's direction word (0 north, 1 west, 2 south, 3 east) as a heading; -1 for anything else. */
int cp_direction_heading(int direction);
/* The heading the picture shows: `direction` until the turn animation runs (delta 2 turns left, -2 right; phase 1..7 is the
 * frame on screen), then the step it has reached. `turning` is set while a frame between two directions is shown. */
float cp_turn_heading(int direction, int delta, int phase, int* turning);

/* What is in front of the player this frame. */
typedef struct {
    int dungeon;       /* the game's 320x200 picture, no movie */
    int game_menu;     /* one of the game's own menu screens */
    int settings_menu; /* the F10 menu: the HUD stays under it as a preview of its settings */
    int dialogue;      /* a character speaks: its subtitles and portrait come first */
    int navigation;    /* the navigation snapshot is valid */
    int modal_screen;  /* a full-screen screen of the game's own that is not a menu: the journal */
} cp_scene_t;

/* Compass and Minimap are independent; both default off. */
void cp_configure(int compass, int minimap, int reveal_map);
int cp_compass_enabled(void);
int cp_minimap_enabled(void);
int cp_reveal_map(void);
/* Enable Waypoints (the objective's marker and distance) and Show Waypoint Route: independent of the three above and of each
 * other; both default off. The Map & Objectives panel and the objectives themselves never depend on them. */
void cp_configure_waypoints(int waypoints, int route);
int cp_waypoints_enabled(void);
int cp_route_enabled(void);
/* Show Objective Text: the current objective under the compass; default off. */
void cp_configure_objective_text(int on);
int cp_objective_text_enabled(void);

int cp_hud_allowed(const cp_scene_t* s);
int cp_compass_allowed(const cp_scene_t* s);
int cp_minimap_allowed(const cp_scene_t* s);

/* The strip at the top centre of the picture, sized by its height so wide screens keep it short. */
typedef struct {
    float left, right, centre, top, height;
    float label_px, small_px, line_px;
    float text_y; /* the lines under the strip: the waypoint's distance, the objective */
} cp_layout_t;

void cp_layout(float view_w, float view_h, cp_layout_t* out);
/* The same for the picture inside the presentation surface (x, y, w, h in the surface's pixels), glued to its top edge. */
void cp_layout_in(float x, float y, float w, float h, cp_layout_t* out);
float cp_outline_px(const cp_layout_t* l);
/* A relative direction on the strip; side -1 or 1 when it is past an end and pinned there. */
float cp_strip_x(const cp_layout_t* l, float relative, int* side);
/* 1 in the middle of the strip, down to 0 at its ends. */
float cp_edge_fade(float relative);

typedef struct {
    float relative;
    const char* name; /* N, NE, ...; NULL for a plain tick */
    int cardinal;
    int north;
} cp_tick_t;

int cp_ticks(float heading, cp_tick_t* out, int max);

#ifdef __cplusplus
}
#endif

#endif
