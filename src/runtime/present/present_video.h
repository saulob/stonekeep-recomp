/* present_video.h - the enhanced movie passes (present_video.c on Direct3D 11, present_video_sdl.c on SDL GPU). */
#pragma once
#include <stdint.h>

#ifdef _WIN32
struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;
#else
struct SDL_GPUDevice;
struct SDL_GPUCommandBuffer;
struct SDL_GPURenderPass;
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct present_video present_video_t;

/* Compiles the passes (no device needed); 0 with present_video_error's reason. */
int present_video_compile(void);
const char* present_video_error(void);
#ifdef _WIN32
present_video_t* present_video_create(struct ID3D11Device* device, struct ID3D11DeviceContext* context);
/* The w x h frame (0x00RRGGBB) through the SK_VIDEO_PASS_* passes in `passes`, scaled by Catmull-Rom onto the rectangle
 * (dst_x, dst_y, dst_w, dst_h) of `target`. 0 on a failure. */
int present_video_draw(present_video_t* g, const uint32_t* xrgb, int w, int h, int passes, int vivid, int dst_x, int dst_y,
                       int dst_w, int dst_h, struct ID3D11RenderTargetView* target);
#else
/* target_format: the SDL_GPUTextureFormat the last pass draws into (the swapchain's). */
present_video_t* present_video_create(struct SDL_GPUDevice* device, int target_format);
/* present_video_draw in two halves: the passes before the last, on cmd outside any render pass; then the Catmull-Rom
 * scale inside the render pass over the window. */
int present_video_prepare(present_video_t* g, struct SDL_GPUCommandBuffer* cmd, const uint32_t* xrgb, int w, int h,
                          int passes, int vivid, int dst_x, int dst_y, int dst_w, int dst_h);
void present_video_finish(present_video_t* g, struct SDL_GPUCommandBuffer* cmd, struct SDL_GPURenderPass* pass);
#endif
void present_video_destroy(present_video_t* g);

#ifdef __cplusplus
}
#endif
