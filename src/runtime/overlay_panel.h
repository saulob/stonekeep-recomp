/* The F10 settings panel, the frame counter, the compass, the minimap, the objective's waypoint and the Map & Objectives
 * panel: Dear ImGui on the presenter's own device (Direct3D 11, SDL GPU on Linux), drawn into the back buffer after the scaled picture
 * (Trespasser's debug_menu_panel). Input never reaches ImGui: the menu's state is settings_menu.c's, the map panel's
 * waypoint.c's, and the panels only record where they can be clicked. */
#ifndef SK_OVERLAY_PANEL_H
#define SK_OVERLAY_PANEL_H

#include "enemy_health.h"
#include "inventory.h"
#include "item_outline.h"
#include "menu_layout.h"
#include "navigation.h"
#include "route.h"
#include "settings_menu.h"
#include "waypoint.h"

#ifdef _WIN32
struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;
#else
struct SDL_GPUDevice;
struct SDL_GPUCommandBuffer;
struct SDL_GPUTexture;
#endif

#define OP_HELP_LINES 2

/* The compass and the minimap over the picture, in the window's pixels. */
typedef struct {
    int compass, minimap, reveal;
    float heading;
    float picture_x, picture_y, picture_w, picture_h;
    float compass_alpha, minimap_alpha; /* lowered while the game's cursor is over them */
    const nav_snapshot_t* nav;
    int waypoint;           /* Enable Waypoints: the objective on the compass and the minimap, its distance under the strip */
    int route;              /* Show Waypoint Route: the route on the minimap, the next step under the strip */
    int target_x, target_y; /* the marker's cell, on the snapshot's floor */
    float target_relative;  /* where it is from the heading, degrees */
    const route_t* path;    /* the route there; NULL when none is known */
    int next_turn;          /* wp_next_turn */
    char distance[48];      /* "12 steps", "No known route" */
    char objective[160];    /* Show Objective Text: the current objective, and its distance when the line above is not shown */
    char notice[64];        /* "Objective updated" while it shows */
    float waypoint_alpha, notice_alpha;
    int enemy_count;        /* Show Enemy Health: the hostile creatures in reach, nearest first */
    eh_enemy_t enemy[EH_MAX];
    int highlight;          /* Item Highlight: the outline of the floor items the frame drew, the hovered one's name */
    ih_view_t items;
    const io_outline_t* outline; /* NULL when the frame's sprites are not known */
    const ih_map_t* map_items;   /* the seen items' cells on the minimap; NULL for none */
    char item_name[INV_NAME_MAX];
} op_hud_t;

/* The Map & Objectives panel: the floor, the party, the objective's marker and route, and its texts. */
typedef struct {
    const nav_snapshot_t* nav;
    int reveal;
    wp_map_layout_t layout;
    wp_map_view_t view;
    int target, target_x, target_y;
    const route_t* path; /* NULL when no route is known */
    char title[48];
    char objective[160];
    char instruction[256];
    char note[160];      /* the route, or why there is none */
    char done[256];      /* the latest objectives completed */
    char pending[256];   /* objectives still needed from floors already left */
    const char* help;
} op_map_t;

/* An item's picture: palette indices | SK_TEXEL_OPAQUE, w*h of them; w 0 for none. */
typedef struct {
    int w, h;
    const uint16_t* texels;
} op_picture_t;

/* One key or button of the footer and what it does. */
typedef struct {
    char key[40];
    const char* action;
} op_prompt_t;

/* The modern inventory over the picture: the caller resolves every text, the panel draws and records its hits. */
#define OP_INV_DETAIL 768
typedef struct {
    inv_layout_t layout;
    const inv_snapshot_t* snap;
    const inv_ui_t* ui;
    const int* order;
    int shown;
    const char* const* names; /* one per snap->entry */
    const char* title;
    const char* tabs[INV_CAT_COUNT];
    const char* search;       /* the typed text, or the hint */
    const char* sort;
    const char* classic;
    const char* primary;
    const char* store_end;
    const char* drop;
    int can_primary, can_store_end, can_drop;
    const char* hand;
    const char* empty;        /* shown with no entry */
    op_prompt_t prompt[INV_PROMPTS_MAX];
    int prompts;
    const char* status;       /* the last refused or pending command, in the prompts' place; NULL for none */
    const char* members[INV_MEMBERS];                /* NULL for an absent member */
    const char* slot_names[INV_SLOTS];
    const char* equipped[INV_MEMBERS][INV_SLOTS];    /* NULL for an empty slot */
    int offers;
    const char* offer[INV_OFFERS_MAX];
    int can_offer;
    const op_picture_t* pictures; /* INV_TYPES of them, by type; NULL for none */
    const uint32_t* palette;      /* 256 entries, 0x00RRGGBB */
    const char* chosen;           /* the mark of the character the game has selected */
    char detail_title[INV_NAME_MAX];
    char detail[OP_INV_DETAIL];
} op_inventory_t;

