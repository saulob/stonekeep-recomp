#include "sk_speech.h"

#include <SDL3/SDL.h>
#include <SDL3_mixer/SDL_mixer.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_log.h"
#include "sk_mixer.h"

enum { MIXER_RATE = 48000, IDENT_BYTES = 16384, ROUNDING = 1, MAX_ENTRIES = 4096 };

typedef struct {
    char name[9];
    uint32_t pcm_offset, pcm_bytes, pages;
} entry_t;

static struct {
    MIX_Mixer* mixer;
    MIX_Track* track;
    MIX_Audio* audio;
    int voice, inited;
    char error[160];
    FILE* voices;
    entry_t* entries;
    int count;
    int current;
    int64_t frames, rate;
    sk_speech_stats stats;
    /* The game thread waits for the next chunk the mixer renders (Trespasser's jpt_sync hub: a mutex, a condition, a
     * monotonic deadline). The renderer only takes the lock while someone waits. */
    SDL_Mutex* wait_lock;
    SDL_Condition* wait_changed;
    SDL_AtomicInt mixes, waiters, woken;
} S;

const char* sk_speech_error(void) { return S.error; }
int sk_speech_active(void) { return S.mixer != NULL; }
const char* sk_speech_version(void) {
    static char text[32];
    const int v = MIX_Version();
    snprintf(text, sizeof text, "%d.%d.%d", v / 1000000, (v / 1000) % 1000, v % 1000);
    return text;
}

static void signal_waiters(void) {
    if (!SDL_GetAtomicInt(&S.waiters)) return;
    SDL_LockMutex(S.wait_lock);
    SDL_BroadcastCondition(S.wait_changed);
    SDL_UnlockMutex(S.wait_lock);
}

static int generate(float* stereo, uint32_t frames) {
    const int bytes = MIX_Generate(S.mixer, stereo, (int)(frames * 2 * sizeof(float)));
    SDL_AddAtomicInt(&S.mixes, 1);
    signal_waiters();
    return bytes;
}

static void synth(float* stereo, uint32_t frames, void* user) {
    (void)user;
    if (S.mixer) generate(stereo, frames);
}

int sk_speech_render(float* stereo, uint32_t frames) {
    if (!S.mixer) return 0;
    return generate(stereo, frames) > 0;
}

uint32_t sk_speech_mix_count(void) { return (uint32_t)SDL_GetAtomicInt(&S.mixes); }

void sk_speech_wake(void) {
    SDL_SetAtomicInt(&S.woken, 1);
    if (S.wait_lock) signal_waiters();
}

int sk_speech_wait_mix(uint32_t seen, uint32_t timeout_ms) {
    if (!S.wait_lock) return 0;
    const Uint64 deadline = SDL_GetTicksNS() + (Uint64)timeout_ms * 1000000ull;
    int changed = 0;
    SDL_LockMutex(S.wait_lock);
    SDL_AddAtomicInt(&S.waiters, 1);
    for (;;) {
        if ((uint32_t)SDL_GetAtomicInt(&S.mixes) != seen || SDL_SetAtomicInt(&S.woken, 0)) {
            changed = 1;
            break;
        }
        const Uint64 now = SDL_GetTicksNS();
        if (now >= deadline) break;
        SDL_WaitConditionTimeout(S.wait_changed, S.wait_lock, (Sint32)((deadline - now + 999999ull) / 1000000ull));
    }
    SDL_AddAtomicInt(&S.waiters, -1);
    SDL_UnlockMutex(S.wait_lock);
    return changed;
}

int sk_speech_start(void) {
    SDL_AudioSpec spec;
    if (S.mixer) return 1;
    S.error[0] = 0;
    if (!MIX_Init()) {
        snprintf(S.error, sizeof S.error, "MIX_Init: %s", SDL_GetError());
        return 0;
    }
    S.inited = 1;
    S.wait_lock = SDL_CreateMutex();
    S.wait_changed = SDL_CreateCondition();
    spec.format = SDL_AUDIO_F32;
    spec.channels = 2;
    spec.freq = MIXER_RATE;
    S.mixer = MIX_CreateMixer(&spec);
    S.track = S.mixer ? MIX_CreateTrack(S.mixer) : NULL;
    if (!S.track || !S.wait_lock || !S.wait_changed) {
        char reason[sizeof S.error];
        snprintf(reason, sizeof reason, "SDL3_mixer: %s", SDL_GetError());
        sk_speech_stop_engine();
        memcpy(S.error, reason, sizeof reason);
        return 0;
    }
    S.voice = audio_play_synth(synth, NULL, 127);
    S.current = -1;
    host_log("speech", "backend SDL3_mixer %s, memory mixer %d Hz float stereo, no device of its own", sk_speech_version(), MIXER_RATE);
    return 1;
}

