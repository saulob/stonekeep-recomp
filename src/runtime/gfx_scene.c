#include "gfx_scene.h"

#include "sprite_decode.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
static SRWLOCK g_lock = SRWLOCK_INIT;
#define LOCK() AcquireSRWLockExclusive(&g_lock)
#define UNLOCK() ReleaseSRWLockExclusive(&g_lock)
#else
#include <pthread.h>
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
#define LOCK() pthread_mutex_lock(&g_lock)
#define UNLOCK() pthread_mutex_unlock(&g_lock)
#endif

enum {
    CACHE_SLOTS = 256,
    MAX_STORES = 1 << 21,
    MAX_BEFORE = 1 << 21,
    MAX_BLITS = GS_MAX_CMDS
};

typedef struct {
    gs_texture* texture;
    uint64_t used;
} cache_slot;

typedef struct {
    gs_cmd cmd;
    uint32_t first_store, store_count, before_offset;
    int rect_x, rect_y, rect_w, rect_h;
} recorded;

static cache_slot g_cache[CACHE_SLOTS];
static uint64_t g_clock;
static uint32_t g_next_id = 1;

static recorded g_blits[MAX_BLITS];
static int g_blit_count;
static uint32_t* g_stores;
static uint32_t g_store_count;
static uint8_t* g_before;
static uint32_t g_before_used;
static int g_open;
static int g_untracked;
static gs_untracked_reason g_reason;

static void mark_untracked(gs_untracked_reason reason) {
    if (!g_untracked) g_reason = reason;
    g_untracked = 1;
}
static uint16_t g_scratch[GS_PIXELS];

static gs_cmd g_overlay[GS_MAX_OVERLAYS];
static int g_overlay_count;
static uint8_t g_overlay_mask[GS_PIXELS];
static gs_cursor_state g_cursor;

static gs_frame g_published;
static gs_caption g_caption;
static int g_have_published;
static uint32_t g_serial;
static gs_stats g_stats;

static void texture_release_locked(gs_texture* t) {
    if (t && --t->refs == 0) free(t);
}

static void drop_overlay_locked(void);

static void frame_release_locked(gs_frame* f) {
    for (int i = 0; i < f->count; ++i) texture_release_locked(f->cmds[i].texture);
    texture_release_locked(f->composited_cmd.texture);
    f->composited_cmd.texture = NULL;
    f->count = 0;
}

static void drop_published_locked(void) {
    if (g_have_published) frame_release_locked(&g_published);
    g_have_published = 0;
}

static void texture_release(gs_texture* t) {
    LOCK();
    texture_release_locked(t);
    UNLOCK();
}

static void drop_recording(void) {
    g_caption.count = 0;
    for (int i = 0; i < g_blit_count; ++i) texture_release(g_blits[i].cmd.texture);
    g_blit_count = 0;
    g_store_count = 0;
    g_before_used = 0;
    g_open = 0;
    g_untracked = 0;
}

static uint64_t hash_stream(const uint8_t* data, size_t n, int w, int h) {
    uint64_t hash = 1469598103934665603ull ^ ((uint64_t)w << 32 | (uint32_t)h);
    for (size_t i = 0; i < n; ++i) hash = (hash ^ data[i]) * 1099511628211ull;
    return hash;
}

static gs_texture* texture_for(uint64_t key, int w, int h) {
    LOCK();
    for (int i = 0; i < CACHE_SLOTS; ++i) {
        gs_texture* t = g_cache[i].texture;
        if (t && t->key == key && t->w == w && t->h == h) {
            g_cache[i].used = ++g_clock;
            ++t->refs;
            ++g_stats.textures_reused;
            UNLOCK();
            return t;
        }
    }
    UNLOCK();
    gs_texture* t = (gs_texture*)malloc(sizeof *t + ((size_t)w * h - 1) * sizeof t->texels[0]);
    if (!t) return NULL;
    t->refs = 2;
    t->id = g_next_id++;
    t->key = key;
    t->w = w;
    t->h = h;
    memcpy(t->texels, g_scratch, (size_t)w * h * sizeof t->texels[0]);
    memset(t->used, 0, sizeof t->used);
    for (size_t i = 0; i < (size_t)w * h; ++i) t->used[(t->texels[i] & 255) >> 3] |= (uint8_t)(1u << (t->texels[i] & 7));
    LOCK();
    int victim = 0;
    for (int i = 0; i < CACHE_SLOTS; ++i) {
        if (!g_cache[i].texture) {
            victim = i;
            break;
        }
        if (g_cache[i].used < g_cache[victim].used) victim = i;
    }
    texture_release_locked(g_cache[victim].texture);
    g_cache[victim].texture = t;
    g_cache[victim].used = ++g_clock;
    ++g_stats.textures_decoded;
    UNLOCK();
    return t;
}

