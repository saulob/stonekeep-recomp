#include "recomp_types.h"
#include "dos32.h"

#include "gfx_scene.h"
#include "gfx_trace.h"
#include "journal_state.h"
#include "menu_state.h"
#include "sprite_code.h"

#include <stdio.h>
#include <string.h>

enum {
    DESCRIPTOR_BYTES = 0x40,
    GLOBALS_BASE = 0x60A0E0,
    GLOBALS_BYTES = 0xC0,
    MEMORY_END = 0x06000000,
    PAGE = 4096
};

typedef struct {
    uint32_t tick, caller, descriptor_va, dst_x, dst_y, width, height;
    uint8_t descriptor[DESCRIPTOR_BYTES];
    uint8_t globals[GLOBALS_BYTES];
} blit_record;

enum { SCREEN_W = 320, SCREEN_H = 200, BACKBUFFER = 0x663070, SURFACE_NONE = 0, SURFACE_BACKBUFFER };

void sk_runtime_log(const char* message);

typedef struct {
    uint32_t source, dest;
    uint8_t pixel, stored, count, pad;
} store_entry;

enum { MAX_STORES = 1 << 20 };
static store_entry g_stores[MAX_STORES];
static uint32_t g_store_count;

static int g_recording, g_scene_on, g_surface, g_in_draw;

static void trace_store(uint32_t source, uint8_t pixel, uint8_t stored, uint32_t dest, int count) {
    if (g_surface == SURFACE_BACKBUFFER) gs_store(dest - BACKBUFFER, stored, count);
    if (g_recording && g_store_count < MAX_STORES) {
        store_entry* e = &g_stores[g_store_count++];
        e->source = source;
        e->dest = dest;
        e->pixel = pixel;
        e->stored = stored;
        e->count = (uint8_t)count;
    }
}

static uint8_t g_globals[GLOBALS_BYTES];
static uint8_t g_source[SCREEN_W * SCREEN_H];
static uint32_t g_source_bytes;
static uint8_t g_before[SCREEN_W * SCREEN_H];

static FILE* g_trace;
static const char* g_memory_path;
static uint32_t g_first, g_ticks, g_tick;
static int g_done;

void gfx_blit_prepare(void (*lifted)(void)) { lifted(); }

void gfx_blit_build(void (*lifted)(void)) {
    if (g_recording) memcpy(g_globals, dos32_mem(GLOBALS_BASE), sizeof g_globals);
    lifted();
}

static void copy_rect(uint8_t* out, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    for (uint32_t row = 0; row < h; ++row) memcpy(out + row * w, dos32_mem(BACKBUFFER + (y + row) * SCREEN_W + x), w);
}

enum { SCRATCH_BYTES = 0x40000, CLIP_STRIDE = 0x60A108, CLIP_SKIP_X = 0x60A10C, CLIP_SKIP_Y = 0x60A110 };

/* A sprite drawn into a surface the scene does not follow is reported once per caller and destination, so the log says which
 * routine draws what (an inventory panel built off screen). */
static void note_other_surface(uint32_t caller, uint32_t destination, const uint32_t* d) {
    if (destination - GS_CURSOR_CANVAS_VA < GS_CURSOR_SIZE * GS_CURSOR_SIZE) return;
    enum { SEEN = 16 };
    static uint32_t seen[SEEN][2];
    static int count;
    const uint32_t region = destination >> 16;
    for (int i = 0; i < count; ++i)
        if (seen[i][0] == caller && seen[i][1] == region) return;
    if (count == SEEN) return;
    seen[count][0] = caller;
    seen[count][1] = region;
    ++count;
    char line[160];
    snprintf(line, sizeof line, "gfx: sprite blit from 0x%08X into surface 0x%08X (%ux%u) is not followed", caller, destination, d[8], d[9]);
    sk_runtime_log(line);
}

