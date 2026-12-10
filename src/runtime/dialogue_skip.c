#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "dialogue_skip.h"

#include <stdatomic.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <pthread.h>
#include <time.h>
#endif

enum { LINE_ACTIVE = 1u, REQUESTED = 2u, SOURCE_SHIFT = 2, SOURCE_MASK = 3u << SOURCE_SHIFT, GENERATION = 16u };
#define LINGER_NS 250000000ull

static atomic_int g_enabled;
static atomic_uint g_mailbox;
static atomic_ullong g_posted_ns, g_ended_ns;

void sk_skip_set_enabled(int on) { atomic_store(&g_enabled, on != 0); }
int sk_skip_enabled(void) { return atomic_load(&g_enabled); }

const char* sk_skip_source_name(sk_skip_source_t source) {
    return source == SK_SKIP_CONTROLLER ? "controller" : source == SK_SKIP_KEYBOARD ? "keyboard" : "none";
}

uint64_t sk_skip_now_ns(void) {
#ifdef _WIN32
    static LARGE_INTEGER hz;
    LARGE_INTEGER now;
    if (!hz.QuadPart) QueryPerformanceFrequency(&hz);
    QueryPerformanceCounter(&now);
    return (uint64_t)(now.QuadPart / hz.QuadPart) * 1000000000ull + (uint64_t)(now.QuadPart % hz.QuadPart) * 1000000000ull / (uint64_t)hz.QuadPart;
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
#endif
}

int64_t sk_skip_thread_cpu_ns(void) {
#ifdef _WIN32
    FILETIME created, exited, kernel, user;
    if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) return -1;
    const uint64_t k = (uint64_t)kernel.dwHighDateTime << 32 | kernel.dwLowDateTime;
    const uint64_t u = (uint64_t)user.dwHighDateTime << 32 | user.dwLowDateTime;
    return (int64_t)((k + u) * 100ull);
#else
    struct timespec t;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t)) return -1;
    return (int64_t)t.tv_sec * 1000000000ll + (int64_t)t.tv_nsec;
#endif
}

int64_t sk_skip_cpu_delta_ns(int64_t start_ns, int64_t end_ns) {
    if (start_ns < 0 || end_ns < start_ns) return -1;
    return end_ns - start_ns;
}

uint64_t sk_skip_thread_id(void) {
#ifdef _WIN32
    return (uint64_t)GetCurrentThreadId();
#else
    return (uint64_t)(uintptr_t)pthread_self();
#endif
}

static unsigned next_generation(void) { return (atomic_load(&g_mailbox) & ~(GENERATION - 1u)) + GENERATION; }

void sk_skip_dialogue_begin(void) { atomic_store(&g_mailbox, next_generation() | LINE_ACTIVE); }

void sk_skip_dialogue_end(void) {
    atomic_store(&g_ended_ns, sk_skip_now_ns());
    atomic_store(&g_mailbox, next_generation());
}

int sk_skip_dialogue_eligible(void) {
    if (atomic_load(&g_mailbox) & LINE_ACTIVE) return 1;
    const uint64_t ended = atomic_load(&g_ended_ns);
    return ended && sk_skip_now_ns() - ended < LINGER_NS;
}

int sk_skip_post(sk_skip_source_t source) {
    unsigned state = atomic_load(&g_mailbox);
    if ((state & (LINE_ACTIVE | REQUESTED)) != LINE_ACTIVE) return 0;
    atomic_store(&g_posted_ns, sk_skip_now_ns());
    // The same line must still be running when the input thread publishes.
    return atomic_compare_exchange_strong(&g_mailbox, &state, state | REQUESTED | (unsigned)source << SOURCE_SHIFT);
}

sk_skip_source_t sk_skip_take(uint64_t* posted_ns) {
    const unsigned state = atomic_fetch_and(&g_mailbox, ~(REQUESTED | SOURCE_MASK));
    if (!(state & REQUESTED)) return SK_SKIP_NONE;
    if (posted_ns) *posted_ns = atomic_load(&g_posted_ns);
    return (sk_skip_source_t)((state & SOURCE_MASK) >> SOURCE_SHIFT);
}

int sk_skip_press(sk_skip_button_t* button, int down, sk_skip_target_t target, sk_skip_source_t source) {
    if (!down) {
        const int owned = button->owned;
        button->held = button->owned = 0;
        return owned;
    }
    if (button->held) return button->owned;
    button->held = 1;
    button->owned = target != SK_SKIP_FOR_NOTHING;
    if (target == SK_SKIP_FOR_DIALOGUE) sk_skip_post(source);
    return button->owned;
}

int sk_skip_button(sk_skip_button_t* button, int down, int eligible, sk_skip_source_t source) {
    return sk_skip_press(button, down, eligible ? SK_SKIP_FOR_DIALOGUE : SK_SKIP_FOR_NOTHING, source);
}

sk_skip_target_t sk_skip_target(int enabled, int blocked, int movie, int dialogue_eligible) {
    if (!enabled || blocked) return SK_SKIP_FOR_NOTHING;
    if (movie) return SK_SKIP_FOR_MOVIE;
    return dialogue_eligible ? SK_SKIP_FOR_DIALOGUE : SK_SKIP_FOR_NOTHING;
}

sk_skip_movie_key_t sk_skip_movie_step(sk_skip_movie_t* movie, int requested, int in_movie, uint64_t now_ns) {
    if (movie->pending) {
        if (in_movie && now_ns - movie->down_ns < SK_SKIP_MOVIE_KEY_NS) return SK_SKIP_MOVIE_KEY_NONE;
        movie->pending = 0;
        return SK_SKIP_MOVIE_KEY_UP;
    }
    if (!requested || !in_movie) return SK_SKIP_MOVIE_KEY_NONE;
    movie->pending = 1;
    movie->down_ns = now_ns;
    return SK_SKIP_MOVIE_KEY_DOWN;
}

uint32_t sk_skip_page_units(uint32_t total_bytes, uint32_t pages) {
    return pages ? total_bytes / (SK_SPEECH_UNIT_BYTES * pages) : 0;
}

uint32_t sk_skip_page_unit(uint32_t page, uint32_t page_units) { return page * (page_units + 1); }

sk_skip_action_t sk_skip_plan(const sk_skip_line_t* line, uint32_t* target_bytes) {
    const int last = line->page + 1 >= line->pages;
    if (line->manual) return last ? SK_SKIP_END : SK_SKIP_NEXT_PAGE;
    if (last || !line->seekable) return SK_SKIP_END;
    // 0x430D52 turns the page once the clock (bytes + lag) / 3675 is more than page_units past page_start; half a unit in,
    // a small change of the lag cannot leave the clock short of the boundary.
    const int64_t unit = (int64_t)line->page_start + line->page_units + 1;
    const int64_t target = unit * SK_SPEECH_UNIT_BYTES - line->lag_bytes + SK_SPEECH_UNIT_BYTES / 2;
    if (target >= (int64_t)line->total_bytes) return SK_SKIP_END;
    // Already past it: the game turns the page on its next tick by itself.
    *target_bytes = target <= (int64_t)line->position_bytes ? line->position_bytes : (uint32_t)target & ~1u;
    return SK_SKIP_SEEK;
}
