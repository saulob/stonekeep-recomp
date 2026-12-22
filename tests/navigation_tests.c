/* The compass, the minimap and the navigation source, headless: Trespasser's compass and minimap checks that apply to
 * Stonekeep, the four directions and the turn animation, the cell grid read from a fake guest memory, fog of war, Reveal Full
 * Map and the visibility policy. With STONEKEEP_SCENE_CAPTURES the real Alt+F8 captures are read too. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "compass_policy.h"
#include "minimap.h"
#include "navigation.h"
#include "nav_dump.h"
#include "settings_menu.h"

static int g_checks, g_failures;

#define CHECK(cond, ...)                                                                                                \
    do {                                                                                                                \
        g_checks++;                                                                                                     \
        if (!(cond)) {                                                                                                  \
            g_failures++;                                                                                               \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                 \
            printf(__VA_ARGS__);                                                                                        \
            printf("\n");                                                                                               \
        }                                                                                                               \
    } while (0)

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define CX 200.0f
#define CY 800.0f
#define RADIUS 135.0f

static int near(float a, float b, float eps) { return fabsf(a - b) <= eps; }

static void frame_at(minimap_frame_t* f, float px, float py, float zoom) { minimap_frame(f, CX, CY, RADIUS, px, py, zoom); }

/* ---- Trespasser's compass checks */

