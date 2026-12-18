/* The frequency, pitch bend and volume tables are those of libADLMIDI's src/models/model_hmi_sos.c (MIT, Copyright (c)
 * 2025-2026 Vitaly Novichkov); they match the ones in Stonekeep's own fmmidi3 byte for byte. The rest follows that
 * driver's code, its quirks included. */
#include "hmi_opl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const uint32_t k_frequency[103] = {
    0x0157, 0x016B, 0x0181, 0x0198, 0x01B0, 0x01CA, 0x01E5, 0x0202, 0x0220, 0x0241, 0x0263, 0x0287,
    0x0557, 0x056B, 0x0581, 0x0598, 0x05B0, 0x05CA, 0x05E5, 0x0602, 0x0620, 0x0641, 0x0663, 0x0687,
    0x0957, 0x096B, 0x0981, 0x0998, 0x09B0, 0x09CA, 0x09E5, 0x0A02, 0x0A20, 0x0A41, 0x0A63, 0x0A87,
    0x0D57, 0x0D6B, 0x0D81, 0x0D98, 0x0DB0, 0x0DCA, 0x0DE5, 0x0E02, 0x0E20, 0x0E41, 0x0E63, 0x0E87,
    0x1157, 0x116B, 0x1181, 0x1198, 0x11B0, 0x11CA, 0x11E5, 0x1202, 0x1220, 0x1241, 0x1263, 0x1287,
    0x1557, 0x156B, 0x1581, 0x1598, 0x15B0, 0x15CA, 0x15E5, 0x1602, 0x1620, 0x1641, 0x1663, 0x1687,
    0x1957, 0x196B, 0x1981, 0x1998, 0x19B0, 0x19CA, 0x19E5, 0x1A02, 0x1A20, 0x1A41, 0x1A63, 0x1A87,
    0x1D57, 0x1D6B, 0x1D81, 0x1D98, 0x1DB0, 0x1DCA, 0x1DE5, 0x1E02, 0x1E20, 0x1E41, 0x1E63, 0x1E87,
    0x1EAE, 0x1EB7, 0x1F02, 0x1F30, 0x1F60, 0x1F94, 0x1FCA};

static const uint32_t k_bend[12] = {0x144, 0x132, 0x121, 0x110, 0x101, 0xF8, 0xE5, 0xD8, 0xCC, 0xC1, 0xB6, 0xAC};

static const uint8_t k_volume[68] = {
    0x3F, 0x3A, 0x35, 0x30, 0x2C, 0x29, 0x25, 0x24, 0x23, 0x22, 0x21, 0x20, 0x1F, 0x1E, 0x1D, 0x1C,
    0x1B, 0x1A, 0x19, 0x18, 0x17, 0x16, 0x15, 0x14, 0x13, 0x12, 0x11, 0x10, 0x0F, 0x0E, 0x0E, 0x0D,
    0x0D, 0x0C, 0x0C, 0x0B, 0x0B, 0x0A, 0x0A, 0x09, 0x09, 0x08, 0x08, 0x07, 0x07, 0x06, 0x06, 0x06,
    0x05, 0x05, 0x05, 0x04, 0x04, 0x04, 0x04, 0x03, 0x03, 0x03, 0x02, 0x02, 0x02, 0x01, 0x01, 0x00};

static const uint8_t k_modulator[HMI_OPL_VOICES] = {0x00, 0x01, 0x02, 0x08, 0x09, 0x0A, 0x10, 0x11, 0x12};
static const uint8_t k_carrier[HMI_OPL_VOICES] = {0x03, 0x04, 0x05, 0x0B, 0x0C, 0x0D, 0x13, 0x14, 0x15};

