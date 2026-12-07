#include "sk_mixer.h"

#include <SDL3/SDL.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_backend.h"
#include "audio_log.h"
#include "audio_mixer.h"
#include "audio_sync.h"
#include "sdl_audio.h"

#define MIXER_RATE 48000u
#define VOICES 32
#define RENDER_CHUNK 1024

typedef struct {
    int id; /* 0 = free */
    audio_voice_t* voice;
    audio_generator_t* synth;
    int bits, channels, vol, pan, paused, streamed;
} slot_t;

static struct {
    audio_mixer_t* mixer;
    const audio_backend_t* backend;
    audio_mutex_t* lock;
    slot_t slots[VOICES];
    int next_id, live;
    unsigned started, stolen, queued, streams_ended;
    FILE* wav;
    uint32_t wav_bytes;
    void (*write_log)(const char* line, int perf);
} A;

static void emit(int perf, const char* tag, const char* fmt, va_list args) {
    char body[512], line[560];
    vsnprintf(body, sizeof body, fmt, args);
    snprintf(line, sizeof line, "%s: %s", tag, body);
    if (A.write_log) A.write_log(line, perf);
}

void host_log(const char* tag, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    emit(0, tag, fmt, args);
    va_end(args);
}

void host_log_perf(const char* tag, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    emit(1, tag, fmt, args);
    va_end(args);
}

void audio_set_logger(void (*write)(const char* line, int perf)) { A.write_log = write; }

static void lock(void) {
    if (A.lock) audio_mutex_lock(A.lock);
}

static void unlock(void) {
    if (A.lock) audio_mutex_unlock(A.lock);
}

static int gain_scale(int vol) { return vol < 0 ? 0 : vol > 127 ? 127 : vol; }

static void apply_pan(slot_t* s) {
    float left = 1.0f, right = 1.0f;
    if (s->channels == 1) {
        int l = s->vol * (127 - s->pan) / 64, r = s->vol * s->pan / 64;
        left = (float)(l > 127 ? 127 : l) / 127.0f;
        right = (float)(r > 127 ? 127 : r) / 127.0f;
        audio_voice_set_gain(s->voice, 1.0f);
        audio_voice_set_spatial(s->voice, left, right);
        return;
    }
    audio_voice_set_gain(s->voice, (float)s->vol / 127.0f);
    audio_voice_set_spatial(s->voice, left, right);
}

static void free_slot(slot_t* s) {
    if (s->voice) audio_voice_destroy(s->voice);
    if (s->synth) audio_generator_remove(s->synth);
    memset(s, 0, sizeof *s);
}

static slot_t* find(int id) {
    if (!id) return NULL;
    for (int k = 0; k < VOICES; k++)
        if (A.slots[k].id == id) return &A.slots[k];
    return NULL;
}

static void reap(slot_t* s) {
    if (s->voice && audio_voice_finished(s->voice)) {
        if (s->streamed) A.streams_ended++;
        free_slot(s);
    }
}

static slot_t* free_slot_for_new(void) {
    int oldest = -1;
    for (int k = 0; k < VOICES; k++) reap(&A.slots[k]);
    for (int k = 0; k < VOICES; k++)
        if (!A.slots[k].id) return &A.slots[k];
    for (int k = 0; k < VOICES; k++)
        if (A.slots[k].voice && (oldest < 0 || A.slots[k].id < A.slots[oldest].id)) oldest = k;
    if (oldest < 0) return NULL;
    A.stolen++;
    free_slot(&A.slots[oldest]);
    return &A.slots[oldest];
}

static int new_id(void) {
    int id = ++A.next_id;
    if (id <= 0) id = A.next_id = 1;
    return id;
}

static int open_mixer(const audio_backend_t* backend, int device) {
    if (A.mixer) return A.live;
    A.lock = audio_mutex_create();
    if (device && backend) {
        A.mixer = backend->open(MIXER_RATE);
        if (A.mixer) {
            A.backend = backend;
            A.live = 1;
        }
    }
    if (!A.mixer) A.mixer = audio_mixer_create(MIXER_RATE, NULL);
    A.next_id = 0;
    return A.live;
}

int audio_init(int silent) { return open_mixer(silent ? NULL : sdl_audio_backend(), !silent); }

static void wav_header(void) {
    uint32_t v[11] = { 0x46464952u, 36 + A.wav_bytes, 0x45564157u, 0x20746D66u, 16, 0x00020001u,
                       MIXER_RATE, MIXER_RATE * 4, 0x00100004u, 0x61746164u, A.wav_bytes };
    fseek(A.wav, 0, SEEK_SET);
    fwrite(v, 4, 11, A.wav);
    fseek(A.wav, 0, SEEK_END);
}