void sk_speech_stop_engine(void) {
    if (!S.inited) return;
    if (S.voice) audio_stop(S.voice);
    if (S.audio) MIX_DestroyAudio(S.audio);
    if (S.track) MIX_DestroyTrack(S.track);
    if (S.mixer) MIX_DestroyMixer(S.mixer);
    if (S.voices) fclose(S.voices);
    free(S.entries);
    if (S.wait_changed) SDL_DestroyCondition(S.wait_changed);
    if (S.wait_lock) SDL_DestroyMutex(S.wait_lock);
    host_log("speech", "summary: %llu speeches started, %llu completed, %llu skipped, %llu interrupted, %llu legacy playbacks suppressed, "
             "%llu fallbacks, %llu restarts after the end detected, %llu of %llu frames played",
             (unsigned long long)S.stats.started, (unsigned long long)S.stats.completed, (unsigned long long)S.stats.skipped,
             (unsigned long long)S.stats.interrupted, (unsigned long long)S.stats.duplicates_prevented, (unsigned long long)S.stats.fallbacks, (unsigned long long)S.stats.bad_restarts,
             (unsigned long long)S.stats.frames_consumed, (unsigned long long)S.stats.frames_total);
    memset(&S, 0, sizeof S);
    MIX_Quit();
}

static uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static int by_offset(const void* a, const void* b) {
    const uint32_t x = *(const uint32_t*)a, y = *(const uint32_t*)b;
    return x < y ? -1 : x > y;
}

int sk_speech_open_voices(const char* path) {
    uint8_t head[12];
    uint32_t* offsets;
    uint32_t* sorted;
    long size;
    int count;
    if (S.voices) return 1;
    S.voices = fopen(path, "rb");
    if (!S.voices) return 0;
    fseek(S.voices, 0, SEEK_END);
    size = ftell(S.voices);
    fseek(S.voices, 0, SEEK_SET);
    if (fread(head, 1, 12, S.voices) != 12 || (count = (int)rd32(head)) < 1 || count > MAX_ENTRIES || rd32(head + 8) != 0x8000u) goto bad;
    S.entries = (entry_t*)calloc((size_t)count, sizeof *S.entries);
    offsets = (uint32_t*)calloc((size_t)count * 2, sizeof *offsets);
    if (!S.entries || !offsets) goto bad;
    sorted = offsets + count;
    for (int i = 0; i < count; i++) {
        uint8_t name[8];
        fseek(S.voices, 12 + 8 * i, SEEK_SET);
        if (fread(name, 1, 8, S.voices) != 8) goto bad;
        memcpy(S.entries[i].name, name, 8);
    }
    fseek(S.voices, 0x8000, SEEK_SET);
    if (fread(offsets, 4, (size_t)count, S.voices) != (size_t)count) goto bad;
    memcpy(sorted, offsets, (size_t)count * sizeof *offsets);
    qsort(sorted, (size_t)count, sizeof *sorted, by_offset);
    for (int i = 0; i < count; i++) {
        uint8_t header[24];
        uint32_t end = (uint32_t)size;
        for (int k = 0; k < count; k++)
            if (sorted[k] > offsets[i]) {
                end = sorted[k];
                break;
            }
        fseek(S.voices, (long)offsets[i], SEEK_SET);
        if (end - offsets[i] < 24 || fread(header, 1, 24, S.voices) != 24) continue;
        S.entries[i].pcm_bytes = rd32(header + 4);
        S.entries[i].pages = rd32(header + 20);
        if (S.entries[i].pcm_bytes == 0 || S.entries[i].pcm_bytes > end - offsets[i] - 24) continue;
        S.entries[i].pcm_offset = end - S.entries[i].pcm_bytes;
    }
    free(offsets);
    S.count = count;
    host_log("speech", "VOICES: %d entries indexed", count);
    return 1;
bad:
    fclose(S.voices);
    S.voices = NULL;
    free(S.entries);
    S.entries = NULL;
    return 0;
}

