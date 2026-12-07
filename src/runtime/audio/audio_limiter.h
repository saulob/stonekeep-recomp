#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A peak limiter for the final stereo mix: it does nothing while the mix stays under the ceiling, and when a peak would pass it
 * the gain falls ahead of the peak (within the block) and returns slowly, so the sum is scaled instead of cut flat. */
typedef struct {
    float gain;            /* the gain the last frame left off at */
    uint64_t limited_frames;
    float lowest_gain;
} audio_limiter_t;

void audio_limiter_init(audio_limiter_t* limiter);
/* Interleaved stereo; returns the largest absolute sample before limiting. scratch holds `frames` floats. */
float audio_limiter_process(audio_limiter_t* limiter, float* stereo, uint32_t frames, uint32_t rate, float* scratch);

#ifdef __cplusplus
}
#endif
