#include "recomp_types.h"
#include "dos32.h"

#include "gfx_scene.h"
#include "gfx_trace.h"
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

enum { SCREEN_W = 320, SCREEN_H = 200, BACKBUFFER = 0x663070 };

typedef struct {
    uint32_t source, dest;
    uint8_t pixel, stored, count, pad;
} store_entry;

enum { MAX_STORES = 1 << 20 };
static store_entry g_stores[MAX_STORES];
static uint32_t g_store_count;

static int g_recording, g_scene_on;

static void trace_store(uint32_t source, uint8_t pixel, uint8_t stored, uint32_t dest, int count) {
    if (g_scene_on) gs_store(dest - BACKBUFFER, stored, count);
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

static int follow_scene(const uint32_t* d) {
    const uint32_t offset = d[1] - BACKBUFFER;
    if (offset >= SCREEN_W * SCREEN_H) return 0; /* drawn into another surface: not part of the picture */
    const gs_blit blit = {(int)d[6], (int)d[7], (int)d[8], (int)d[9], (int)(d[11] & 1), (int)(offset % SCREEN_W),
                          (int)(offset / SCREEN_W), (const uint8_t*)dos32_mem(d[10] & ~0xFFu),
                          (const uint8_t*)dos32_mem(BACKBUFFER)};
    return gs_blit_begin(&blit);
}

static int guest_int(uint32_t va) { return (int)*(const uint32_t*)dos32_mem(va); }

static void finish_scene(const uint32_t* d) {
    const gs_source source = {(const uint8_t*)dos32_mem(d[0]), SCRATCH_BYTES, guest_int(CLIP_STRIDE), guest_int(CLIP_SKIP_X),
                              guest_int(CLIP_SKIP_Y)};
    gs_blit_end(&source);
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
    if (g_scene_on) followed = follow_scene(d);
    sk_sprite_set_trace(record || followed ? trace_store : NULL);
    lifted();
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

void gfx_scene_enable(int on) {
    if (on && !g_scene_on) gs_reset();
    g_scene_on = on;
}

/* The three routines that copy the back buffer to the screen; the pointer is the game's own. */
void gfx_present_screen(void (*lifted)(void)) {
    if (g_scene_on) {
        const uint32_t source = *(const uint32_t*)dos32_mem(0x5040CC);
        if (source == BACKBUFFER) gs_present((const uint8_t*)dos32_mem(source));
        else {
            gs_untracked();
            gs_present((const uint8_t*)dos32_mem(BACKBUFFER));
        }
    }
    lifted();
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
