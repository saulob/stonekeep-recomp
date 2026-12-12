/* scene_gpu.h - what present_scene.c asks of a GPU: Direct3D 11 (scene_gpu_d3d11.c) or SDL GPU (scene_gpu_sdl.c). */
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The constant block every scene shader reads; std140 and HLSL cbuffer packing agree on it. */
typedef struct {
    float quad[4], dest[4], win[4];
    int clip[4];
    float scale[4];
    float enh[4];
} scene_constants;

enum {
    SCENE_TEX_INDEX16,  /* R16_UINT: a sprite's indices or a 320x200 layer */
    SCENE_TEX_LUT8,     /* R8_UINT 256x1: a shading table */
    SCENE_TEX_PALETTE,  /* B8G8R8A8 256x1 */
    SCENE_TEX_TARGET,   /* B8G8R8A8 render target: the scene */
    SCENE_TEX_ENHANCED, /* R8G8B8A8 render target: an enlarged sprite */
};

/* ps reads indices, shade and palette; ps_enhance the same, into an ENHANCED target; ps_draw an enhanced sprite. */
enum { SCENE_SHADER_PS, SCENE_SHADER_ENHANCE, SCENE_SHADER_DRAW };

enum { SCENE_BLEND_REPLACE, SCENE_BLEND_ALPHA };

typedef struct scene_gpu scene_gpu;
typedef struct scene_tex scene_tex;

/* Records a failure for present_scene_error (present_scene.c). Returns 0. */
int present_scene_fail(const char* message);

int scene_gpu_compile(void);
/* D3D11: device and context. SDL GPU: the device, context NULL. Not owned on SDL GPU. */
scene_gpu* scene_gpu_create(void* device, void* context);
scene_gpu* scene_gpu_create_headless(void);
void scene_gpu_destroy(scene_gpu* g);

/* data (pitch bytes a row) fills it at once, or NULL leaves it to scene_gpu_upload. */
scene_tex* scene_gpu_texture(scene_gpu* g, int kind, int w, int h, const void* data, int pitch);
void scene_gpu_release(scene_gpu* g, scene_tex** t);
void scene_gpu_upload(scene_gpu* g, scene_tex* t, const void* data, int pitch);

/* Draws go into `target` (w x h) until scene_gpu_end; clear makes it opaque black first. */
void scene_gpu_begin(scene_gpu* g, scene_tex* target, int w, int h, int blend, int clear);
void scene_gpu_draw(scene_gpu* g, int shader, const scene_constants* c, scene_tex* indices, scene_tex* shade,
                    scene_tex* palette, scene_tex* enhanced);
void scene_gpu_end(scene_gpu* g);
/* The frame's work is complete: SDL GPU submits it. */
void scene_gpu_finish(scene_gpu* g);
/* target as 0x00RRGGBB rows into out (w x h); 0 on a failure. */
int scene_gpu_readback(scene_gpu* g, scene_tex* target, int w, int h, uint32_t* out);
/* What a presenter samples: ID3D11ShaderResourceView* or SDL_GPUTexture*. */
void* scene_gpu_view(scene_tex* t);

#ifdef __cplusplus
}
#endif