int sk_speech_entry_count(void) { return S.count; }
uint32_t sk_speech_entry_bytes(int entry) { return entry >= 0 && entry < S.count ? S.entries[entry].pcm_bytes : 0; }
uint32_t sk_speech_entry_pages(int entry) { return entry >= 0 && entry < S.count ? S.entries[entry].pages : 0; }

size_t sk_speech_read_entry(int entry, size_t offset, uint8_t* out, size_t bytes) {
    if (!S.voices || entry < 0 || entry >= S.count || offset >= S.entries[entry].pcm_bytes) return 0;
    if (bytes > S.entries[entry].pcm_bytes - offset) bytes = S.entries[entry].pcm_bytes - offset;
    fseek(S.voices, (long)(S.entries[entry].pcm_offset + offset), SEEK_SET);
    return fread(out, 1, bytes, S.voices);
}
const char* sk_speech_entry_name(int entry) { return entry >= 0 && entry < S.count ? S.entries[entry].name : ""; }

static void map_through(uint8_t* pcm, size_t bytes, const uint8_t* even, const uint8_t* odd) {
    for (size_t i = 0; i < bytes; i++) pcm[i] = (i & 1 ? odd : even)[pcm[i]];
}

int sk_speech_identify_stream(uint32_t total, const uint8_t* first, size_t length, const uint8_t* even, const uint8_t* odd) {
    uint8_t* head = (uint8_t*)malloc(IDENT_BYTES);
    int found = -1, candidates = 0;
    if (!S.voices || !head) {
        free(head);
        return -1;
    }
    for (int e = 0; e < S.count && found < 0; e++) {
        size_t n = length < IDENT_BYTES ? length : IDENT_BYTES;
        int same = 1;
        if (S.entries[e].pcm_bytes != total) continue;
        candidates++;
        if (n > total) n = total;
        fseek(S.voices, (long)S.entries[e].pcm_offset, SEEK_SET);
        if (fread(head, 1, n, S.voices) != n) continue;
        if (even && odd) map_through(head, n, even, odd);
        for (size_t i = 0; same && i < n; i++) same = abs((int)first[i] - (int)head[i]) <= ROUNDING;
        if (same) found = e;
    }
    free(head);
    host_log("speech", "identification: stream of %u bytes, %d resource(s) of that length, %s%s", total, candidates,
             found >= 0 ? "resource identified: " : "none matches", found >= 0 ? S.entries[found].name : "");
    return found;
}

int sk_speech_current(void) { return S.current; }

static void finish_audio(void) {
    if (S.audio) MIX_DestroyAudio(S.audio);
    S.audio = NULL;
}

int sk_speech_play_pcm(const uint8_t* pcm, size_t bytes, int rate, int channels, const char* label, float gain) {
    SDL_AudioSpec spec;
    if (!S.mixer || !pcm || !bytes) return 0;
    if (S.current >= 0 || MIX_TrackPlaying(S.track)) sk_speech_cancel(1);
    finish_audio();
    /* audio_stop_all() removes every generator, this one included. */
    if (!S.voice || !audio_playing(S.voice)) S.voice = audio_play_synth(synth, NULL, 127);
    spec.format = SDL_AUDIO_U8;
    spec.channels = channels;
    spec.freq = rate;
    S.audio = MIX_LoadRawAudio(S.mixer, pcm, bytes, &spec);
    if (!S.audio || !MIX_SetTrackAudio(S.track, S.audio)) {
        host_log("speech", "resource %s could not be loaded: %s", label, SDL_GetError());
        finish_audio();
        return 0;
    }
    S.frames = (int64_t)(bytes / (size_t)channels);
    S.rate = rate;
    MIX_SetTrackGain(S.track, gain);
    if (!MIX_PlayTrack(S.track, 0)) {
        host_log("speech", "resource %s could not be played: %s", label, SDL_GetError());
        finish_audio();
        return 0;
    }
    S.current = 0;
    S.stats.started++;
    S.stats.frames_total += (uint64_t)S.frames;
    host_log("speech", "resource %s, source PCM unsigned 8-bit, source rate %d, source channels %d, bytes loaded %llu, total frames %lld, "
             "expected duration %.3f s, modern playback started", label, rate, channels, (unsigned long long)bytes, (long long)S.frames,
             (double)S.frames / rate);
    return 1;
}