static int follow_scene(const uint32_t* d, uint32_t caller) {
    /* The blitter mirrors for any non-zero word: creatures pass 0xFFFF8000, the fixed wrappers 1. */
    gs_blit blit = {(int)d[6], (int)d[7], (int)d[8], (int)d[9], d[11] != 0, 0, 0,
                    (const uint8_t*)dos32_mem(d[10] & ~0xFFu), (const uint8_t*)dos32_mem(BACKBUFFER), (int)(d[12] & 0xFF)};
    const uint32_t back = d[1] - BACKBUFFER;
    g_surface = SURFACE_NONE;
    if (back < SCREEN_W * SCREEN_H) {
        blit.x = (int)(back % SCREEN_W);
        blit.y = (int)(back / SCREEN_W);
        if (gs_blit_begin(&blit)) g_surface = SURFACE_BACKBUFFER;
        return g_surface != SURFACE_NONE;
    }
    note_other_surface(caller, d[1], d);
    return 0;
}

static int guest_int(uint32_t va) { return (int)*(const uint32_t*)dos32_mem(va); }

static int g_caption_page;

void gfx_caption_page(void (*lifted)(void)) {
    g_caption_page = 1;
    lifted();
    g_caption_page = 0;
}

void gfx_caption_glyph(void (*lifted)(void)) {
    const unsigned code = g_eax & 255u;
    if (g_scene_on && g_caption_page && code > 32 && code <= 0xB0 && guest_int(0x5CAAE4) == BACKBUFFER) {
        const uint32_t tables = (uint32_t)guest_int(0x650BC4);
        if (tables && tables <= MEMORY_END - 0x1600) {
            const uint8_t ink = *(const uint8_t*)dos32_mem(0x5CAAF0);
            gs_caption_record(guest_int(0x5CAAEC), guest_int(0x5CAAE8), (uint8_t)code, ink,
                              dos32_mem(0x5CA664 + (code - 32) * 8), dos32_mem(tables + 0x1500), dos32_mem(BACKBUFFER));
        }
    }
    lifted();
}

static void finish_scene(const uint32_t* d) {
    const gs_source source = {(const uint8_t*)dos32_mem(d[0]), SCRATCH_BYTES, guest_int(CLIP_STRIDE), guest_int(CLIP_SKIP_X),
                              guest_int(CLIP_SKIP_Y)};
    gs_blit_end(&source);
    g_surface = SURFACE_NONE;
}

/* The draw routine, run unchanged: the scene recorder and the capture watch its stores. */
void gfx_draw_sprite(void (*lifted)(void)) {
    const int capture = g_recording && g_trace;
    if (!capture && !g_scene_on) {
        lifted();
        return;
    }
    blit_record r;
    uint32_t descriptor_va = g_eax, caller = g_cur_func;
    const uint32_t* d = (const uint32_t*)dos32_mem(descriptor_va);
    const uint32_t dst = d[1], offset = dst - BACKBUFFER;
    int record = 0, followed = 0;
    if (capture) {
        r.tick = g_tick;
        r.caller = caller;
        r.descriptor_va = descriptor_va;
        r.dst_x = offset % SCREEN_W;
        r.dst_y = offset / SCREEN_W;
        r.width = d[8];
        r.height = d[9];
        record = dst >= BACKBUFFER && offset < SCREEN_W * SCREEN_H && r.width && r.height &&
                 r.dst_x + r.width <= SCREEN_W && r.dst_y + r.height <= SCREEN_H;
        memcpy(r.descriptor, d, DESCRIPTOR_BYTES);
        if (record) copy_rect(g_before, r.dst_x, r.dst_y, r.width, r.height);
        g_store_count = 0;
        g_source_bytes = d[6] * d[7] <= sizeof g_source ? d[6] * d[7] : 0;
        memcpy(g_source, dos32_mem(d[0]), g_source_bytes);
    }
    if (g_scene_on) followed = follow_scene(d, caller);
    sk_sprite_set_trace(record || followed ? trace_store : NULL);
    g_in_draw = 1;
    lifted();
    g_in_draw = 0;
    sk_sprite_set_trace(NULL);
    if (followed) finish_scene(d);
    if (record) {
        static uint8_t after[SCREEN_W * SCREEN_H];
        memcpy(r.globals, g_globals, sizeof r.globals);
        copy_rect(after, r.dst_x, r.dst_y, r.width, r.height);
        fwrite(&r, sizeof r, 1, g_trace);
        fwrite(g_before, 1, r.width * r.height, g_trace);
        fwrite(after, 1, r.width * r.height, g_trace);
        fwrite(&g_store_count, 4, 1, g_trace);
        fwrite(g_stores, sizeof g_stores[0], g_store_count, g_trace);
        fwrite(g_source, 1, g_source_bytes, g_trace);
    }
}

