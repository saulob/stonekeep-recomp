/* HMP parsing and playback adapted from themepark-recomp src/runtime/sound.c (MIT,
 * Copyright (c) 2026 sp00nz): parse_hmp, song_thread and song_stop. */
#include "sk_music.h"

#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "midi_out.h"

enum { MAX_SONGS = 8, HMP_DEVICES_OFFSET = 0x80, HMP_TRACKS_OFFSET = 0x308, HMP2_TRACKS_OFFSET = 0x388 };

static uint32_t read32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int compare_events(const void* a, const void* b) {
    const sk_music_event* x = a;
    const sk_music_event* y = b;
    return x->tick < y->tick ? -1 : x->tick > y->tick;
}

static int append(sk_music_song* song, int* capacity, uint32_t tick, uint32_t message, uint8_t fm) {
    if (song->count == *capacity) {
        int grown = *capacity * 2;
        sk_music_event* events = realloc(song->events, (size_t)grown * sizeof *events);
        if (!events) return 0;
        song->events = events;
        *capacity = grown;
    }
    song->events[song->count].tick = tick;
    song->events[song->count].message = message;
    song->events[song->count].fm = fm;
    ++song->count;
    return 1;
}

int sk_music_track_plays_fm(const uint8_t* p, size_t size, uint32_t track) {
    if (track >= 16) return 1;
    if (HMP_DEVICES_OFFSET + (size_t)(track + 1) * 20 > size) return 1;
    const uint8_t* devices = p + HMP_DEVICES_OFFSET + track * 20;
    if (!read32(devices)) return 1;
    for (int k = 0; k < 5; ++k) {
        const uint32_t device = read32(devices + 4 * k);
        if (!device) break;
        if (device == 0xA002 || device == 0xA009) return 1;
    }
    return 0;
}

/* HMP: "HMIMIDIP", track count at +0x30, ticks per second at +0x38, tracks from +0x308
 * (+0x388 in the "HMIMIDIP013195" revision Stonekeep's songs use),
 * each a 12-byte header (+4 the chunk length including it). Delta times are 7-bit groups,
 * least significant first, the last one with its top bit set. */
int sk_music_parse_hmp(const uint8_t* p, size_t size, sk_music_song* song) {
    memset(song, 0, sizeof *song);
    if (size < HMP_TRACKS_OFFSET || memcmp(p, "HMIMIDIP", 8) != 0) return 0;
    size_t offset = memcmp(p + 8, "013195", 6) == 0 ? HMP2_TRACKS_OFFSET : HMP_TRACKS_OFFSET;
    uint32_t tracks = read32(p + 0x30);
    uint32_t rate = read32(p + 0x38);
    song->ticks_per_second = rate == 0 || rate > 1000 ? 120 : (int)rate;
    int capacity = 4096;
    song->events = malloc((size_t)capacity * sizeof *song->events);
    if (!song->events) return 0;
    for (uint32_t t = 0; t < tracks && offset + 12 <= size; ++t) {
        uint32_t chunk = read32(p + offset + 4);
        if (chunk < 12 || offset + chunk > size) break;
        const uint8_t* q = p + offset + 12;
        const uint8_t* end = p + offset + chunk;
        uint32_t tick = 0;
        uint8_t status = 0;
        const uint8_t fm = (uint8_t)sk_music_track_plays_fm(p, size, t);
        while (q < end) {
            uint32_t delta = 0;
            int shift = 0;
            for (;;) {
                uint8_t b = *q++;
                delta |= (uint32_t)(b & 0x7F) << shift;
                shift += 7;
                if ((b & 0x80) || q >= end) break;
            }
            tick += delta;
            if (q >= end) break;
            if (*q & 0x80) status = *q++;
            if (status == 0xFF) {
                if (q + 2 > end) break;
                uint8_t type = *q++;
                uint8_t length = *q++;
                q += length;
                if (type == 0x2F) break;
                continue;
            }
            if (status == 0xF0 || status == 0xF7) {
                if (q >= end) break;
                q += 1 + *q;
                continue;
            }
            int n = (status & 0xF0) == 0xC0 || (status & 0xF0) == 0xD0 ? 1 : 2;
            if (!status || q + n > end) break;
            uint32_t message = status | (uint32_t)q[0] << 8 | (n == 2 ? (uint32_t)q[1] << 16 : 0);
            q += n;
            if (!append(song, &capacity, tick, message, fm)) return 0;
        }
        offset += chunk;
    }
    qsort(song->events, (size_t)song->count, sizeof *song->events, compare_events);
    return 1;
}

