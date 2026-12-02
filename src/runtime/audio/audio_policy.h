#ifndef STONEKEEP_AUDIO_POLICY_H
#define STONEKEEP_AUDIO_POLICY_H

#include <stdint.h>

typedef enum { AUDIO_PLATFORM_WINDOWS, AUDIO_PLATFORM_LINUX, AUDIO_PLATFORM_OTHER } audio_platform_t;

static inline audio_platform_t audio_current_platform(void) {
#if defined(_WIN32)
    return AUDIO_PLATFORM_WINDOWS;
#elif defined(__linux__)
    return AUDIO_PLATFORM_LINUX;
#else
    return AUDIO_PLATFORM_OTHER;
#endif
}

/* Which SDL3 audio driver the host asks for, by platform:
 *  - SDL_AUDIODRIVER set by the user or the environment: respected as is, SDL reads it itself (no hint is set);
 *  - a headless run (SK_AUDIO_HEADLESS=1): SDL's dummy driver, no device is opened;
 *  - Windows: WASAPI only, SDL's DirectSound and WinMM drivers are never a fallback;
 *  - anywhere else (Linux): none, SDL picks the first driver its build and the system offer (PipeWire, PulseAudio,
 *    ALSA, ...). */
typedef enum { AUDIO_DRIVER_PLATFORM, AUDIO_DRIVER_AUTOMATIC, AUDIO_DRIVER_EXPLICIT, AUDIO_DRIVER_HEADLESS } audio_driver_source_t;
typedef struct {
    const char* hint; /* the value for SDL_HINT_AUDIO_DRIVER; NULL leaves SDL's own selection alone */
    audio_driver_source_t source;
} audio_driver_choice_t;

audio_driver_choice_t audio_choose_driver(audio_platform_t platform, const char* sdl_audio_driver, int headless);
/* 1 for a headless request ("1" or "true"). */
int audio_headless_requested(const char* value);
/* The single start-up line of the log: "Audio: SDL3 backend initialized, 48000 Hz, stereo, driver wasapi". */
int audio_backend_line(char* out, unsigned capacity, uint32_t rate, const char* driver);

#endif
