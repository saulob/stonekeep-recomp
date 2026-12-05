/* sk_speech.h - whole character speeches played by SDL3_mixer from the VOICES file, instead of the game's 4096-byte HMI blocks.
 * The SDL3_mixer mixer renders to memory (MIX_Generate); its output is a generator of the shared float mixer. */
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint64_t started, completed, interrupted, skipped, duplicates_prevented, fallbacks, bad_restarts, frames_total, frames_consumed;
} sk_speech_stats;

typedef enum { SK_SPEECH_COMPLETED, SK_SPEECH_INTERRUPTED, SK_SPEECH_SKIPPED } sk_speech_outcome;

/* Creates the memory mixer and puts it in the shared mixer; 0 with the reason in sk_speech_error. */
int sk_speech_start(void);
void sk_speech_stop_engine(void);
int sk_speech_active(void);
const char* sk_speech_error(void);
const char* sk_speech_version(void);

/* Reads the VOICES directory (and the first bytes of each entry) so a speech can be recognised and loaded alone. */
int sk_speech_open_voices(const char* path);
int sk_speech_entry_count(void);
const char* sk_speech_entry_name(int entry);
/* The PCM length of an entry, and a read of its PCM (what a test or a tool compares against). */
uint32_t sk_speech_entry_bytes(int entry);
/* The subtitle pages of an entry: its text count, which the game reads into [0x4E4F50]. */
uint32_t sk_speech_entry_pages(int entry);
size_t sk_speech_read_entry(int entry, size_t offset, uint8_t* out, size_t bytes);
/* The resource the game is streaming: its header length (the game's own copy of it) and the first bytes it has read, which
 * the game passed through its volume tables (`even`/`odd`, 256 entries each, or NULL). -1 when none matches. */
int sk_speech_identify_stream(uint32_t total, const uint8_t* first, size_t length, const uint8_t* even, const uint8_t* odd);
/* The entry being played, or -1. */
int sk_speech_current(void);
/* Loads only this entry's PCM (through the same tables, so the game's volume is kept) and plays it from the start at `rate`. */
int sk_speech_play_entry(int entry, int rate, float gain, const uint8_t* even, const uint8_t* odd);
/* The same for PCM the caller holds (tools, tests). */
int sk_speech_play_pcm(const uint8_t* pcm, size_t bytes, int rate, int channels, const char* label, float gain);
void sk_speech_set_gain(float gain);
void sk_speech_pause(int paused);
/* Stops the clip; `interrupted` says the game cut it short. */
void sk_speech_cancel(int interrupted);
void sk_speech_end(sk_speech_outcome outcome);
/* Moves the playing clip to a source frame; 0 when there is no clip or the frame is past its end. */
int sk_speech_seek(int64_t frame);
/* The playing clip's length in source frames, 0 with none. */
int64_t sk_speech_frames(void);
int sk_speech_playing(void);
/* Notes a clip that ran to its end (call regularly). */
void sk_speech_poll(void);
/* The clip's frames played so far. */
int64_t sk_speech_position(void);
sk_speech_stats sk_speech_get_stats(void);
/* Renders `frames` stereo float frames straight from the SDL3_mixer mixer (what the shared mixer pulls). */
int sk_speech_render(float* stereo, uint32_t frames);
/* Chunks rendered so far; the clip's position can only change when this does. */
uint32_t sk_speech_mix_count(void);
/* Sleeps until a chunk after `seen` is rendered, sk_speech_wake is called or `timeout_ms` passes; 1 unless it timed out. */
int sk_speech_wait_mix(uint32_t seen, uint32_t timeout_ms);
/* Ends a sk_speech_wait_mix now, or the next one to start. Any thread. */
void sk_speech_wake(void);
void sk_speech_note_duplicate(void);
/* The game's own stream was played for a speech SDL3_mixer could not take / restarted one it had already finished. */
void sk_speech_note_fallback(const char* reason);
void sk_speech_note_suppressed(void);
void sk_speech_note_released(int stream_complete);

#ifdef __cplusplus
}
#endif