void gs_reset(void) {
    drop_recording();
    LOCK();
    for (int i = 0; i < CACHE_SLOTS; ++i) {
        texture_release_locked(g_cache[i].texture);
        g_cache[i].texture = NULL;
    }
    drop_published_locked();
    drop_overlay_locked();
    memset(&g_cursor, 0, sizeof g_cursor);
    memset(&g_stats, 0, sizeof g_stats);
    g_serial = 0;
    UNLOCK();
    free(g_stores);
    free(g_before);
    g_stores = NULL;
    g_before = NULL;
}

void gs_untracked(void) { mark_untracked(GS_UNTRACKED_EXTERNAL); }

static int ensure_arenas(void) {
    if (!g_stores) g_stores = (uint32_t*)malloc(MAX_STORES * sizeof *g_stores);
    if (!g_before) g_before = (uint8_t*)malloc(MAX_BEFORE);
    return g_stores && g_before;
}

int gs_blit_begin(const gs_blit* b) {
    ++g_stats.blits;
    if (g_untracked) return 0;
    const int rect_x = b->x < 0 ? 0 : b->x, rect_y = b->y < 0 ? 0 : b->y;
    const int rect_r = b->x + b->dw > GS_W ? GS_W : b->x + b->dw;
    const int rect_b = b->y + b->dh > GS_H ? GS_H : b->y + b->dh;
    const int rect_w = rect_r - rect_x, rect_h = rect_b - rect_y;
    if (g_open) {
        mark_untracked(GS_UNTRACKED_NESTED);
        return 0;
    }
    if (b->sw <= 0 || b->sh <= 0 || b->dw <= 0 || b->dh <= 0 || rect_w <= 0 || rect_h <= 0) {
        mark_untracked(GS_UNTRACKED_GEOMETRY);
        return 0;
    }
    if (g_blit_count >= MAX_BLITS || !ensure_arenas() || g_before_used + (uint32_t)(rect_w * rect_h) > MAX_BEFORE) {
        mark_untracked(GS_UNTRACKED_LIMITS);
        return 0;
    }
    recorded* r = &g_blits[g_blit_count];
    r->cmd.texture = NULL;
    const int mask = b->mask ? b->mask & 0xFF : 0xFF;
    for (int i = 0; i < GS_LUT; ++i) r->cmd.lut[i] = b->lut[i & mask];
    r->cmd.x = b->x;
    r->cmd.y = b->y;
    r->cmd.dw = b->dw;
    r->cmd.dh = b->dh;
    r->cmd.win_w = b->sw;
    r->cmd.win_h = b->sh;
    r->cmd.mirror = b->mirror;
    r->cmd.clip_l = GS_W;
    r->cmd.clip_t = GS_H;
    r->cmd.clip_r = 0;
    r->cmd.clip_b = 0;
    r->first_store = g_store_count;
    r->store_count = 0;
    r->before_offset = g_before_used;
    r->rect_x = rect_x;
    r->rect_y = rect_y;
    r->rect_w = rect_w;
    r->rect_h = rect_h;
    for (int row = 0; row < rect_h; ++row)
        memcpy(g_before + g_before_used + (size_t)row * (size_t)rect_w,
               b->surface + (size_t)(rect_y + row) * GS_W + (size_t)rect_x, (size_t)rect_w);
    g_before_used += (uint32_t)(rect_w * rect_h);
    g_open = 1;
    return 1;
}

