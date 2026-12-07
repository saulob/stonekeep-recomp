/* sk_mixer.h - the game's sound API (voices that play PCM from guest memory, streamed blocks, synthesizers) on the shared
 * float mixer and its SDL3 output (audio_mixer.c, audio_pacer.c, sdl_audio.c). */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 0: the SDL3 device; 1: no device, the mix is pulled by audio_render. Returns 1 when a device is open. */
int audio_init(int silent);
/* A run with no device: SDL's dummy driver paces the same pacer and mixer as a device would, and what it is sent is written
 * to `wav` (16-bit stereo) when that is given. */
int audio_init_headless(const char* wav);
void audio_shutdown(void);
/* Writes what the device is sent (16-bit stereo WAV) to `path` from now on; 0 when there is no output to tap. */
int audio_capture_wav(const char* path);
int audio_rate(void);
int audio_live(void);
void audio_render(int16_t* stereo, int frames);

/* Returns a voice id (0 = not played). vol 0..127, pan 0..127 (64 centre); ch 1 or 2 (interleaved; a stereo voice ignores
 * pan); loop is how many times to repeat after the first play, -1 for ever. 8-bit data is unsigned. */
int audio_play_ch(const void* data, uint32_t bytes, int bits, int is_signed, int ch, int rate, int vol, int pan, int loop);
/* A synthesizer: `fn` adds stereo float frames at audio_rate() on the mixing thread; it must not call audio_*. */
typedef void (*audio_synth_fn)(float* stereo, uint32_t frames, void* user);
int audio_play_synth(audio_synth_fn fn, void* user, int vol);
/* What the voice plays with no gap when its block ends: 0 when one waits already or the voice has ended. */
int audio_queue(int id, const void* data, uint32_t bytes);
int audio_queued(int id);
void audio_stop(int id);
int audio_playing(int id);
/* Frames into the block playing, -1 when the voice has ended. */
int audio_frames(int id);
void audio_set(int id, int vol, int pan, int rate); /* -1 leaves a field */
void audio_loop(int id, int loop);
void audio_pause(int id, int paused);
void audio_stop_all(void);
void audio_master(int vol);

typedef struct {
    const char* driver;
    int rate;
    int live;
    uint64_t mixed_frames, clipped_samples, limited_frames;
    float lowest_gain;
    float peak;
    uint64_t underruns, backlog_drops, producer_stalls;
    uint32_t queue_target_periods;
    uint64_t mix_calls, mix_total_ns, mix_max_ns;
    unsigned voices_started, voices_stolen, blocks_queued, streams_ended;
} audio_diagnostics_t;
void audio_get_diagnostics(audio_diagnostics_t* out);
int audio_underruns(void);

/* The log hook; the host's own line writer. `perf` lines are for Detailed logging. */
void audio_set_logger(void (*write)(const char* line, int perf));

#ifdef __cplusplus
}
#endif
