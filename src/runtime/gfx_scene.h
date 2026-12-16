/* gfx_scene.h - the dungeon picture as its parts: the sprites the blitter drew, from their decompressed sources, over
 * what the rest of the game drew. The recorder runs beside the original blitter (which still draws the 320x200
 * framebuffer); the GPU renderer in present/present_scene.c composes the parts at the render resolution. */
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { GS_W = 320, GS_H = 200, GS_PIXELS = GS_W * GS_H, GS_MAX_CMDS = 256, GS_MAX_OVERLAYS = 8, GS_LUT = 256 };

typedef struct gs_texture {
    int refs;
    uint32_t id;
    uint64_t key;
    int w, h;
    uint8_t used[GS_LUT / 8]; /* the palette indices the texels hold, one bit each */
    uint16_t texels[1]; /* w*h; palette index | SK_TEXEL_OPAQUE */
} gs_texture;

typedef struct {
    gs_texture* texture;
    uint8_t lut[GS_LUT];
    int x, y, dw, dh; /* the destination rectangle in framebuffer pixels */
    int win_x, win_y, win_w, win_h; /* the part of the texture that is drawn (the rest was clipped away) */
    int mirror;
    int clip_l, clip_t, clip_r, clip_b; /* the pixels the blitter wrote: [l, r) x [t, b) */
} gs_cmd;

/* The game's cursor is a 50x50 canvas of palette indices (0 is transparent) whose pixel (GS_CURSOR_HOTSPOT, GS_CURSOR_HOTSPOT) is the
 * mouse position. It is part of every picture the game presents (0x4007C0 composites it first, 0x400510), and moving the mouse
 * redraws it straight onto the screen. */
enum { GS_CURSOR_SIZE = 50, GS_CURSOR_HOTSPOT = 10 };
/* Guest addresses: the canvas; the position and screen of the last mouse redraw, and whether it is drawn; the position the last
 * presented picture composited it at, and the pixels saved from under its rectangle, rows packed after clipping. */
enum { GS_CURSOR_CANVAS_VA = 0x5040D0, GS_CURSOR_X_VA = 0x504A98, GS_CURSOR_Y_VA = 0x504A94, GS_CURSOR_DRAWN_VA = 0x4E3874,
       GS_CURSOR_SURFACE_VA = 0x4E3878, GS_VGA_VA = 0xA0000, GS_FLIP_X_VA = 0x503700, GS_FLIP_Y_VA = 0x503704,
       GS_FLIP_UNDER_VA = 0x503708 };

typedef struct {
    int visible, x, y; /* the position the game last drew the cursor at */
    uint8_t canvas[GS_CURSOR_SIZE * GS_CURSOR_SIZE];
} gs_cursor_state;

typedef struct {
    int count; /* 0 or 1 */
    gs_cmd cmds[GS_MAX_OVERLAYS];
    uint8_t mask[GS_PIXELS]; /* the index the cursor puts on each framebuffer pixel, 0 where it has none */
    int hot_x, hot_y;        /* the pixel the game draws the cursor's hotspot on */
} gs_overlay;

typedef struct {
    int x, y;
    const uint8_t* canvas; /* GS_CURSOR_SIZE x GS_CURSOR_SIZE */
    const uint8_t* under;  /* as saved at GS_FLIP_UNDER_VA */
} gs_flip_cursor;

enum {
    GS_FLIP_NONE,    /* the presented picture holds no cursor */
    GS_FLIP_REMOVED, /* its cursor was verified and taken out whole */
    GS_FLIP_KEPT     /* the picture under it could not be proven: it stays, and no other cursor may be drawn */
};

enum { GS_CAPTION_W = 6, GS_CAPTION_H = 7, GS_CAPTION_MAX = 128 };
typedef struct {
    int x, y;
    uint8_t code, ink;
    uint8_t mask[GS_CAPTION_H], shade[GS_CAPTION_H][GS_CAPTION_W];
    uint32_t replacement; /* Unicode character selected on the presenter's copy, or zero for original ink. */
} gs_caption_glyph;

typedef struct {
    int count;
    gs_caption_glyph glyphs[GS_CAPTION_MAX];
} gs_caption;

typedef struct {
    uint32_t serial;
    int count;
    gs_cmd cmds[GS_MAX_CMDS];
    uint8_t base[GS_PIXELS];       /* the framebuffer with the sprites and a removed cursor taken out */
    uint16_t foreign[GS_PIXELS];   /* pixels something else drew over a sprite: index | SK_TEXEL_OPAQUE, else 0 */
    uint8_t presented[GS_PIXELS];  /* the framebuffer as the game showed it */
    int flip;                      /* GS_FLIP_*; the three below are set for GS_FLIP_REMOVED */
    gs_cursor_state composited;
    gs_cmd composited_cmd;         /* its sprite; the texture is NULL when none of it is on the screen */
    uint8_t under[GS_CURSOR_SIZE * GS_CURSOR_SIZE]; /* the picture under each of its opaque canvas pixels */
    gs_caption caption;
} gs_frame;

