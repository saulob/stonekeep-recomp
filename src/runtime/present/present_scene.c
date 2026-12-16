/*
 * The enhanced renderer's GPU half: the dungeon picture drawn from its parts at the render resolution. Sprites are
 * their decompressed index textures; the shading table and then the DAC palette are applied by the pixel shader, in the
 * order the blitter applies them, and a sprite is sampled from its own source size, not from the 320x200 raster. What
 * the sprites were drawn over is the framebuffer with them taken out, and what the game drew over a sprite afterwards
 * goes on top.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../sprite_decode.h"
#include "present_scene.h"
#include "scene_gpu.h"

const present_scene_size present_scene_sizes[PRESENT_SCENE_SIZES] = {
    { "640x480", 640, 480 },     { "800x600", 800, 600 },     { "1024x768", 1024, 768 }, { "1280x960", 1280, 960 },
    { "1600x1200", 1600, 1200 }, { "1920x1080", 1440, 1080 }, { "2560x1440", 1920, 1440 }, { "3840x2160", 2880, 2160 },
};

int present_scene_size_index(const char* key) {
    for (int i = 0; key && i < PRESENT_SCENE_SIZES; ++i)
        if (strcmp(key, present_scene_sizes[i].key) == 0) return i;
    return 1;
}

enum { TEXTURE_SLOTS = 256, LUT_SLOTS = 64 };
/* Sprites are digitised art; the framebuffer layers are hard-edged interface and text. */
enum { SCENE_NEAREST, SCENE_SPRITE, SCENE_SHARP, SCENE_BILINEAR };
enum { EVICTED_MEMORY = 512, FADE_ENTRIES = 64, SETTLE_FRAMES = 3, SETTLE_BUDGET = 4 };
enum { ENHANCED_SLOTS = 192, ENHANCE_PIXEL_BUDGET = 1 << 20, ENHANCED_VRAM_BYTES = 96 << 20, ENHANCED_MAX_EDGE = 4096 };
static const float k_cas_sharpness = 0.4f;

typedef struct {
    uint32_t id;
    scene_tex* srv;
    uint64_t used;
} texture_slot;

typedef struct {
    uint8_t table[GS_LUT];
    scene_tex* srv;
    uint64_t used;
} lut_slot;

/* A sprite enlarged once (Catmull-Rom inside its neighbourhood, then CAS) with its shading table and the palette baked in. */
typedef struct {
    uint32_t texture_id;
    int scale;
    uint64_t colors_hash; /* the colours the sprite's indices resolve to through its shading table and the palette */
    scene_tex* srv;
    uint64_t used, frame;
    size_t bytes;
} enhanced_slot;

struct present_scene {
    scene_gpu* gpu;
    scene_tex* identity;
    scene_tex* palette;
    scene_tex* picture;
    scene_tex* foreign;
    scene_tex* target;
    int width, height;
    uint64_t clock;
    texture_slot textures[TEXTURE_SLOTS];
    lut_slot luts[LUT_SLOTS];
    enhanced_slot enhanced[ENHANCED_SLOTS];
    size_t enhanced_bytes;
    uint64_t frame;
    int built_pixels;
    uint32_t last_palette[GS_LUT];
    int have_palette, settle_frames;
    uint64_t evicted_keys[EVICTED_MEMORY];
    int evicted_next;
};

static char s_error[192];

const char* present_scene_error(void) { return s_error; }

void present_scene_target_size(const present_scene_t* s, int* w, int* h) {
    *w = s && s->target ? s->width : 0;
    *h = s && s->target ? s->height : 0;
}

static int s_failures;
static present_scene_stats s_stats;

present_scene_stats present_scene_get_stats(void) { return s_stats; }

int present_scene_failures(void) { return s_failures; }

int present_scene_fail(const char* message) {
    snprintf(s_error, sizeof s_error, "%s", message);
    ++s_failures;
    return 0;
}

int present_scene_compile(void) { return scene_gpu_compile(); }

