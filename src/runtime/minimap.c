#include "minimap.h"

#include <math.h>
#include <string.h>

void minimap_cell_centre(int x, int y, float* wx, float* wy) {
    *wx = (float)x + 0.5f;
    *wy = -(float)y - 0.5f;
}

static float clamp_zoom(float zoom) {
    if (!(zoom >= MM_ZOOM_MIN)) return MM_ZOOM_MIN;
    return zoom > MM_ZOOM_MAX ? MM_ZOOM_MAX : zoom;
}

void minimap_frame(minimap_frame_t* f, float cx, float cy, float radius, float player_x, float player_y, float zoom) {
    f->cx = cx;
    f->cy = cy;
    f->radius = radius;
    f->scale = 2.0f * radius * clamp_zoom(zoom) / MM_VIEW_CELLS;
    f->player_x = player_x;
    f->player_y = player_y;
    f->up_x = 0.0f;
    f->up_y = 1.0f;
}

void minimap_face(minimap_frame_t* f, float heading_deg) {
    const double rad = (double)heading_deg * 0.017453292519943295;
    if (!isfinite(heading_deg)) return;
    f->up_x = (float)sin(rad);
    f->up_y = (float)cos(rad);
}

int minimap_place(const minimap_rect_t* picture, float player_x, float player_y, float zoom, minimap_frame_t* out) {
    float diameter, margin, limit;
    if (!picture || !out || !(picture->w > 0.0f) || !(picture->h > 0.0f)) return 0;
    limit = (picture->w < picture->h ? picture->w : picture->h) * 0.45f;
    diameter = picture->h * MM_HEIGHT_FRACTION;
    if (diameter > limit) diameter = limit;
    if (diameter < MM_DIAMETER_MIN) return 0;
    margin = picture->h * MM_MARGIN_FRACTION;
    minimap_frame(out, picture->x + margin + diameter * 0.5f, picture->y + picture->h - margin - diameter * 0.5f,
                  diameter * 0.5f, player_x, player_y, zoom);
    return 1;
}

int minimap_place_facing(const minimap_rect_t* picture, float player_x, float player_y, float heading_deg, float zoom,
                         minimap_frame_t* out) {
    if (!minimap_place(picture, player_x, player_y, zoom, out)) return 0;
    minimap_face(out, heading_deg);
    return 1;
}

void minimap_to_screen(const minimap_frame_t* f, float x, float y, float* sx, float* sy) {
    const float dx = x - f->player_x, dy = y - f->player_y;
    const float right = dx * f->up_y - dy * f->up_x, ahead = dx * f->up_x + dy * f->up_y;
    if (sx) *sx = f->cx + right * f->scale;
    if (sy) *sy = f->cy - ahead * f->scale;
}

typedef struct {
    float nx, ny;
} clip_normal_t;

static clip_normal_t s_normals[MM_CLIP_SIDES];
static int s_normals_ready;

static void prepare_normals(void) {
    if (s_normals_ready) return;
    for (int i = 0; i < MM_CLIP_SIDES; i++) {
        const double a = 6.283185307179586 * ((double)i + 0.5) / (double)MM_CLIP_SIDES;
        s_normals[i].nx = (float)cos(a);
        s_normals[i].ny = (float)sin(a);
    }
    s_normals_ready = 1;
}