static void test_wrap_and_ticks(void) {
    cp_layout_t l;
    cp_tick_t ticks[CP_TICKS_MAX];
    float last_x = -1.0f, worst = 0.0f;
    int found_all = 1;
    cp_layout(1920.0f, 1080.0f, &l);
    for (float h = 350.0f; h <= 370.0f; h += 0.1f) {
        float heading = cp_wrap360(h), x = -1.0f;
        int n = cp_ticks(heading, ticks, CP_TICKS_MAX), side;
        for (int i = 0; i < n; i++)
            if (ticks[i].name && !strcmp(ticks[i].name, "N")) x = cp_strip_x(&l, ticks[i].relative, &side);
        if (x < 0.0f) found_all = 0;
        if (last_x >= 0.0f && x >= 0.0f && fabsf(x - last_x) > worst) worst = fabsf(x - last_x);
        last_x = x;
    }
    CHECK(found_all && worst < 1.0f, "N slides smoothly through 359 -> 0 (largest step %.3f px per 0.1 deg)", worst);
    {
        int n = cp_ticks(0.0f, ticks, CP_TICKS_MAX), names = 0, cardinals = 0, inside = 1;
        for (int i = 0; i < n; i++) {
            names += ticks[i].name != NULL;
            cardinals += ticks[i].cardinal;
            inside &= fabsf(ticks[i].relative) <= CP_HALF_SPAN_DEG;
        }
        CHECK(n == 13 && names == 5 && cardinals == 3 && inside,
              "facing north: ticks every 15 deg over +-100, W NW N NE E named (%d ticks, %d names)", n, names);
    }
    {
        int n = cp_ticks(359.5f, ticks, CP_TICKS_MAX), n_ok = 0;
        for (int i = 0; i < n; i++)
            if (ticks[i].name && !strcmp(ticks[i].name, "N")) n_ok = near(ticks[i].relative, 0.5f, 1e-3f);
        CHECK(n_ok, "at 359.5, N is half a degree to the right");
    }
    {
        static const char* const names[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
        for (int i = 0; i < 8; i++)
            CHECK(cp_direction_name(i * 45) && !strcmp(cp_direction_name(i * 45), names[i]), "%d deg is %s", i * 45, names[i]);
        CHECK(!cp_direction_name(30) && !strcmp(cp_direction_name(-90), "W") && !strcmp(cp_direction_name(405), "NE"),
              "only multiples of 45 are named, wrapped");
        CHECK(near(cp_wrap180(190.0f), -170.0f, 1e-4f) && near(cp_wrap180(-180.0f), 180.0f, 1e-4f) &&
                  near(cp_wrap360(-10.0f), 350.0f, 1e-4f) && near(cp_relative(10.0f, 350.0f), 20.0f, 1e-4f),
              "wraps");
        CHECK(near(cp_edge_fade(0.0f), 1.0f, 1e-6f) && near(cp_edge_fade(CP_HALF_SPAN_DEG), 0.0f, 1e-6f) &&
                  cp_edge_fade(85.0f) < 1.0f && cp_edge_fade(85.0f) > 0.0f,
              "the strip fades out towards its ends");
    }
}

static void test_layout(void) {
    static const struct {
        const char* name;
        float w, h;
    } shapes[] = { { "4:3", 1440.0f, 1080.0f },  { "16:9", 1920.0f, 1080.0f }, { "16:10", 1728.0f, 1080.0f },
                   { "21:9", 2520.0f, 1080.0f }, { "4:3 small", 640.0f, 480.0f }, { "4:3 4K", 2880.0f, 2160.0f },
                   { "16:9 4K", 3840.0f, 2160.0f } };
    for (int i = 0; i < COUNT(shapes); i++) {
        cp_layout_t l;
        float width;
        cp_layout(shapes[i].w, shapes[i].h, &l);
        width = l.right - l.left;
        CHECK(near(l.centre, shapes[i].w * 0.5f, 1e-3f) && near(l.centre - l.left, l.right - l.centre, 1e-3f),
              "%s: centred on the picture", shapes[i].name);
        CHECK(l.left > 0.0f && l.right < shapes[i].w && l.top > 0.0f && l.top + l.height < shapes[i].h * 0.1f,
              "%s: inside the top of the picture", shapes[i].name);
        CHECK(width <= 0.44f * shapes[i].w + 1e-3f && width <= 0.55f * shapes[i].h + 1e-3f, "%s: short (%.0f px of %.0f)",
              shapes[i].name, width, shapes[i].w);
        CHECK(l.height > 0.0f && l.label_px >= 11.0f && l.small_px >= 10.0f && l.line_px >= 1.0f && cp_outline_px(&l) >= 1.0f,
              "%s: sizes", shapes[i].name);
    }
    {
        /* Letterbox: a 4:3 picture in a 16:9 window; the strip belongs to the picture, not to the bars. */
        cp_layout_t in, alone;
        cp_layout_in(240.0f, 0.0f, 1440.0f, 1080.0f, &in);
        cp_layout(1440.0f, 1080.0f, &alone);
        CHECK(near(in.centre, 960.0f, 1e-3f) && in.left >= 240.0f && in.right <= 1680.0f && near(in.top, alone.top, 1e-3f),
              "letterboxed: centred on the picture between the bars");
        cp_layout_in(0.0f, 60.0f, 1920.0f, 960.0f, &in);
        CHECK(in.top >= 60.0f, "a picture below a bar: the strip starts inside it");
    }
}

/* ---- Trespasser's minimap checks */

static void test_player_centred(void) {
    const float spots[][2] = { { 0.0f, 0.0f }, { 3.5f, -16.5f }, { 27.5f, -0.5f }, { 53.5f, -53.5f } };
    for (int i = 0; i < COUNT(spots); i++) {
        minimap_frame_t f;
        float sx, sy;
        frame_at(&f, spots[i][0], spots[i][1], MM_ZOOM);
        minimap_to_screen(&f, spots[i][0], spots[i][1], &sx, &sy);
        CHECK(sx == CX && sy == CY, "the player is exactly at the minimap centre wherever it stands (%g, %g)", spots[i][0],
              spots[i][1]);
    }
}

static void test_map_moves_under_player(void) {
    minimap_frame_t f0, f;
    float x0, y0, x1, y1, px, py;
    minimap_cell_centre(10, 10, &px, &py);
    frame_at(&f0, px, py, MM_ZOOM);
    minimap_to_screen(&f0, px + 2.0f, py + 1.0f, &x0, &y0);
    frame_at(&f, px + 1.0f, py, MM_ZOOM);
    minimap_to_screen(&f, px + 2.0f, py + 1.0f, &x1, &y1);
    CHECK(x1 < x0 && near(y1, y0, 1e-3f) && near(x0 - x1, f0.scale, 1e-3f), "a step east moves the map one cell left");
    frame_at(&f, px, py + 1.0f, MM_ZOOM);
    minimap_to_screen(&f, px + 2.0f, py + 1.0f, &x1, &y1);
    CHECK(y1 > y0 && near(x1, x0, 1e-3f), "a step north moves the map down");
}

static void test_heading_dir_and_shape(void) {
    float dx, dy;
    const float k = RADIUS * MM_PLAYER_K;
    minimap_heading_dir(0.0f, &dx, &dy);
    CHECK(near(dx, 0.0f, 1e-5f) && near(dy, -1.0f, 1e-5f), "heading 0 points north (up)");
    minimap_heading_dir(90.0f, &dx, &dy);
    CHECK(near(dx, 1.0f, 1e-5f) && near(dy, 0.0f, 1e-5f), "heading 90 points east (right)");
    minimap_heading_dir(180.0f, &dx, &dy);
    CHECK(near(dx, 0.0f, 1e-5f) && near(dy, 1.0f, 1e-5f), "heading 180 points south (down)");
    minimap_heading_dir(270.0f, &dx, &dy);
    CHECK(near(dx, -1.0f, 1e-5f) && near(dy, 0.0f, 1e-5f), "heading 270 points west (left)");
    for (float heading = 0.0f; heading < 360.0f; heading += 23.0f) {
        minimap_point_t a[4];
        float area = 0.0f, mx = 0.0f, my = 0.0f;
        minimap_heading_dir(heading, &dx, &dy);
        minimap_player_shape(CX, CY, dx, dy, k, a);
        for (int tri = 0; tri < 2; tri++) {
            const minimap_point_t p0 = a[0], p1 = tri ? a[2] : a[1], p2 = tri ? a[3] : a[2];
            const float cross = (p1.x - p0.x) * (p2.y - p0.y) - (p1.y - p0.y) * (p2.x - p0.x);
            area += cross * 0.5f;
            mx += cross * 0.5f * (p0.x + p1.x + p2.x) / 3.0f;
            my += cross * 0.5f * (p0.y + p1.y + p2.y) / 3.0f;
        }
        CHECK(fabsf(area) > 1.0f && near(mx / area, CX, 1e-2f) && near(my / area, CY, 1e-2f),
              "heading %g: the arrow pivots on the player", heading);
        CHECK(((a[0].x - CX) * dx + (a[0].y - CY) * dy) > 0.0f, "heading %g: the tip faces the heading", heading);
    }
}

/* Player-up: heading h faces world (sin h, cos h) (north +y, headings clockwise); that direction is drawn up. */
static void test_player_up(void) {
    static const struct {
        float heading;
        float n_dx, n_dy;
    } turns[] = { { 0.0f, 0.0f, -1.0f }, { 90.0f, -1.0f, 0.0f }, { 180.0f, 0.0f, 1.0f }, { 270.0f, 1.0f, 0.0f } };
    const float px = 3.5f, py = -16.5f, d = 2.0f;
    for (int i = 0; i < COUNT(turns); i++) {
        const float h = turns[i].heading, rad = h * 0.017453292f;
        const float fx = sinf(rad), fy = cosf(rad), rx = cosf(rad), ry = -sinf(rad);
        const struct {
            const char* what;
            float wx, wy, sdx, sdy;
        } marks[] = { { "ahead", px + fx * d, py + fy * d, 0.0f, -1.0f }, { "behind", px - fx * d, py - fy * d, 0.0f, 1.0f },
                      { "right", px + rx * d, py + ry * d, 1.0f, 0.0f },  { "left", px - rx * d, py - ry * d, -1.0f, 0.0f },
                      { "north", px, py + d, turns[i].n_dx, turns[i].n_dy },
                      { "east", px + d, py, -turns[i].n_dy, turns[i].n_dx } };
        minimap_frame_t f;
        float sx, sy, nx, ny;
        frame_at(&f, px, py, MM_ZOOM);
        minimap_face(&f, h);
        for (int m = 0; m < COUNT(marks); m++) {
            minimap_to_screen(&f, marks[m].wx, marks[m].wy, &sx, &sy);
            CHECK(near(sx - CX, marks[m].sdx * d * f.scale, 1e-2f) && near(sy - CY, marks[m].sdy * d * f.scale, 1e-2f),
                  "heading %g: a cell %s of the player is drawn in place", h, marks[m].what);
        }
        minimap_north(&f, &nx, &ny);
        CHECK(near((nx - CX) / (RADIUS * MM_NORTH_ANCHOR), turns[i].n_dx, 1e-3f) &&
                  near((ny - CY) / (RADIUS * MM_NORTH_ANCHOR), turns[i].n_dy, 1e-3f),
              "heading %g: the north mark sits on the rim towards north", h);
    }
    {
        minimap_frame_t a;
        frame_at(&a, 0.0f, 0.0f, MM_ZOOM);
        minimap_face(&a, NAN);
        CHECK(a.up_x == 0.0f && a.up_y == 1.0f, "a heading that is not finite leaves the map north-up");
    }
}

static void test_clipping(void) {
    minimap_frame_t f;
    minimap_point_t pts[MM_CLIP_MAX];
    int n;
    frame_at(&f, 0.0f, 0.0f, MM_ZOOM);
    CHECK(minimap_clip_rect(&f, CX + RADIUS, CY - 10.0f, CX + RADIUS + 50.0f, CY + 10.0f, pts) == 0, "a rect outside is dropped");
    CHECK(minimap_clip_rect(&f, CX - 5.0f, CY - 5.0f, CX + 5.0f, CY + 5.0f, pts) == 4, "a rect inside is untouched");
    n = minimap_clip_rect(&f, CX - 1000.0f, CY - 1000.0f, CX + 1000.0f, CY + 1000.0f, pts);
    CHECK(n >= MM_CLIP_SIDES - 2 && n <= MM_CLIP_MAX, "a rect covering the minimap becomes the circle (%d)", n);
    for (int i = 0; i < n; i++) {
        const float d = hypotf(pts[i].x - CX, pts[i].y - CY);
        CHECK(d <= RADIUS + 1e-2f && d >= RADIUS * 0.999f, "clip vertex %d lies on the circle (%.3f)", i, d);
    }
    n = minimap_clip_rect(&f, CX + RADIUS * 0.6f, CY - RADIUS * 0.9f, CX + RADIUS * 1.5f, CY - RADIUS * 0.2f, pts);
    CHECK(n >= 3, "a rect straddling the edge is clipped, not dropped");
    for (int k = 0; k < n; k++) CHECK(hypotf(pts[k].x - CX, pts[k].y - CY) <= RADIUS + 1e-2f, "a clipped vertex is inside");
}

static void test_place(void) {
    static const struct {
        float w, h, lo, hi;
    } sizes[] = { { 1440, 1080, 250, 300 }, { 1920, 1440, 330, 400 }, { 2880, 2160, 480, 560 } };
    for (int i = 0; i < COUNT(sizes); i++) {
        minimap_rect_t pic = { 0.0f, 0.0f, sizes[i].w, sizes[i].h };
        minimap_frame_t f;
        float d, margin;
        CHECK(minimap_place(&pic, 0.0f, 0.0f, MM_ZOOM, &f), "%gp has a minimap", sizes[i].h);
        d = f.radius * 2.0f;
        margin = f.cx - f.radius;
        CHECK(d >= sizes[i].lo && d <= sizes[i].hi, "%gp diameter %.0f", sizes[i].h, d);
        CHECK(margin >= sizes[i].h * 0.02f && margin <= sizes[i].h * 0.025f && near(sizes[i].h - (f.cy + f.radius), margin, 1e-2f),
              "%gp margins", sizes[i].h);
        CHECK(f.cx < sizes[i].w * 0.5f && f.cy > sizes[i].h * 0.5f, "%gp: bottom-left", sizes[i].h);
    }
    {
        minimap_rect_t pic = { 240.0f, 0.0f, 1440.0f, 1080.0f };
        minimap_frame_t f;
        CHECK(minimap_place(&pic, 0.0f, 0.0f, MM_ZOOM, &f) && f.cx - f.radius >= pic.x && f.cy + f.radius <= pic.y + pic.h &&
                  f.cx - f.radius < pic.x + pic.h * 0.03f,
              "letterboxed: the minimap hugs the picture's bottom-left, not the window's");
        pic = (minimap_rect_t){ 0.0f, 0.0f, 320.0f, 200.0f };
        CHECK(!minimap_place(&pic, 0.0f, 0.0f, MM_ZOOM, &f), "a 320x200 window has no room for it");
        CHECK(!minimap_place(NULL, 0.0f, 0.0f, MM_ZOOM, &f), "no picture: no minimap");
    }
}

/* ---- Stonekeep: directions, turns, cells */

static void test_directions(void) {
    CHECK(cp_direction_heading(NAV_NORTH) == 0 && cp_direction_heading(NAV_EAST) == 90 &&
              cp_direction_heading(NAV_SOUTH) == 180 && cp_direction_heading(NAV_WEST) == 270,
          "N 0, E 90, S 180, W 270");
    CHECK(cp_direction_heading(1) == 270 && cp_direction_heading(3) == 90,
          "the game's 1 is west and 3 east: never the enumeration as an angle");
    CHECK(cp_direction_heading(-1) < 0 && cp_direction_heading(4) < 0, "anything else has no heading");
    for (int d = 0; d < 4; d++) {
        int turning = 1;
        CHECK(near(cp_turn_heading(d, 0, 0, &turning), (float)cp_direction_heading(d), 1e-6f) && !turning,
              "at rest: the direction %d", d);
        CHECK(near(cp_turn_heading(d, 2, 0, &turning), (float)cp_direction_heading(d), 1e-6f) && !turning,
              "the turn word keeps its last value after a turn: phase 0 is at rest");
        CHECK(near(cp_turn_heading(d, 2, 8, &turning), (float)cp_direction_heading(d), 1e-6f) && !turning,
              "a phase the turn never stores is ignored");
        CHECK(near(cp_turn_heading(d, 5, 3, &turning), (float)cp_direction_heading(d), 1e-6f) && !turning,
              "an unknown turn word is ignored");
    }
}

/* 0x472899: delta 2 shows frames 0..6 (phase 1..7) then adds 1 to the direction (north -> west: a left turn); delta -2
 * shows frames 6..0 (phase 7..1) then subtracts 1 (north -> east). */
static void test_turns(void) {
    for (int d = 0; d < 4; d++) {
        float last = (float)cp_direction_heading(d), worst = 0.0f;
        int monotonic = 1, turning;
        for (int phase = 1; phase <= 7; phase++) {
            const float h = cp_turn_heading(d, 2, phase, &turning), step = cp_relative(h, last);
            monotonic &= turning && step < 0.0f && step > -12.0f;
            if (fabsf(step) > worst) worst = fabsf(step);
            last = h;
        }
        CHECK(monotonic, "turning left from %d: the heading only decreases, an eighth at a time", d);
        CHECK(near(cp_relative((float)cp_direction_heading((d + 1) % 4), last), -11.25f, 1e-3f),
              "turning left from %d: the last frame is an eighth short of the new direction, which comes with it", d);
        last = (float)cp_direction_heading(d);
        monotonic = 1;
        for (int phase = 7; phase >= 1; phase--) {
            const float h = cp_turn_heading(d, -2, phase, &turning), step = cp_relative(h, last);
            monotonic &= turning && step > 0.0f && step < 12.0f;
            last = h;
        }
        CHECK(monotonic, "turning right from %d: the heading only increases", d);
        CHECK(near(cp_relative((float)cp_direction_heading((d + 3) % 4), last), 11.25f, 1e-3f),
              "turning right from %d ends an eighth short of the new direction", d);
    }
    {
        int turning;
        const float a = cp_turn_heading(NAV_NORTH, 2, 1, &turning), b = cp_turn_heading(NAV_NORTH, -2, 7, &turning);
        CHECK(near(a, 348.75f, 1e-3f) && near(b, 11.25f, 1e-3f), "from north both ways cross 359 / 0 (%g, %g)", a, b);
        CHECK(near(cp_turn_heading(NAV_EAST, -2, 1, &turning), 168.75f, 1e-3f), "east turning right nears south");
    }
}

static void test_cells_on_the_minimap(void) {
    minimap_frame_t f;
    float px, py, sx, sy, ex, ey;
    minimap_cell_centre(3, 16, &px, &py);
    CHECK(near(px, 3.5f, 1e-6f) && near(py, -16.5f, 1e-6f), "world x = x, world y = -y");
    frame_at(&f, px, py, MM_ZOOM);
    minimap_face(&f, 0.0f);
    minimap_cell_centre(3, 15, &ex, &ey);
    minimap_to_screen(&f, ex, ey, &sx, &sy);
    CHECK(near(sx, CX, 1e-3f) && sy < CY, "facing north, the cell at y - 1 is above the player");
    minimap_cell_centre(4, 16, &ex, &ey);
    minimap_to_screen(&f, ex, ey, &sx, &sy);
    CHECK(sx > CX && near(sy, CY, 1e-3f), "facing north, x + 1 (east) is to the right");
    minimap_face(&f, (float)cp_direction_heading(NAV_SOUTH));
    minimap_cell_centre(3, 17, &ex, &ey);
    minimap_to_screen(&f, ex, ey, &sx, &sy);
    CHECK(near(sx, CX, 1e-3f) && sy < CY, "facing south (the new game), the cell at y + 1 is ahead");
    minimap_cell_centre(4, 16, &ex, &ey);
    minimap_to_screen(&f, ex, ey, &sx, &sy);
    CHECK(sx < CX, "facing south, east is on the left");
    minimap_face(&f, (float)cp_direction_heading(NAV_WEST));
    minimap_cell_centre(2, 16, &ex, &ey);
    minimap_to_screen(&f, ex, ey, &sx, &sy);
    CHECK(sy < CY && near(sx, CX, 1e-3f), "facing west (1), x - 1 is ahead");
    minimap_face(&f, (float)cp_direction_heading(NAV_EAST));
    minimap_cell_centre(4, 16, &ex, &ey);
    minimap_to_screen(&f, ex, ey, &sx, &sy);
    CHECK(sy < CY && near(sx, CX, 1e-3f), "facing east (3), x + 1 is ahead");

    /* Each side's strip lies on that side of the cell, as seen on a north-up map. */
    minimap_face(&f, 0.0f);
    {
        static const struct {
            int d;
            float sdx, sdy;
        } sides[] = { { NAV_NORTH, 0.0f, -1.0f }, { NAV_WEST, -1.0f, 0.0f }, { NAV_SOUTH, 0.0f, 1.0f }, { NAV_EAST, 1.0f, 0.0f } };
        for (int i = 0; i < COUNT(sides); i++) {
            minimap_point_t pts[MM_CLIP_MAX];
            const int n = minimap_edge_polygon(&f, 3, 16, sides[i].d, 0.0f, 1.0f, 0.1f, pts);
            float mx = 0.0f, my = 0.0f;
            for (int k = 0; k < n; k++) {
                mx += pts[k].x / (float)n;
                my += pts[k].y / (float)n;
            }
            CHECK(n == 4 && near(mx - CX, sides[i].sdx * f.scale * 0.5f, 1e-2f) && near(my - CY, sides[i].sdy * f.scale * 0.5f, 1e-2f),
                  "side %d is drawn on its own edge of the cell", sides[i].d);
        }
        {
            minimap_point_t pts[MM_CLIP_MAX];
            CHECK(minimap_edge_polygon(&f, 3, 16, 4, 0.0f, 1.0f, 0.1f, pts) == 0, "there is no fifth side");
            CHECK(minimap_cell_polygon(&f, 3, 16, pts) == 4, "the player's cell floor is inside the circle");
            CHECK(minimap_cell_polygon(&f, 40, 16, pts) == 0, "a cell far away is not drawn");
        }
    }
    {
        int x0, y0, x1, y1;
        CHECK(minimap_visible_cells(&f, 29, 26, &x0, &y0, &x1, &y1) && x0 <= 3 && x1 >= 3 && y0 <= 16 && y1 >= 16 &&
                  x1 - x0 <= (int)MM_VIEW_CELLS + 2 && y1 - y0 <= (int)MM_VIEW_CELLS + 2,
              "only the cells around the player are visited (%d..%d, %d..%d)", x0, x1, y0, y1);
        CHECK(!minimap_visible_cells(&f, 0, 26, &x0, &y0, &x1, &y1), "an empty grid has none");
        CHECK(minimap_thickness(&f, MM_WALL_K, MM_WALL_MIN_PX) * f.scale >= MM_WALL_MIN_PX - 1e-4f, "walls stay visible");
    }
}

static void test_edges(void) {
    static const uint8_t wall_bit[4] = { 0x08, 0x02, 0x04, 0x01 };
    for (int d = 0; d < 4; d++) {
        const uint8_t wall = wall_bit[d], door = (uint8_t)(wall_bit[d] << 4);
        CHECK(nav_edge(0, d) == NAV_EDGE_OPEN, "side %d: nothing is open", d);
        CHECK(nav_edge(wall, d) == NAV_EDGE_WALL, "side %d: the low bit is a wall", d);
        CHECK(nav_edge((uint8_t)(wall | door), d) == NAV_EDGE_DOOR_CLOSED, "side %d: both bits are a closed door", d);
        CHECK(nav_edge(door, d) == NAV_EDGE_DOOR_OPEN, "side %d: an opened door clears only the low bit", d);
        CHECK(nav_edge((uint8_t)(0xFF & ~wall & ~door), d) == NAV_EDGE_OPEN, "side %d: other sides' bits do not leak", d);
    }
    CHECK(nav_edge(0xFF, 4) == NAV_EDGE_OPEN && nav_edge(0xFF, -1) == NAV_EDGE_OPEN, "no other sides");
    {
        nav_cell_t pillar = { .walls = 0x0F }, closet = { .walls = 0x8F }, room = { .walls = 0x03 }, rock = { .flags = NAV_CELL_VOID };
        CHECK(!nav_cell_open(pillar) && nav_cell_open(closet) && nav_cell_open(room) && !nav_cell_open(rock),
              "a cell shut on four sides is a pillar unless a door leads in; void is never open");
    }
}

/* ---- the navigation source over a fake guest memory */

#define GRID_VA 0x652AB0u

typedef struct {
    uint8_t* bytes; /* guest addresses [base, base + size) */
    uint32_t base, size;
    unsigned reads;
} fake_memory_t;

static const uint8_t* fake_map(void* user, uint32_t va, uint32_t size) {
    fake_memory_t* m = (fake_memory_t*)user;
    m->reads++;
    if (va < m->base || (uint64_t)va + size > (uint64_t)m->base + m->size) return NULL;
    return m->bytes + (va - m->base);
}

static fake_memory_t fake_new(void) {
    fake_memory_t m;
    m.base = 0x4E0000u;
    m.size = 0x700000u - m.base;
    m.bytes = (uint8_t*)calloc(m.size, 1);
    m.reads = 0;
    return m;
}

static void put16(fake_memory_t* m, uint32_t va, int v) {
    m->bytes[va - m->base] = (uint8_t)v;
    m->bytes[va - m->base + 1] = (uint8_t)((unsigned)v >> 8);
}

static void put32(fake_memory_t* m, uint32_t va, uint32_t v) {
    for (int i = 0; i < 4; i++) m->bytes[va - m->base + i] = (uint8_t)(v >> (8 * i));
}

static uint8_t* cell_at(fake_memory_t* m, uint32_t grid, int w, int x, int y) {
    return m->bytes + (grid - m->base) + (size_t)(y * w + x) * NAV_CELL_BYTES;
}

/* A 6 x 5 level: a corridor along y = 2 from x = 1 to 4 with a door on the east side of (2, 2), walls around it, the rest void. */
static void fake_level(fake_memory_t* m, uint32_t grid, int level) {
    const int w = 6, h = 5;
    put16(m, NAV_MAP_WIDTH_VA, w);
    put16(m, NAV_MAP_HEIGHT_VA, h);
    put16(m, NAV_PLAYER_LEVEL_VA, level);
    put32(m, NAV_GRID_POINTER_VA, grid);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t* c = cell_at(m, grid, w, x, y);
            memset(c, 0, NAV_CELL_BYTES);
            c[0] = NAV_CELL_VOID;
        }
    for (int x = 1; x <= 4; x++) {
        uint8_t* c = cell_at(m, grid, w, x, 2);
        c[0] = 0;
        c[2] = 0x08 | 0x04; /* north and south walls */
        if (x == 1) c[2] |= 0x02;
        if (x == 4) c[2] |= 0x01;
        c[3] = c[4] = c[5] = c[6] = (uint8_t)(int8_t)-100;
    }
    cell_at(m, grid, w, 2, 2)[2] |= 0x01 | 0x10; /* a closed door east */
    cell_at(m, grid, w, 3, 2)[2] |= 0x02 | 0x20; /* and its other side */
}