void gs_store(uint32_t offset, uint8_t value, int count) {
    if (!g_open) return;
    recorded* r = &g_blits[g_blit_count];
    for (int i = 0; i < count; ++i) {
        const uint32_t at = offset + (uint32_t)i;
        const int x = (int)(at % GS_W), y = (int)(at / GS_W);
        if (at >= GS_PIXELS || x < r->rect_x || x >= r->rect_x + r->rect_w || y < r->rect_y ||
            y >= r->rect_y + r->rect_h || g_store_count >= MAX_STORES) {
            mark_untracked(g_store_count >= MAX_STORES ? GS_UNTRACKED_LIMITS : GS_UNTRACKED_STORE);
            return;
        }
        g_stores[g_store_count++] = at << 8 | value;
        ++r->store_count;
        if (x < r->cmd.clip_l) r->cmd.clip_l = x;
        if (y < r->cmd.clip_t) r->cmd.clip_t = y;
        if (x + 1 > r->cmd.clip_r) r->cmd.clip_r = x + 1;
        if (y + 1 > r->cmd.clip_b) r->cmd.clip_b = y + 1;
    }
}

static gs_texture* decode_source(const gs_source* source, int win_w, int win_h, gs_untracked_reason* why) {
    const int rows = source->skip_y + win_h;
    const size_t visible = (size_t)(rows - 1) * (size_t)source->stride + (size_t)source->skip_x + (size_t)win_w;
    *why = GS_UNTRACKED_SOURCE;
    if (source->stride <= 0 || source->skip_x < 0 || source->skip_y < 0 || source->skip_x + win_w > source->stride ||
        (size_t)source->stride * (size_t)rows > GS_PIXELS)
        return NULL;
    const long used = sk_sprite_decode_prefix(source->stream, source->available, source->stride, rows, visible, g_scratch);
    if (used < 0) return NULL;
    gs_texture* texture = texture_for(hash_stream(source->stream, (size_t)used, source->stride, rows), source->stride, rows);
    *why = GS_UNTRACKED_LIMITS;
    return texture;
}

void gs_blit_end(const gs_source* source) {
    if (!g_open) return;
    g_open = 0;
    if (g_untracked) return;
    recorded* r = &g_blits[g_blit_count];
    if (r->store_count == 0) return;
    gs_untracked_reason why;
    r->cmd.texture = decode_source(source, r->cmd.win_w, r->cmd.win_h, &why);
    if (!r->cmd.texture) {
        mark_untracked(why);
        return;
    }
    r->cmd.win_x = source->skip_x;
    r->cmd.win_y = source->skip_y;
    ++g_blit_count;
}

static void drop_overlay_locked(void) {
    for (int i = 0; i < g_overlay_count; ++i) texture_release_locked(g_overlay[i].texture);
    g_overlay_count = 0;
    memset(g_overlay_mask, 0, sizeof g_overlay_mask);
}

static void cursor_bounds(const gs_cursor_state* c, int* l, int* t, int* r, int* b) {
    *l = GS_CURSOR_SIZE;
    *t = GS_CURSOR_SIZE;
    *r = *b = -1;
    for (int y = 0; y < GS_CURSOR_SIZE; ++y)
        for (int x = 0; x < GS_CURSOR_SIZE; ++x) {
            if (!c->canvas[y * GS_CURSOR_SIZE + x]) continue;
            *l = x < *l ? x : *l;
            *t = y < *t ? y : *t;
            *r = x > *r ? x : *r;
            *b = y > *b ? y : *b;
        }
}

/* The screen rectangle [l, r) x [t, b) of the canvas of a cursor at (x, y). */
static void cursor_window(int x, int y, int* l, int* t, int* r, int* b) {
    *l = x - GS_CURSOR_HOTSPOT < 0 ? 0 : x - GS_CURSOR_HOTSPOT;
    *t = y - GS_CURSOR_HOTSPOT < 0 ? 0 : y - GS_CURSOR_HOTSPOT;
    *r = x - GS_CURSOR_HOTSPOT + GS_CURSOR_SIZE > GS_W ? GS_W : x - GS_CURSOR_HOTSPOT + GS_CURSOR_SIZE;
    *b = y - GS_CURSOR_HOTSPOT + GS_CURSOR_SIZE > GS_H ? GS_H : y - GS_CURSOR_HOTSPOT + GS_CURSOR_SIZE;
}

static int canvas_index(const gs_cursor_state* c, int sx, int sy) {
    return (sy - c->y + GS_CURSOR_HOTSPOT) * GS_CURSOR_SIZE + sx - c->x + GS_CURSOR_HOTSPOT;
}

