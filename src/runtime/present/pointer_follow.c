#include "pointer_follow.h"

static double clamp(double v, double hi) { return v < 0 ? 0 : v > hi ? hi : v; }

void sk_pointer_follow(sk_pointer_t* p, double ex, double ey, int percent, int w, int h) {
    const double max_x = w - 1e-3, max_y = h - 1e-3;
    if (percent == 100 || !p->anchored) {
        p->x = ex;
        p->y = ey;
    } else if (p->tracked) {
        const double scale = percent / 100.0;
        p->x += (ex - p->ex) * scale;
        p->y += (ey - p->ey) * scale;
        if (ex <= 0) p->x = 0;
        else if (ex >= max_x) p->x = max_x;
        if (ey <= 0) p->y = 0;
        else if (ey >= max_y) p->y = max_y;
    }
    p->x = clamp(p->x, max_x);
    p->y = clamp(p->y, max_y);
    p->ex = ex;
    p->ey = ey;
    p->anchored = p->tracked = 1;
}

void sk_pointer_untrack(sk_pointer_t* p) { p->tracked = 0; }

void sk_pointer_put(sk_pointer_t* p, double x, double y) {
    p->x = x;
    p->y = y;
    p->anchored = 1;
}

void sk_pointer_reset(sk_pointer_t* p) { p->anchored = p->tracked = 0; }