int sk_speech_play_entry(int entry, int rate, float gain, const uint8_t* even, const uint8_t* odd) {
    uint8_t* pcm;
    int ok;
    if (!S.voices || entry < 0 || entry >= S.count || !S.entries[entry].pcm_bytes) return 0;
    pcm = (uint8_t*)malloc(S.entries[entry].pcm_bytes);
    if (!pcm) return 0;
    fseek(S.voices, (long)S.entries[entry].pcm_offset, SEEK_SET);
    if (fread(pcm, 1, S.entries[entry].pcm_bytes, S.voices) != S.entries[entry].pcm_bytes) {
        free(pcm);
        return 0;
    }
    if (even && odd) map_through(pcm, S.entries[entry].pcm_bytes, even, odd);
    ok = sk_speech_play_pcm(pcm, S.entries[entry].pcm_bytes, rate, 2, S.entries[entry].name, gain);
    free(pcm);
    if (ok) S.current = entry;
    return ok;
}

void sk_speech_set_gain(float gain) {
    if (S.track) MIX_SetTrackGain(S.track, gain);
}

void sk_speech_pause(int paused) {
    if (!S.track) return;
    if (paused) MIX_PauseTrack(S.track);
    else MIX_ResumeTrack(S.track);
}

int sk_speech_playing(void) { return S.track && MIX_TrackPlaying(S.track); }

void sk_speech_poll(void) {
    if (S.current >= 0 && S.track && !MIX_TrackPlaying(S.track) && !MIX_TrackPaused(S.track)) sk_speech_cancel(0);
}

int64_t sk_speech_position(void) { return S.track ? MIX_GetTrackPlaybackPosition(S.track) : 0; }

int64_t sk_speech_frames(void) { return S.current >= 0 ? S.frames : 0; }

int sk_speech_seek(int64_t frame) {
    if (!S.track || S.current < 0 || frame < 0 || frame >= S.frames) return 0;
    if (MIX_SetTrackPlaybackPosition(S.track, frame)) return 1;
    host_log("speech", "seek to frame %lld failed: %s", (long long)frame, SDL_GetError());
    return 0;
}

void sk_speech_end(sk_speech_outcome outcome) {
    static const char* const kWords[] = {"completed", "interrupted", "skipped by the player"};
    int64_t position;
    if (!S.track || S.current < 0) return;
    position = MIX_GetTrackPlaybackPosition(S.track);
    if (MIX_TrackPlaying(S.track)) MIX_StopTrack(S.track, 0);
    if (position < 0) position = 0;
    if (outcome == SK_SPEECH_COMPLETED || position > S.frames) position = S.frames;
    S.stats.frames_consumed += (uint64_t)position;
    if (outcome == SK_SPEECH_SKIPPED) S.stats.skipped++;
    else if (outcome == SK_SPEECH_INTERRUPTED) S.stats.interrupted++;
    else S.stats.completed++;
    host_log("speech", "modern playback %s, frames consumed %lld of %lld", kWords[outcome], (long long)position, (long long)S.frames);
    S.current = -1;
}

void sk_speech_cancel(int interrupted) { sk_speech_end(interrupted ? SK_SPEECH_INTERRUPTED : SK_SPEECH_COMPLETED); }

sk_speech_stats sk_speech_get_stats(void) { return S.stats; }

void sk_speech_note_duplicate(void) {
    S.stats.duplicates_prevented++;
    host_log("speech", "duplicate playback prevented");
}

void sk_speech_note_suppressed(void) {
    S.stats.duplicates_prevented++;
    S.stats.bad_restarts++;
    host_log_perf("speech", "legacy playback suppressed: the game restarted a speech SDL3_mixer already finished");
}

void sk_speech_note_fallback(const char* reason) {
    S.stats.fallbacks++;
    host_log("speech", "fallback to the game's own stream: %s", reason);
}

void sk_speech_note_released(int stream_complete) {
    host_log("speech", "game stream %s, session released", stream_complete ? "completed" : "released before its end");
}