static void cursor_mask(const gs_cursor_state* c, uint8_t* mask) {
    int l, t, r, b;
    cursor_window(c->x, c->y, &l, &t, &r, &b);
    memset(mask, 0, GS_PIXELS);
    for (int y = t; y < b; ++y)
        for (int x = l; x < r; ++x) mask[y * GS_W + x] = c->canvas[canvas_index(c, x, y)];
}

/* The cursor as a sprite holding one texture reference; 0 when it is hidden or none of it is on the screen. Guest thread. */
static int cursor_sprite(const gs_cursor_state* state, gs_cmd* cmd) {
    int l, t, r, b;
    cursor_bounds(state, &l, &t, &r, &b);
    memset(cmd, 0, sizeof *cmd);
    if (!state->visible || r < l) return 0;
    const int w = r - l + 1, h = b - t + 1;
    const int left = state->x - GS_CURSOR_HOTSPOT + l, top = state->y - GS_CURSOR_HOTSPOT + t;
    if (left >= GS_W || top >= GS_H || left + w <= 0 || top + h <= 0) return 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint8_t v = state->canvas[(t + y) * GS_CURSOR_SIZE + l + x];
            g_scratch[y * w + x] = (uint16_t)(v ? v | SK_TEXEL_OPAQUE : 0);
        }
    cmd->texture = texture_for(hash_stream(state->canvas, sizeof state->canvas, w, h) ^ ((uint64_t)l << 48 | (uint64_t)t << 40), w, h);
    if (!cmd->texture) return 0;
    for (int i = 0; i < GS_LUT; ++i) cmd->lut[i] = (uint8_t)i;
    cmd->x = left;
    cmd->y = top;
    cmd->dw = cmd->win_w = w;
    cmd->dh = cmd->win_h = h;
    cmd->clip_l = left < 0 ? 0 : left;
    cmd->clip_t = top < 0 ? 0 : top;
    cmd->clip_r = left + w > GS_W ? GS_W : left + w;
    cmd->clip_b = top + h > GS_H ? GS_H : top + h;
    return 1;
}

void gs_cursor_update(const gs_cursor_state* state) {
    if (g_cursor.visible == state->visible && g_cursor.x == state->x && g_cursor.y == state->y &&
        memcmp(g_cursor.canvas, state->canvas, sizeof g_cursor.canvas) == 0)
        return;
    g_cursor = *state;
    ++g_stats.cursor_updates;
    gs_cmd cmd;
    const int drawn = cursor_sprite(state, &cmd);
    LOCK();
    drop_overlay_locked();
    if (drawn) {
        g_overlay[0] = cmd;
        g_overlay_count = 1;
        cursor_mask(state, g_overlay_mask);
    }
    UNLOCK();
}

/* The cursor must be exactly what 0x400510 composites: its opaque canvas pixels over `surface`, and everywhere else in its
 * rectangle the very pixels saved. Only then is the saved picture known to be what lies under it. */
static int verify_flip_cursor(const uint8_t* surface, const gs_flip_cursor* c, uint8_t* under) {
    gs_cursor_state at;
    at.x = c->x;
    at.y = c->y;
    int l, t, r, b, opaque = 0, differs = 0;
    cursor_window(c->x, c->y, &l, &t, &r, &b);
    memset(under, 0, GS_CURSOR_SIZE * GS_CURSOR_SIZE);
    for (int y = t; y < b; ++y)
        for (int x = l; x < r; ++x) {
            const int texel = canvas_index(&at, x, y);
            const uint8_t saved = c->under[(y - t) * (r - l) + x - l], drawn = c->canvas[texel];
            if (drawn) {
                ++opaque;
                under[texel] = saved;
            }
            differs |= surface[y * GS_W + x] != (drawn ? drawn : saved);
        }
    return !opaque ? GS_FLIP_NONE : differs ? GS_FLIP_KEPT : GS_FLIP_REMOVED;
}

void gs_clean_picture(const gs_frame* frame, uint8_t* out) {
    memcpy(out, frame->presented, GS_PIXELS);
    if (frame->flip != GS_FLIP_REMOVED) return;
    int l, t, r, b;
    cursor_window(frame->composited.x, frame->composited.y, &l, &t, &r, &b);
    for (int y = t; y < b; ++y)
        for (int x = l; x < r; ++x) {
            const int texel = canvas_index(&frame->composited, x, y);
            if (frame->composited.canvas[texel]) out[y * GS_W + x] = frame->under[texel];
        }
}

