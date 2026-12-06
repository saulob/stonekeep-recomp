#include "sk_levels.h"

#include <stdatomic.h>

static atomic_int g_changed;

int sk_option_clamp(int setting) { return setting < 0 ? 0 : setting > SK_OPTION_MAX ? SK_OPTION_MAX : setting; }

int sk_music_midi_volume(int setting) { return sk_option_clamp(setting) * SK_MIDI_FULL / SK_OPTION_MAX; }

int sk_music_target(int song_volume, int applied, int live) {
    live = sk_option_clamp(live);
    applied = sk_option_clamp(applied);
    if (song_volume < 0) song_volume = 0;
    if (song_volume > SK_MIDI_FULL) song_volume = SK_MIDI_FULL;
    if (live == applied) return song_volume;
    if (applied == 0) return sk_music_midi_volume(live);
    const int scaled = song_volume * live / applied;
    return scaled > SK_MIDI_FULL ? SK_MIDI_FULL : scaled;
}

int sk_music_ramp(int current, int target, int step) {
    if (step < 1) step = 1;
    if (target > current + step) return current + step;
    if (target < current - step) return current - step;
    return target;
}

int sk_speech_volume_word(int setting) { return 3276 * (sk_option_clamp(setting) + 1) + 7; }

int sk_effect_percent(int setting) { return sk_option_clamp(setting) * 100 / SK_OPTION_MAX; }

int sk_mouse_percent(int setting) {
    static const int ratio[10] = {200, 180, 160, 140, 120, 100, 90, 80, 70, 50};
    return 10000 / ratio[sk_option_clamp(setting)];
}

void sk_option_adjusted(void (*lifted)(void)) {
    lifted();
    atomic_store(&g_changed, 1);
}

int sk_options_take_changed(void) { return atomic_exchange(&g_changed, 0); }