static void fake_player(fake_memory_t* m, int x, int y, int direction) {
    put16(m, NAV_PLAYER_X_VA, x);
    put16(m, NAV_PLAYER_Y_VA, y);
    put16(m, NAV_PLAYER_DIR_VA, direction);
}

static uint64_t checksum(const fake_memory_t* m) {
    uint64_t h = 1469598103934665603ull;
    for (uint32_t i = 0; i < m->size; i++) h = (h ^ m->bytes[i]) * 1099511628211ull;
    return h;
}

static int settle(nav_source_t* s, const nav_memory_t* mem) {
    nav_source_update(s, mem);
    return nav_source_update(s, mem);
}

static void test_source(void) {
    fake_memory_t m = fake_new();
    nav_memory_t mem = { fake_map, &m };
    nav_source_t s;
    nav_source_reset(&s);
    CHECK(!s.snap.valid, "nothing before the first retrace");
    CHECK(nav_source_update(&s, &mem) && !s.snap.valid && s.snap.reason == NAV_INVALID_SIZE, "no level loaded: invalid");

    fake_level(&m, GRID_VA, 15);
    fake_player(&m, 1, 2, NAV_SOUTH);
    cell_at(&m, GRID_VA, 6, 1, 2)[0] |= NAV_CELL_VISITED;
    const uint64_t before = checksum(&m);
    CHECK(nav_source_update(&s, &mem) && !s.snap.valid && s.snap.reason == NAV_INVALID_SETTLING,
          "a level appears: not used until it is seen twice");
    CHECK(nav_source_update(&s, &mem) && s.snap.valid, "seen twice: valid");
    CHECK(s.snap.level == 15 && s.snap.x == 1 && s.snap.y == 2 && s.snap.direction == NAV_SOUTH &&
              near(s.snap.heading, 180.0f, 1e-6f) && s.snap.width == 6 && s.snap.height == 5,
          "the pose and the size");
    CHECK(nav_cell(&s.snap, 2, 2)->walls == (0x0C | 0x11) && (nav_cell(&s.snap, 1, 2)->flags & NAV_CELL_VISITED) &&
              (nav_cell(&s.snap, 0, 0)->flags & NAV_CELL_VOID),
          "the cells' flags and walls");
    CHECK(!nav_cell(&s.snap, 6, 0) && !nav_cell(&s.snap, -1, 0) && !nav_cell(NULL, 0, 0), "outside the grid: none");
    const uint32_t map = s.snap.map_serial, cells = s.snap.cells_serial;
    CHECK(!nav_source_update(&s, &mem), "nothing changed: nothing to publish");
    unsigned scans = s.stats.scans;
    for (int i = 0; i < NAV_SCAN_INTERVAL * 3; i++) nav_source_update(&s, &mem);
    CHECK(s.stats.scans - scans <= 3, "standing still, the grid is scanned every %d retraces (%u)", NAV_SCAN_INTERVAL,
          s.stats.scans - scans);

    /* A step east: the new cell is marked, the snapshot follows at once. */
    fake_player(&m, 2, 2, NAV_EAST);
    cell_at(&m, GRID_VA, 6, 2, 2)[0] |= NAV_CELL_VISITED;
    CHECK(nav_source_update(&s, &mem) && s.snap.x == 2 && near(s.snap.heading, 90.0f, 1e-6f) &&
              (nav_cell(&s.snap, 2, 2)->flags & NAV_CELL_VISITED) && s.snap.cells_serial != cells && s.snap.map_serial == map,
          "a step: the pose and the newly visited cell, the same map");

    /* The door opens: only its low bits clear. */
    cell_at(&m, GRID_VA, 6, 2, 2)[2] &= (uint8_t)~0x01;
    cell_at(&m, GRID_VA, 6, 3, 2)[2] &= (uint8_t)~0x02;
    int seen = 0;
    for (int i = 0; i < NAV_SCAN_INTERVAL && !seen; i++) seen = nav_source_update(&s, &mem);
    CHECK(seen && nav_edge(nav_cell(&s.snap, 2, 2)->walls, NAV_EAST) == NAV_EDGE_DOOR_OPEN,
          "a door opened by a click shows within %d retraces", NAV_SCAN_INTERVAL);

    const uint32_t before_switch = s.snap.cells_serial;
    cell_at(&m, GRID_VA, 6, 2, 2)[3] = 25;
    seen = 0;
    for (int i = 0; i < NAV_SCAN_INTERVAL && !seen; i++) seen = nav_source_update(&s, &mem);
    CHECK(seen && nav_cell(&s.snap, 2, 2)->north_side == 25 && s.snap.cells_serial != before_switch && s.snap.map_serial == map,
          "a wall button update republishes the cells even with no new wall or lock");

    /* A turn to the left from east: frames in between, never past the turn. */
    put16(&m, NAV_TURN_DELTA_VA, 2);
    put16(&m, NAV_TURN_PHASE_VA, 4);
    CHECK(nav_source_update(&s, &mem) && s.snap.turning && near(s.snap.heading, 45.0f, 1e-3f) && s.snap.direction == NAV_EAST,
          "mid-turn: the frame on screen (%g)", s.snap.heading);
    put16(&m, NAV_PLAYER_DIR_VA, NAV_NORTH); /* stored before the phase is cleared */
    put16(&m, NAV_TURN_PHASE_VA, 7);
    CHECK(nav_source_update(&s, &mem) && !s.snap.turning && near(s.snap.heading, 0.0f, 1e-6f),
          "the direction changed while the phase is still set: the new direction, not a frame beyond it");
    put16(&m, NAV_TURN_PHASE_VA, 0);
    nav_source_update(&s, &mem);
    CHECK(!s.snap.turning && near(s.snap.heading, 0.0f, 1e-6f), "at rest after the turn (the turn word stays 2)");

    /* The game marks a cell when the player leaves it: the cell stood in is shown before that. */
    fake_player(&m, 3, 2, NAV_NORTH);
    CHECK(nav_source_update(&s, &mem) && s.snap.valid && s.snap.x == 3 && !(nav_cell(&s.snap, 3, 2)->flags & NAV_CELL_VISITED),
          "a cell not marked yet: valid");
    CHECK(minimap_cell_shown(&s.snap, 3, 2, 0) && minimap_side(&s.snap, 3, 2, NAV_WEST, 0) == NAV_EDGE_DOOR_OPEN &&
              !minimap_cell_shown(&s.snap, 4, 2, 0),
          "the player's own cell and its sides are shown, the next one is not");

    /* A position off the maze for a moment does not blink the HUD. */
    fake_player(&m, 3, 1, NAV_NORTH);
    nav_source_update(&s, &mem);
    CHECK(s.snap.valid && s.snap.x == 3 && s.snap.y == 2, "a void cell for a moment: the last pose is kept");
    for (int i = 0; i < NAV_HOLD_RETRACES + 1; i++) nav_source_update(&s, &mem);
    CHECK(!s.snap.valid && s.snap.reason == NAV_INVALID_VOID, "but not for long");
    fake_player(&m, 3, 2, NAV_NORTH);
    CHECK(nav_source_update(&s, &mem) && s.snap.valid && s.snap.y == 2, "back in the maze: valid again");

    /* A save of the same level is loaded: same grid, other cells. */
    cell_at(&m, GRID_VA, 6, 2, 2)[0] &= (uint8_t)~NAV_CELL_VISITED;
    cell_at(&m, GRID_VA, 6, 2, 2)[2] |= 0x01;
    fake_player(&m, 1, 2, NAV_WEST);
    for (int i = 0; i < 2; i++) nav_source_update(&s, &mem);
    CHECK(s.snap.valid && s.snap.x == 1 && !(nav_cell(&s.snap, 2, 2)->flags & NAV_CELL_VISITED) &&
              nav_edge(nav_cell(&s.snap, 2, 2)->walls, NAV_EAST) == NAV_EDGE_DOOR_CLOSED,
          "a loaded save: its own exploration and doors, nothing kept from the other");
    {
        const cp_scene_t loaded = { 1, 0, 0, 0, s.snap.valid, 0 };
        cp_configure(1, 1, 0);
        CHECK(cp_compass_allowed(&loaded) && cp_minimap_allowed(&loaded), "after the load both are back on their own");
        cp_configure(0, 0, 0);
    }

    /* Another floor: the old one is dropped at once, the new one used once it is seen twice. */
    fake_level(&m, GRID_VA + 0x1000, 2);
    fake_player(&m, 4, 2, NAV_NORTH);
    cell_at(&m, GRID_VA + 0x1000, 6, 4, 2)[0] |= NAV_CELL_VISITED;
    CHECK(nav_source_update(&s, &mem) && !s.snap.valid && s.snap.reason == NAV_INVALID_SETTLING, "a floor change invalidates");
    {
        const cp_scene_t loading = { 1, 0, 0, 0, s.snap.valid, 0 };
        cp_configure(1, 1, 0);
        CHECK(!cp_hud_allowed(&loading), "nothing is shown while the new floor settles");
        cp_configure(0, 0, 0);
    }
    CHECK(nav_source_update(&s, &mem) && s.snap.valid && s.snap.level == 2 && s.snap.map_serial != map &&
              !(nav_cell(&s.snap, 1, 2)->flags & NAV_CELL_VISITED),
          "the new floor with its own exploration");

    /* The floor word changes before the grid of a floor of the same size is written into the same buffer. */
    {
        const uint32_t settled = s.snap.map_serial, rewrites = s.stats.rewrites;
        for (int y = 0; y < 5; y++)
            for (int x = 0; x < 6; x++) {
                uint8_t* c = cell_at(&m, GRID_VA + 0x1000, 6, x, y);
                const int inside = x >= 1 && x <= 4 && y >= 1 && y <= 3;
                c[0] = inside ? 0 : NAV_CELL_VOID;
                c[2] = (uint8_t)(inside ? (y == 1 ? 0x08 : 0) | (y == 3 ? 0x04 : 0) | (x == 1 ? 0x02 : 0) | (x == 4 ? 0x01 : 0) : 0);
            }
        int seen = 0;
        for (int i = 0; i < NAV_SCAN_INTERVAL + 1 && !seen; i++) seen = nav_source_update(&s, &mem) && s.snap.map_serial != settled;
        CHECK(seen && s.snap.valid && s.snap.level == 2 && s.snap.rewritten && s.stats.rewrites == rewrites + 1 &&
                  nav_cell_open(*nav_cell(&s.snap, 2, 1)),
              "the grid rewritten in place: a new map of the same floor");
        const uint32_t rewritten = s.snap.map_serial;
        cell_at(&m, GRID_VA + 0x1000, 6, 2, 1)[2] |= 0x01;
        seen = 0;
        for (int i = 0; i < NAV_SCAN_INTERVAL + 1 && !seen; i++) seen = nav_source_update(&s, &mem);
        CHECK(seen && s.snap.map_serial == rewritten && s.stats.rewrites == rewrites + 1, "one wall more is no new map");
        fake_level(&m, GRID_VA + 0x1000, 2);
        fake_player(&m, 4, 2, NAV_NORTH);
        seen = 0;
        for (int i = 0; i < NAV_SCAN_INTERVAL + 1 && !seen; i++) seen = nav_source_update(&s, &mem) && s.snap.map_serial != rewritten;
        CHECK(seen && s.snap.valid, "and back");
    }

    /* Bad states: never read past the grid, never valid. */
    put32(&m, NAV_GRID_POINTER_VA, 0);
    CHECK(nav_source_update(&s, &mem) && s.snap.reason == NAV_INVALID_MEMORY, "a null grid pointer");
    put32(&m, NAV_GRID_POINTER_VA, m.base + m.size - 100);
    nav_source_update(&s, &mem);
    CHECK(!s.snap.valid && s.snap.reason == NAV_INVALID_MEMORY, "a grid running past the memory");
    put32(&m, NAV_GRID_POINTER_VA, 0xFFFFFFF0u);
    nav_source_update(&s, &mem);
    CHECK(!s.snap.valid && s.snap.reason == NAV_INVALID_MEMORY, "a grid that wraps the address space");
    put32(&m, NAV_GRID_POINTER_VA, GRID_VA + 0x1000);
    put16(&m, NAV_MAP_WIDTH_VA, 0);
    nav_source_update(&s, &mem);
    CHECK(!s.snap.valid && s.snap.reason == NAV_INVALID_SIZE, "width 0");
    put16(&m, NAV_MAP_WIDTH_VA, NAV_SIDE_MAX + 1);
    nav_source_update(&s, &mem);
    CHECK(!s.snap.valid && s.snap.reason == NAV_INVALID_SIZE, "width past the game's limit");
    put16(&m, NAV_MAP_WIDTH_VA, -6);
    nav_source_update(&s, &mem);
    CHECK(!s.snap.valid && s.snap.reason == NAV_INVALID_SIZE, "a negative width");
    put16(&m, NAV_MAP_WIDTH_VA, 6);
    settle(&s, &mem);
    CHECK(s.snap.valid, "restored");
    fake_player(&m, 9, 2, NAV_NORTH);
    for (int i = 0; i < NAV_HOLD_RETRACES + 2; i++) nav_source_update(&s, &mem);
    CHECK(!s.snap.valid && s.snap.reason == NAV_INVALID_PLAYER, "the player off the grid");
    fake_player(&m, 4, 2, 7);
    for (int i = 0; i < NAV_HOLD_RETRACES + 2; i++) nav_source_update(&s, &mem);
    CHECK(!s.snap.valid, "a direction the game never stores");
    fake_player(&m, 4, 2, NAV_NORTH);
    put16(&m, NAV_PLAYER_LEVEL_VA, 40);
    settle(&s, &mem);
    for (int i = 0; i < NAV_HOLD_RETRACES + 2; i++) nav_source_update(&s, &mem);
    CHECK(!s.snap.valid, "a level the game does not have");
    {
        nav_source_t t;
        nav_memory_t none = { NULL, NULL };
        nav_source_reset(&t);
        nav_source_update(&t, &none);
        CHECK(!t.snap.valid && t.snap.reason == NAV_INVALID_MEMORY, "no memory at all");
        nav_source_update(&t, NULL);
        CHECK(!t.snap.valid, "no reader");
    }
    CHECK(nav_source_off(&s) || !s.snap.valid, "off");
    CHECK(!s.snap.valid && s.snap.reason == NAV_INVALID_OFF && !nav_source_off(&s), "off once");
    put16(&m, NAV_PLAYER_LEVEL_VA, 2);
    CHECK(nav_source_update(&s, &mem) && !s.snap.valid && nav_source_update(&s, &mem) && s.snap.valid,
          "on again: it settles first");

    /* Reading never writes: the guest memory is byte for byte what the game left, apart from what the test wrote. */
    {
        fake_memory_t r = fake_new();
        nav_memory_t rm = { fake_map, &r };
        nav_source_t q;
        fake_level(&r, GRID_VA, 15);
        fake_player(&r, 1, 2, NAV_SOUTH);
        cell_at(&r, GRID_VA, 6, 1, 2)[0] |= NAV_CELL_VISITED;
        const uint64_t sum = checksum(&r);
        nav_source_reset(&q);
        for (int i = 0; i < 50; i++) nav_source_update(&q, &rm);
        CHECK(checksum(&r) == sum && q.snap.valid, "fifty retraces read the state and change no byte of it");
        free(r.bytes);
    }
    (void)before;
    free(m.bytes);
}