static void wav_tap(const float* stereo, uint32_t frames, void* user) {
    int16_t pcm[RENDER_CHUNK * 2];
    (void)user;
    for (uint32_t done = 0; done < frames;) {
        uint32_t n = frames - done < RENDER_CHUNK ? frames - done : RENDER_CHUNK;
        for (uint32_t i = 0; i < n * 2; i++) {
            float v = stereo[done * 2 + i] * 32767.0f;
            pcm[i] = (int16_t)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : v);
        }
        fwrite(pcm, 4, n, A.wav);
        A.wav_bytes += n * 4;
        done += n;
    }
}

int audio_capture_wav(const char* path) {
    if (!A.backend || A.wav || !(A.wav = fopen(path, "wb"))) return 0;
    wav_header();
    sdl_audio_set_tap(wav_tap, NULL);
    return 1;
}

int audio_init_headless(const char* wav) {
    SDL_setenv_unsafe("SK_AUDIO_HEADLESS", "1", 1);
    open_mixer(sdl_audio_backend(), 1);
    if (A.live && wav && (A.wav = fopen(wav, "wb"))) {
        wav_header();
        sdl_audio_set_tap(wav_tap, NULL);
    }
    A.live = 0;
    return 0;
}

void audio_shutdown(void) {
    audio_diagnostics_t d;
    if (!A.mixer) return;
    audio_get_diagnostics(&d);
    if (A.backend) {
        sdl_audio_set_tap(NULL, NULL);
        A.backend->close();
    } else {
        audio_mixer_destroy(A.mixer);
    }
    host_log("audio", "summary: %s, %d Hz, %llu frames mixed, peak %.2f, limiter scaled %llu frames (lowest gain %.2f), %llu clipped samples, %llu underruns, %llu backlog drops, "
             "%llu producer stalls, mixer %.3f ms average and %.3f ms longest per chunk, %u voices started, %u voices stolen, "
             "%u blocks queued, %u streamed voices ended",
             d.driver, d.rate, (unsigned long long)d.mixed_frames, d.peak, (unsigned long long)d.limited_frames, d.lowest_gain,
             (unsigned long long)d.clipped_samples,
             (unsigned long long)d.underruns, (unsigned long long)d.backlog_drops, (unsigned long long)d.producer_stalls,
             d.mix_calls ? (double)d.mix_total_ns / (double)d.mix_calls / 1e6 : 0.0, (double)d.mix_max_ns / 1e6, d.voices_started,
             d.voices_stolen, d.blocks_queued, d.streams_ended);
    if (A.wav) {
        wav_header();
        fclose(A.wav);
    }
    if (A.lock) audio_mutex_destroy(A.lock);
    memset(&A, 0, sizeof A);
}

void audio_get_diagnostics(audio_diagnostics_t* out) {
    audio_pacer_stats_t pacer;
    sdl_audio_mix_stats_t mix;
    audio_mixer_stats_t mixed = { 0, 0, 0, 1.0f, 0.0f };
    memset(out, 0, sizeof *out);
    out->rate = (int)MIXER_RATE;
    out->driver = A.backend ? A.backend->name() : "none";
    out->live = A.live;
    if (A.mixer) mixed = audio_mixer_stats(A.mixer);
    out->mixed_frames = mixed.mixed_frames;
    out->clipped_samples = mixed.clipped_samples;
    out->limited_frames = mixed.limited_frames;
    out->lowest_gain = mixed.lowest_gain;
    out->peak = mixed.peak;
    if (A.backend) {
        sdl_audio_stats(&pacer);
        sdl_audio_mix_stats(&mix);
        out->underruns = pacer.underruns;
        out->backlog_drops = pacer.backlog_drops;
        out->producer_stalls = pacer.producer_stalls;
        out->queue_target_periods = pacer.target_periods;
        out->mix_calls = mix.calls;
        out->mix_total_ns = mix.total_ns;
        out->mix_max_ns = mix.max_ns;
    }
    lock();
    out->voices_started = A.started;
    out->voices_stolen = A.stolen;
    out->blocks_queued = A.queued;
    out->streams_ended = A.streams_ended;
    unlock();
}

int audio_underruns(void) {
    audio_pacer_stats_t pacer;
    if (!A.backend) return 0;
    sdl_audio_stats(&pacer);
    return (int)pacer.underruns;
}

int audio_rate(void) { return (int)MIXER_RATE; }
int audio_live(void) { return A.live; }

void audio_render(int16_t* stereo, int frames) {
    float chunk[RENDER_CHUNK * 2];
    if (!A.mixer) return;
    while (frames > 0) {
        int n = frames > RENDER_CHUNK ? RENDER_CHUNK : frames;
        audio_mixer_mix(A.mixer, chunk, (uint32_t)n);
        for (int i = 0; i < n * 2; i++) {
            float v = chunk[i] * 32767.0f;
            stereo[i] = (int16_t)(v > 32767.0f ? 32767.0f : v < -32768.0f ? -32768.0f : (v >= 0 ? v + 0.5f : v - 0.5f));
        }
        stereo += n * 2;
        frames -= n;
    }
}

static void release_nothing(void* context) { (void)context; }

