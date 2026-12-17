/* The curves of the game's Options menu (Music, Sound FX, Mouse Sensitivity: each 0..9), as SK.EXE applies them. No
 * Windows, no guest memory. */
#ifndef SK_LEVELS_H
#define SK_LEVELS_H

#ifdef __cplusplus
extern "C" {
#endif

enum {
    SK_OPTION_MAX = 9,
    SK_MUSIC_VOLUME_VA = 0x69C6C6, /* the game's words: 0..9 */
    SK_SFX_VOLUME_VA = 0x69C6C2,
    SK_MOUSE_SENSITIVITY_VA = 0x69C6A6,
    SK_SPEECH_VOLUME_VA = 0x6385F0, /* dwords the speech loop builds its amplitude tables from (0x430FF6) */
    SK_SPEECH_VOLUME_ALT_VA = 0x6385F4,
    SK_MIDI_FULL = 127
};

/* The game's cursor (handler 0x4A6CE6, set 0x469FCA): position and limits in picture pixels, and what gates the handler. */
enum {
    SK_CURSOR_X_VA = 0x504A98,
    SK_CURSOR_Y_VA = 0x504A94,
    SK_CURSOR_MIN_X_VA = 0x638AE0,
    SK_CURSOR_MIN_Y_VA = 0x638AE4,
    SK_CURSOR_MAX_X_VA = 0x638AE8,
    SK_CURSOR_MAX_Y_VA = 0x638AF0,
    SK_CURSOR_INSTALLED_VA = 0x4E3872,
    SK_CURSOR_ENABLED_VA = 0x69C504,
    SK_CURSOR_LOCKED_VA = 0x4E5415,
    SK_CURSOR_SCALE_SET_VA = 0x4E5417,
    SK_CURSOR_SCALE_VA = 0x638914, /* 0x280: the handler halves the driver's x */
    SK_CURSOR_SCALE_HALVED = 0x280
};

int sk_option_clamp(int setting);

/* A song's MIDI volume for a Music setting: the game's setting * 127 / 9 (0x46FAC8). */
int sk_music_midi_volume(int setting);
/* The level the song plays at now. `song_volume`: what the game last gave the song (0..127) while the Music setting was
 * `applied`; `live`: the setting now. Equal settings keep the game's own volume, its fade included. */
int sk_music_target(int song_volume, int applied, int live);
/* One step of at most `step` from `current` toward `target`, so a change never jumps. */
int sk_music_ramp(int current, int target, int step);

/* What 0x43090C stores for a Sound FX setting: 3276 * (n + 1) + 7. The speech tables scale by it / 32768. */
int sk_speech_volume_word(int setting);
/* The effects' share (0..100) of the game's volume for a Sound FX setting: n / 9 (0x470715). */
int sk_effect_percent(int setting);

/* The pointer's speed for a Mouse Sensitivity setting, in percent of the neutral speed (setting 5). It is the inverse of
 * the game's mickeys-per-8-pixels table (0x4E541B): 200 180 160 140 120 100 90 80 70 50. */
int sk_mouse_percent(int setting);

/* The Options menu's adjusters (0x422D69 music, 0x422D9F sound FX, 0x422E2F mouse) run the game's own code, then note that a
 * value was changed by the player, so CONFIG can follow. A save that restores the values does not call them. */
void sk_option_adjusted(void (*lifted)(void));
/* 1 once after a change. */
int sk_options_take_changed(void);

#ifdef __cplusplus
}
#endif

#endif