static void test_publish(void) {
    static nav_snapshot_t a, b;
    memset(&a, 0, sizeof a);
    memset(&b, 0, sizeof b);
    a.valid = 1;
    a.width = 3;
    a.height = 2;
    a.map_serial = 100001;
    a.cells_serial = 100002;
    a.cells[4].walls = 0x5A;
    a.heading = 90.0f;
    nav_publish(&a);
    nav_acquire(&b);
    CHECK(b.valid && b.width == 3 && b.cells[4].walls == 0x5A && near(b.heading, 90.0f, 0.0f), "the published snapshot");
    b.cells[4].walls = 0;
    a.heading = 45.0f;
    nav_publish(&a);
    nav_acquire(&b);
    CHECK(near(b.heading, 45.0f, 0.0f) && b.cells[4].walls == 0, "same cells: only the pose is copied");
    a.cells_serial = 100003;
    nav_publish(&a);
    nav_acquire(&b);
    CHECK(b.cells[4].walls == 0x5A, "other cells: copied");
}

/* ---- fog of war and Reveal Full Map */

static void corridor(nav_snapshot_t* s) {
    memset(s, 0, sizeof *s);
    s->valid = 1;
    s->width = 6;
    s->height = 5;
    for (int i = 0; i < 30; i++) s->cells[i].flags = NAV_CELL_VOID;
    for (int x = 1; x <= 4; x++) {
        nav_cell_t* c = &s->cells[2 * 6 + x];
        c->flags = 0;
        c->walls = 0x0C | (x == 1 ? 0x02 : 0) | (x == 4 ? 0x01 : 0);
    }
    s->cells[2 * 6 + 2].walls |= 0x11;
    s->cells[2 * 6 + 3].walls |= 0x22;
    s->cells[1 * 6 + 2].flags = 0;
    s->cells[1 * 6 + 2].walls = 0x0F; /* a pillar */
    s->cells[2 * 6 + 1].flags |= NAV_CELL_VISITED;
    s->cells[2 * 6 + 2].flags |= NAV_CELL_VISITED;
}