/* The circle is clipped as an inscribed polygon: its vertices lie on the circle, so nothing is emitted outside it. */
int minimap_clip_polygon(const minimap_frame_t* f, const minimap_point_t* in, int count, minimap_point_t out[MM_CLIP_MAX]) {
    minimap_point_t a[MM_CLIP_MAX], b[MM_CLIP_MAX];
    minimap_point_t *src = a, *dst = b;
    const float apothem = f->radius * (float)cos(3.141592653589793 / (double)MM_CLIP_SIDES);
    float min_x, max_x, min_y, max_y;
    int n = count, inside = 1;
    if (!(f->radius > 0.0f) || count < 3 || count > MM_CLIP_MAX - MM_CLIP_SIDES) return 0;
    min_x = max_x = in[0].x;
    min_y = max_y = in[0].y;
    for (int i = 0; i < count; i++) {
        const float dx = in[i].x - f->cx, dy = in[i].y - f->cy;
        if (!isfinite(in[i].x) || !isfinite(in[i].y)) return 0;
        if (in[i].x < min_x) min_x = in[i].x;
        if (in[i].x > max_x) max_x = in[i].x;
        if (in[i].y < min_y) min_y = in[i].y;
        if (in[i].y > max_y) max_y = in[i].y;
        if (dx * dx + dy * dy > apothem * apothem) inside = 0;
        a[i] = in[i];
    }
    if (max_x <= f->cx - f->radius || min_x >= f->cx + f->radius || max_y <= f->cy - f->radius ||
        min_y >= f->cy + f->radius)
        return 0;
    if (inside) {
        memcpy(out, a, (size_t)count * sizeof *out);
        return count;
    }
    prepare_normals();
    for (int e = 0; e < MM_CLIP_SIDES && n > 0; e++) {
        const float nx = s_normals[e].nx, ny = s_normals[e].ny;
        int kept = 0;
        for (int i = 0; i < n; i++) {
            const minimap_point_t p = src[i], q = src[(i + 1) % n];
            const float dp = nx * (p.x - f->cx) + ny * (p.y - f->cy) - apothem;
            const float dq = nx * (q.x - f->cx) + ny * (q.y - f->cy) - apothem;
            if (dp <= 0.0f && kept < MM_CLIP_MAX) dst[kept++] = p;
            if ((dp <= 0.0f) != (dq <= 0.0f) && kept < MM_CLIP_MAX) {
                const float t = dp / (dp - dq);
                dst[kept].x = p.x + (q.x - p.x) * t;
                dst[kept].y = p.y + (q.y - p.y) * t;
                kept++;
            }
        }
        { minimap_point_t* t = src; src = dst; dst = t; }
        n = kept;
    }
    if (n < 3) return 0;
    memcpy(out, src, (size_t)n * sizeof *out);
    return n;
}

int minimap_clip_rect(const minimap_frame_t* f, float x0, float y0, float x1, float y1, minimap_point_t out[MM_CLIP_MAX]) {
    const minimap_point_t corners[4] = { { x0, y0 }, { x1, y0 }, { x1, y1 }, { x0, y1 } };
    return minimap_clip_polygon(f, corners, 4, out);
}

void minimap_heading_dir(float heading_deg, float* dx, float* dy) {
    const float rad = heading_deg * 0.0174532925f;
    *dx = sinf(rad);
    *dy = -cosf(rad);
}

void minimap_arrow(float cx, float cy, float dx, float dy, float k, minimap_point_t out[3]) {
    out[0] = (minimap_point_t){ cx + dx * k, cy + dy * k };
    out[1] = (minimap_point_t){ cx - dx * k * 0.5f - dy * k * 0.5f, cy - dy * k * 0.5f + dx * k * 0.5f };
    out[2] = (minimap_point_t){ cx - dx * k * 0.5f + dy * k * 0.5f, cy - dy * k * 0.5f - dx * k * 0.5f };
}

void minimap_waypoint(const minimap_frame_t* f, float x, float y, minimap_marker_t* out) {
    float sx, sy, dx, dy, d, anchor = f->radius * MM_EDGE_ANCHOR, clear = f->radius * MM_WAYPOINT_CLEAR, at;
    minimap_to_screen(f, x, y, &sx, &sy);
    dx = sx - f->cx;
    dy = sy - f->cy;
    d = sqrtf(dx * dx + dy * dy);
    if (d > 1e-3f) {
        dx /= d;
        dy /= d;
    } else {
        dx = 0.0f;
        dy = -1.0f;
        d = 0.0f;
    }
    out->inside = d <= anchor;
    out->icon = out->inside ? MM_ICON_DIAMOND : MM_ICON_ARROW;
    at = d > anchor ? anchor : d < clear ? clear : d;
    out->x = f->cx + dx * at;
    out->y = f->cy + dy * at;
    out->dir_x = dx;
    out->dir_y = dy;
}

