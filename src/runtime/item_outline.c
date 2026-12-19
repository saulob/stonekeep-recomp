#include "item_outline.h"

#include <string.h>

#include "sprite_decode.h"

/* The step gs_raster uses, so each pixel's owner is the blit that coloured it. */
static int source_index(int dest, int source_size, int dest_size) {
    const int64_t step = (((int64_t)source_size << 16) / dest_size) + 1;
    const int64_t at = ((int64_t)dest * step) >> 16;
    return at < source_size ? (int)at : source_size - 1;
}

static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void io_scene_from(const gs_frame* f, io_scene_t* out) {
    out->serial = f->serial;
    out->count = 0;
    for (int at = 0; at < GS_PIXELS; ++at) out->owner[at] = -1;
    for (int k = 0; k < f->count && k < GS_MAX_CMDS; ++k) {
        const gs_cmd* c = &f->cmds[k];
        const gs_texture* t = c->texture;
        out->x0[k] = (int16_t)clamp(c->x > c->clip_l ? c->x : c->clip_l, 0, GS_W);
        out->y0[k] = (int16_t)clamp(c->y > c->clip_t ? c->y : c->clip_t, 0, GS_H);
        out->x1[k] = (int16_t)clamp(c->x + c->dw < c->clip_r ? c->x + c->dw : c->clip_r, 0, GS_W);
        out->y1[k] = (int16_t)clamp(c->y + c->dh < c->clip_b ? c->y + c->dh : c->clip_b, 0, GS_H);
        out->fx0[k] = c->x, out->fy0[k] = c->y;
        out->fx1[k] = c->x + c->dw, out->fy1[k] = c->y + c->dh;
        out->count = k + 1;
        if (!t || c->dw <= 0 || c->dh <= 0 || c->win_w <= 0 || c->win_h <= 0) continue;
        const int top = clamp(c->clip_t, 0, GS_H), bottom = clamp(c->clip_b, 0, GS_H);
        const int left = clamp(c->clip_l, 0, GS_W), right = clamp(c->clip_r, 0, GS_W);
        for (int y = top; y < bottom; ++y) {
            const int ly = y - c->y;
            if (ly < 0 || ly >= c->dh) continue;
            const int sy = c->win_y + source_index(ly, c->win_h, c->dh);
            if (sy < 0 || sy >= t->h) continue;
            for (int x = left; x < right; ++x) {
                const int lx = x - c->x;
                if (lx < 0 || lx >= c->dw) continue;
                int sx = source_index(lx, c->win_w, c->dw);
                if (c->mirror) sx = c->win_w - 1 - sx;
                sx += c->win_x;
                if (sx < 0 || sx >= t->w) continue;
                if (t->texels[sy * t->w + sx] & SK_TEXEL_OPAQUE) out->owner[y * GS_W + x] = (int16_t)k;
            }
        }
    }
    for (int at = 0; at < GS_PIXELS; ++at)
        if (f->foreign[at]) out->owner[at] = -1;
}

static long overlap(long a0, long a1, long b0, long b1) {
    const long lo = a0 > b0 ? a0 : b0, hi = a1 < b1 ? a1 : b1;
    return hi > lo ? hi - lo : 0;
}

typedef struct {
    long x0, y0, x1, y1;
} box_t;

/* Thousandths of the two rectangles' joint area that they share; -1 under IO_MATCH_PERCENT. */
static long likeness(box_t a, box_t b) {
    const long aw = a.x1 - a.x0, ah = a.y1 - a.y0, bw = b.x1 - b.x0, bh = b.y1 - b.y0;
    if (aw <= 0 || ah <= 0 || bw <= 0 || bh <= 0) return -1;
    const long shared = overlap(a.x0, a.x1, b.x0, b.x1) * overlap(a.y0, a.y1, b.y0, b.y1);
    const long joint = aw * ah + bw * bh - shared;
    return shared * 100 < joint * IO_MATCH_PERCENT ? -1 : shared * 1000 / joint;
}

int io_match(const io_scene_t* s, const ih_item_t* it) {
    const box_t whole = { it->x0 + IH_HIT_PAD, it->y0 + IH_HIT_PAD, it->x1 - IH_HIT_PAD + 1, it->y1 - IH_HIT_PAD + 1 };
    const box_t shown = { it->sx0, it->sy0, it->sx1 + 1, it->sy1 + 1 };
    int best = -1;
    long best_score = -1;
    for (int k = s->count - 1; k >= 0; --k) {
        const long full = likeness(whole, (box_t){ s->fx0[k], s->fy0[k], s->fx1[k], s->fy1[k] });
        const long cut = likeness(shown, (box_t){ s->x0[k], s->y0[k], s->x1[k], s->y1[k] });
        const long score = full > cut ? full : cut;
        if (score > best_score) {
            best_score = score;
            best = k;
        }
    }
    return best;
}

static int owned(const io_scene_t* s, int x, int y, int k) {
    return x >= 0 && y >= 0 && x < GS_W && y < GS_H && s->owner[y * GS_W + x] == k;
}

static void add(io_outline_t* o, int x0, int y0, int x1, int y1, int item) {
    if (o->count >= IO_SEGMENTS_MAX) return;
    io_segment_t* g = &o->seg[o->count++];
    g->x0 = (int16_t)x0, g->y0 = (int16_t)y0, g->x1 = (int16_t)x1, g->y1 = (int16_t)y1;
    g->item = (uint8_t)item;
}

/* Runs of the pixel sides that face away from the silhouette, joined along each row and column. */
static void trace(const io_scene_t* s, int k, int item, io_outline_t* o) {
    const int left = clamp(s->x0[k], 0, GS_W), right = clamp(s->x1[k], 0, GS_W);
    const int top = clamp(s->y0[k], 0, GS_H), bottom = clamp(s->y1[k], 0, GS_H);
    for (int side = -1; side <= 1; side += 2) {
        for (int y = top; y < bottom; ++y) {
            int start = -1;
            for (int x = left; x <= right; ++x) {
                const int edge = x < right && owned(s, x, y, k) && !owned(s, x, y + side, k);
                if (edge && start < 0) start = x;
                if (!edge && start >= 0) {
                    add(o, start, side < 0 ? y : y + 1, x, side < 0 ? y : y + 1, item);
                    start = -1;
                }
            }
        }
        for (int x = left; x < right; ++x) {
            int start = -1;
            for (int y = top; y <= bottom; ++y) {
                const int edge = y < bottom && owned(s, x, y, k) && !owned(s, x + side, y, k);
                if (edge && start < 0) start = y;
                if (!edge && start >= 0) {
                    add(o, side < 0 ? x : x + 1, start, side < 0 ? x : x + 1, y, item);
                    start = -1;
                }
            }
        }
    }
}

void io_outline(const io_scene_t* s, const ih_view_t* v, io_outline_t* o) {
    o->count = o->matched = o->unmatched = 0;
    for (int i = 0; v && i < v->count; ++i) {
        const int k = io_match(s, &v->item[i]);
        if (k < 0) {
            ++o->unmatched;
            continue;
        }
        ++o->matched;
        trace(s, k, i, o);
    }
}