static void test_fog(void) {
    static nav_snapshot_t s;
    corridor(&s);
    CHECK(minimap_cell_shown(&s, 1, 2, 0) && minimap_cell_shown(&s, 2, 2, 0), "visited cells are shown");
    CHECK(!minimap_cell_shown(&s, 3, 2, 0) && !minimap_cell_shown(&s, 4, 2, 0), "unknown cells are hidden");
    CHECK(minimap_side(&s, 2, 2, NAV_EAST, 0) == NAV_EDGE_DOOR_CLOSED, "the visited side of the door is drawn");
    CHECK(minimap_side(&s, 3, 2, NAV_WEST, 0) == NAV_EDGE_OPEN && minimap_side(&s, 3, 2, NAV_NORTH, 0) == NAV_EDGE_OPEN,
          "nothing of an unknown cell is drawn, not even its walls");
    CHECK(minimap_side(&s, 2, 2, NAV_NORTH, 0) == NAV_EDGE_WALL, "a visited cell's own wall is drawn");
    CHECK(!minimap_cell_shown(&s, 2, 1, 0) && !minimap_cell_shown(&s, 0, 0, 0), "pillars and void stay hidden");

    CHECK(minimap_cell_shown(&s, 3, 2, 1) && minimap_cell_shown(&s, 4, 2, 1), "Reveal Full Map: unknown open cells");
    CHECK(minimap_cell_look(&s, 1, 2, 0) == MM_CELL_EXPLORED && minimap_cell_look(&s, 1, 2, 1) == MM_CELL_EXPLORED,
          "a visited cell looks explored with Reveal on or off");
    CHECK(minimap_cell_look(&s, 3, 2, 0) == MM_CELL_HIDDEN && minimap_cell_look(&s, 3, 2, 1) == MM_CELL_UNEXPLORED,
          "an unvisited cell: hidden, or subdued with Reveal Full Map");
    CHECK(minimap_cell_look(&s, 2, 1, 1) == MM_CELL_HIDDEN && minimap_cell_look(&s, 0, 0, 1) == MM_CELL_HIDDEN,
          "pillars and void are never drawn");
    s.cells[2 * 6 + 3].flags |= NAV_CELL_VISITED;
    CHECK(minimap_cell_look(&s, 3, 2, 1) == MM_CELL_EXPLORED, "a cell the game marks visited turns explored");
    s.cells[2 * 6 + 3].flags &= (uint8_t)~NAV_CELL_VISITED;
    CHECK(!minimap_cell_shown(&s, 2, 1, 1) && !minimap_cell_shown(&s, 0, 0, 1) && !minimap_cell_shown(&s, 5, 4, 1),
          "Reveal Full Map: no floor for pillars or void");
    CHECK(minimap_side(&s, 3, 2, NAV_WEST, 1) == NAV_EDGE_DOOR_CLOSED && minimap_side(&s, 4, 2, NAV_EAST, 1) == NAV_EDGE_WALL,
          "Reveal Full Map: their walls and doors");
    CHECK(!minimap_cell_shown(&s, 9, 9, 1) && minimap_side(&s, 9, 9, 0, 1) == NAV_EDGE_OPEN, "outside the grid");
    {
        nav_snapshot_t copy = s;
        (void)minimap_cell_shown(&s, 3, 2, 1);
        (void)minimap_side(&s, 3, 2, NAV_WEST, 1);
        CHECK(!memcmp(&copy, &s, sizeof s), "revealing changes nothing in the snapshot");
        CHECK(!minimap_cell_shown(&s, 3, 2, 0), "Reveal off: the fog is back at once");
    }
    {
        nav_cell_t c = { .flags = NAV_CELL_VISITED | NAV_CELL_VOID };
        s.cells[0] = c;
        CHECK(!minimap_cell_shown(&s, 0, 0, 0), "a void cell is never drawn even if marked");
        s.valid = 1;
        s.x = 4;
        s.y = 2;
        CHECK(minimap_cell_shown(&s, 4, 2, 0) && minimap_side(&s, 4, 2, NAV_EAST, 0) == NAV_EDGE_WALL &&
                  !minimap_cell_shown(&s, 3, 2, 0),
              "the cell the player stands in is shown before the game marks it");
        CHECK(minimap_cell_look(&s, 4, 2, 1) == MM_CELL_EXPLORED, "and looks explored under Reveal Full Map too");
        s.x = 0;
        s.y = 0;
        CHECK(!minimap_cell_shown(&s, 0, 0, 0), "but never a void one");
    }
}