int minimap_clip_segment(const minimap_frame_t* f, float inset, minimap_point_t* a, minimap_point_t* b) {
    const float r = f->radius * inset, ax = a->x - f->cx, ay = a->y - f->cy, dx = b->x - a->x, dy = b->y - a->y;
    const float qa = dx * dx + dy * dy, qb = 2.0f * (ax * dx + ay * dy), qc = ax * ax + ay * ay - r * r;
    float t0 = 0.0f, t1 = 1.0f;
    if (!(r > 0.0f) || !isfinite(qa) || !isfinite(qc)) return 0;
    if (qa < 1e-12f) return qc <= 0.0f;
    {
        const float disc = qb * qb - 4.0f * qa * qc;
        if (disc < 0.0f) return 0;
        const float root = sqrtf(disc), enter = (-qb - root) / (2.0f * qa), leave = (-qb + root) / (2.0f * qa);
        if (enter > t0) t0 = enter;
        if (leave < t1) t1 = leave;
    }
    if (t0 >= t1) return 0;
    {
        const minimap_point_t from = *a;
        a->x = from.x + dx * t0;
        a->y = from.y + dy * t0;
        b->x = from.x + dx * t1;
        b->y = from.y + dy * t1;
    }
    return 1;
}

void minimap_player_shape(float cx, float cy, float dx, float dy, float k, minimap_point_t out[4]) {
    static const float local[4][2] = { { 1.0f, 0.0f }, { -0.78f, -0.72f }, { -0.38f, 0.0f }, { -0.78f, 0.72f } };
    /* area centroid of the tip-wing-notch and tip-notch-wing triangles, so the arrow pivots on the player */
    const float centroid = ((local[0][0] + local[1][0] + local[2][0]) + (local[0][0] + local[2][0] + local[3][0])) / 6.0f;
    for (int i = 0; i < 4; i++) {
        const float fwd = (local[i][0] - centroid) * k, side = local[i][1] * k;
        out[i].x = cx + dx * fwd - dy * side;
        out[i].y = cy + dy * fwd + dx * side;
    }
}

void minimap_north(const minimap_frame_t* f, float* sx, float* sy) {
    const float reach = f->radius * MM_NORTH_ANCHOR / f->scale;
    minimap_to_screen(f, f->player_x, f->player_y + reach, sx, sy);
}

int minimap_visible_cells(const minimap_frame_t* f, int width, int height, int* x0, int* y0, int* x1, int* y1) {
    float half;
    if (!(f->radius > 0.0f) || !(f->scale > 0.0f) || width <= 0 || height <= 0) return 0;
    half = f->radius / f->scale;
    *x0 = (int)floorf(f->player_x - half);
    *x1 = (int)floorf(f->player_x + half);
    *y0 = (int)floorf(-(f->player_y + half));
    *y1 = (int)floorf(-(f->player_y - half));
    if (*x0 < 0) *x0 = 0;
    if (*y0 < 0) *y0 = 0;
    if (*x1 > width - 1) *x1 = width - 1;
    if (*y1 > height - 1) *y1 = height - 1;
    return *x0 <= *x1 && *y0 <= *y1;
}

static int world_polygon(const minimap_frame_t* f, const float wx[4], const float wy[4], minimap_point_t out[MM_CLIP_MAX]) {
    minimap_point_t corners[4];
    for (int i = 0; i < 4; i++) minimap_to_screen(f, wx[i], wy[i], &corners[i].x, &corners[i].y);
    return minimap_clip_polygon(f, corners, 4, out);
}

