/* The F10 settings menu without windows or the guest (Trespasser's debug_menu_policy): its rows, the cursor, the keys
 * and the clicks. Every row is a setting of settings.ini with the launcher's own choices (sk_options.h). */
#ifndef SK_SETTINGS_MENU_H
#define SK_SETTINGS_MENU_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SM_TEXT_MAX 64
#define SM_ROWS_MAX 40

typedef enum {
    SM_DISPLAY_MODE,
    SM_PRESENTATION,
    SM_VSYNC,
    SM_RENDERER,
    SM_RENDER_RESOLUTION,
    SM_FILTER,
    SM_INTEGER,
    SM_VIVID,
    SM_VIDEO,
    SM_FPS_TITLE,
    SM_RESOLUTION_TITLE,
    SM_FRAME_COUNTER,
    SM_SKIP_DIALOGUE,
    SM_VIDEO_SUBTITLES,
    SM_ORIGINAL_FM,
    SM_MODERN_INVENTORY,
    SM_ITEM_HIGHLIGHT,
    SM_COMPASS,
    SM_MINIMAP,
    SM_REVEAL_MAP,
    SM_WAYPOINTS,
    SM_WAYPOINT_ROUTE,
    SM_OBJECTIVE_TEXT,
    SM_SHOW_ENEMY_HEALTH,
    SM_INFINITE_HEALTH,
    SM_INFINITE_ALLY_HEALTH,
    SM_UNLOCK_DOORS,
    SM_UNARMED_DAMAGE,
    SM_DAMAGE_MULTIPLIER,
    SM_NO_CLIP,
    SM_CLOSE,
    SM_ITEM_COUNT
} sm_item_t;

typedef struct {
    int fullscreen, stretch, vsync;
    int renderer, render_resolution; /* indexes of sk_renderers and sk_render_resolutions */
    int filter, integer, vivid, video;
    int fps_title, resolution_title, frame_counter, skip_dialogue, video_subtitles, original_fm;
    int compass, minimap, reveal_map, waypoints, waypoint_route, objective_text, infinite_health;
    int infinite_ally_health, unlock_doors, show_enemy_health, unarmed_damage, no_clip;
    int modern_inventory, item_highlight;
    int damage_multiplier; /* index of sk_damage_multipliers */
} sm_values_t;

typedef enum { SM_ROW_SECTION, SM_ROW_ITEM } sm_row_kind_t;

typedef struct {
    sm_row_kind_t kind;
    int item; /* sm_item_t; -1 for a section */
    int enabled, selected;
    int lit;  /* the value is on: drawn in the accent */
    char text[SM_TEXT_MAX];
    char value[SM_TEXT_MAX];
} sm_row_t;

typedef struct {
    int open;
    int cursor; /* sm_item_t */
} sm_state_t;

void sm_open(sm_state_t* s);
void sm_close(sm_state_t* s);
int sm_rows(const sm_state_t* s, const sm_values_t* v, sm_row_t* rows, int max);

/* What a key or a click did. */
enum { SM_NOTHING = 0, SM_CHANGED = 1, SM_CLOSED = 2 };

/* Up and Down move, Left and Right step the value, Enter steps it (or closes on Close), Esc and F10 close. The
 * presenter hands the menu every key while it is open, and the release of each key that went down under it. */
int sm_key(sm_state_t* s, sm_values_t* v, unsigned vk, int down, int repeat);
/* A click on a row (its item, from the panel's hit table) steps its value. */
int sm_click(sm_state_t* s, sm_values_t* v, int item);
/* The selected item's step: +1 or -1, wrapping. Returns 1 when a value changed. */
int sm_step(sm_values_t* v, int item, int direction);

const char* sm_help(void);

/* Maps the English text of the rows, their values and the help to the language of the interface; none shows English. */
typedef const char* (*sm_translate_fn)(const char* english);
void sm_set_translate(sm_translate_fn translate);

#ifdef __cplusplus
}
#endif

#endif
