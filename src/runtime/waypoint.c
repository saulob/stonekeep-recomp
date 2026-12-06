#include "waypoint.h"

#include <math.h>
#include <string.h>

void wp_reset(wp_state_t* w) {
    memset(w, 0, sizeof *w);
    route_doors_reset(&w->doors);
}

static int on_floor(const wp_target_t* t, const nav_snapshot_t* s) {
    return t->set && s->valid && t->level == s->level && t->width == s->width && t->height == s->height;
}

int wp_active(const wp_state_t* w, const nav_snapshot_t* s) { return on_floor(&w->target, s); }

void wp_set_unlock_doors(wp_state_t* w, int on) { w->doors.unlock = on != 0; }

static int same_goals(const route_goals_t* a, const route_goals_t* b) {
    if (a->count != b->count) return 0;
    for (int i = 0; i < a->count; i++)
        if (a->x[i] != b->x[i] || a->y[i] != b->y[i] || a->facing[i] != b->facing[i]) return 0;
    return 1;
}

int wp_aim(wp_state_t* w, const nav_snapshot_t* s, const route_goals_t* goals, int marker_x, int marker_y) {
    if (!s || !s->valid || !goals || goals->count <= 0) return wp_clear(w);
    wp_target_t* t = &w->target;
    if (on_floor(t, s) && same_goals(&t->goals, goals) && t->x == marker_x && t->y == marker_y) return 0;
    t->set = 1;
    t->level = s->level;
    t->width = s->width;
    t->height = s->height;
    t->goals = *goals;
    t->x = marker_x;
    t->y = marker_y;
    w->target_version++;
    w->have_route = 0;
    w->stats.aimed++;
    return 1;
}

int wp_clear(wp_state_t* w) {
    if (!w->target.set) return 0;
    memset(&w->target, 0, sizeof w->target);
    w->target_version++;
    w->have_route = 0;
    w->route.found = 0;
    w->stats.cleared++;
    return 1;
}

static wp_why_t why_again(const wp_state_t* w, const nav_snapshot_t* s, uint32_t doors) {
    if (w->key_target != w->target_version) return WP_WHY_TARGET;
    if (w->key_map != s->map_serial) return WP_WHY_MAP;
    if (w->key_x != s->x || w->key_y != s->y) return WP_WHY_MOVED;
    if (w->key_cells != s->cells_serial || w->key_doors != doors) return WP_WHY_CELLS;
    if (w->key_unlock != w->doors.unlock) return WP_WHY_UNLOCK;
    return WP_WHY_COUNT;
}

int wp_update(wp_state_t* w, const nav_snapshot_t* s, wp_why_t* why) {
    if (!s || !s->valid) return 0;
    if (w->doors.map_serial != s->map_serial || w->doors_cells != s->cells_serial) {
        if (route_doors_observe(&w->doors, s)) w->doors_version++;
        w->doors_cells = s->cells_serial;
    }
    if (!wp_active(w, s)) {
        w->have_route = 0;
        w->route.found = 0;
        return 0;
    }
    const wp_why_t reason = why_again(w, s, w->doors_version);
    if (w->have_route && reason == WP_WHY_COUNT) return 0;
    route_find_goals(s, s->x, s->y, &w->target.goals, &w->doors, &w->scratch, &w->route);
    w->have_route = 1;
    w->key_target = w->target_version;
    w->key_map = s->map_serial;
    w->key_cells = s->cells_serial;
    w->key_doors = w->doors_version;
    w->key_unlock = w->doors.unlock;
    w->key_x = s->x;
    w->key_y = s->y;
    w->stats.searches++;
    w->stats.why[reason == WP_WHY_COUNT ? WP_WHY_TARGET : reason]++;
    if (w->route.found) w->stats.found++;
    else w->stats.missing++;
    w->stats.examined += (uint64_t)w->route.examined;
    if ((uint32_t)w->route.examined > w->stats.examined_max) w->stats.examined_max = (uint32_t)w->route.examined;
    if (why) *why = reason == WP_WHY_COUNT ? WP_WHY_TARGET : reason;
    return WP_EVENT_SEARCHED;
}

wp_status_t wp_status(const wp_state_t* w, const nav_snapshot_t* s) {
    if (!w->target.set) return WP_STATUS_NONE;
    if (!wp_active(w, s)) return WP_STATUS_OTHER_FLOOR;
    return w->have_route && w->route.found ? WP_STATUS_ROUTE : WP_STATUS_NO_ROUTE;
}

static int fresh(const wp_state_t* w, const nav_snapshot_t* s) {
    return wp_status(w, s) == WP_STATUS_ROUTE && w->route.x[0] == s->x && w->route.y[0] == s->y;
}