static void drop(present_scene_t* s, scene_tex** t) { scene_gpu_release(s->gpu, t); }

void present_scene_destroy(present_scene_t* s) {
    if (!s) return;
    for (int i = 0; i < TEXTURE_SLOTS; i++) drop(s, &s->textures[i].srv);
    for (int i = 0; i < LUT_SLOTS; i++) drop(s, &s->luts[i].srv);
    for (int i = 0; i < ENHANCED_SLOTS; i++) drop(s, &s->enhanced[i].srv);
    drop(s, &s->target);
    drop(s, &s->foreign);
    drop(s, &s->picture);
    drop(s, &s->palette);
    drop(s, &s->identity);
    scene_gpu_destroy(s->gpu);
    free(s);
}

static present_scene_t* scene_on(scene_gpu* gpu) {
    uint8_t identity[GS_LUT];
    if (!gpu) return NULL;
    present_scene_t* s = (present_scene_t*)calloc(1, sizeof *s);
    if (!s) {
        scene_gpu_destroy(gpu);
        return NULL;
    }
    s->gpu = gpu;
    for (int i = 0; i < GS_LUT; i++) identity[i] = (uint8_t)i;
    s->identity = scene_gpu_texture(gpu, SCENE_TEX_LUT8, GS_LUT, 1, identity, GS_LUT);
    s->palette = scene_gpu_texture(gpu, SCENE_TEX_PALETTE, GS_LUT, 1, NULL, 0);
    s->picture = scene_gpu_texture(gpu, SCENE_TEX_INDEX16, GS_W, GS_H, NULL, 0);
    s->foreign = scene_gpu_texture(gpu, SCENE_TEX_INDEX16, GS_W, GS_H, NULL, 0);
    if (!s->identity || !s->palette || !s->picture || !s->foreign) {
        present_scene_destroy(s);
        return NULL;
    }
    return s;
}

#ifdef _WIN32
present_scene_t* present_scene_create(struct ID3D11Device* device, struct ID3D11DeviceContext* context) {
    s_error[0] = 0;
    if (!device || !context || !present_scene_compile()) return NULL;
    return scene_on(scene_gpu_create(device, context));
}
#else
present_scene_t* present_scene_create(struct SDL_GPUDevice* device) {
    s_error[0] = 0;
    if (!device || !present_scene_compile()) return NULL;
    return scene_on(scene_gpu_create(device, NULL));
}
#endif

present_scene_t* present_scene_create_headless(void) {
    s_error[0] = 0;
    if (!present_scene_compile()) return NULL;
    return scene_on(scene_gpu_create_headless());
}

static scene_tex* texture_view(present_scene_t* s, const gs_texture* t) {
    int victim = 0;
    for (int i = 0; i < TEXTURE_SLOTS; i++) {
        if (s->textures[i].srv && s->textures[i].id == t->id) {
            s->textures[i].used = ++s->clock;
            return s->textures[i].srv;
        }
    }
    for (int i = 0; i < TEXTURE_SLOTS; i++) {
        if (!s->textures[i].srv) {
            victim = i;
            break;
        }
        if (s->textures[i].used < s->textures[victim].used) victim = i;
    }
    drop(s, &s->textures[victim].srv);
    s->textures[victim].srv = scene_gpu_texture(s->gpu, SCENE_TEX_INDEX16, t->w, t->h, t->texels, t->w * 2);
    if (!s->textures[victim].srv) return NULL;
    s->textures[victim].id = t->id;
    s->textures[victim].used = ++s->clock;
    return s->textures[victim].srv;
}

