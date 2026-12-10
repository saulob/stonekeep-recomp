/* Skip Dialogue: one press of A or Space advances the speech the game is playing by one subtitle page, ends it on its
 * last page, or ends the movie that plays. The input thread posts the press (Sons of Sparta's sos_skip_dialogue mailbox); the game thread takes it in the
 * speech loop (0x43129A) and acts. No Windows or guest calls. */
#ifndef SK_DIALOGUE_SKIP_H
#define SK_DIALOGUE_SKIP_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { SK_SKIP_NONE, SK_SKIP_KEYBOARD, SK_SKIP_CONTROLLER } sk_skip_source_t;

void sk_skip_set_enabled(int on);
int sk_skip_enabled(void);
const char* sk_skip_source_name(sk_skip_source_t source);

/* Game thread: the speech loop runs between these. */
void sk_skip_dialogue_begin(void);
void sk_skip_dialogue_end(void);
/* A press is the dialogue's while a line runs and for a moment after it, so the key never reaches the next line. */
int sk_skip_dialogue_eligible(void);
/* Input thread: 1 when the press was posted to the running line. */
int sk_skip_post(sk_skip_source_t source);
/* Game thread: the pending press, if any, and when it was posted. */
sk_skip_source_t sk_skip_take(uint64_t* posted_ns);

/* One button or key, pressed and released: 1 when this event is the skip's and the game must not see it. A press counts
 * on its edge only; a held button, the key's auto-repeat and the release stay with whoever took the press. */
typedef struct {
    int held, owned;
} sk_skip_button_t;
int sk_skip_button(sk_skip_button_t* button, int down, int eligible, sk_skip_source_t source);

/* What a press that starts now is for: a movie wins over a line of dialogue, so one press never does both. `blocked`: a
 * menu or the map is in front of the game. */
typedef enum { SK_SKIP_FOR_NOTHING, SK_SKIP_FOR_DIALOGUE, SK_SKIP_FOR_MOVIE } sk_skip_target_t;
sk_skip_target_t sk_skip_target(int enabled, int blocked, int movie, int dialogue_eligible);
/* sk_skip_button for a press with a target: only a dialogue press is posted to the speech loop. */
int sk_skip_press(sk_skip_button_t* button, int down, sk_skip_target_t target, sk_skip_source_t source);

/* The movie's end is the game's own: it ends on Esc. The key goes down on the press and up when the movie is over or after
 * SK_SKIP_MOVIE_KEY_NS, so it never reaches the next movie or the game's menu. */
enum { SK_SKIP_MOVIE_KEY_NS = 150000000 };
typedef struct {
    int pending;
    uint64_t down_ns;
} sk_skip_movie_t;
typedef enum { SK_SKIP_MOVIE_KEY_NONE, SK_SKIP_MOVIE_KEY_DOWN, SK_SKIP_MOVIE_KEY_UP } sk_skip_movie_key_t;
sk_skip_movie_key_t sk_skip_movie_step(sk_skip_movie_t* movie, int requested, int in_movie, uint64_t now_ns);

/* The game's subtitle state for the line, in its own units (1/12 s of audio = 3675 bytes of 22050 Hz 8-bit stereo). */
typedef struct {
    uint32_t page, pages;     /* [0x63864C], [0x4E4F50] */
    uint32_t page_start;      /* [0x638648]: the clock when the page came up */
    uint32_t page_units;      /* [0x4E4F48]: the page turns once the clock is past page_start by more than this */
    int32_t lag_bytes;        /* [0x4E4F44]: what the game adds to the audio position */
    uint32_t position_bytes, total_bytes;
    int manual;               /* [0x6385E0]: Enter switched the subtitles to paging by key */
    int seekable;             /* the line is SDL3_mixer's track */
} sk_skip_line_t;

typedef enum { SK_SKIP_SEEK, SK_SKIP_NEXT_PAGE, SK_SKIP_END } sk_skip_action_t;
enum { SK_SPEECH_UNIT_BYTES = 3675 };

/* SEEK: move the audio to `target_bytes`, where the game's own clock turns the page (the position itself when the clock is
 * already there); NEXT_PAGE: the game's paging key; END: the game's own end of the line (its Space). */
sk_skip_action_t sk_skip_plan(const sk_skip_line_t* line, uint32_t* target_bytes);
/* The unit at which the game shows `page` when nothing skips: page * (page_units + 1). */
uint32_t sk_skip_page_unit(uint32_t page, uint32_t page_units);
/* The game's page length for a speech: [0x4E4F48] = total / (3675 * pages). */
uint32_t sk_skip_page_units(uint32_t total_bytes, uint32_t pages);

uint64_t sk_skip_now_ns(void);
/* The calling thread's CPU time in ns, -1 when the clock is unavailable. */
int64_t sk_skip_thread_cpu_ns(void);
/* end - start, or -1 when a sample is missing or the clock ran backwards. */
int64_t sk_skip_cpu_delta_ns(int64_t start_ns, int64_t end_ns);
/* The thread a line started on, so its CPU is never sampled on another one. */
uint64_t sk_skip_thread_id(void);

#ifdef __cplusplus
}
#endif

#endif