typedef struct {
    unsigned frames;
    unsigned cells, edges, route_segments;
    double seconds; /* building the HUD's draw lists */
} op_hud_stats_t;

/* A movie's subtitle: its lines (separated by \n) at the bottom of the picture. */
typedef struct {
    char text[256];
    float picture_x, picture_y, picture_w, picture_h;
} op_subtitle_t;

typedef struct {
    float view_w, view_h; /* the window's client area, in its own pixels */
    float dpi_scale;
    int menu;
    const char* title;
    const sm_row_t* rows;
    int row_count;
    const char* help;         /* the keys; NULL for none */
    const char* context_help; /* what the selected row does; NULL for none */
    int help_lines;
    int pointer;              /* the pointer is over the view */
    float pointer_x, pointer_y;
    const char* counter;      /* the frame counter's text; NULL for none */
    const op_hud_t* hud;      /* NULL for none */
    const op_map_t* map;      /* NULL unless the map panel is open */
    const op_inventory_t* inventory; /* NULL unless the modern inventory is open */
    const op_subtitle_t* subtitle; /* NULL for none */
    const struct menu_picture* game_menu;
    const struct dialogue_picture* dialogue;
} op_frame_t;

#ifdef __cplusplus
extern "C" {
#endif

#ifdef _WIN32
void op_draw(struct ID3D11Device* device, struct ID3D11DeviceContext* context, struct ID3D11RenderTargetView* target,
             int bb_w, int bb_h, const op_frame_t* frame);
#else
/* A render pass of its own over `target` (target_format: its SDL_GPUTextureFormat), recorded on cmd after the picture's. */
void op_draw(struct SDL_GPUDevice* device, struct SDL_GPUCommandBuffer* cmd, struct SDL_GPUTexture* target,
             int target_format, int bb_w, int bb_h, const op_frame_t* frame);
#endif
/* The panel lets go of the device: before it is released or replaced. */
void op_release(void);
/* Maps the English text the panel itself draws (a default title, an enemy without a name, the compass letters as
 * "Compass::NE") to the interface language; a text it returns unchanged is drawn as it is. None shows English. */
typedef const char* (*op_translate_fn)(const char* english);
void op_set_translate(op_translate_fn translate);
/* Where the last drawn menu can be clicked; not valid when no menu was drawn. */
const dml_hits_t* op_hits(void);
/* Where the last drawn inventory can be clicked; count 0 when none was drawn. */
const inv_hits_t* op_inventory_hits(void);
int op_imgui_errors(void);
op_hud_stats_t op_hud_stats(void);
/* How many times a movie subtitle was put in the overlay's draw list (a new call is a new presented frame). */
unsigned op_subtitle_draws(void);
/* Where the compass strip and the minimap circle would be drawn on this picture: 0 for what has no room. */
int op_hud_compass_box(const op_hud_t* hud, float* x0, float* y0, float* x1, float* y1);
int op_hud_minimap_circle(const op_hud_t* hud, float* cx, float* cy, float* radius);
/* The lines under the strip that hold the waypoint's distance and the objective. */
int op_hud_enemy_box(const op_hud_t* hud, float* x0, float* y0, float* x1, float* y1);
int op_hud_waypoint_box(const op_hud_t* hud, float* x0, float* y0, float* x1, float* y1);
/* The HUD's waypoint fields: left alone unless the waypoint is on the snapshot's floor. `route` is Show Waypoint Route;
 * `no_route` and `here` are the texts for no route and for standing on the goal. */
void op_hud_set_waypoint(op_hud_t* hud, const wp_state_t* w, const nav_snapshot_t* s, int route, const char* no_route,
                         const char* here, const char* step, const char* steps);
/* The open panel over the picture (x, y, width, height), its view and the objective's marker and route; the caller writes
 * the texts. 0 when it is closed or has no room. */
int op_map_build(op_map_t* m, wp_map_t* map, const wp_state_t* w, const nav_snapshot_t* s, int reveal, float x, float y,
                 float width, float height);

#ifdef __cplusplus
}
#endif

#endif
