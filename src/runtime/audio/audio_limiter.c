#include "audio_limiter.h"

#define CEILING 1.0f
#define ATTACK_SECONDS 0.002f
#define RELEASE_SECONDS 0.08f

void audio_limiter_init(audio_limiter_t* limiter) {
    limiter->gain = 1.0f;
    limiter->limited_frames = 0;
    limiter->lowest_gain = 1.0f;
}

float audio_limiter_process(audio_limiter_t* l, float* s, uint32_t frames, uint32_t rate, float* need) {
    const float attack_step = 1.0f / (ATTACK_SECONDS * (float)rate + 1.0f);
    const float release_step = 1.0f / (RELEASE_SECONDS * (float)rate + 1.0f);
    float peak = 0.0f;
    int over = 0;
    for (uint32_t i = 0; i < frames; i++) {
        const float a = s[2 * i] < 0.0f ? -s[2 * i] : s[2 * i];
        const float b = s[2 * i + 1] < 0.0f ? -s[2 * i + 1] : s[2 * i + 1];
        const float m = a > b ? a : b;
        if (m > peak) peak = m;
        need[i] = m > CEILING ? CEILING / m : 1.0f;
        over |= m > CEILING;
    }
    if (!over && l->gain >= 1.0f) return peak;
    /* Backwards, the gain may rise by one attack step a frame, so going forwards it falls to each peak's need in time. */
    float next = 1.0f;
    for (uint32_t i = frames; i-- > 0;) {
        const float limit = next + attack_step;
        need[i] = need[i] < limit ? need[i] : limit;
        next = need[i];
    }
    float gain = l->gain;
    for (uint32_t i = 0; i < frames; i++) {
        const float rising = gain + release_step;
        gain = need[i] < rising ? need[i] : rising;
        if (gain > 1.0f) gain = 1.0f;
        if (gain < 1.0f) {
            s[2 * i] *= gain;
            s[2 * i + 1] *= gain;
            l->limited_frames++;
            if (gain < l->lowest_gain) l->lowest_gain = gain;
        }
    }
    l->gain = gain;
    return peak;
}
