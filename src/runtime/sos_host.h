#pragma once
#include <stdint.h>

#define SOS_SLOT_TABLE_VA 0x4F92E8u
#define SOS_SLOTS 32u
#define SOS_SAMPLE_SIZE 0x80u
#define SOS_DIGI_FILL_VA 0x7F000010u
#define SOS_DATA_SELECTOR 0x178u
#define SOS_CODE_SELECTOR 0x170u

enum {
    SOS_SAMPLE_DATA = 0x08,
    SOS_SAMPLE_LENGTH = 0x18,
    SOS_SAMPLE_BYTES_LEFT = 0x24,
    SOS_SAMPLE_FLAGS = 0x30,
    SOS_SAMPLE_VOLUME = 0x32,
    SOS_SAMPLE_ID = 0x34,
    SOS_SAMPLE_CHANNEL = 0x36,
    SOS_SAMPLE_LOOP_COUNT = 0x38,
    SOS_SAMPLE_CALLBACK = 0x3C,
    SOS_SAMPLE_PITCH = 0x44,
    SOS_SAMPLE_PROCESSED = 0x4C,
    SOS_SAMPLE_BYTE_LENGTH = 0x50,
    SOS_SAMPLE_PAN = 0x54,
};

enum {
    SOS_ACTIVE = 0x8000,
    SOS_LOOPING = 0x4000,
    SOS_FIRST_TIME = 0x2000,
    SOS_PITCH_SHIFT = 0x0400,
    SOS_PANNING = 0x0200,
    SOS_VOLUME = 0x0100,
    SOS_CALLBACK_PROCESSED = 0,
    SOS_CALLBACK_LOOPING = 1,
    SOS_CALLBACK_DONE = 2,
    SOS_INTERLEAVED = 3,
};

#ifdef __cplusplus
extern "C" {
#endif

void sk_sos_register_host_calls(void);
void sk_sos_digital_service(void);
void sk_sos_shutdown(void);
/* Presenter tick: the song's volume follows the Music setting while it plays; Sound FX changes are logged. */
void sk_sos_audio_tick(void);
/* Frames the presenter has shown, for the dialogue summary in the log. */
void sk_sos_set_frame_count(uint64_t (*count)(void));

#ifdef __cplusplus
}
#endif
