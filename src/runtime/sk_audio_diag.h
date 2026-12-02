/* Opt-in capture of what the game hands the sound driver (--audio-diag <folder>): its sample structures and the PCM blocks as the
 * game leaves them in memory, before the mixer touches them. Never active in a normal session. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { SK_DIAG_BLOCK_START = 0, SK_DIAG_BLOCK_NEXT = 1, SK_DIAG_BLOCK_RESUME = 2 };

int sk_audio_diag_open(const char* folder);
void sk_audio_diag_close(void);
int sk_audio_diag_active(void);
void sk_audio_diag_event(const char* format, ...);
void sk_audio_diag_hex(const char* label, const uint8_t* bytes, uint32_t length);
/* blocks.bin: "SKBLK001", then records of five u32 (sequence, slot, kind, guest address, length) and the bytes. */
void sk_audio_diag_block(int slot, int kind, uint32_t guest, const uint8_t* data, uint32_t length);

#ifdef __cplusplus
}
#endif