static scene_tex* lut_view(present_scene_t* s, const uint8_t* table) {
    int victim = 0;
    for (int i = 0; i < LUT_SLOTS; i++) {
        if (s->luts[i].srv && memcmp(s->luts[i].table, table, GS_LUT) == 0) {
            s->luts[i].used = ++s->clock;
            return s->luts[i].srv;
        }
    }
    for (int i = 0; i < LUT_SLOTS; i++) {
        if (!s->luts[i].srv) {
            victim = i;
            break;
        }
        if (s->luts[i].used < s->luts[victim].used) victim = i;
    }
    drop(s, &s->luts[victim].srv);
    s->luts[victim].srv = scene_gpu_texture(s->gpu, SCENE_TEX_LUT8, GS_LUT, 1, table, GS_LUT);
    if (!s->luts[victim].srv) return NULL;
    memcpy(s->luts[victim].table, table, GS_LUT);
    s->luts[victim].used = ++s->clock;
    return s->luts[victim].srv;
}

static void draw_part(present_scene_t* s, scene_tex* indices, scene_tex* shade, float l, float t, float r, float b,
                      float dx, float dy, float dw, float dh, const float win[4], int mirror, const int clip[4], int mode,
                      scene_tex* enhanced, const float enh[4]) {
    scene_constants c;
    const float sx = (float)s->width / GS_W, sy = (float)s->height / GS_H;
    c.quad[0] = l * sx;
    c.quad[1] = t * sy;
    c.quad[2] = r * sx;
    c.quad[3] = b * sy;
    c.dest[0] = dx;
    c.dest[1] = dy;
    c.dest[2] = dw;
    c.dest[3] = dh;
    memcpy(c.win, win, sizeof c.win);
    memcpy(c.clip, clip, sizeof c.clip);
    c.scale[0] = (float)s->width;
    c.scale[1] = (float)s->height;
    c.scale[2] = (float)mode;
    c.scale[3] = (float)mirror;
    memcpy(c.enh, enh, sizeof c.enh);
    scene_gpu_draw(s->gpu, enhanced ? SCENE_SHADER_DRAW : SCENE_SHADER_PS, &c, indices, shade, s->palette, enhanced);
}

