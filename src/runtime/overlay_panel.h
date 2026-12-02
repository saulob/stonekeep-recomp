/* The F10 settings panel and the frame counter: Dear ImGui on the presenter's own Direct3D 11 device, drawn into the
 * back buffer after the scaled picture (Trespasser's debug_menu_panel). Input never reaches ImGui: the menu's state is
 * settings_menu.c's, and the panel only records where its rows can be clicked. */
#ifndef SK_OVERLAY_PANEL_H
#define SK_OVERLAY_PANEL_H

#include "menu_layout.h"
#include "settings_menu.h"

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;

#define OP_HELP_LINES 2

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

#ifdef __cplusplus
}
#endif

#endif