int audio_play_ch(const void* data, uint32_t bytes, int bits, int is_signed, int ch, int rate, int vol, int pan, int loop) {
    audio_format_t format;
    audio_memory_t memory;
    slot_t* s;
    uint32_t align;
    int id = 0;
    if (!A.mixer || !data || !bytes || rate <= 0 || ch < 1 || ch > 2 || (bits != 8 && bits != 16) || (bits == 8 && is_signed)) return 0;
    format.rate = (uint32_t)rate;
    format.channels = (uint16_t)ch;
    format.bits = (uint16_t)bits;
    align = audio_format_block(&format);
    bytes -= bytes % align;
    if (!bytes) return 0;
    memory.bytes = (uint8_t*)data;
    memory.release = release_nothing;
    memory.context = NULL;
    lock();
    s = free_slot_for_new();
    if (s) {
        audio_voice_t* voice = audio_voice_attach(A.mixer, &format, bytes, &memory);
        if (voice) {
            memset(s, 0, sizeof *s);
            s->voice = voice;
            s->bits = bits;
            s->channels = ch;
            s->vol = gain_scale(vol);
            s->pan = pan < 0 ? 0 : pan > 127 ? 127 : pan;
            s->id = id = new_id();
            apply_pan(s);
            audio_voice_play_loops(voice, loop);
            A.started++;
        }
    }
    unlock();
    return id;
}

int audio_play_synth(audio_synth_fn fn, void* user, int vol) {
    slot_t* s;
    int id = 0;
    if (!A.mixer || !fn) return 0;
    lock();
    for (int k = 0; k < VOICES; k++) reap(&A.slots[k]);
    s = NULL;
    for (int k = 0; k < VOICES && !s; k++)
        if (!A.slots[k].id) s = &A.slots[k];
    if (s) {
        s->synth = audio_generator_add(A.mixer, fn, user, (float)gain_scale(vol) / 127.0f);
        if (s->synth) s->id = id = new_id();
    }
    unlock();
    return id;
}

int audio_queue(int id, const void* data, uint32_t bytes) {
    slot_t* s;
    int ok = 0;
    lock();
    s = find(id);
    if (s && s->voice) {
        audio_memory_t memory = { (uint8_t*)data, release_nothing, NULL };
        uint32_t align = (uint32_t)s->channels * (uint32_t)(s->bits / 8);
        ok = audio_voice_queue(s->voice, &memory, bytes - bytes % align);
        if (ok) {
            s->streamed = 1;
            A.queued++;
        }
    }
    unlock();
    return ok;
}

int audio_queued(int id) {
    slot_t* s;
    int queued = 0;
    lock();
    s = find(id);
    if (s && s->voice) queued = audio_voice_queued(s->voice);
    unlock();
    return queued;
}

void audio_stop(int id) {
    slot_t* s;
    lock();
    s = find(id);
    if (s) free_slot(s);
    unlock();
}

int audio_playing(int id) {
    slot_t* s;
    int playing = 0;
    lock();
    s = find(id);
    if (s) {
        reap(s);
        playing = s->id != 0;
    }
    unlock();
    return playing;
}

int audio_frames(int id) {
    slot_t* s;
    int frames = -1;
    lock();
    s = find(id);
    if (s) {
        reap(s);
        if (s->id && s->voice) {
            uint32_t play, write;
            audio_voice_positions(s->voice, &play, &write);
            frames = (int)(play / ((uint32_t)s->channels * (uint32_t)(s->bits / 8)));
        }
    }
    unlock();
    return frames;
}

void audio_set(int id, int vol, int pan, int rate) {
    slot_t* s;
    lock();
    s = find(id);
    if (s && s->voice) {
        if (vol >= 0) s->vol = gain_scale(vol);
        if (pan >= 0) s->pan = pan > 127 ? 127 : pan;
        if (vol >= 0 || pan >= 0) apply_pan(s);
        if (rate > 0) audio_voice_set_frequency(s->voice, (uint32_t)rate);
    } else if (s && s->synth && vol >= 0) {
        audio_generator_set_gain(s->synth, (float)gain_scale(vol) / 127.0f);
    }
    unlock();
}

void audio_loop(int id, int loop) {
    slot_t* s;
    lock();
    s = find(id);
    if (s && s->voice) audio_voice_set_loops(s->voice, loop);
    unlock();
}

void audio_pause(int id, int paused) {
    slot_t* s;
    lock();
    s = find(id);
    if (s && s->voice) {
        s->paused = paused != 0;
        audio_voice_pause(s->voice, paused);
    }
    unlock();
}

void audio_stop_all(void) {
    lock();
    for (int k = 0; k < VOICES; k++)
        if (A.slots[k].id) free_slot(&A.slots[k]);
    unlock();
}

void audio_master(int vol) {
    if (A.mixer) audio_mixer_set_master_gain(A.mixer, (float)gain_scale(vol) / 127.0f);
}
