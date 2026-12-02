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
void sk_midi_close(void);

#ifdef __cplusplus
}
#endif