/* Whether every pixel of the cursor is on the screen, and at least one of them is something the picture does not hold. */
static int cursor_is_whole(const gs_overlay* cursor, const uint8_t* shown, const uint8_t* clean) {
    int changed = 0;
    for (int at = 0; at < GS_PIXELS; ++at) {
        if (!cursor->mask[at]) continue;
        if (shown[at] != cursor->mask[at]) return 0;
        changed |= clean[at] != cursor->mask[at];
    }
    return changed;
}

static int inside_window(int x, int y, int hot_x, int hot_y) {
    int l, t, r, b;
    cursor_window(hot_x, hot_y, &l, &t, &r, &b);
    return x >= l && x < r && y >= t && y < b;
}

/* Screen pixels around the cursor (and around where the picture composited it) that neither explains: a cursor drawn only in
 * part, or a leftover of one. */
static int cursor_residue(const gs_frame* frame, const gs_overlay* cursor, const uint8_t* shown, const uint8_t* clean) {
    int count = 0;
    for (int at = 0; at < GS_PIXELS; ++at) {
        if (shown[at] == clean[at] || cursor->mask[at]) continue;
        const int x = at % GS_W, y = at / GS_W;
        count += inside_window(x, y, cursor->hot_x, cursor->hot_y) ||
                 (frame->flip == GS_FLIP_REMOVED && inside_window(x, y, frame->composited.x, frame->composited.y));
    }
    return count;
}

static void composited_overlay(const gs_frame* frame, gs_overlay* out) {
    out->count = 1;
    out->cmds[0] = frame->composited_cmd;
    out->hot_x = frame->composited.x;
    out->hot_y = frame->composited.y;
    cursor_mask(&frame->composited, out->mask);
}

gs_cursor_verdict gs_cursor_select(const gs_frame* frame, const uint8_t* shown, const gs_overlay* latest, gs_overlay* out,
                                   int* residue) {
    uint8_t clean[GS_PIXELS];
    gs_cursor_verdict verdict = GS_CURSOR_ABSENT;
    *residue = 0;
    out->count = 0;
    if (frame->flip == GS_FLIP_KEPT) return GS_CURSOR_UNRESTORABLE;
    gs_clean_picture(frame, clean);
    for (int candidate = 0; candidate < 2; ++candidate) {
        if (candidate == 0) {
            if (!latest || !latest->count) continue;
            *out = *latest;
        } else {
            if (frame->flip != GS_FLIP_REMOVED || !frame->composited_cmd.texture) continue;
            composited_overlay(frame, out);
        }
        if (!cursor_is_whole(out, shown, clean)) {
            if (verdict == GS_CURSOR_ABSENT) verdict = GS_CURSOR_INCOMPLETE;
            continue;
        }
        const int left_over = cursor_residue(frame, out, shown, clean);
        if (!left_over) {
            *residue = 0;
            return GS_CURSOR_SEPARATE;
        }
        verdict = GS_CURSOR_RESIDUE;
        *residue = left_over;
    }
    out->count = 0;
    return verdict;
}

int gs_overlay_acquire(gs_overlay* out) {
    LOCK();
    out->count = g_overlay_count;
    out->hot_x = g_cursor.x;
    out->hot_y = g_cursor.y;
    if (g_overlay_count) {
        memcpy(out->cmds, g_overlay, sizeof g_overlay[0] * (size_t)g_overlay_count);
        memcpy(out->mask, g_overlay_mask, sizeof out->mask);
        for (int i = 0; i < g_overlay_count; ++i) ++out->cmds[i].texture->refs;
    }
    UNLOCK();
    return out->count;
}

void gs_overlay_release(gs_overlay* overlay) {
    LOCK();
    for (int i = 0; i < overlay->count; ++i) texture_release_locked(overlay->cmds[i].texture);
    overlay->count = 0;
    UNLOCK();
}

