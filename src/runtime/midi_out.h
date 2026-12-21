#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*sk_midi_sink)(const uint8_t* message, int length, void* user);

int sk_midi_message_length(uint8_t status);
int sk_midi_parse(const uint8_t* data, size_t size, sk_midi_sink sink, void* user);

int sk_midi_open_device(void);
void sk_midi_set_recorder(sk_midi_sink recorder, void* user);
void sk_midi_set_volume(int gain127);
void sk_midi_send(const uint8_t* data, size_t size);
/* A song event; `fm` when the HMI sequencer would hand its track to the Sound Blaster FM driver. */
void sk_midi_send_track(const uint8_t* data, size_t size, int fm);
/* Moves the music between the OPL3 driver and the General MIDI synthesizer: the old one releases its notes, the new one
 * receives the channel state the song has set so far. */
void sk_midi_use_opl(int on);
int sk_midi_using_opl(void);
/* Forgets the channel state of every route (tests). */
void sk_midi_reset_state(void);
void sk_midi_close(void);

#ifdef __cplusplus
}
#endif
