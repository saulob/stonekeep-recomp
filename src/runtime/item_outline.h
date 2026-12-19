/* item_outline.h - Item Highlight's outline: the edge of the pixels each floor item's sprite still shows in the recorded
 * frame (gfx_scene.h), after whatever was drawn over it. No windows, no guest. */
#ifndef SK_ITEM_OUTLINE_H
#define SK_ITEM_OUTLINE_H

#include <stdint.h>

#include "gfx_scene.h"
#include "inventory.h"

#ifdef __cplusplus
extern "C" {
#endif

#define IO_SEGMENTS_MAX 4096
#define IO_MATCH_PERCENT 60 /* a sprite is the item's when they share this much of their joint rectangle */

/* Which blit shows each framebuffer pixel, -1 for the background or a pixel something else drew over. */
typedef struct {
    uint32_t serial;
    int count;
    int16_t x0[GS_MAX_CMDS], y0[GS_MAX_CMDS], x1[GS_MAX_CMDS], y1[GS_MAX_CMDS]; /* each blit's visible rectangle, exclusive */
    int32_t fx0[GS_MAX_CMDS], fy0[GS_MAX_CMDS], fx1[GS_MAX_CMDS], fy1[GS_MAX_CMDS]; /* and the whole one, before its clip */
    int16_t owner[GS_PIXELS];
} io_scene_t;

typedef struct {
    int16_t x0, y0, x1, y1; /* framebuffer pixel corners: a horizontal or vertical run */
    uint8_t item;           /* index into the ih_view_t */
} io_segment_t;

typedef struct {
    int count, matched, unmatched;
    io_segment_t seg[IO_SEGMENTS_MAX];
} io_outline_t;

void io_scene_from(const gs_frame* frame, io_scene_t* out);
/* The blit drawn as `item`: the latest one whose rectangle matches the item's; -1 for none. */
int io_match(const io_scene_t* scene, const ih_item_t* item);
/* The outlines of every item in `view` that a blit drew and that still shows; an item with no recorded blit gets none. */
void io_outline(const io_scene_t* scene, const ih_view_t* view, io_outline_t* out);

#ifdef __cplusplus
}
#endif

#endif
