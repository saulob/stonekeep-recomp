/* present_scene.h - the enhanced renderer's GPU half (present_scene.c over Direct3D 11 on Windows, SDL GPU elsewhere). */
#pragma once
#include <stdint.h>

#include "../gfx_scene.h"

#ifdef _WIN32
struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11ShaderResourceView;
typedef struct ID3D11ShaderResourceView present_scene_view;
#else
struct SDL_GPUDevice;
struct SDL_GPUTexture;
typedef struct SDL_GPUTexture present_scene_view;
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct present_scene present_scene_t;

/* How the scene is sampled: nearest neighbour everywhere; plain bilinear everywhere; or sharp (the picture and interface
 * sharp-bilinear, sprites Catmull-Rom + CAS from the enhanced sprite cache). */
enum { SCENE_QUALITY_NEAREST, SCENE_QUALITY_BILINEAR, SCENE_QUALITY_SHARP };

/* What the scene is drawn from: the frame's parts and the DAC as 0x00RRGGBB. `shown` (or NULL) is the framebuffer the game has
 * on screen now: what it changed since the frame was published is drawn as the game drew it. The cursor is drawn apart from it
 * only as gs_cursor_select allows. */
typedef struct {
    const gs_frame* frame;
    const uint32_t* palette;
    int width, height;
    int quality; /* SCENE_QUALITY_* */
    const uint8_t* shown;
    const gs_overlay* overlay; /* the cursor as the game last redrew it, or NULL */
    const float* pointer;      /* the host pointer in frame pixels (x, y), or NULL */
} present_scene_input;

typedef struct {
    uint32_t enhanced_draws, direct_draws, hits, built, evicted, deferred, overlay_draws;
    uint32_t bypass_unfiltered, bypass_bilinear, bypass_small, bypass_large, bypass_view; /* direct draws, by why */
    /* Renders by gs_cursor_select's verdict (overlay_draws counts the separate ones), and what it found. */
    uint32_t cursor_incomplete, cursor_residue, cursor_unrestorable;
    uint64_t cursor_residue_pixels;
    uint32_t cursor_shifted; /* separate cursors moved off the game's pixel toward the pointer */
    uint32_t bypass_fade, rebuilt, evicted_for_bytes, evicted_for_slots; /* a fade; a copy built again after eviction */
    uint64_t vram_peak;
} present_scene_stats;
present_scene_stats present_scene_get_stats(void);

int present_scene_compile(void);
/* Times a scene render or its set-up failed, since start. */
int present_scene_failures(void);
/* A scene on a device of its own (WARP; SDL GPU without a window), for runs without a window. */
present_scene_t* present_scene_create_headless(void);
const char* present_scene_error(void);
/* The size of the render target the last render drew into; 0 x 0 before one. */
void present_scene_target_size(const present_scene_t* s, int* w, int* h);
#ifdef _WIN32
present_scene_t* present_scene_create(struct ID3D11Device* device, struct ID3D11DeviceContext* context);
#else
/* The device stays the caller's; the scene's work is submitted on command buffers of its own. */
present_scene_t* present_scene_create(struct SDL_GPUDevice* device);
#endif
/* Draws the frame at width x height into the scene's render target and returns its view (owned by the scene), or NULL. */
present_scene_view* present_scene_render(present_scene_t* s, const present_scene_input* in);
int present_scene_render_preview(present_scene_t* s, const present_scene_input* source, int render_size);
/* The last render as 0x00RRGGBB rows into `out` (width x height); 0 on a failure. */
int present_scene_readback(present_scene_t* s, uint32_t* out);
present_scene_t* present_window_scene(void);
void present_scene_destroy(present_scene_t* s);

/* The 4:3 render sizes the Render resolution setting offers (the 16:9 names are their height, 4:3 wide). */
enum { PRESENT_SCENE_SIZES = 8 };
typedef struct {
    const char* key;
    int width, height;
} present_scene_size;
extern const present_scene_size present_scene_sizes[PRESENT_SCENE_SIZES];
/* Index of the key; 1 (800x600) when unknown. */
int present_scene_size_index(const char* key);

#ifdef __cplusplus
}
#endif
