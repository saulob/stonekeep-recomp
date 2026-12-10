#include "movie_clock.h"

#include <stdatomic.h>

#include "dos32.h"
#include "recomp_types.h"

/* running (bit 63), serial (bits 32..62), frame (bits 0..31): one word, so a reader never mixes two movies. */
static atomic_ullong g_state;
static uint32_t g_serial;

#define RUNNING (1ull << 63)

static uint64_t pack(int running, uint32_t serial, uint32_t frame) {
    return (running ? RUNNING : 0) | ((uint64_t)(serial & 0x7FFFFFFFu) << 32) | frame;
}

sk_movie_clock_t sk_movie_clock(void) {
    const uint64_t state = atomic_load(&g_state);
    sk_movie_clock_t clock = {(state & RUNNING) != 0, (uint32_t)((state >> 32) & 0x7FFFFFFFu), (uint32_t)state};
    if (!clock.running) clock.frame = 0;
    return clock;
}

void sk_movie_run(void (*lifted)(void)) {
    atomic_store(&g_state, pack(1, ++g_serial, 0));
    lifted();
    atomic_store(&g_state, pack(0, g_serial, 0));
}

void sk_movie_frame(void) {
    if (g_eax != 0) return;
    const uint32_t frame = *(const uint32_t*)dos32_mem(SK_MOVIE_FRAME_COUNTER_VA);
    atomic_store(&g_state, pack(1, g_serial, frame));
}