int wp_arrived(const wp_state_t* w, const nav_snapshot_t* s) { return fresh(w, s) && w->route.steps == 0; }

int wp_next_turn(const wp_state_t* w, const nav_snapshot_t* s) {
    if (!fresh(w, s) || s->direction < 0 || s->direction > 3) return -1;
    int direction = route_first_direction(&w->route);
    if (w->route.steps == 0) {
        const int goal = w->route.goal;
        direction = goal >= 0 && goal < w->target.goals.count ? w->target.goals.facing[goal] : -1;
    }
    return direction < 0 ? -1 : (direction - s->direction) & 3;
}

/* ---- the Map & Objectives panel */

static float at_least(float v, float floor) { return v < floor ? floor : v; }

int wp_map_layout(float x, float y, float w, float h, wp_map_layout_t* out) {
    memset(out, 0, sizeof *out);
    if (!(w >= 160.0f) || !(h >= 120.0f)) return 0;
    const float ph = h * 0.92f, pw = fminf(w * 0.94f, ph * 1.18f), pad = ph * 0.025f;
    out->title_px = at_least(h * 0.034f, 13.0f);
    out->text_px = at_least(h * 0.024f, 11.0f);
    out->line_px = at_least(h / 540.0f, 1.0f);
    out->panel = (wp_rect_t){ x + (w - pw) * 0.5f, y + (h - ph) * 0.5f, pw, ph };
    const float title_h = out->title_px * 1.9f, footer_h = out->text_px * 8.2f, box = title_h * 0.62f;
    out->title = (wp_rect_t){ out->panel.x, out->panel.y, pw, title_h };
    out->close = (wp_rect_t){ out->panel.x + pw - pad - box, out->panel.y + (title_h - box) * 0.5f, box, box };
    out->footer = (wp_rect_t){ out->panel.x + pad, out->panel.y + ph - footer_h - pad * 0.5f, pw - pad * 2.0f, footer_h };
    out->map = (wp_rect_t){ out->panel.x + pad, out->panel.y + title_h + pad * 0.5f, pw - pad * 2.0f,
                            out->footer.y - (out->panel.y + title_h + pad * 0.5f) - pad * 0.5f };
    return out->map.w > 32.0f && out->map.h > 32.0f;
}

static const float k_zoom_cells[WP_ZOOMS] = { 0.0f, 21.0f, 15.0f, 10.0f };

static float cell_size(const wp_map_t* m, const wp_map_layout_t* l, int width, int height) {
    const float fit = fminf(l->map.w / (float)width, l->map.h / (float)height);
    const int zoom = m->zoom < 0 ? 0 : m->zoom >= WP_ZOOMS ? WP_ZOOMS - 1 : m->zoom;
    if (!zoom) return fit;
    const float cell = fminf(l->map.w, l->map.h) / k_zoom_cells[zoom];
    return cell > fit ? cell : fit;
}

/* The view's centre along one axis: the floor centred when it fits, else kept so the floor fills the view. */
static float clamp_centre(float centre, float half, int cells) {
    const float n = (float)cells;
    if (n <= 2.0f * half) return n * 0.5f;
    if (centre < half) centre = half;
    if (centre > n - half) centre = n - half;
    return centre;
}

void wp_map_view(const wp_map_t* m, const wp_map_layout_t* l, int width, int height, wp_map_view_t* out) {
    const float cell = width > 0 && height > 0 ? cell_size(m, l, width, height) : 1.0f;
    out->cell = cell;
    out->x0 = l->map.x + l->map.w * 0.5f - m->centre_x * cell;
    out->y0 = l->map.y + l->map.h * 0.5f - m->centre_y * cell;
}

void wp_map_follow(wp_map_t* m, const wp_map_layout_t* l, int width, int height) {
    if (width <= 0 || height <= 0) return;
    const float cell = cell_size(m, l, width, height);
    m->centre_x = clamp_centre(m->centre_x, l->map.w * 0.5f / cell, width);
    m->centre_y = clamp_centre(m->centre_y, l->map.h * 0.5f / cell, height);
}

int wp_map_cell_at(const wp_map_view_t* v, const wp_map_layout_t* l, int width, int height, float px, float py, int* x,
                   int* y) {
    if (px < l->map.x || py < l->map.y || px >= l->map.x + l->map.w || py >= l->map.y + l->map.h || !(v->cell > 0.0f)) return 0;
    const int cx = (int)floorf((px - v->x0) / v->cell), cy = (int)floorf((py - v->y0) / v->cell);
    if (cx < 0 || cy < 0 || cx >= width || cy >= height) return 0;
    *x = cx;
    *y = cy;
    return 1;
}

