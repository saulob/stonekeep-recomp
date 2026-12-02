/* The frame counter's measurement and text (Trespasser's fps_counter and title_fps_text): frames that reached the
 * screen, counted per second of a high-resolution clock, never the game's own 70 Hz logic. */
#ifndef SK_FPS_COUNTER_H
#define SK_FPS_COUNTER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int64_t frequency;
    int64_t window_start;
    int64_t last_present;
    uint32_t frames;
    uint64_t total_frames;
    double fps;
} fps_counter_t;

void fps_counter_init(fps_counter_t* c, int64_t frequency, int64_t now);
/* Returns 1 when a new rate is available (about once per second of presented frames). */
int fps_counter_present(fps_counter_t* c, int64_t now);
/* Returns 1 when presentation has stalled long enough that the shown rate must drop to 0. */
int fps_counter_idle(fps_counter_t* c, int64_t now);

/* "FPS: 59.9" */
void fps_counter_text(double fps, char* out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif
