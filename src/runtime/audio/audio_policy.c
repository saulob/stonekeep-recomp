#include "audio_policy.h"

#include <stdio.h>
#include <string.h>

static int same_text(const char* a, const char* b) {
    for (; *a && *b; a++, b++) {
        char x = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a, y = *b >= 'A' && *b <= 'Z' ? (char)(*b + 32) : *b;
        if (x != y) return 0;
    }
    return *a == *b;
}

audio_driver_choice_t audio_choose_driver(audio_platform_t platform, const char* sdl_audio_driver, int headless) {
    audio_driver_choice_t choice = { NULL, AUDIO_DRIVER_AUTOMATIC };
    if (sdl_audio_driver && *sdl_audio_driver) {
        choice.source = AUDIO_DRIVER_EXPLICIT;
    } else if (headless) {
        choice.hint = "dummy";
        choice.source = AUDIO_DRIVER_HEADLESS;
    } else if (platform == AUDIO_PLATFORM_WINDOWS) {
        choice.hint = "wasapi";
        choice.source = AUDIO_DRIVER_PLATFORM;
    }
    return choice;
}

int audio_headless_requested(const char* value) {
    return value && (!strcmp(value, "1") || same_text(value, "true"));
}

int audio_backend_line(char* out, unsigned capacity, uint32_t rate, const char* driver) {
    return snprintf(out, capacity, "Audio: SDL3 backend initialized, %u Hz, stereo, driver %s", (unsigned)rate,
                    driver && *driver ? driver : "unknown");
}