static uint32_t read16(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t read32(const uint8_t* p) { return read16(p) | read16(p + 2) << 16; }

static int bank_error(char* error, size_t size, const char* text) {
    if (error && size) snprintf(error, size, "%s", text);
    return 0;
}

/* fmmidi3 packs the operator fields of every record but the last two into register bytes, in place. */
static void pack_record(uint8_t* r) {
    r[0x0B] = (uint8_t)(r[0x0B] << 7 | r[0x0C] << 6 | r[0x07] << 5 | r[0x0D] << 4 | r[0x03]);
    r[0x02] = (uint8_t)(r[0x02] << 6 | r[0x0A]);
    r[0x05] = (uint8_t)(r[0x05] << 4 | r[0x08]);
    r[0x06] = (uint8_t)(r[0x06] << 4 | r[0x09]);
    r[0x0E] = (uint8_t)(r[0x04] << 1 | r[0x0E]);
    r[0x18] = (uint8_t)(r[0x18] << 7 | r[0x19] << 6 | r[0x14] << 5 | r[0x1A] << 4 | r[0x10]);
    r[0x0F] = (uint8_t)(r[0x0F] << 6 | r[0x17]);
    r[0x12] = (uint8_t)(r[0x12] << 4 | r[0x15]);
    r[0x13] = (uint8_t)(r[0x13] << 4 | r[0x16]);
}

int hmi_bank_load(hmi_bank* bank, const uint8_t* data, size_t size, char* error, size_t error_size) {
    memset(bank, 0, sizeof *bank);
    if (!data || size < HMI_BANK_HEADER) return bank_error(error, error_size, "the file is shorter than a bank header");
    if (size > HMI_BANK_LIMIT) return bank_error(error, error_size, "the file is larger than any instrument bank");
    if (memcmp(data + 2, "ADLIB-", 6) != 0) return bank_error(error, error_size, "the file has no ADLIB- bank signature");
    uint32_t used = read16(data + 8), total = read16(data + 10), names = read32(data + 12), records = read32(data + 16);
    if (used == 0 || used > total) return bank_error(error, error_size, "the bank's instrument counts are inconsistent");
    if (names < HMI_BANK_HEADER || names > size || (size - names) / HMI_BANK_NAME < used)
        return bank_error(error, error_size, "the bank's name table lies outside the file");
    if (records < HMI_BANK_HEADER || records > size || (size - records) / HMI_BANK_RECORD < used)
        return bank_error(error, error_size, "the bank's instrument records lie outside the file");
    bank->bytes = malloc(size);
    if (!bank->bytes) return bank_error(error, error_size, "out of memory");
    memcpy(bank->bytes, data, size);
    bank->size = size;
    bank->used = (uint16_t)used;
    bank->total = (uint16_t)total;
    bank->names = names;
    bank->records = records;
    for (uint32_t i = 0; i + 2 < used; ++i) pack_record(bank->bytes + records + i * HMI_BANK_RECORD);
    return 1;
}

void hmi_bank_free(hmi_bank* bank) {
    free(bank->bytes);
    memset(bank, 0, sizeof *bank);
}

const uint8_t* hmi_bank_record(const hmi_bank* bank, unsigned index) {
    if (!bank || !bank->bytes || index >= bank->used) return NULL;
    return bank->bytes + bank->records + (size_t)index * HMI_BANK_RECORD;
}

/* The driver indexes one stretch of its data: the end of the volume table, the frequencies, then the bend steps. Notes
 * below 12 and drum keys below 12 read the volume bytes as frequencies; past the bend steps nothing sounds. */
static uint32_t table_word(int index) {
    if (index >= -12 && index < 0) {
        const uint8_t* p = k_volume + 0x14 + 4 * (index + 12);
        return read32(p);
    }
    if (index >= 0 && index < 103) return k_frequency[index];
    if (index >= 103 && index < 115) return k_bend[index - 103];
    return 0;
}

uint32_t hmi_opl_frequency(int note) { return table_word(note - 12); }

static void both(hmi_opl* d, uint16_t reg, uint8_t value) {
    d->write(d->user, reg, value);
    d->write(d->user, (uint16_t)(0x100 | reg), value);
}

static uint8_t total_level(uint32_t volume, uint8_t level) {
    uint32_t attenuation = k_volume[(volume & 0xFF) >> 1];
    uint32_t out = ((64 - attenuation) << 1) * (64u - (level & 0x3Fu));
    return (uint8_t)((0x2000u - out) >> 7);
}

static uint32_t channel_level(const hmi_opl* d, uint32_t volume, int voice) {
    return (uint8_t)((((volume << 7) / 127) * d->voice_velocity[voice]) >> 7);
}

static void voice_off(hmi_opl* d, int v) {
    if (!d->note[v]) return;
    d->block[v] &= 0xDF;
    both(d, (uint16_t)(0xB0 + v), d->block[v]);
    d->note[v] = 0;
}

static void set_frequency(hmi_opl* d, int v, uint32_t frequency, int retrigger) {
    d->block[v] = (uint8_t)((frequency >> 8) | 0x20);
    both(d, (uint16_t)(0xA0 + v), (uint8_t)frequency);
    if (retrigger) both(d, (uint16_t)(0xB0 + v), d->block[v] & 0xDF);
    both(d, (uint16_t)(0xB0 + v), d->block[v]);
}

/* 32-bit unsigned arithmetic as in the driver, wrap-arounds included. The downward step reads the bend range of the
 * channel numbered like the voice: a driver slip kept as is. */
static uint32_t bent_frequency(const hmi_opl* d, uint32_t bend, int note, int v) {
    const int index = note - 12;
    const uint32_t step = (uint32_t)index % 12;
    const uint32_t range = d->bend_range[d->voice_channel[v] & 15];
    uint32_t frequency = table_word(index), octave = frequency & 0x1C00, number = frequency & 0x3FF, delta, factor;
    if (bend < 0x40) {
        factor = ((0x3F - bend) * 1000) >> 6;
        delta = frequency - table_word(index - (int)d->bend_range[v]);
        if (delta > 0x2CF) delta = (number - table_word(103 + (int)range - 1)) & 0x3FF;
        delta = delta * factor / 1000;
        frequency -= delta;
    } else {
        factor = ((bend - 0x40) * 1000) >> 6;
        delta = table_word(index + (int)range) - frequency;
        if (delta > 0x2CF) {
            octave += 0x400;
            number = table_word(103 + 11 - (int)step);
            frequency = octave | number;
            delta = table_word(index + (int)range) - frequency;
        }
        delta = delta * factor / 1000;
        frequency += delta;
    }
    return frequency;
}

static void load_instrument(hmi_opl* d, int v, const uint8_t* r) {
    const uint8_t mod = k_modulator[v], car = k_carrier[v];
    const uint8_t connection = (uint8_t)((r[0x0E] & 0x1F) | 0x20);
    d->release[car] = r[0x13];
    d->release[mod] = r[0x06];
    both(d, (uint16_t)(0x20 + mod), r[0x0B]);
    both(d, (uint16_t)(0x40 + mod), r[0x02]);
    d->level[mod] = r[0x02];
    both(d, (uint16_t)(0x60 + mod), r[0x05]);
    both(d, (uint16_t)(0x80 + mod), r[0x06]);
    /* Each voice plays on both register banks: bank 0 to the right output only, bank 1 to the left only. */
    d->write(d->user, (uint16_t)(0xC0 + v), connection);
    d->write(d->user, (uint16_t)(0x1C0 + v), (uint8_t)((connection & 0xDF) | 0x10));
    both(d, (uint16_t)(0xE0 + mod), r[0x1C]);
    both(d, (uint16_t)(0x20 + car), r[0x18]);
    d->level[car] = r[0x0F];
    both(d, (uint16_t)(0x60 + car), r[0x12]);
    both(d, (uint16_t)(0x80 + car), r[0x13]);
    both(d, (uint16_t)(0xE0 + car), r[0x1D]);
}

static int allocate(const hmi_opl* d, uint32_t channel) {
    for (int v = 0; v < HMI_OPL_VOICES; ++v)
        if (!d->note[v]) return v;
    for (uint32_t c = 0; c < HMI_OPL_CHANNELS; ++c) {
        if (d->bent[c]) continue;
        for (int v = 0; v < HMI_OPL_VOICES; ++v)
            if (d->voice_channel[v] == c) return v;
    }
    return (int)(channel >= 9 ? channel - 9 : channel);
}

/* The melodic instrument's connection byte decides whether the modulator follows the level: for a drum voice too. */
static int scales_modulator(const hmi_opl* d, uint32_t channel) {
    const uint8_t* r = hmi_bank_record(d->melodic, d->program[channel & 15]);
    return r && r[0x0E] == 0;
}

static void pan(hmi_opl* d, uint32_t channel, uint32_t value) {
    d->pan[channel] = value;
    const uint32_t side = (uint8_t)((value < 0x40 ? value : 0x7F - value) << 1);
    const uint16_t bank = value < 0x40 ? 0x100 : 0x000;
    for (int v = 0; v < HMI_OPL_VOICES; ++v) {
        if (!d->note[v] || d->voice_channel[v] != channel) continue;
        const uint32_t level = channel_level(d, d->volume[channel], v);
        const uint8_t tl = total_level((uint8_t)((((level << 7) / 127) * side) >> 7), d->level[k_carrier[v]]);
        d->write(d->user, (uint16_t)(bank | (0x40 + k_carrier[v])), (uint8_t)((d->level[k_carrier[v]] & 0xC0) | tl));
        if (scales_modulator(d, d->voice_channel[v]))
            d->write(d->user, (uint16_t)(bank | (0x40 + k_modulator[v])), (uint8_t)((d->level[k_modulator[v]] & 0xC0) | tl));
    }
}

static void note_on(hmi_opl* d, uint32_t channel, uint32_t note, uint32_t velocity) {
    const int drum = channel == 9;
    const uint8_t* r = drum ? hmi_bank_record(d->drum, note) : hmi_bank_record(d->melodic, d->program[channel]);
    if (!r) return;
    const int v = allocate(d, channel);
    const uint8_t mod = k_modulator[v], car = k_carrier[v];
    voice_off(d, v);
    d->voice_channel[v] = channel;
    for (int i = 0; i < 5; ++i) {
        both(d, (uint16_t)(0x80 + car), d->release[car] | 0x0F);
        both(d, (uint16_t)(0x80 + mod), d->release[mod] | 0x0F);
    }
    load_instrument(d, v, r);
    d->voice_velocity[v] = velocity;
    const uint8_t tl = total_level(channel_level(d, d->volume[channel], v), d->level[car]);
    if (drum) {
        both(d, (uint16_t)(0x40 + car), (uint8_t)((d->level[car] & 0xC0) | tl));
    } else {
        if (r[0x0E] == 0) {
            d->write(d->user, (uint16_t)(0x140 + mod), (uint8_t)((d->level[mod] & 0xC0) | tl));
            d->write(d->user, (uint16_t)(0x040 + mod), (uint8_t)((d->level[mod] & 0xC0) | tl));
        }
        d->write(d->user, (uint16_t)(0x140 + car), (uint8_t)((d->level[car] & 0xC0) | tl));
        d->write(d->user, (uint16_t)(0x040 + car), (uint8_t)((d->level[car] & 0xC0) | tl));
    }
    d->note[v] = (uint8_t)note;
    pan(d, channel, d->pan[channel]);
    if (drum) {
        const uint8_t key = d->drum->bytes[d->drum->names + note * HMI_BANK_NAME + 2];
        set_frequency(d, v, hmi_opl_frequency(key), 1);
        return;
    }
    set_frequency(d, v, hmi_opl_frequency((int)note), 1);
    if (d->bent[channel]) set_frequency(d, v, bent_frequency(d, d->bend[channel], (int)note, v), 0);
}

static void note_off(hmi_opl* d, uint32_t channel, uint32_t note, uint32_t velocity) {
    if (d->sustain[channel] && d->queued[channel] < HMI_OPL_SUSTAIN_QUEUE) {
        uint8_t* entry = d->queue[channel][d->queued[channel]++];
        entry[0] = (uint8_t)note;
        entry[1] = (uint8_t)velocity;
        entry[2] = (uint8_t)channel;
        return;
    }
    for (int v = 0; v < HMI_OPL_VOICES; ++v)
        if (d->note[v] == note && d->voice_channel[v] == channel) voice_off(d, v);
}

static void set_volume(hmi_opl* d, uint32_t channel, uint32_t value) {
    d->volume[channel] = value;
    for (int v = 0; v < HMI_OPL_VOICES; ++v) {
        if (!d->note[v] || d->voice_channel[v] != channel) continue;
        const uint8_t tl = total_level(channel_level(d, value, v), d->level[k_carrier[v]]);
        both(d, (uint16_t)(0x40 + k_carrier[v]), (uint8_t)((d->level[k_carrier[v]] & 0xC0) | tl));
        if (scales_modulator(d, channel))
            both(d, (uint16_t)(0x40 + k_modulator[v]), (uint8_t)((d->level[k_modulator[v]] & 0xC0) | tl));
    }
}

/* Reset Controllers and All Notes Off restore the velocity of the voice numbered like the channel: a driver slip. */
static void reset_channel(hmi_opl* d, uint32_t channel) {
    d->volume[channel] = 127;
    if (channel < HMI_OPL_VOICES) d->voice_velocity[channel] = 127;
    d->sustain[channel] = 0;
}

static void controller(hmi_opl* d, uint32_t channel, uint32_t number, uint32_t value) {
    switch (number) {
    case 7: set_volume(d, channel, value); break;
    case 10: pan(d, channel, value); break;
    case 64:
        d->sustain[channel] = value;
        while (!value && d->queued[channel]) {
            const uint8_t* entry = d->queue[channel][--d->queued[channel]];
            note_off(d, entry[2] & 15, entry[0], entry[1]);
        }
        break;
    case 102: d->bend_range[channel] = value; break;
    case 121:
        reset_channel(d, channel);
        d->bend[channel] = 0x40;
        d->bend_range[channel] = 2;
        break;
    case 123:
        reset_channel(d, channel);
        for (int v = 0; v < HMI_OPL_VOICES; ++v)
            if (d->voice_channel[v] == channel) voice_off(d, v);
        break;
    default: break;
    }
}

static void pitch_bend(hmi_opl* d, uint32_t channel, uint32_t value) {
    if (channel == 9) return;
    d->bend[channel] = value;
    d->bent[channel] = 1;
    for (int v = 0; v < HMI_OPL_VOICES; ++v)
        if (d->note[v] && d->voice_channel[v] == channel) set_frequency(d, v, bent_frequency(d, value, d->note[v], v), 0);
}

void hmi_opl_message(hmi_opl* d, const uint8_t* m, int length) {
    if (!d->write || length < 2) return;
    const uint32_t channel = m[0] & 15u, a = m[1] & 0x7Fu, b = length > 2 ? m[2] & 0x7Fu : 0;
    switch (m[0] & 0xF0) {
    case 0x80: note_off(d, channel, a, b); break;
    case 0x90:
        if (b) note_on(d, channel, a, b);
        else note_off(d, channel, a, b);
        break;
    case 0xB0:
        if (length > 2) controller(d, channel, a, b);
        break;
    case 0xC0: d->program[channel] = a; break;
    case 0xE0:
        if (length > 2) pitch_bend(d, channel, b);
        break;
    default: break;
    }
}

void hmi_opl_silence(hmi_opl* d) {
    if (!d->write) return;
    for (uint32_t c = 0; c < HMI_OPL_CHANNELS; ++c) {
        d->sustain[c] = 0;
        d->queued[c] = 0;
    }
    for (int v = 0; v < HMI_OPL_VOICES; ++v) voice_off(d, v);
}

int hmi_opl_sounding(const hmi_opl* d) {
    int count = 0;
    for (int v = 0; v < HMI_OPL_VOICES; ++v) count += d->note[v] != 0;
    return count;
}

void hmi_opl_init(hmi_opl* d, const hmi_bank* melodic, const hmi_bank* drum, hmi_opl_write_fn write, void* user) {
    memset(d, 0, sizeof *d);
    d->melodic = melodic;
    d->drum = drum;
    d->write = write;
    d->user = user;
    for (int v = 0; v < HMI_OPL_VOICES; ++v) d->voice_velocity[v] = 127;
    for (int c = 0; c < HMI_OPL_CHANNELS; ++c) {
        d->volume[c] = 127;
        d->pan[c] = 0x40;
        d->bend[c] = 0x40;
        d->bend_range[c] = 2;
    }
    if (!write) return;
    write(user, 0x105, 0x01);
    write(user, 0x104, 0x00);
    for (int v = 0; v < HMI_OPL_VOICES; ++v) both(d, (uint16_t)(0xB0 + v), 0);
    write(user, 0xBD, 0x00);
}
