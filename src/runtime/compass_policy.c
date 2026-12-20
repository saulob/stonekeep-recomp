#include "compass_policy.h"

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#define EDGE_FADE_FROM 0.7f
#define TURN_FRAMES 8

float cp_wrap360(float deg) {
    double r = fmod((double)deg, 360.0);
    if (r < 0.0) r += 360.0;
    return r >= 360.0 ? 0.0f : (float)r;
}

float cp_wrap180(float deg) {
    double r = fmod((double)deg, 360.0);
    if (r <= -180.0) r += 360.0;
    if (r > 180.0) r -= 360.0;
    return (float)r;
}

float cp_relative(float bearing, float heading) { return cp_wrap180(bearing - heading); }

const char* cp_direction_name(int deg) {
    static const char* const names[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
    deg = ((deg % 360) + 360) % 360;
    return deg % 45 ? NULL : names[deg / 45];
}

float cp_bearing_cells(int from_x, int from_y, int to_x, int to_y) {
    const double east = (double)(to_x - from_x), north = (double)(from_y - to_y);
    if (east == 0.0 && north == 0.0) return 0.0f;
    return cp_wrap360((float)(atan2(east, north) * 57.29577951308232));
}

int cp_format_steps(int steps, char* out, size_t cap) {
    const int n = snprintf(out, cap, steps == 1 ? "%d step" : "%d steps", steps < 0 ? 0 : steps);
    return n > 0 && (size_t)n < cap;
}

int cp_direction_heading(int direction) {
    static const int headings[4] = { 0, 270, 180, 90 };
    return direction >= 0 && direction < 4 ? headings[direction] : -1;
}

/* 0x472899 turns in seven frames and stores the new direction only after the last; 0x4290E0 sets the phase to the
 * frame + 1, which reaches the screen as (phase / 8) of the turn when turning left and ((8 - phase) / 8) turning right. */
float cp_turn_heading(int direction, int delta, int phase, int* turning) {
    const int base = cp_direction_heading(direction);
    if (turning) *turning = 0;
    if (base < 0) return 0.0f;
    if ((delta != 2 && delta != -2) || phase < 1 || phase >= TURN_FRAMES) return (float)base;
    if (turning) *turning = 1;
    if (delta > 0) return cp_wrap360((float)base - 90.0f * (float)phase / TURN_FRAMES);
    return cp_wrap360((float)base + 90.0f * (float)(TURN_FRAMES - phase) / TURN_FRAMES);
}

/* Set by the menu's thread, read by the game's and the presenter's. */
static atomic_int s_compass, s_minimap, s_reveal, s_waypoints, s_route, s_objective_text;

void cp_configure(int compass, int minimap, int reveal_map) {
    atomic_store(&s_compass, compass != 0);
    atomic_store(&s_minimap, minimap != 0);
    atomic_store(&s_reveal, reveal_map != 0);
}

int cp_compass_enabled(void) { return atomic_load(&s_compass); }

int cp_minimap_enabled(void) { return atomic_load(&s_minimap); }

int cp_reveal_map(void) { return atomic_load(&s_reveal); }

void cp_configure_waypoints(int waypoints, int route) {
    atomic_store(&s_waypoints, waypoints != 0);
    atomic_store(&s_route, route != 0);
}

int cp_waypoints_enabled(void) { return atomic_load(&s_waypoints); }

int cp_route_enabled(void) { return atomic_load(&s_route); }

void cp_configure_objective_text(int on) { atomic_store(&s_objective_text, on != 0); }

int cp_objective_text_enabled(void) { return atomic_load(&s_objective_text); }

int cp_hud_allowed(const cp_scene_t* s) {
    return s->dungeon && s->navigation && !s->game_menu && !s->modal_screen && !s->dialogue;
}

int cp_compass_allowed(const cp_scene_t* s) { return cp_compass_enabled() && cp_hud_allowed(s); }

int cp_minimap_allowed(const cp_scene_t* s) { return cp_minimap_enabled() && cp_hud_allowed(s); }

static float at_least(float v, float floor) { return v < floor ? floor : v; }

void cp_layout(float view_w, float view_h, cp_layout_t* out) {
    float width = fminf(0.40f * view_w, 0.50f * view_h) * CP_SCALE;
    memset(out, 0, sizeof *out);
    out->centre = view_w * 0.5f;
    out->left = out->centre - width * 0.5f;
    out->right = out->centre + width * 0.5f;
    out->top = 0.025f * view_h;
    out->height = 0.036f * view_h * CP_SCALE;
    out->label_px = at_least(0.026f * view_h * CP_SCALE, 11.0f);
    out->small_px = at_least(0.019f * view_h * CP_SCALE, 10.0f);
    out->line_px = at_least(view_h / 540.0f, 1.0f);
    out->text_y = out->top + out->height + 0.008f * view_h;
}

void cp_layout_in(float x, float y, float w, float h, cp_layout_t* out) {
    cp_layout(w, h, out);
    out->left += x;
    out->right += x;
    out->centre += x;
    out->top += y;
    out->text_y += y;
}

float cp_outline_px(const cp_layout_t* l) { return at_least(roundf(l->line_px), 1.0f); }

float cp_strip_x(const cp_layout_t* l, float relative, int* side) {
    float half = (l->right - l->left) * 0.5f;
    *side = 0;
    if (fabsf(relative) <= CP_HALF_SPAN_DEG) return l->centre + relative / CP_HALF_SPAN_DEG * half;
    *side = relative > 0.0f ? 1 : -1;
    return *side > 0 ? l->right : l->left;
}

float cp_edge_fade(float relative) {
    float t = fabsf(relative) / CP_HALF_SPAN_DEG;
    if (t <= EDGE_FADE_FROM) return 1.0f;
    if (t >= 1.0f) return 0.0f;
    return 1.0f - (t - EDGE_FADE_FROM) / (1.0f - EDGE_FADE_FROM);
}

int cp_ticks(float heading, cp_tick_t* out, int max) {
    int n = 0, first = (int)ceilf((heading - CP_HALF_SPAN_DEG) / CP_TICK_DEG) * CP_TICK_DEG;
    for (int a = first; (float)a <= heading + CP_HALF_SPAN_DEG && n < max; a += CP_TICK_DEG) {
        int deg = ((a % 360) + 360) % 360;
        float relative = cp_relative((float)a, heading);
        if (fabsf(relative) > CP_HALF_SPAN_DEG) continue;
        out[n].relative = relative;
        out[n].name = cp_direction_name(deg);
        out[n].cardinal = deg % 90 == 0;
        out[n].north = deg % 360 == 0;
        n++;
    }
    return n;
}
