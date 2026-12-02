/* The constants of the video passes: Trespasser's jpt_video_pass.h tuning, with the codec's block size of Interplay MVE. */
#ifndef SK_VIDEO_PASS_H
#define SK_VIDEO_PASS_H

#include <stdint.h>

#define SK_VIDEO_MAX_SIDE 4096
#define SK_VIDEO_BLOCK 8
#define SK_VIDEO_SMOOTH_FULL (16.0f / 255.0f)
#define SK_VIDEO_SMOOTH_NONE (28.0f / 255.0f)
#define SK_VIDEO_DEBLOCK_STEP_FULL (12.0f / 255.0f)
#define SK_VIDEO_DEBLOCK_STEP_NONE (32.0f / 255.0f)
#define SK_VIDEO_DEBLOCK_FLAT_FULL (4.0f / 255.0f)
#define SK_VIDEO_DEBLOCK_FLAT_NONE (10.0f / 255.0f)

enum { SK_VIDEO_PASS_DEBLOCK = 1, SK_VIDEO_PASS_SMOOTH = 2 };

typedef struct {
    int32_t src[4];     /* width, height, vivid, 0 */
    float video[4];     /* where the picture lands in the target: x, y, w, h */
    float tune[4];      /* smooth full, smooth none, 0, 0 */
    float deblock[4];   /* step full, step none, flat full, flat none */
} sk_video_constants_t;

static inline void sk_video_constants(sk_video_constants_t* c, int width, int height, int vivid, int dst_x, int dst_y,
                                      int dst_w, int dst_h) {
    c->src[0] = width;
    c->src[1] = height;
    c->src[2] = vivid;
    c->src[3] = 0;
    c->video[0] = (float)dst_x;
    c->video[1] = (float)dst_y;
    c->video[2] = (float)dst_w;
    c->video[3] = (float)dst_h;
    c->tune[0] = SK_VIDEO_SMOOTH_FULL;
    c->tune[1] = SK_VIDEO_SMOOTH_NONE;
    c->tune[2] = c->tune[3] = 0.0f;
    c->deblock[0] = SK_VIDEO_DEBLOCK_STEP_FULL;
    c->deblock[1] = SK_VIDEO_DEBLOCK_STEP_NONE;
    c->deblock[2] = SK_VIDEO_DEBLOCK_FLAT_FULL;
    c->deblock[3] = SK_VIDEO_DEBLOCK_FLAT_NONE;
}

#endif
