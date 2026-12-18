#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t tick;
    uint32_t message;
    uint8_t fm; /* the HMI sequencer would play the event's track on the Sound Blaster FM driver */
} sk_music_event;

typedef struct {
    sk_music_event* events;
    int count;
    int ticks_per_second;
} sk_music_song;

int sk_music_parse_hmp(const uint8_t* data, size_t size, sk_music_song* song);
/* The HMI sequencer's choice for Stonekeep's track map: tracks 16-31 go to the driver; a lower one does when it names no
 * device, or names FM (0xA002) or OPL3 (0xA009) among the five of the song's device table. */
int sk_music_track_plays_fm(const uint8_t* data, size_t size, uint32_t track);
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
