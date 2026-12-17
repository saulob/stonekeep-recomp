#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The blitter's two entries, as run_lift.py's overrides: they record, then run the lifted function unchanged. */
void gfx_blit_prepare(void (*lifted)(void));
void gfx_blit_build(void (*lifted)(void));
void gfx_draw_sprite(void (*lifted)(void));
void gfx_present_screen(void (*lifted)(void));
void gfx_caption_page(void (*lifted)(void));
void gfx_caption_glyph(void (*lifted)(void));

/* Follows the blits for the enhanced renderer (gfx_scene.h). */
void gfx_scene_enable(int on);
/* Once per retrace, on the guest thread: the cursor the game last drew, for the enhanced renderer. */
void gfx_cursor_tick(void);
/* 1 while the sprite draw routine (0x419DB0) runs: other users of the generated sprite code are not followed. */
int gfx_inside_draw_sprite(void);

/* Records the blits drawn from tick `first` for `ticks` retraces into `trace_path`, and writes the guest memory
 * (non-zero pages) to `memory_path` when they end. Both paths may be NULL. */
void gfx_capture_start(const char* trace_path, const char* memory_path, uint32_t first, uint32_t ticks);
/* Once per retrace, on the guest thread. */
void gfx_capture_tick(void);
/* 1 once the capture has been written. */
int gfx_capture_done(void);

#ifdef __cplusplus
}
#endif
