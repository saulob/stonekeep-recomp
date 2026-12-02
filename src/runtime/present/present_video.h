/* present_video.h - the enhanced movie passes (present_video.c). */
#pragma once
#include <stdint.h>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;

#ifdef __cplusplus
extern "C" {
#endif

typedef struct present_video present_video_t;

/* Compiles the passes (no device needed); 0 with present_video_error's reason. */
int present_video_compile(void);
const char* present_video_error(void);
present_video_t* present_video_create(struct ID3D11Device* device, struct ID3D11DeviceContext* context);
/* The w x h frame (0x00RRGGBB) through the SK_VIDEO_PASS_* passes in `passes`, scaled by Catmull-Rom onto the rectangle
 * (dst_x, dst_y, dst_w, dst_h) of `target`. 0 on a failure. */
int present_video_draw(present_video_t* g, const uint32_t* xrgb, int w, int h, int passes, int vivid, int dst_x, int dst_y,
                       int dst_w, int dst_h, struct ID3D11RenderTargetView* target);
void present_video_destroy(present_video_t* g);

#ifdef __cplusplus
}
#endif
