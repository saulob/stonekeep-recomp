/* The F10 settings panel, the frame counter, the compass and the minimap: Dear ImGui on the presenter's own Direct3D 11
 * device, drawn into the back buffer after the scaled picture (Trespasser's debug_menu_panel). Input never reaches ImGui:
 * the menu's state is settings_menu.c's, and the panel only records where its rows can be clicked. */
#ifndef SK_OVERLAY_PANEL_H
#define SK_OVERLAY_PANEL_H

#include "menu_layout.h"
#include "navigation.h"
#include "settings_menu.h"

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;

#define OP_HELP_LINES 2

/* The compass and the minimap over the picture, in the window's pixels. */
typedef struct {
    int compass, minimap, reveal;
    float heading;
    float picture_x, picture_y, picture_w, picture_h;
    float compass_alpha, minimap_alpha; /* lowered while the game's cursor is over them */
    const nav_snapshot_t* nav;
} op_hud_t;

typedef struct {
    unsigned frames;
    unsigned cells, edges;
    double seconds; /* building the HUD's draw lists */
} op_hud_stats_t;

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
} op_frame_t;

#ifdef __cplusplus
extern "C" {
#endif

void op_draw(struct ID3D11Device* device, struct ID3D11DeviceContext* context, struct ID3D11RenderTargetView* target,
             int bb_w, int bb_h, const op_frame_t* frame);
/* The panel lets go of the device: before it is released or replaced. */
void op_release(void);
/* Where the last drawn menu can be clicked; not valid when no menu was drawn. */
const dml_hits_t* op_hits(void);
int op_imgui_errors(void);
op_hud_stats_t op_hud_stats(void);
/* Where the compass strip and the minimap circle would be drawn on this picture: 0 for what has no room. */
int op_hud_compass_box(const op_hud_t* hud, float* x0, float* y0, float* x1, float* y1);
int op_hud_minimap_circle(const op_hud_t* hud, float* cx, float* cy, float* radius);

#ifdef __cplusplus
}
#endif

#endif
