#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { SK_GROUP_MUSIC, SK_GROUP_SFX, SK_GROUP_VOICE } sk_audio_group;

typedef struct {
    int mute;
    int master;
    int music;
    int sfx;
    int voice;
} sk_audio_settings;

sk_audio_settings sk_audio_default_settings(void);
void sk_audio_configure(const sk_audio_settings* settings);
int sk_audio_gain(sk_audio_group group);

int sk_audio_start(int headless, const char* wav_path);
void sk_audio_shutdown(void);

#ifdef __cplusplus
}
#endif