void gfx_cursor_tick(void) {
    if (!g_scene_on) return;
    gs_cursor_state state;
    state.visible = *(const uint16_t*)dos32_mem(GS_CURSOR_DRAWN_VA) != 0 && *(const uint32_t*)dos32_mem(GS_CURSOR_SURFACE_VA) == GS_VGA_VA;
    state.x = (int)*(const uint32_t*)dos32_mem(GS_CURSOR_X_VA);
    state.y = (int)*(const uint32_t*)dos32_mem(GS_CURSOR_Y_VA);
    memcpy(state.canvas, dos32_mem(GS_CURSOR_CANVAS_VA), sizeof state.canvas);
    gs_cursor_update(&state);
}

int gfx_inside_draw_sprite(void) { return g_in_draw; }

void gfx_scene_enable(int on) {
    if (on && !g_scene_on) gs_reset();
    g_scene_on = on;
}

/* The three routines that copy the back buffer to the screen; the pointer is the game's own. */
void gfx_present_screen(void (*lifted)(void)) {
    sk_journal_note_flip();
    if (g_scene_on) {
        const gs_flip_cursor cursor = {(int)*(const uint32_t*)dos32_mem(GS_FLIP_X_VA), (int)*(const uint32_t*)dos32_mem(GS_FLIP_Y_VA),
                                       (const uint8_t*)dos32_mem(GS_CURSOR_CANVAS_VA), (const uint8_t*)dos32_mem(GS_FLIP_UNDER_VA)};
        if (*(const uint32_t*)dos32_mem(0x5040CC) != BACKBUFFER) gs_untracked();
        gs_present_with_cursor((const uint8_t*)dos32_mem(BACKBUFFER), &cursor);
    }
    const int slots = sk_menu_begin_present();
    lifted();
    if (slots) sk_menu_end_present();
}

void gfx_capture_start(const char* trace_path, const char* memory_path, uint32_t first, uint32_t ticks) {
    g_first = first;
    g_ticks = ticks;
    g_memory_path = memory_path;
    g_tick = 0;
    g_done = 0;
    if (trace_path) {
        g_trace = fopen(trace_path, "wb");
        if (g_trace) fwrite("SKBLIT04", 1, 8, g_trace);
    }
}

static void write_memory(void) {
    FILE* f = fopen(g_memory_path, "wb");
    uint8_t zero[PAGE] = {0};
    if (!f) return;
    fwrite("SKMEM001", 1, 8, f);
    for (uint32_t va = 0x1000; va < MEMORY_END; va += PAGE) {
        const uint8_t* p = dos32_mem(va);
        uint32_t header[2] = {va, PAGE};
        if (memcmp(p, zero, PAGE) == 0) continue;
        fwrite(header, 4, 2, f);
        fwrite(p, 1, PAGE, f);
    }
    fclose(f);
}

void gfx_capture_tick(void) {
    if (g_done || (!g_trace && !g_memory_path)) return;
    ++g_tick;
    if (g_tick == g_first) g_recording = 1;
    if (g_tick == g_first + g_ticks) {
        g_recording = 0;
        if (g_trace) {
            fclose(g_trace);
            g_trace = NULL;
        }
        if (g_memory_path) write_memory();
        g_done = 1;
    }
}

int gfx_capture_done(void) { return g_done; }