/* ---- settings and visibility */

static void test_settings(void) {
    cp_configure(0, 0, 0);
    CHECK(!cp_compass_enabled() && !cp_minimap_enabled() && !cp_reveal_map(), "all off: nothing is drawn");
    cp_configure(1, 0, 0);
    CHECK(cp_compass_enabled() && !cp_minimap_enabled(), "compass alone");
    cp_configure(0, 1, 0);
    CHECK(!cp_compass_enabled() && cp_minimap_enabled(), "minimap alone");
    cp_configure(0, 0, 1);
    CHECK(cp_reveal_map() && !cp_compass_enabled() && !cp_minimap_enabled(), "Reveal alone draws nothing");
    {
        cp_scene_t play = { 1, 0, 0, 0, 1, 0 };
        cp_configure(1, 0, 0);
        CHECK(cp_compass_allowed(&play) && !cp_minimap_allowed(&play), "Compass On, Minimap Off");
        cp_configure(0, 1, 1);
        CHECK(!cp_compass_allowed(&play) && cp_minimap_allowed(&play), "Minimap On, Compass Off");
        cp_configure(1, 1, 0);
        CHECK(cp_compass_allowed(&play) && cp_minimap_allowed(&play), "both");
        {
            cp_scene_t s = play;
            s.dungeon = 0;
            CHECK(!cp_compass_allowed(&s) && !cp_minimap_allowed(&s), "movies and other screen modes hide both");
            s = play;
            s.game_menu = 1;
            CHECK(!cp_hud_allowed(&s), "the game's menus hide both");
            s = play;
            s.dialogue = 1;
            CHECK(!cp_hud_allowed(&s), "a dialogue hides both: subtitles first");
            s.dialogue = 0;
            CHECK(cp_hud_allowed(&s), "and both come back when it ends, spoken out or skipped");
            s = play;
            s.navigation = 0;
            CHECK(!cp_hud_allowed(&s), "no valid state: nothing");
        }
        {
            cp_scene_t s = play;
            s.settings_menu = 1;
            cp_configure(0, 0, 0);
            CHECK(!cp_compass_allowed(&s) && !cp_minimap_allowed(&s), "F10 open, both off: nothing");
            cp_configure(1, 0, 0);
            CHECK(cp_compass_allowed(&s) && !cp_minimap_allowed(&s), "F10 open: Enable Compass shows the compass at once");
            cp_configure(1, 1, 0);
            CHECK(cp_compass_allowed(&s) && cp_minimap_allowed(&s), "and Enable Minimap the minimap");
            cp_configure(1, 1, 1);
            CHECK(cp_reveal_map() && cp_compass_allowed(&s) && cp_minimap_allowed(&s), "Reveal Full Map changes only the map");
            cp_configure(0, 1, 1);
            CHECK(!cp_compass_allowed(&s) && cp_minimap_allowed(&s), "Compass off: it goes at once, the minimap stays");
            cp_configure(0, 0, 1);
            CHECK(!cp_minimap_allowed(&s) && !cp_compass_allowed(&s), "Minimap off too: nothing is drawn");
            cp_configure(1, 1, 0);
            s.navigation = 0;
            CHECK(!cp_hud_allowed(&s), "F10 open does not show a state that is not valid");
            s.navigation = 1;
            s.dialogue = 1;
            CHECK(!cp_hud_allowed(&s), "nor during a dialogue");
            s.dialogue = 0;
            s.game_menu = 1;
            CHECK(!cp_hud_allowed(&s), "nor over the game's own menus");
        }
    }
    cp_configure(0, 0, 0);
    {
        sm_state_t st = { 0, 0 };
        sm_values_t v;
        sm_row_t rows[SM_ROWS_MAX];
        int n, gameplay = -1, compass = -1, minimap = -1, reveal = -1;
        memset(&v, 0, sizeof v);
        sm_open(&st);
        n = sm_rows(&st, &v, rows, SM_ROWS_MAX);
        for (int i = 0; i < n; i++) {
            if (rows[i].kind == SM_ROW_SECTION && !strcmp(rows[i].text, "Gameplay")) gameplay = i;
            if (rows[i].item == SM_COMPASS) compass = i;
            if (rows[i].item == SM_MINIMAP) minimap = i;
            if (rows[i].item == SM_REVEAL_MAP) reveal = i;
        }
        CHECK(n < SM_ROWS_MAX, "every row fits (%d)", n);
        CHECK(gameplay >= 0 && gameplay < compass && compass < minimap && minimap < reveal,
              "Gameplay holds Enable Compass, Enable Minimap and Reveal Full Map");
        CHECK(compass >= 0 && !strcmp(rows[compass].text, "Enable Compass") && !strcmp(rows[compass].value, "Off") &&
                  minimap >= 0 && !strcmp(rows[minimap].text, "Enable Minimap") && reveal >= 0 &&
                  !strcmp(rows[reveal].text, "Reveal Full Map") && !strcmp(rows[reveal].value, "Off"),
              "labels, Off by default");
        CHECK(sm_click(&st, &v, SM_COMPASS) == SM_CHANGED && v.compass && !v.minimap && !v.reveal_map, "Compass alone changes");
        CHECK(sm_click(&st, &v, SM_MINIMAP) == SM_CHANGED && v.minimap && v.compass && !v.reveal_map, "Minimap alone changes");
        st.cursor = SM_REVEAL_MAP;
        CHECK(sm_key(&st, &v, 0x27, 1, 0) == SM_CHANGED && v.reveal_map, "Reveal with the keys");
        CHECK(sm_key(&st, &v, 0x25, 1, 0) == SM_CHANGED && !v.reveal_map && v.compass && v.minimap, "and back, the rest kept");
        n = sm_rows(&st, &v, rows, SM_ROWS_MAX);
        CHECK(rows[compass].lit && !strcmp(rows[compass].value, "On"), "On is lit");
    }
}

