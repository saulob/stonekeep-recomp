/* sk_opl.h - the game's music on an emulated OPL3 (Nuked-OPL3), driven like Stonekeep's own Sound Blaster FM driver with
 * the instrument banks of the player's installation, in the shared float mixer (no audio device of its own). */
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Validates and keeps MELODIC.BNK and DRUM.BNK; 0 with the cause in sk_opl_error. */
int sk_opl_load_banks(const uint8_t* melodic, size_t melodic_size, const uint8_t* drum, size_t drum_size);
int sk_opl_banks_loaded(void);
void sk_opl_free_banks(void);
/* Resets the chip and puts it in the mixer (once) as the music's synthesizer; needs the banks. 0 with the cause in
 * sk_opl_error. */
int sk_opl_start(void);
/* The music moved to another synthesizer: the voices are keyed off and the chip fades out over a quarter second, then
 * stays silent in the mixer until it starts again. */
void sk_opl_release(void);
/* Takes the chip out of the mixer at once (shutdown). */
void sk_opl_stop(void);
int sk_opl_active(void);
const char* sk_opl_error(void);
/* A summary for the log: emulator and revision, driver model, banks, output rate. */
const char* sk_opl_description(void);
/* One MIDI channel message for the FM driver. */
void sk_opl_message(const uint8_t* message, int length);
/* Keys every voice off; they fade with their own release. */
void sk_opl_silence(void);
/* Voices that hold a note now. */
int sk_opl_sounding(void);
/* Frames the chip wrote and the most voices it played at once, since it started. */
void sk_opl_counters(uint64_t* frames, int* peak_voices);
/* Adds `frames` stereo float frames from the chip (what the mixer pulls; also for tests). */
void sk_opl_render(float* stereo, uint32_t frames);

#ifdef __cplusplus
}
#endif
