/* The frame of the movie the player has presented, read from the original player instead of a host timer.
 *
 * 0x4AEFC0 runs one movie (prepare, then step and call the game's per-frame callback until a step or the callback ends it:
 * the end of the file, a key, Skip Videos). 0x4AE820 steps the file chunk by chunk and returns after each displayed
 * frame, which the player counts in the dword at 0x69D848, zeroed when the movie is prepared. The cue frames of the
 * subtitle packs are that count. A movie that ends or is skipped leaves the run, so the clock stops with it. */
#ifndef SK_MOVIE_CLOCK_H
#define SK_MOVIE_CLOCK_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { SK_MOVIE_FRAME_COUNTER_VA = 0x69D848 };

typedef struct {
    int running;       /* a movie is being played */
    uint32_t serial;   /* changes with every movie, so a repeat of the same file starts over */
    uint32_t frame;    /* frames presented so far (0 before the first) */
} sk_movie_clock_t;

/* The clock as of now; callable from any thread. */
sk_movie_clock_t sk_movie_clock(void);

/* tools/run_lift.py OVERRIDES (0x4AEFC0): the movie runs between the two marks. */
void sk_movie_run(void (*lifted)(void));
/* tools/run_lift.py CALL_HOOKS (after the step call at 0x4AEFEA): a frame was presented. */
void sk_movie_frame(void);

#ifdef __cplusplus
}
#endif

#endif