static int centre_on(wp_map_t* m, float x, float y) {
    m->centre_x = x;
    m->centre_y = y;
    return WP_MAP_MOVED;
}

void wp_map_open(wp_map_t* m, const nav_snapshot_t* s) {
    m->open = 1;
    centre_on(m, (float)s->x + 0.5f, (float)s->y + 0.5f);
}

void wp_map_close(wp_map_t* m) { m->open = 0; }

static int pan(wp_map_t* m, const nav_snapshot_t* s, int dx, int dy) {
    if (!dx && !dy) return WP_MAP_NOTHING;
    const float x = m->centre_x + (float)dx, y = m->centre_y + (float)dy;
    if (x < 0.0f || y < 0.0f || x > (float)s->width || y > (float)s->height) return WP_MAP_NOTHING;
    return centre_on(m, x, y);
}

static int zoom(wp_map_t* m, int step) {
    const int z = m->zoom + step;
    if (z < 0 || z >= WP_ZOOMS) return WP_MAP_NOTHING;
    m->zoom = z;
    return WP_MAP_ZOOMED;
}

static int home(wp_map_t* m, const nav_snapshot_t* s) { return centre_on(m, (float)s->x + 0.5f, (float)s->y + 0.5f); }

int wp_map_key(wp_map_t* m, const nav_snapshot_t* s, unsigned vk, int down, int repeat) {
    if (!m->open || !down || !s || !s->valid) return WP_MAP_NOTHING;
    switch (vk & 0xFFu) {
    case WP_VK_LEFT: return pan(m, s, -1, 0);
    case WP_VK_RIGHT: return pan(m, s, 1, 0);
    case WP_VK_UP: return pan(m, s, 0, -1);
    case WP_VK_DOWN: return pan(m, s, 0, 1);
    default: break;
    }
    if (repeat) return WP_MAP_NOTHING;
    switch (vk & 0xFFu) {
    case WP_VK_PRIOR:
    case WP_VK_ADD:
    case WP_VK_OEM_PLUS: return zoom(m, 1);
    case WP_VK_NEXT:
    case WP_VK_SUBTRACT:
    case WP_VK_OEM_MINUS: return zoom(m, -1);
    case WP_VK_HOME: return home(m, s);
    case WP_VK_ESCAPE:
    case WP_VK_F1:
    case WP_VK_F10: wp_map_close(m); return WP_MAP_CLOSED;
    default: return WP_MAP_NOTHING;
    }
}

int wp_map_pad(wp_map_t* m, const nav_snapshot_t* s, unsigned pressed) {
    if (!m->open || !s || !s->valid || !pressed) return WP_MAP_NOTHING;
    if (pressed & (WP_PAD_B | WP_PAD_BACK)) {
        wp_map_close(m);
        return WP_MAP_CLOSED;
    }
    if (pressed & WP_PAD_Y) return home(m, s);
    if (pressed & WP_PAD_RB) return zoom(m, 1);
    if (pressed & WP_PAD_LB) return zoom(m, -1);
    return pan(m, s, (pressed & WP_PAD_RIGHT ? 1 : 0) - (pressed & WP_PAD_LEFT ? 1 : 0),
               (pressed & WP_PAD_DOWN ? 1 : 0) - (pressed & WP_PAD_UP ? 1 : 0));
}

static int inside(const wp_rect_t* r, float x, float y) { return x >= r->x && y >= r->y && x < r->x + r->w && y < r->y + r->h; }

int wp_map_pointer(wp_map_t* m, const nav_snapshot_t* s, const wp_map_layout_t* l, int event, float px, float py) {
    wp_map_view_t v;
    int x = 0, y = 0;
    if (!m->open || !s || !s->valid) return WP_MAP_NOTHING;
    switch (event) {
    case WP_POINTER_LEFT:
        if (inside(&l->close, px, py)) {
            wp_map_close(m);
            return WP_MAP_CLOSED;
        }
        wp_map_view(m, l, s->width, s->height, &v);
        return wp_map_cell_at(&v, l, s->width, s->height, px, py, &x, &y) ? centre_on(m, (float)x + 0.5f, (float)y + 0.5f)
                                                                         : WP_MAP_NOTHING;
    case WP_POINTER_WHEEL_UP: return inside(&l->panel, px, py) ? zoom(m, 1) : WP_MAP_NOTHING;
    case WP_POINTER_WHEEL_DOWN: return inside(&l->panel, px, py) ? zoom(m, -1) : WP_MAP_NOTHING;
    default: return WP_MAP_NOTHING;
    }
}
