/* present_scene.h - the enhanced renderer's GPU half (present_scene.c). */
#pragma once
#include <stdint.h>

#include "../gfx_scene.h"

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11ShaderResourceView;

#ifdef __cplusplus
extern "C" {
#endif

typedef struct present_scene present_scene_t;

/* What the scene is drawn from: the frame's parts and the DAC as 0x00RRGGBB. `filtered` 0 samples sprites and
 * the picture with nearest neighbour. `shown` (or NULL) is the framebuffer the game has on screen now: what it changed
 * since the frame was published (a cursor drawn straight onto the screen) is drawn over the composition as the game drew it. */
typedef struct {
    const gs_frame* frame;
    const uint32_t* palette;
    int width, height;
    int filtered;
    const uint8_t* shown;
    const gs_overlay* overlay; /* the game's cursor as a sprite, or NULL */
} present_scene_input;

typedef struct {
    uint32_t enhanced_draws, direct_draws, hits, built, evicted, deferred, overlay_draws;
    uint32_t bypass_unfiltered, bypass_small, bypass_large, bypass_view; /* direct draws, by why */
    uint32_t cursor_rejected;
    uint64_t vram_peak;
} present_scene_stats;
present_scene_stats present_scene_get_stats(void);

int present_scene_compile(void);
/* Times a scene render or its set-up failed, since start. */
int present_scene_failures(void);
/* A scene on a WARP device of its own, for runs without a window. */
present_scene_t* present_scene_create_headless(void);
const char* present_scene_error(void);
present_scene_t* present_scene_create(struct ID3D11Device* device, struct ID3D11DeviceContext* context);
/* Draws the frame at width x height into the scene's render target and returns its view (owned by the scene), or NULL. */
struct ID3D11ShaderResourceView* present_scene_render(present_scene_t* s, const present_scene_input* in);
/* The last render as 0x00RRGGBB rows into `out` (width x height); 0 on a failure. */
int present_scene_readback(present_scene_t* s, uint32_t* out);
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
