/* sk_synth.h - the game's music, synthesized: FluidSynth renders the HMP song's MIDI events with a SoundFont into the
 * shared float mixer (no audio device of its own). */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Opens the synthesizer on `soundfont` and puts it in the mixer; 0 with the cause in sk_synth_error. */
int sk_synth_start(const char* soundfont);
void sk_synth_stop(void);
int sk_synth_active(void);
const char* sk_synth_error(void);
/* A summary for the log: library version, SoundFont, polyphony, interpolation. */
const char* sk_synth_description(void);
/* One MIDI channel message (or a system exclusive one) from the song. */
void sk_synth_message(const uint8_t* message, int length);
/* Frames the synthesizer wrote and the most voices it played at once, since it started. */
void sk_synth_counters(uint64_t* frames, int* peak_voices);
/* Renders `frames` stereo float frames straight from the synthesizer (what the mixer pulls; also for tests). */
void sk_synth_render(float* stereo, uint32_t frames);

#ifdef __cplusplus
}
#endif
