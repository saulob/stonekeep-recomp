#include "sk_audio.h"

#include "audio/audio_log.h"
#include "audio/sk_mixer.h"
#include "audio/sk_opl.h"
#include "audio/sk_speech.h"
#include "audio/sk_synth.h"
#include "sk_audio_diag.h"

static sk_audio_settings g_settings = {0, 100, 100, 100, 100};

static int clamp_percent(int value) {
    return value < 0 ? 0 : value > 100 ? 100 : value;
}

sk_audio_settings sk_audio_default_settings(void) {
    sk_audio_settings settings = {0, 100, 100, 100, 100};
    return settings;
}

void sk_audio_configure(const sk_audio_settings* settings) {
    g_settings.mute = settings->mute != 0;
    g_settings.master = clamp_percent(settings->master);
    g_settings.music = clamp_percent(settings->music);
    g_settings.sfx = clamp_percent(settings->sfx);
    g_settings.voice = clamp_percent(settings->voice);
    audio_master(g_settings.mute ? 0 : g_settings.master * 127 / 100);
}

int sk_audio_gain(sk_audio_group group) {
    if (g_settings.mute) return 0;
    int percent = group == SK_GROUP_MUSIC ? g_settings.music : group == SK_GROUP_SFX ? g_settings.sfx : g_settings.voice;
    return g_settings.master * percent * 127 / 10000;
}

int sk_audio_start(int headless, const char* wav_path) {
    return headless ? audio_init_headless(wav_path) : audio_init(0);
}

void sk_audio_shutdown(void) {
    if (sk_synth_active()) {
        uint64_t frames;
        int peak;
        sk_synth_counters(&frames, &peak);
        host_log("music", "synthesized %llu frames, at most %d voices at once", (unsigned long long)frames, peak);
    }
    if (sk_opl_active()) {
        uint64_t frames;
        int peak;
        sk_opl_counters(&frames, &peak);
        host_log("music", "OPL3 synthesized %llu frames, at most %d of 9 voices at once", (unsigned long long)frames, peak);
    }
    sk_opl_free_banks();
    sk_synth_stop();
    sk_speech_stop_engine();
    audio_stop_all();
    audio_shutdown();
    sk_audio_diag_close();
}
