#include "pointer_follow.h"

static double clamp(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

static double frame_x(const sk_pointer_view_t* v, int cx) {
    const int dw = v->right - v->left;
    return dw > 0 ? (double)(cx - v->left) * v->w / dw : 0.0;
}

static double frame_y(const sk_pointer_view_t* v, int cy) {
    const int dh = v->bottom - v->top;
    return dh > 0 ? (double)(cy - v->top) * v->h / dh : 0.0;
}

/* A client point of the frame position, never one that reads back as the game pixel before it. */
static int client_of(double frame, int lo, int hi, int size) {
    int c = size > 0 ? (int)(frame * (hi - lo) / size) : 0;
    if ((long long)c * size < (long long)(int)frame * (hi - lo)) c++;
    return c >= hi - lo ? hi - 1 : c < 0 ? lo : lo + c;
}

static int on_picture(const sk_pointer_view_t* v, int cx, int cy) {
    return cx >= v->left && cx < v->right && cy >= v->top && cy < v->bottom;
}

static void place(sk_pointer_t* p, const sk_pointer_view_t* v, double x, double y) {
    p->x = clamp(x, v->min_x, v->max_x);
    p->y = clamp(y, v->min_y, v->max_y);
    p->anchored = 1;
}

/* The pointer already rests on an edge and the OS pointer is past it: leave that axis so it can travel on out. */
static int held(double was, double now, double os, double lo, double hi) {
    return was == now && ((now == hi && os >= now) || (now == lo && os <= now));
}

void sk_pointer_view(sk_pointer_view_t* v, int left, int top, int right, int bottom, int w, int h) {
    v->left = left;
    v->top = top;
    v->right = right;
    v->bottom = bottom;
    v->w = w;
    v->h = h;
    v->min_x = v->min_y = 0.0;
    v->max_x = w - 1e-3;
    v->max_y = h - 1e-3;
}

void sk_pointer_game(sk_pointer_t* p, sk_pointer_view_t* v, const sk_game_pointer_t* g, int settled) {
    if (g->max_x > g->min_x && g->max_y > g->min_y) {
        v->min_x = clamp(g->min_x, 0.0, v->max_x);
        v->min_y = clamp(g->min_y, 0.0, v->max_y);
        v->max_x = clamp(g->max_x + 1 - 1e-3, v->min_x, v->max_x);
        v->max_y = clamp(g->max_y + 1 - 1e-3, v->min_y, v->max_y);
    }
    if (!p->anchored || (settled && ((int)p->x != g->x || (int)p->y != g->y))) place(p, v, g->x, g->y);
}

void sk_pointer_client(const sk_pointer_t* p, const sk_pointer_view_t* v, int* cx, int* cy) {
    *cx = client_of(p->x, v->left, v->right, v->w);
    *cy = client_of(p->y, v->top, v->bottom, v->h);
}

int sk_pointer_move(sk_pointer_t* p, const sk_pointer_view_t* v, int cx, int cy, int percent, int* wx, int* wy) {
    const int on = on_picture(v, cx, cy);
    const double ex = frame_x(v, cx), ey = frame_y(v, cy);
    int tx = cx, ty = cy;
    if (!p->tracked) {
        if (!on) return 0;
        if (p->anchored) {
            place(p, v, p->x, p->y);
            sk_pointer_client(p, v, &tx, &ty);
        } else {
            place(p, v, ex, ey);
        }
        p->tracked = 1;
        p->released = 0;
    } else {
        place(p, v, p->x, p->y);
        const double scale = percent / 100.0;
        const double nx = p->x + (ex - p->ex) * scale, ny = p->y + (ey - p->ey) * scale;
        const double mx = clamp(nx, v->min_x, v->max_x), my = clamp(ny, v->min_y, v->max_y);
        if (!on && (mx != nx || my != ny)) { /* it has left, and the game pointer reached the edge with it */
            p->x = mx;
            p->y = my;
            p->tracked = 0;
            return 0;
        }
        if (!held(p->x, mx, ex, v->min_x, v->max_x)) tx = client_of(mx, v->left, v->right, v->w);
        if (!held(p->y, my, ey, v->min_y, v->max_y)) ty = client_of(my, v->top, v->bottom, v->h);
        p->x = mx;
        p->y = my;
    }
    /* One client pixel is rounding, not a gap; moving the OS pointer for it would fight the player's hand. */
    const int warp = tx - cx > 1 || cx - tx > 1 || ty - cy > 1 || cy - ty > 1;
    if (!warp) {
        tx = cx;
        ty = cy;
    }
    sk_pointer_anchor(p, v, tx, ty);
    *wx = tx;
    *wy = ty;
    return warp;
}

void sk_pointer_anchor(sk_pointer_t* p, const sk_pointer_view_t* v, int cx, int cy) {
    p->ex = frame_x(v, cx);
    p->ey = frame_y(v, cy);
}

void sk_pointer_absolute(sk_pointer_t* p, const sk_pointer_view_t* v, int cx, int cy) {
    place(p, v, frame_x(v, cx), frame_y(v, cy));
    p->tracked = 0;
}

void sk_pointer_nudge(sk_pointer_t* p, const sk_pointer_view_t* v, double dx, double dy) {
    place(p, v, p->x + dx, p->y + dy);
}

int sk_pointer_engage(sk_pointer_t* p, const sk_pointer_view_t* v, int cx, int cy, double dx, double dy) {
    if (p->tracked || !on_picture(v, cx, cy)) return 0;
    if (((p->released & SK_EDGE_LEFT) && dx < 0) || ((p->released & SK_EDGE_RIGHT) && dx > 0) ||
        ((p->released & SK_EDGE_TOP) && dy < 0) || ((p->released & SK_EDGE_BOTTOM) && dy > 0))
        return 0;
    if (!p->anchored) place(p, v, frame_x(v, cx), frame_y(v, cy));
    p->tracked = 1;
    p->released = 0;
    return 1;
}

int sk_pointer_relative(sk_pointer_t* p, const sk_pointer_view_t* v, double dx, double dy, int percent) {
    const int dw = v->right - v->left, dh = v->bottom - v->top;
    if (!p->tracked || dw <= 0 || dh <= 0) return 0;
    const double nx = p->x + dx * v->w / dw * percent / 100.0, ny = p->y + dy * v->h / dh * percent / 100.0;
    const int edges = (dx < 0 && nx < v->min_x ? SK_EDGE_LEFT : 0) | (dx > 0 && nx > v->max_x ? SK_EDGE_RIGHT : 0) |
                      (dy < 0 && ny < v->min_y ? SK_EDGE_TOP : 0) | (dy > 0 && ny > v->max_y ? SK_EDGE_BOTTOM : 0);
    place(p, v, nx, ny);
    if (!edges) return 0;
    p->tracked = 0;
    p->released = edges;
    return 1;
}

void sk_pointer_untrack(sk_pointer_t* p) { p->tracked = p->released = 0; }

void sk_pointer_reset(sk_pointer_t* p) { p->anchored = p->tracked = p->released = 0; }

int sk_pointer_on_bars(const sk_pointer_view_t* v, int cx, int cy) { return !on_picture(v, cx, cy); }

int sk_pointer_press_accepted(const sk_pointer_view_t* v, int cx, int cy, int buttons_held, int captured) {
    return buttons_held || captured || !sk_pointer_on_bars(v, cx, cy);
}

int sk_pointer_system_cursor(int focused, int menu_open) { return menu_open || !focused; }