void gs_caption_record(int x, int y, uint8_t code, uint8_t ink, const uint8_t* mask, const uint8_t* shade, const uint8_t* surface) {
    if (x < 0 || x > GS_W - GS_CAPTION_W || y < 0 || y > GS_H - 9 || g_caption.count >= GS_CAPTION_MAX) return;
    gs_caption_glyph* g = &g_caption.glyphs[g_caption.count++];
    g->x = x;
    g->y = y + 1; /* The first scanline is shaded padding. */
    g->code = code;
    g->ink = ink;
    memcpy(g->mask, mask, GS_CAPTION_H);
    for (int j = 0; j < GS_CAPTION_H; ++j)
        for (int i = 0; i < GS_CAPTION_W; ++i)
            g->shade[j][i] = shade[surface[(g->y + j) * GS_W + x + i]];
}

void gs_present(const uint8_t* surface) { gs_present_with_cursor(surface, NULL); }

void gs_present_with_cursor(const uint8_t* surface, const gs_flip_cursor* cursor) {
    static uint8_t first_before[GS_PIXELS], last_written[GS_PIXELS], touched[GS_PIXELS], clean[GS_PIXELS];
    static uint8_t under[GS_CURSOR_SIZE * GS_CURSOR_SIZE];
    ++g_stats.frames;
    if (g_untracked || g_open) {
        ++g_stats.untracked_frames;
        ++g_stats.untracked_by[g_untracked ? g_reason : GS_UNTRACKED_NESTED];
        drop_recording();
        LOCK();
        drop_published_locked();
        UNLOCK();
        return;
    }
    memset(touched, 0, sizeof touched);
    for (int k = 0; k < g_blit_count; ++k) {
        const recorded* r = &g_blits[k];
        for (uint32_t s = 0; s < r->store_count; ++s) {
            const uint32_t entry = g_stores[r->first_store + s], at = entry >> 8;
            if (!touched[at]) {
                const int x = (int)(at % GS_W) - r->rect_x, y = (int)(at / GS_W) - r->rect_y;
                touched[at] = 1;
                first_before[at] = g_before[r->before_offset + (uint32_t)(y * r->rect_w + x)];
            }
            last_written[at] = (uint8_t)entry;
        }
    }
    const int flip = cursor ? verify_flip_cursor(surface, cursor, under) : GS_FLIP_NONE;
    gs_cursor_state composited;
    gs_cmd composited_cmd;
    memset(&composited, 0, sizeof composited);
    memset(&composited_cmd, 0, sizeof composited_cmd);
    if (flip == GS_FLIP_REMOVED) {
        composited.visible = 1;
        composited.x = cursor->x;
        composited.y = cursor->y;
        memcpy(composited.canvas, cursor->canvas, sizeof composited.canvas);
        cursor_sprite(&composited, &composited_cmd);
        ++g_stats.flip_removed;
    } else if (flip == GS_FLIP_KEPT) {
        ++g_stats.flip_kept;
    }
    LOCK();
    drop_published_locked();
    gs_frame* f = &g_published;
    f->serial = ++g_serial;
    f->caption.count = g_caption.count;
    memcpy(f->caption.glyphs, g_caption.glyphs, (size_t)g_caption.count * sizeof(gs_caption_glyph));
    g_caption.count = 0;
    f->count = g_blit_count;
    for (int k = 0; k < g_blit_count; ++k) f->cmds[k] = g_blits[k].cmd;
    memcpy(f->presented, surface, GS_PIXELS);
    f->flip = flip;
    f->composited = composited;
    f->composited_cmd = composited_cmd;
    if (flip == GS_FLIP_REMOVED) memcpy(f->under, under, sizeof f->under);
    else memset(f->under, 0, sizeof f->under);
    gs_clean_picture(f, clean);
    memcpy(f->base, clean, GS_PIXELS);
    memset(f->foreign, 0, sizeof f->foreign);
    for (int at = 0; at < GS_PIXELS; ++at) {
        if (!touched[at]) continue;
        if (clean[at] == last_written[at]) f->base[at] = first_before[at];
        else f->foreign[at] = (uint16_t)(clean[at] | SK_TEXEL_OPAQUE);
    }
    g_have_published = 1;
    UNLOCK();
    g_blit_count = 0;
    g_store_count = 0;
    g_before_used = 0;
}

int gs_acquire(gs_frame* out, uint32_t have) {
    LOCK();
    if (!g_have_published || g_published.serial == have) {
        UNLOCK();
        return 0;
    }
    memcpy(out, &g_published, sizeof *out);
    for (int i = 0; i < out->count; ++i) ++out->cmds[i].texture->refs;
    if (out->composited_cmd.texture) ++out->composited_cmd.texture->refs;
    UNLOCK();
    return 1;
}