int minimap_cell_polygon(const minimap_frame_t* f, int x, int y, minimap_point_t out[MM_CLIP_MAX]) {
    const float left = (float)x, right = left + 1.0f, top = -(float)y, bottom = top - 1.0f;
    const float wx[4] = { left, right, right, left }, wy[4] = { top, top, bottom, bottom };
    return world_polygon(f, wx, wy, out);
}

int minimap_edge_polygon(const minimap_frame_t* f, int x, int y, int direction, float from, float to, float thickness,
                         minimap_point_t out[MM_CLIP_MAX]) {
    const float left = (float)x, top = -(float)y, half = thickness * 0.5f;
    float ax, ay, bx, by, nx, ny;
    switch (direction) {
    case NAV_NORTH: ax = left, ay = top, bx = left + 1.0f, by = top, nx = 0.0f, ny = 1.0f; break;
    case NAV_SOUTH: ax = left, ay = top - 1.0f, bx = left + 1.0f, by = top - 1.0f, nx = 0.0f, ny = 1.0f; break;
    case NAV_WEST: ax = left, ay = top, bx = left, by = top - 1.0f, nx = 1.0f, ny = 0.0f; break;
    case NAV_EAST: ax = left + 1.0f, ay = top, bx = left + 1.0f, by = top - 1.0f, nx = 1.0f, ny = 0.0f; break;
    default: return 0;
    }
    {
        const float sx = ax + (bx - ax) * from, sy = ay + (by - ay) * from;
        const float ex = ax + (bx - ax) * to, ey = ay + (by - ay) * to;
        const float wx[4] = { sx - nx * half, ex - nx * half, ex + nx * half, sx + nx * half };
        const float wy[4] = { sy - ny * half, ey - ny * half, ey + ny * half, sy + ny * half };
        return world_polygon(f, wx, wy, out);
    }
}

float minimap_thickness(const minimap_frame_t* f, float k, float min_px) {
    if (!(f->scale > 0.0f)) return k;
    return k * f->scale < min_px ? min_px / f->scale : k;
}

minimap_cell_look_t minimap_cell_look(const nav_snapshot_t* s, int x, int y, int reveal) {
    const nav_cell_t* c = nav_cell(s, x, y);
    if (!c || (c->flags & NAV_CELL_VOID)) return MM_CELL_HIDDEN;
    /* The game marks a cell only once the player leaves it. */
    if ((c->flags & NAV_CELL_VISITED) || (s->valid && x == s->x && y == s->y)) return MM_CELL_EXPLORED;
    return reveal && nav_cell_open(*c) ? MM_CELL_UNEXPLORED : MM_CELL_HIDDEN;
}

int minimap_item_marker(const minimap_frame_t* f, const nav_snapshot_t* s, int x, int y, minimap_point_t* at, float* radius) {
    const nav_cell_t* c = nav_cell(s, x, y);
    float wx, wy;
    if (!c || (c->flags & NAV_CELL_VOID)) return 0;
    minimap_cell_centre(x, y, &wx, &wy);
    minimap_to_screen(f, wx, wy, &at->x, &at->y);
    minimap_point_t b = *at;
    if (!minimap_clip_segment(f, MM_ROUTE_INSET, at, &b)) return 0;
    *radius = f->scale * MM_ITEM_K > MM_ITEM_MIN_PX ? f->scale * MM_ITEM_K : MM_ITEM_MIN_PX;
    return 1;
}

int minimap_cell_shown(const nav_snapshot_t* s, int x, int y, int reveal) {
    return minimap_cell_look(s, x, y, reveal) != MM_CELL_HIDDEN;
}

nav_edge_t minimap_side(const nav_snapshot_t* s, int x, int y, int direction, int reveal) {
    const nav_cell_t* c = nav_cell(s, x, y);
    if (!c || !minimap_cell_shown(s, x, y, reveal)) return NAV_EDGE_OPEN;
    return nav_edge(c->walls, direction);
}
