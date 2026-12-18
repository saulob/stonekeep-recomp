/* hmi_opl.h - Stonekeep's OPL3 music driver (HMI SOS fmmidi3, HMIMDRV.386) as a register model: the MELODIC.BNK and
 * DRUM.BNK instrument banks and the MIDI messages become the OPL3 register writes the original driver makes. */
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { HMI_BANK_RECORD = 30, HMI_BANK_NAME = 12, HMI_BANK_HEADER = 20, HMI_BANK_LIMIT = 65536 };

/* A validated bank, its records packed into register bytes the way the driver packs them on load. */
typedef struct {
    uint8_t* bytes;
    size_t size;
    uint16_t used, total;
    uint32_t names, records;
} hmi_bank;

/* Copies and validates a bank file; 0 with the cause in `error`. */
int hmi_bank_load(hmi_bank* bank, const uint8_t* data, size_t size, char* error, size_t error_size);
void hmi_bank_free(hmi_bank* bank);
/* The packed 30-byte record of an instrument, NULL past the bank. */
const uint8_t* hmi_bank_record(const hmi_bank* bank, unsigned index);

typedef void (*hmi_opl_write_fn)(void* user, uint16_t reg, uint8_t value);

enum { HMI_OPL_VOICES = 9, HMI_OPL_CHANNELS = 16, HMI_OPL_SUSTAIN_QUEUE = 32 };

typedef struct {
    const hmi_bank* melodic;
    const hmi_bank* drum;
    hmi_opl_write_fn write;
    void* user;
    uint8_t note[HMI_OPL_VOICES];
    uint32_t voice_channel[HMI_OPL_VOICES];
    uint32_t voice_velocity[HMI_OPL_VOICES];
    uint8_t level[0x20];   /* the instrument's 0x40 byte per operator slot */
    uint8_t release[0x20]; /* the instrument's 0x80 byte per operator slot */
    uint8_t block[HMI_OPL_VOICES];
    uint32_t program[HMI_OPL_CHANNELS], volume[HMI_OPL_CHANNELS], pan[HMI_OPL_CHANNELS];
    uint32_t bend[HMI_OPL_CHANNELS], bent[HMI_OPL_CHANNELS], bend_range[HMI_OPL_CHANNELS];
    uint32_t sustain[HMI_OPL_CHANNELS], queued[HMI_OPL_CHANNELS];
    uint8_t queue[HMI_OPL_CHANNELS][HMI_OPL_SUSTAIN_QUEUE][3];
} hmi_opl;

/* Resets the driver state and the chip (OPL3 mode, all keys off); `write` receives register 0x000-0x1FF. */
void hmi_opl_init(hmi_opl* d, const hmi_bank* melodic, const hmi_bank* drum, hmi_opl_write_fn write, void* user);
/* One MIDI channel message as the HMI sequencer hands it to the driver. */
void hmi_opl_message(hmi_opl* d, const uint8_t* message, int length);
/* Keys every voice off and drops held notes: a stop, a pause or a change of synthesizer. */
void hmi_opl_silence(hmi_opl* d);
/* Voices that hold a note now. */
int hmi_opl_sounding(const hmi_opl* d);
/* The block/F-number word the driver keys a note with (0 for a note its tables do not reach). */
uint32_t hmi_opl_frequency(int note);

#ifdef __cplusplus
}
#endif
