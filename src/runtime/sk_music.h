#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t tick;
    uint32_t message;
} sk_music_event;

typedef struct {
    sk_music_event* events;
    int count;
    int ticks_per_second;
} sk_music_song;

int sk_music_parse_hmp(const uint8_t* data, size_t size, sk_music_song* song);
void sk_music_free(sk_music_song* song);
double sk_music_seconds(const sk_music_song* song);

int sk_music_load(const uint8_t* data, size_t size);
int sk_music_start(int handle);
void sk_music_stop(int handle);
void sk_music_unload(int handle);
int sk_music_playing(int handle);
void sk_music_stop_all(void);

#ifdef __cplusplus
}
#endif