static uint64_t hash64(const void* data, size_t n, uint64_t h) {
    const uint8_t* p = (const uint8_t*)data;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

static uint64_t enhanced_key(uint32_t id, int scale, uint64_t colors_hash) {
    return (uint64_t)id * 0x9E3779B97F4A7C15ull ^ colors_hash ^ (uint64_t)scale << 56;
}

static void evict_enhanced(present_scene_t* s, int i) {
    const enhanced_slot* e = &s->enhanced[i];
    s->evicted_keys[s->evicted_next++ % EVICTED_MEMORY] = enhanced_key(e->texture_id, e->scale, e->colors_hash);
    s->enhanced_bytes -= s->enhanced[i].bytes;
    drop(s, &s->enhanced[i].srv);
    memset(&s->enhanced[i], 0, sizeof s->enhanced[i]);
    ++s_stats.evicted;
}

static int enhanced_slot_for(present_scene_t* s, size_t need) {
    for (;;) {
        int free_slot = -1, oldest = -1;
        for (int i = 0; i < ENHANCED_SLOTS; i++) {
            if (!s->enhanced[i].srv) free_slot = free_slot < 0 ? i : free_slot;
            else if (s->enhanced[i].frame != s->frame && (oldest < 0 || s->enhanced[i].used < s->enhanced[oldest].used)) oldest = i;
        }
        if (free_slot >= 0 && s->enhanced_bytes + need <= ENHANCED_VRAM_BYTES) return free_slot;
        if (oldest < 0) return -1;
        if (free_slot >= 0) ++s_stats.evicted_for_bytes;
        else ++s_stats.evicted_for_slots;
        evict_enhanced(s, oldest);
    }
}

static int enhancement_scale(const present_scene_t* s, const gs_cmd* c) {
    const float gx = (float)s->width / GS_W * (float)c->dw / (float)c->win_w;
    const float gy = (float)s->height / GS_H * (float)c->dh / (float)c->win_h;
    const float grow = gx < gy ? gx : gy;
    return grow >= 4.5f ? 4 : grow >= 2.5f ? 3 : grow >= 1.5f ? 2 : 0;
}

static int build_enhanced(present_scene_t* s, const gs_texture* t, scene_tex* texture, scene_tex* shade, int scale,
                          uint64_t colors_hash) {
    const int w = t->w * scale, h = t->h * scale;
    const size_t bytes = (size_t)w * (size_t)h * 4;
    if (w > ENHANCED_MAX_EDGE || h > ENHANCED_MAX_EDGE) return -1;
    const int budget = s->settle_frames > 0 ? ENHANCE_PIXEL_BUDGET * SETTLE_BUDGET : ENHANCE_PIXEL_BUDGET;
    if (s->built_pixels && s->built_pixels + w * h > budget) {
        ++s_stats.deferred;
        return -1;
    }
    const int slot = enhanced_slot_for(s, bytes);
    if (slot < 0) {
        ++s_stats.deferred;
        return -1;
    }
    scene_tex* srv = scene_gpu_texture(s->gpu, SCENE_TEX_ENHANCED, w, h, NULL, 0);
    if (!srv) return -1;
    scene_constants c;
    memset(&c, 0, sizeof c);
    c.quad[2] = (float)w;
    c.quad[3] = (float)h;
    c.win[2] = (float)t->w;
    c.win[3] = (float)t->h;
    c.clip[2] = GS_W;
    c.clip[3] = GS_H;
    c.scale[0] = (float)w;
    c.scale[1] = (float)h;
    c.enh[0] = (float)scale;
    c.enh[1] = (float)t->w;
    c.enh[2] = (float)t->h;
    c.enh[3] = k_cas_sharpness;
    scene_gpu_begin(s->gpu, srv, w, h, SCENE_BLEND_REPLACE, 0);
    scene_gpu_draw(s->gpu, SCENE_SHADER_ENHANCE, &c, texture, shade, s->palette, NULL);
    scene_gpu_end(s->gpu);
    s->enhanced[slot].texture_id = t->id;
    s->enhanced[slot].scale = scale;
    s->enhanced[slot].colors_hash = colors_hash;
    const uint64_t key = enhanced_key(t->id, scale, colors_hash);
    for (int i = 0; i < EVICTED_MEMORY; i++)
        if (s->evicted_keys[i] == key) {
            s->evicted_keys[i] = 0;
            ++s_stats.rebuilt;
            break;
        }
    s->enhanced[slot].srv = srv;
    s->enhanced[slot].used = ++s->clock;
    s->enhanced[slot].frame = s->frame;
    s->enhanced[slot].bytes = bytes;
    s->enhanced_bytes += bytes;
    s->built_pixels += w * h;
    ++s_stats.built;
    if (s->enhanced_bytes > s_stats.vram_peak) s_stats.vram_peak = s->enhanced_bytes;
    return slot;
}

/* The colours a sprite shows: what each index it holds becomes through its shading table and the palette. Another palette or
 * table that leaves them alone leaves its enlarged copy valid. */
static uint64_t sprite_colors_hash(const gs_cmd* c, const uint32_t* palette) {
    uint64_t h = 1469598103934665603ull;
    for (int i = 0; i < GS_LUT; i++) {
        if (!(c->texture->used[i >> 3] >> (i & 7) & 1)) continue;
        const uint32_t color = palette[c->lut[i]];
        h = (h ^ (uint64_t)i) * 1099511628211ull;
        h = hash64(&color, sizeof color, h);
    }
    return h;
}

/* The slot holding this sprite as enlarged under this shading table and palette, built now when it is missing and the frame
 * still has budget; -1 draws it directly from its indices. */
static int resolve_enhanced(present_scene_t* s, const gs_cmd* c, const uint32_t* palette) {
    const int scale = enhancement_scale(s, c);
    if (!scale) {
        ++s_stats.bypass_small;
        return -1;
    }
    if (c->texture->w * scale > ENHANCED_MAX_EDGE || c->texture->h * scale > ENHANCED_MAX_EDGE) {
        ++s_stats.bypass_large;
        return -1;
    }
    const uint64_t colors_hash = sprite_colors_hash(c, palette);
    for (int i = 0; i < ENHANCED_SLOTS; i++) {
        enhanced_slot* e = &s->enhanced[i];
        if (e->srv && e->texture_id == c->texture->id && e->scale == scale && e->colors_hash == colors_hash) {
            e->used = ++s->clock;
            e->frame = s->frame;
            ++s_stats.hits;
            return i;
        }
    }
    scene_tex* texture = texture_view(s, c->texture);
    scene_tex* shade = lut_view(s, c->lut);
    if (!texture || !shade) {
        ++s_stats.bypass_view;
        return -1;
    }
    return build_enhanced(s, c->texture, texture, shade, scale, colors_hash);
}

static int layer_mode(int quality) {
    return quality == SCENE_QUALITY_SHARP ? SCENE_SHARP : quality == SCENE_QUALITY_BILINEAR ? SCENE_BILINEAR : SCENE_NEAREST;
}

static int sprite_mode(int quality) {
    return quality == SCENE_QUALITY_SHARP ? SCENE_SPRITE : quality == SCENE_QUALITY_BILINEAR ? SCENE_BILINEAR : SCENE_NEAREST;
}

static int draw_cmd(present_scene_t* s, const gs_cmd* c, int quality, int enhanced, float shift_x, float shift_y) {
    const int shifted = shift_x != 0.0f || shift_y != 0.0f;
    int clip[4] = { c->clip_l, c->clip_t, c->clip_r, c->clip_b };
    if (shifted) {
        clip[0] = clip[0] > 0 ? clip[0] - 1 : 0;
        clip[1] = clip[1] > 0 ? clip[1] - 1 : 0;
        clip[2] = clip[2] < GS_W ? clip[2] + 1 : GS_W;
        clip[3] = clip[3] < GS_H ? clip[3] + 1 : GS_H;
    }
    const float window[4] = { (float)c->win_x, (float)c->win_y, (float)c->win_w, (float)c->win_h };
    const float x = (float)c->x + shift_x, y = (float)c->y + shift_y;
    const float flag = shifted ? 1.0f : 0.0f;
    if (quality == SCENE_QUALITY_SHARP && enhanced >= 0) {
        const enhanced_slot* e = &s->enhanced[enhanced];
        const float enh[4] = { (float)e->scale, (float)c->texture->w, (float)c->texture->h, flag };
        draw_part(s, NULL, NULL, (float)clip[0], (float)clip[1], (float)clip[2], (float)clip[3], x, y, (float)c->dw,
                  (float)c->dh, window, c->mirror, clip, SCENE_SPRITE, e->srv, enh);
        ++s_stats.enhanced_draws;
        return 1;
    }
    const float direct[4] = { 0.0f, 0.0f, 0.0f, flag };
    scene_tex* texture = texture_view(s, c->texture);
    scene_tex* shade = lut_view(s, c->lut);
    if (!texture || !shade) return 0;
    draw_part(s, texture, shade, (float)clip[0], (float)clip[1], (float)clip[2], (float)clip[3], x, y, (float)c->dw,
              (float)c->dh, window, c->mirror, clip, sprite_mode(quality), NULL, direct);
    ++s_stats.direct_draws;
    return 1;
}

static int ensure_target(present_scene_t* s, int w, int h) {
    if (s->target && s->width == w && s->height == h) return 1;
    drop(s, &s->target);
    s->target = scene_gpu_texture(s->gpu, SCENE_TEX_TARGET, w, h, NULL, 0);
    if (!s->target) return 0;
    s->width = w;
    s->height = h;
    return 1;
}

/* How far the cursor leaves the game's pixel toward the pointer: half a pixel at most, so it never leaves the pixel the game
 * hit-tests. */
static float pointer_offset(float pointer, int hot) {
    const float d = pointer - ((float)hot + 0.5f);
    return d < -0.5f ? -0.5f : d > 0.5f ? 0.5f : d;
}

static const gs_overlay* separate_cursor(const present_scene_input* in, const uint8_t* shown) {
    static gs_overlay chosen;
    int residue = 0;
    switch (gs_cursor_select(in->frame, shown, in->overlay, &chosen, &residue)) {
    case GS_CURSOR_SEPARATE: return &chosen;
    case GS_CURSOR_INCOMPLETE: ++s_stats.cursor_incomplete; break;
    case GS_CURSOR_RESIDUE:
        ++s_stats.cursor_residue;
        s_stats.cursor_residue_pixels += (uint64_t)residue;
        break;
    case GS_CURSOR_UNRESTORABLE: ++s_stats.cursor_unrestorable; break;
    case GS_CURSOR_ABSENT: break;
    }
    return NULL;
}

/* The picture and foreign layers for the screen `shown`. Wherever it differs from the picture without the cursor drawn apart,
 * both layers take the screen's pixel: a filter must not find an older one under it. */
static void build_layers(const gs_frame* frame, const uint8_t* shown, const gs_overlay* cursor, uint16_t* picture,
                         uint16_t* foreign) {
    static uint8_t clean[GS_PIXELS];
    gs_clean_picture(frame, clean);
    for (int i = 0; i < GS_PIXELS; i++) {
        picture[i] = (uint16_t)(frame->base[i] | SK_TEXEL_OPAQUE);
        foreign[i] = frame->foreign[i];
        if (shown[i] != clean[i] && !(cursor && cursor->mask[i] == shown[i]))
            picture[i] = foreign[i] = (uint16_t)(shown[i] | SK_TEXEL_OPAQUE);
    }
    for (int n = 0; n < frame->caption.count; ++n) {
        const gs_caption_glyph* g = &frame->caption.glyphs[n];
        if (!g->replacement) continue;
        for (int j = 0; j < GS_CAPTION_H; ++j) {
            for (int i = 0; i < GS_CAPTION_W; ++i) {
                if (!(g->mask[j] & (1 << i))) continue;
                const int at = (g->y + j) * GS_W + g->x + i;
                picture[at] = foreign[at] = (uint16_t)(g->shade[j][i] | SK_TEXEL_OPAQUE);
            }
        }
    }
}

present_scene_view* present_scene_render(present_scene_t* s, const present_scene_input* in) {
    static uint16_t picture[GS_PIXELS], foreign[GS_PIXELS];
    static const float k_none[4] = { 0, 0, 0, 0 };
    uint32_t palette[GS_LUT];
    const int whole[4] = { 0, 0, GS_W, GS_H };
    const float whole_window[4] = { 0.0f, 0.0f, (float)GS_W, (float)GS_H };
    int slots[GS_MAX_CMDS + GS_MAX_OVERLAYS];
    if (!s || !in || !in->frame || !in->palette || in->width < GS_W || in->height < GS_H) {
        present_scene_fail("scene input (invalid argument)");
        return NULL;
    }
    if (!ensure_target(s, in->width, in->height)) return NULL;
    for (int i = 0; i < GS_LUT; i++) palette[i] = 0xFF000000u | in->palette[i];
    scene_gpu_upload(s->gpu, s->palette, palette, GS_LUT * 4);
    const uint8_t* shown = in->shown ? in->shown : in->frame->presented;
    const gs_overlay* cursor = separate_cursor(in, shown);
    build_layers(in->frame, shown, cursor, picture, foreign);
    scene_gpu_upload(s->gpu, s->picture, picture, GS_W * 2);
    scene_gpu_upload(s->gpu, s->foreign, foreign, GS_W * 2);

    ++s->frame;
    s->built_pixels = 0;
    const int overlays = cursor ? cursor->count : 0;
    const int quality = in->quality;
    if (quality == SCENE_QUALITY_SHARP) {
        int changed = 0;
        for (int i = 0; s->have_palette && i < GS_LUT; i++) changed += s->last_palette[i] != in->palette[i];
        memcpy(s->last_palette, in->palette, sizeof s->last_palette);
        s->have_palette = 1;
        if (changed > FADE_ENTRIES) {
            /* A fade changes every colour every frame: all sprites are drawn directly, so the picture does not alternate between
             * enlarged and plain sprites, and the copies are made once the palette settles. */
            for (int k = 0; k < GS_MAX_CMDS + GS_MAX_OVERLAYS; k++) slots[k] = -1;
            s_stats.bypass_fade += (uint32_t)(in->frame->count + overlays);
            s->settle_frames = SETTLE_FRAMES;
        } else {
            for (int k = 0; k < in->frame->count; k++) slots[k] = resolve_enhanced(s, &in->frame->cmds[k], in->palette);
            for (int k = 0; k < overlays; k++) slots[GS_MAX_CMDS + k] = resolve_enhanced(s, &cursor->cmds[k], in->palette);
            if (s->settle_frames > 0) --s->settle_frames;
        }
    } else {
        s->have_palette = s->settle_frames = 0;
        for (int k = 0; k < GS_MAX_CMDS + GS_MAX_OVERLAYS; k++) slots[k] = -1;
        uint32_t* const counter = quality == SCENE_QUALITY_BILINEAR ? &s_stats.bypass_bilinear : &s_stats.bypass_unfiltered;
        *counter += (uint32_t)(in->frame->count + overlays);
    }

    scene_gpu_begin(s->gpu, s->target, s->width, s->height, SCENE_BLEND_ALPHA, 1);
    draw_part(s, s->picture, s->identity, 0, 0, GS_W, GS_H, 0, 0, GS_W, GS_H, whole_window, 0, whole,
              layer_mode(quality), NULL, k_none);
    for (int k = 0; k < in->frame->count; k++) {
        if (!draw_cmd(s, &in->frame->cmds[k], quality, slots[k], 0.0f, 0.0f)) {
            scene_gpu_end(s->gpu);
            scene_gpu_finish(s->gpu);
            return NULL;
        }
    }
    draw_part(s, s->foreign, s->identity, 0, 0, GS_W, GS_H, 0, 0, GS_W, GS_H, whole_window, 0, whole,
              layer_mode(quality), NULL, k_none);
    float shift_x = 0.0f, shift_y = 0.0f;
    if (cursor && in->pointer && quality != SCENE_QUALITY_NEAREST) {
        shift_x = pointer_offset(in->pointer[0], cursor->hot_x);
        shift_y = pointer_offset(in->pointer[1], cursor->hot_y);
        s_stats.cursor_shifted += shift_x != 0.0f || shift_y != 0.0f;
    }
    for (int k = 0; k < overlays; k++) {
        if (!draw_cmd(s, &cursor->cmds[k], quality, slots[GS_MAX_CMDS + k], shift_x, shift_y)) {
            scene_gpu_end(s->gpu);
            scene_gpu_finish(s->gpu);
            return NULL;
        }
        ++s_stats.overlay_draws;
    }
    scene_gpu_end(s->gpu);
    scene_gpu_finish(s->gpu);
    return (present_scene_view*)scene_gpu_view(s->target);
}

int present_scene_render_preview(present_scene_t* s, const present_scene_input* source, int render_size) {
    if (!s || !source || !source->frame || render_size < 0 || render_size >= PRESENT_SCENE_SIZES) return 0;
    const present_scene_size size = present_scene_sizes[render_size];
    uint8_t clean[GS_PIXELS];
    gs_clean_picture(source->frame, clean);
    const present_scene_input input = {source->frame, source->palette, size.width, size.height, SCENE_QUALITY_SHARP,
                                       clean, NULL, NULL};
    /* A one-off still has no previous palette or subsequent frames to settle the sprite cache. */
    s->have_palette = 0;
    s->settle_frames = 1;
    return present_scene_render(s, &input) != NULL;
}

int present_scene_readback(present_scene_t* s, uint32_t* out) {
    if (!s || !s->target) return 0;
    return scene_gpu_readback(s->gpu, s->target, s->width, s->height, out);
}
