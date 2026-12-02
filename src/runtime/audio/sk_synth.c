#include "sk_synth.h"

#include <fluidsynth.h>
#include <stdio.h>
#include <string.h>

#include "audio_log.h"
#include "sk_mixer.h"

enum { POLYPHONY = 128 };

static struct {
    fluid_settings_t* settings;
    fluid_synth_t* synth;
    int voice;
    int peak_voices;
    uint64_t frames;
    char error[256];
    char description[256];
} S;

const char* sk_synth_error(void) { return S.error; }
const char* sk_synth_description(void) { return S.description; }
int sk_synth_active(void) { return S.synth != NULL; }

static void log_fluid(int level, const char* message, void* user) {
    (void)user;
    host_log("music", "FluidSynth %s: %s", level <= FLUID_ERR ? "error" : "warning", message);
}

static int fail(const char* what) {
    snprintf(S.error, sizeof S.error, "%s", what);
    sk_synth_stop();
    return 0;
}

void sk_synth_render(float* stereo, uint32_t frames) {
    int voices;
    if (!S.synth) return;
    fluid_synth_write_float(S.synth, (int)frames, stereo, 0, 2, stereo, 1, 2);
    S.frames += frames;
    voices = fluid_synth_get_active_voice_count(S.synth);
    if (voices > S.peak_voices) S.peak_voices = voices;
}

static void pull(float* stereo, uint32_t frames, void* user) {
    (void)user;
    sk_synth_render(stereo, frames);
}

int sk_synth_start(const char* soundfont) {
    char version[32];
    S.error[0] = 0;
    if (S.synth) return 1;
    fluid_set_log_function(FLUID_PANIC, log_fluid, NULL);
    fluid_set_log_function(FLUID_ERR, log_fluid, NULL);
    fluid_set_log_function(FLUID_WARN, log_fluid, NULL);
    fluid_set_log_function(FLUID_INFO, NULL, NULL);
    fluid_set_log_function(FLUID_DBG, NULL, NULL);
    S.settings = new_fluid_settings();
    if (!S.settings) return fail("FluidSynth settings could not be created");
    fluid_settings_setnum(S.settings, "synth.sample-rate", audio_rate());
    fluid_settings_setint(S.settings, "synth.polyphony", POLYPHONY);
    fluid_settings_setnum(S.settings, "synth.gain", 0.4);
    fluid_settings_setint(S.settings, "synth.reverb.active", 1);
    fluid_settings_setint(S.settings, "synth.chorus.active", 1);
    fluid_settings_setstr(S.settings, "synth.midi-bank-select", "gm");
    S.synth = new_fluid_synth(S.settings);
    if (!S.synth) return fail("FluidSynth could not create the synthesizer");
    if (!soundfont || !*soundfont) return fail("no SoundFont was found next to the game");
    if (fluid_synth_sfload(S.synth, soundfont, 1) == FLUID_FAILED) return fail("the SoundFont could not be loaded");
    fluid_synth_set_interp_method(S.synth, -1, FLUID_INTERP_4THORDER);
    fluid_synth_set_reverb_group_roomsize(S.synth, -1, 0.4);
    fluid_synth_set_reverb_group_damp(S.synth, -1, 0.3);
    fluid_synth_set_reverb_group_width(S.synth, -1, 0.5);
    fluid_synth_set_reverb_group_level(S.synth, -1, 0.45);
    fluid_synth_set_chorus_group_nr(S.synth, -1, 3);
    fluid_synth_set_chorus_group_level(S.synth, -1, 1.2);
    fluid_synth_set_chorus_group_speed(S.synth, -1, 0.3);
    fluid_synth_set_chorus_group_depth(S.synth, -1, 6.0);
    fluid_synth_set_chorus_group_type(S.synth, -1, FLUID_CHORUS_MOD_SINE);
    S.voice = audio_play_synth(pull, NULL, 127);
    if (!S.voice) return fail("the mixer has no room for the synthesizer");
    snprintf(version, sizeof version, "%s", fluid_version_str());
    snprintf(S.description, sizeof S.description, "FluidSynth %s, %d voices, 4th-order interpolation, reverb and chorus on, SoundFont %s",
             version, POLYPHONY, soundfont);
    return 1;
}

void sk_synth_stop(void) {
    if (S.voice) audio_stop(S.voice);
    if (S.synth) delete_fluid_synth(S.synth);
    if (S.settings) delete_fluid_settings(S.settings);
    S.voice = 0;
    S.synth = NULL;
    S.settings = NULL;
}

void sk_synth_counters(uint64_t* frames, int* peak_voices) {
    if (frames) *frames = S.frames;
    if (peak_voices) *peak_voices = S.peak_voices;
}

void sk_synth_message(const uint8_t* m, int length) {
    int channel, a, b;
    if (!S.synth || length < 1) return;
    if (m[0] == 0xF0) {
        fluid_synth_sysex(S.synth, (const char*)m + 1, length - 1, NULL, NULL, NULL, 0);
        return;
    }
    channel = m[0] & 15;
    a = length > 1 ? m[1] & 0x7F : 0;
    b = length > 2 ? m[2] & 0x7F : 0;
    switch (m[0] & 0xF0) {
    case 0x80: fluid_synth_noteoff(S.synth, channel, a); break;
    case 0x90:
        if (b) fluid_synth_noteon(S.synth, channel, a, b);
        else fluid_synth_noteoff(S.synth, channel, a);
        break;
    case 0xA0: fluid_synth_key_pressure(S.synth, channel, a, b); break;
    case 0xB0: fluid_synth_cc(S.synth, channel, a, b); break;
    case 0xC0: fluid_synth_program_change(S.synth, channel, a); break;
    case 0xD0: fluid_synth_channel_pressure(S.synth, channel, a); break;
    case 0xE0: fluid_synth_pitch_bend(S.synth, channel, a | (b << 7)); break;
    default: break;
    }
}