void sk_music_free(sk_music_song* song) {
    free(song->events);
    memset(song, 0, sizeof *song);
}

double sk_music_seconds(const sk_music_song* song) {
    if (!song->count || song->ticks_per_second <= 0) return 0.0;
    return (double)song->events[song->count - 1].tick / song->ticks_per_second;
}

typedef struct {
    sk_music_song song;
    volatile int playing;
    int loaded;
    SDL_Thread* thread;
} slot;

static slot g_songs[MAX_SONGS];

static void send_message(uint32_t message, int fm) {
    uint8_t bytes[3] = {(uint8_t)message, (uint8_t)(message >> 8), (uint8_t)(message >> 16)};
    sk_midi_send_track(bytes, (size_t)sk_midi_message_length(bytes[0]), fm);
}

static void all_notes_off(void) {
    for (uint32_t channel = 0; channel < 16; ++channel) send_message(0xB0 | channel | (123u << 8), 1);
}

static int SDLCALL song_thread(void* parameter) {
    slot* s = parameter;
    const double frequency = (double)SDL_GetPerformanceFrequency();
    const Uint64 start = SDL_GetPerformanceCounter();
    double at = 0.0;
    uint32_t last = 0;
    for (int i = 0; i < s->song.count && s->playing; ++i) {
        at += (double)(s->song.events[i].tick - last) / s->song.ticks_per_second;
        last = s->song.events[i].tick;
        for (;;) {
            double elapsed = (double)(SDL_GetPerformanceCounter() - start) / frequency;
            if (elapsed >= at || !s->playing) break;
            SDL_DelayNS(elapsed + 0.003 < at ? 2000000 : 0);
        }
        if (!s->playing) break;
        send_message(s->song.events[i].message, s->song.events[i].fm);
    }
    all_notes_off();
    s->playing = 0;
    return 0;
}

int sk_music_load(const uint8_t* data, size_t size) {
    for (int handle = 0; handle < MAX_SONGS; ++handle) {
        if (g_songs[handle].loaded) continue;
        if (!sk_music_parse_hmp(data, size, &g_songs[handle].song)) return -1;
        g_songs[handle].loaded = 1;
        return handle;
    }
    return -1;
}

static slot* find(int handle) {
    return handle >= 0 && handle < MAX_SONGS && g_songs[handle].loaded ? &g_songs[handle] : NULL;
}

void sk_music_stop(int handle) {
    slot* s = find(handle);
    if (!s) return;
    s->playing = 0;
    if (s->thread) {
        SDL_WaitThread(s->thread, NULL);
        s->thread = NULL;
    }
}

int sk_music_start(int handle) {
    slot* s = find(handle);
    if (!s) return 0;
    sk_music_stop(handle);
    s->playing = 1;
    s->thread = SDL_CreateThread(song_thread, "stonekeep-music", s);
    if (!s->thread) s->playing = 0;
    return s->playing;
}

void sk_music_unload(int handle) {
    slot* s = find(handle);
    if (!s) return;
    sk_music_stop(handle);
    sk_music_free(&s->song);
    s->loaded = 0;
}

int sk_music_playing(int handle) {
    slot* s = find(handle);
    return s && s->playing;
}

void sk_music_stop_all(void) {
    for (int handle = 0; handle < MAX_SONGS; ++handle) sk_music_stop(handle);
}
