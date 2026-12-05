/* The gameplay compass without windows or the guest (Trespasser's compass_policy): angles, the strip's layout and ticks,
 * the heading of Stonekeep's four directions and its turn animation, and when the modern HUD may be drawn. Headings are
 * degrees clockwise from north. */
#ifndef SK_COMPASS_POLICY_H
#define SK_COMPASS_POLICY_H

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
} cp_scene_t;

/* Compass and Minimap are independent; both default off. */
void cp_configure(int compass, int minimap, int reveal_map);
int cp_compass_enabled(void);
int cp_minimap_enabled(void);
int cp_reveal_map(void);
/* The navigation state is read only while one of the two is shown. */
int cp_navigation_wanted(void);

int cp_hud_allowed(const cp_scene_t* s);
int cp_compass_allowed(const cp_scene_t* s);
int cp_minimap_allowed(const cp_scene_t* s);

/* The strip at the top centre of the picture, sized by its height so wide screens keep it short. */
typedef struct {
    float left, right, centre, top, height;
    float label_px, small_px, line_px;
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