typedef struct {
    int sw, sh, dw, dh; /* the visible source and the destination, in pixels */
    int mirror;
    int x, y;
    const uint8_t* lut;      /* 256 bytes */
    const uint8_t* surface;  /* the 320x200 framebuffer the blit draws into */
    int mask;                /* the blitter ANDs each source pixel with it before the lookup; 0 means 0xFF */
} gs_blit;

/* The sprite's run stream, known once the blitter has set its clip: the sprite is `stride` wide and the blit shows sw x sh
 * of it from (skip_x, skip_y). */
typedef struct {
    const uint8_t* stream;
    size_t available;
    int stride, skip_x, skip_y;
} gs_source;

/* Why a frame could not be followed. */
typedef enum {
    GS_UNTRACKED_EXTERNAL,
    GS_UNTRACKED_NESTED,
    GS_UNTRACKED_LIMITS,
    GS_UNTRACKED_GEOMETRY,
    GS_UNTRACKED_STORE,
    GS_UNTRACKED_SOURCE,
    GS_UNTRACKED_REASONS
} gs_untracked_reason;

typedef struct {
    uint32_t blits, textures_decoded, textures_reused, frames, untracked_frames;
    uint32_t untracked_by[GS_UNTRACKED_REASONS];
    uint32_t cursor_updates;
    uint32_t flip_removed, flip_kept; /* presented pictures whose cursor was taken out whole, or could not be */
} gs_stats;

void gs_reset(void);
/* Something drew the picture that is not followed: the frame is shown as the game made it. */
void gs_untracked(void);
/* 1 when the blit is being followed; 0 marks the frame untracked (the original picture is shown for it). The blit is
 * complete at gs_blit_end, which decodes its source. */
int gs_blit_begin(const gs_blit* blit);
/* One pixel store of the blit in progress: `count` pixels from `offset` in the framebuffer, all `value`. */
void gs_store(uint32_t offset, uint8_t value, int count);
void gs_blit_end(const gs_source* source);
void gs_caption_record(int x, int y, uint8_t code, uint8_t ink, const uint8_t* mask, const uint8_t* shade, const uint8_t* surface);
/* The game showed `surface`: the blits since the last call become the newest frame. */
void gs_present(const uint8_t* surface);
/* The same, for a surface the game composited its cursor into. */
void gs_present_with_cursor(const uint8_t* surface, const gs_flip_cursor* cursor);
/* The presented picture without the cursor that was taken out of it. */
void gs_clean_picture(const gs_frame* frame, uint8_t* out);
/* The newest frame whose parts are complete; 0 when there is none or it is newer than `have`. Release it after use. */
int gs_acquire(gs_frame* out, uint32_t have);
void gs_release(gs_frame* frame);
/* The cursor as the game has it now, from the guest thread at a retrace; nothing is done when it has not changed. */
void gs_cursor_update(const gs_cursor_state* state);
/* The cursor sprite, or 0 when it is hidden or empty. Release it after use. */
int gs_overlay_acquire(gs_overlay* out);
void gs_overlay_release(gs_overlay* overlay);

typedef enum {
    GS_CURSOR_ABSENT,       /* no cursor is known */
    GS_CURSOR_SEPARATE,     /* the screen holds the chosen cursor whole: it is drawn apart from the screen */
    GS_CURSOR_INCOMPLETE,   /* no known cursor is whole on the screen */
    GS_CURSOR_RESIDUE,      /* one is, but the screen also differs from the picture around it */
    GS_CURSOR_UNRESTORABLE  /* the picture holds a cursor that could not be taken out */
} gs_cursor_verdict;
/* Which cursor can be drawn apart from the screen `shown`: the latest redraw (`latest`, may be NULL), else the one the frame
 * composited. Any verdict but GS_CURSOR_SEPARATE leaves `out` empty and the screen's own cursor as the only one. `out`
 * borrows the textures of `frame` and `latest`. `residue` receives the unexplained pixels of a GS_CURSOR_RESIDUE. */
gs_cursor_verdict gs_cursor_select(const gs_frame* frame, const uint8_t* shown, const gs_overlay* latest, gs_overlay* out,
                                   int* residue);
gs_stats gs_get_stats(void);

/* The newest published frame, the screen as shown and the cursor, as one file (SKSCENE02); 0 when there is no frame. */
int gs_write_scene(const char* path, const uint8_t* shown);

/* The frame drawn on the CPU at the framebuffer's own resolution: what the GPU draws is this, at a higher one. */
void gs_raster(const gs_frame* frame, uint8_t* out);

#ifdef __cplusplus
}
#endif