void gs_release(gs_frame* frame) {
    LOCK();
    frame_release_locked(frame);
    UNLOCK();
}

gs_stats gs_get_stats(void) { return g_stats; }

static int source_index(int dest, int source_size, int dest_size) {
    const int64_t step = (((int64_t)source_size << 16) / dest_size) + 1;
    const int64_t at = ((int64_t)dest * step) >> 16;
    return at < source_size ? (int)at : source_size - 1;
}

/* A shrunk sprite is mirrored by its columns on the screen, any other by its own. */
static int mirrored_index(int dest, int source_size, int dest_size) {
    return dest_size < source_size ? source_index(dest_size - 1 - dest, source_size, dest_size)
                                   : source_size - 1 - source_index(dest, source_size, dest_size);
}

void gs_raster(const gs_frame* frame, uint8_t* out) {
    memcpy(out, frame->base, GS_PIXELS);
    for (int k = 0; k < frame->count; ++k) {
        const gs_cmd* c = &frame->cmds[k];
        const gs_texture* t = c->texture;
        for (int y = c->clip_t; y < c->clip_b; ++y) {
            const int ly = y - c->y;
            if (ly < 0 || ly >= c->dh) continue;
            const int sy = c->win_y + source_index(ly, c->win_h, c->dh);
            for (int x = c->clip_l; x < c->clip_r; ++x) {
                const int lx = x - c->x;
                if (lx < 0 || lx >= c->dw) continue;
                const int sx = c->win_x + (c->mirror ? mirrored_index(lx, c->win_w, c->dw) : source_index(lx, c->win_w, c->dw));
                const uint16_t texel = t->texels[sy * t->w + sx];
                if (texel & SK_TEXEL_OPAQUE) out[y * GS_W + x] = c->lut[texel & 0xFF];
            }
        }
    }
    for (int at = 0; at < GS_PIXELS; ++at)
        if (frame->foreign[at]) out[at] = (uint8_t)frame->foreign[at];
}

static void write_cmd(FILE* out, const gs_cmd* c) {
    const int32_t geometry[15] = {c->x, c->y, c->dw, c->dh, c->win_x, c->win_y, c->win_w, c->win_h, c->mirror,
                                  c->clip_l, c->clip_t, c->clip_r, c->clip_b, c->texture->w, c->texture->h};
    fwrite(geometry, sizeof geometry[0], 15, out);
    fwrite(c->lut, 1, GS_LUT, out);
    fwrite(c->texture->texels, sizeof c->texture->texels[0], (size_t)c->texture->w * (size_t)c->texture->h, out);
}

int gs_write_scene(const char* path, const uint8_t* shown) {
    gs_frame* frame = (gs_frame*)malloc(sizeof *frame);
    if (!frame) return 0;
    if (!gs_acquire(frame, 0)) {
        free(frame);
        return 0;
    }
    FILE* out = fopen(path, "wb");
    int ok = out != NULL;
    if (ok) {
        const uint32_t head[2] = {frame->serial, (uint32_t)frame->count};
        fwrite("SKSCENE02", 1, 8, out);
        fwrite(head, sizeof head[0], 2, out);
        for (int k = 0; k < frame->count; ++k) write_cmd(out, &frame->cmds[k]);
        fwrite(frame->base, 1, GS_PIXELS, out);
        fwrite(frame->foreign, sizeof frame->foreign[0], GS_PIXELS, out);
        fwrite(frame->presented, 1, GS_PIXELS, out);
        fwrite(shown, 1, GS_PIXELS, out);
        fwrite(&g_cursor, sizeof g_cursor, 1, out);
        const int32_t flip[2] = {frame->flip, frame->composited_cmd.texture != NULL};
        fwrite(flip, sizeof flip[0], 2, out);
        fwrite(&frame->composited, sizeof frame->composited, 1, out);
        fwrite(frame->under, 1, sizeof frame->under, out);
        if (flip[1]) write_cmd(out, &frame->composited_cmd);
        ok = fclose(out) == 0;
    }
    gs_release(frame);
    free(frame);
    return ok;
}
