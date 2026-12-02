#ifndef STONEKEEP_SDL_AUDIO_H
#define STONEKEEP_SDL_AUDIO_H

#include "audio_backend.h"
#include "audio_pacer.h"

/* The running output's queue statistics (zero when none runs). */
void sdl_audio_stats(audio_pacer_stats_t* out);

/* Every chunk the producer hands the device, silence included, as float stereo frames: what a WAV capture records. */
typedef void (*sdl_audio_tap_fn)(const float* stereo, uint32_t frames, void* user);
void sdl_audio_set_tap(sdl_audio_tap_fn tap, void* user);

typedef struct {
    uint64_t calls, total_ns, max_ns; /* time spent in the mixer, per chunk */
} sdl_audio_mix_stats_t;
void sdl_audio_mix_stats(sdl_audio_mix_stats_t* out);
/* Frames the device stream holds that the device has not taken yet. */
int sdl_audio_device_queued_frames(void);

#endif