/* ---- real captures (STONEKEEP_SCENE_CAPTURES): the SKMEM001 dumps of Alt+F8 */

static void test_real_captures(void) {
    const char* root = getenv("STONEKEEP_SCENE_CAPTURES");
    int found = 0, other = 0;
    if (!root || !*root) {
        printf("navigation: STONEKEEP_SCENE_CAPTURES not set, real captures skipped\n");
        return;
    }
    /* <root>/scene_capture_N (before the logs were numbered per session) and <root>/stonekeep_NNN/scene_capture_N. */
    for (int n = 1; n <= 64 + 200 * 16; n++) {
        static dump_t d;
        char path[1024];
        nav_source_t s;
        nav_memory_t mem = { dump_map, &d };
        if (n <= 64) snprintf(path, sizeof path, "%s/scene_capture_%d/memory.bin", root, n);
        else snprintf(path, sizeof path, "%s/stonekeep_%03d/scene_capture_%d/memory.bin", root, (n - 65) / 16 + 1, (n - 65) % 16 + 1);
        if (!dump_load(&d, path)) continue;
        found++;
        nav_source_reset(&s);
        settle(&s, &mem);
        if (s.snap.valid && s.snap.level != 15) {
            other++;
            dump_free(&d);
            continue;
        }
        CHECK(s.snap.valid, "capture %d: a valid navigation state (%d)", n, s.snap.reason);
        if (s.snap.valid) {
            int visited = 0, doors = 0, closed = 0;
            for (int i = 0; i < s.snap.width * s.snap.height; i++) {
                visited += (s.snap.cells[i].flags & NAV_CELL_VISITED) != 0;
                for (int k = 0; k < 4; k++) {
                    const nav_edge_t e = nav_edge(s.snap.cells[i].walls, k);
                    doors += e == NAV_EDGE_DOOR_CLOSED || e == NAV_EDGE_DOOR_OPEN;
                    closed += e == NAV_EDGE_DOOR_CLOSED;
                }
            }
            CHECK(s.snap.level == 15 && s.snap.width == 29 && s.snap.height == 26, "capture %d: level01a, 29 x 26", n);
            CHECK(near(s.snap.heading, (float)cp_direction_heading(s.snap.direction), 1e-6f) && !s.snap.turning,
                  "capture %d: at rest", n);
            CHECK(minimap_cell_shown(&s.snap, s.snap.x, s.snap.y, 0), "capture %d: the player's cell is explored", n);
            CHECK(doors == 26 && closed == 26, "capture %d: 13 closed doors, both sides (%d, %d)", n, doors, closed);
            if (n == 1)
                CHECK(s.snap.x == 3 && s.snap.y == 16 && s.snap.direction == NAV_SOUTH && visited == 1,
                      "capture 1: the new game, (3, 16) facing south, one cell explored");
            if (n == 16)
                CHECK(s.snap.x == 2 && s.snap.y == 18 && !(nav_cell(&s.snap, 2, 18)->flags & NAV_CELL_VISITED) &&
                          (nav_cell(&s.snap, 2, 17)->flags & NAV_CELL_VISITED),
                      "capture 16: standing in (2, 18), which the game has not marked yet");
            if (n == 22)
                CHECK(s.snap.x == 9 && s.snap.y == 21 && s.snap.direction == NAV_NORTH && visited == 16,
                      "capture 22: (9, 21) facing north, sixteen cells explored (%d)", visited);
        }
        dump_free(&d);
    }
    printf("navigation: %d real captures read, %d of other levels skipped\n", found, other);
}

int main(void) {
    test_wrap_and_ticks();
    test_layout();
    test_player_centred();
    test_map_moves_under_player();
    test_heading_dir_and_shape();
    test_player_up();
    test_clipping();
    test_place();
    test_directions();
    test_turns();
    test_cells_on_the_minimap();
    test_edges();
    test_source();
    test_publish();
    test_fog();
    test_settings();
    test_real_captures();
    printf("navigation tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
