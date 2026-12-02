#include "fps_counter.h"

#include <stdio.h>
#include <string.h>

#define FPS_STALL_WINDOWS 2

void fps_counter_init(fps_counter_t* c, int64_t frequency, int64_t now) {
    memset(c, 0, sizeof *c);
    c->frequency = frequency > 0 ? frequency : 1;
    c->window_start = now;
    c->last_present = now;
}

int fps_counter_present(fps_counter_t* c, int64_t now) {
    int64_t elapsed = now - c->window_start;
    c->frames++;
    c->total_frames++;
    c->last_present = now;
    if (elapsed < c->frequency) return 0;
    c->fps = (double)c->frames * (double)c->frequency / (double)elapsed;
    c->frames = 0;
    c->window_start = now;
    return 1;
}

int fps_counter_idle(fps_counter_t* c, int64_t now) {
    if (now - c->last_present < FPS_STALL_WINDOWS * c->frequency) return 0;
    c->frames = 0;
    c->window_start = now;
    if (c->fps == 0.0) return 0;
    c->fps = 0.0;
    return 1;
}

void fps_counter_text(double fps, char* out, size_t cap) {
    if (!cap) return;
    snprintf(out, cap, "FPS: %.1f", fps);
}
