/* The enhanced movie passes on SDL GPU (Vulkan on Linux): present_video.c's passes from the SPIR-V the build compiles
 * from shaders/video_*.frag. The passes before the last run in render passes of their own; the last one draws inside
 * the presenter's pass over the window. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../common/sk_video_pass.h"
/* glslang's headers define their arrays without static; present_sdl.c includes this one too. */
#define k_fullscreen_vert k_video_fullscreen_vert
#include "fullscreen_vert.spv.h"
#undef k_fullscreen_vert
#include "present_video.h"
#include "video_convert_frag.spv.h"
#include "video_deblock_x_frag.spv.h"
#include "video_deblock_y_frag.spv.h"
#include "video_final_frag.spv.h"
#include "video_smooth_frag.spv.h"

enum { PS_CONVERT, PS_SMOOTH, PS_DEBLOCK_X, PS_DEBLOCK_Y, PS_FINAL, PS_COUNT };

typedef struct {
    SDL_GPUTexture* texture;
    int w, h;
} target_t;

struct present_video {
    SDL_GPUDevice* device;
    SDL_GPUGraphicsPipeline* pipeline[PS_COUNT];
    SDL_GPUSampler* point;
    SDL_GPUTexture* decoded;
    SDL_GPUTransferBuffer* upload;
    int decoded_w, decoded_h;
    target_t frame, spare;
    target_t* picture;
    sk_video_constants_t constants;
};

static char s_error[192];

const char* present_video_error(void) { return s_error; }

static int fail(const char* what) {
    snprintf(s_error, sizeof s_error, "%s (%s)", what, SDL_GetError());
    return 0;
}

int present_video_compile(void) { return 1; }

static SDL_GPUShader* make_shader(SDL_GPUDevice* device, const uint32_t* code, size_t size, SDL_GPUShaderStage stage) {
    SDL_GPUShaderCreateInfo info;
    SDL_zero(info);
    info.code = (const Uint8*)code;
    info.code_size = size;
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.stage = stage;
    info.num_samplers = stage == SDL_GPU_SHADERSTAGE_FRAGMENT ? 1 : 0;
    info.num_uniform_buffers = stage == SDL_GPU_SHADERSTAGE_FRAGMENT ? 1 : 0;
    return SDL_CreateGPUShader(device, &info);
}

static SDL_GPUGraphicsPipeline* make_pipeline(SDL_GPUDevice* device, SDL_GPUShader* vs, SDL_GPUShader* fs,
                                              SDL_GPUTextureFormat format) {
    SDL_GPUColorTargetDescription target;
    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_zero(target);
    SDL_zero(info);
    target.format = format;
    info.vertex_shader = vs;
    info.fragment_shader = fs;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    info.target_info.color_target_descriptions = &target;
    info.target_info.num_color_targets = 1;
    return SDL_CreateGPUGraphicsPipeline(device, &info);
}

static void drop_target(present_video_t* g, target_t* t) {
    if (t->texture) SDL_ReleaseGPUTexture(g->device, t->texture);
    t->texture = NULL;
    t->w = t->h = 0;
}

void present_video_destroy(present_video_t* g) {
    if (!g) return;
    drop_target(g, &g->frame);
    drop_target(g, &g->spare);
    if (g->decoded) SDL_ReleaseGPUTexture(g->device, g->decoded);
    if (g->upload) SDL_ReleaseGPUTransferBuffer(g->device, g->upload);
    for (int i = 0; i < PS_COUNT; i++)
        if (g->pipeline[i]) SDL_ReleaseGPUGraphicsPipeline(g->device, g->pipeline[i]);
    if (g->point) SDL_ReleaseGPUSampler(g->device, g->point);
    free(g);
}

present_video_t* present_video_create(struct SDL_GPUDevice* device, int target_format) {
    static const struct {
        const uint32_t* code;
        size_t size;
    } k_fragments[PS_COUNT] = {
        { k_video_convert_frag, sizeof k_video_convert_frag },     { k_video_smooth_frag, sizeof k_video_smooth_frag },
        { k_video_deblock_x_frag, sizeof k_video_deblock_x_frag }, { k_video_deblock_y_frag, sizeof k_video_deblock_y_frag },
        { k_video_final_frag, sizeof k_video_final_frag },
    };
    s_error[0] = 0;
    if (!device) return NULL;
    present_video_t* g = (present_video_t*)calloc(1, sizeof *g);
    if (!g) return NULL;
    g->device = device;
    SDL_GPUShader* vs = make_shader(device, k_video_fullscreen_vert, sizeof k_video_fullscreen_vert, SDL_GPU_SHADERSTAGE_VERTEX);
    for (int i = 0; vs && i < PS_COUNT; i++) {
        SDL_GPUShader* fs = make_shader(device, k_fragments[i].code, k_fragments[i].size, SDL_GPU_SHADERSTAGE_FRAGMENT);
        if (!fs) break;
        const SDL_GPUTextureFormat format =
            i == PS_FINAL ? (SDL_GPUTextureFormat)target_format : SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
        g->pipeline[i] = make_pipeline(device, vs, fs, format);
        SDL_ReleaseGPUShader(device, fs);
    }
    if (vs) SDL_ReleaseGPUShader(device, vs);
    SDL_GPUSamplerCreateInfo sampler;
    SDL_zero(sampler);
    sampler.min_filter = sampler.mag_filter = SDL_GPU_FILTER_NEAREST;
    sampler.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    sampler.address_mode_u = sampler.address_mode_v = sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    g->point = SDL_CreateGPUSampler(device, &sampler);
    for (int i = 0; i < PS_COUNT; i++) {
        if (!g->pipeline[i] || !g->point) {
            fail("video shader or state");
            present_video_destroy(g);
            return NULL;
        }
    }
    return g;
}

static SDL_GPUTexture* make_texture(present_video_t* g, int w, int h, SDL_GPUTextureFormat format,
                                    SDL_GPUTextureUsageFlags usage) {
    SDL_GPUTextureCreateInfo info;
    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.usage = usage;
    info.width = (Uint32)w;
    info.height = (Uint32)h;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    SDL_GPUTexture* texture = SDL_CreateGPUTexture(g->device, &info);
    if (!texture) fail("video texture");
    return texture;
}

static int ensure_target(present_video_t* g, target_t* t, int w, int h) {
    if (t->texture && t->w == w && t->h == h) return 1;
    drop_target(g, t);
    t->texture = make_texture(g, w, h, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
                              SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    if (!t->texture) return 0;
    t->w = w;
    t->h = h;
    return 1;
}

static int upload(present_video_t* g, SDL_GPUCommandBuffer* cmd, const uint32_t* xrgb, int w, int h) {
    const Uint32 bytes = (Uint32)w * (Uint32)h * 4;
    if (!g->decoded || g->decoded_w != w || g->decoded_h != h) {
        if (g->decoded) SDL_ReleaseGPUTexture(g->device, g->decoded);
        if (g->upload) SDL_ReleaseGPUTransferBuffer(g->device, g->upload);
        g->upload = NULL;
        g->decoded = make_texture(g, w, h, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER);
        if (!g->decoded) return 0;
        SDL_GPUTransferBufferCreateInfo info;
        SDL_zero(info);
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        info.size = bytes;
        g->upload = SDL_CreateGPUTransferBuffer(g->device, &info);
        if (!g->upload) return fail("video upload buffer");
        g->decoded_w = w;
        g->decoded_h = h;
    }
    void* mapped = SDL_MapGPUTransferBuffer(g->device, g->upload, true);
    if (!mapped) return fail("video upload map");
    memcpy(mapped, xrgb, bytes);
    SDL_UnmapGPUTransferBuffer(g->device, g->upload);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureTransferInfo source;
    SDL_GPUTextureRegion region;
    SDL_zero(source);
    SDL_zero(region);
    source.transfer_buffer = g->upload;
    source.pixels_per_row = (Uint32)w;
    source.rows_per_layer = (Uint32)h;
    region.texture = g->decoded;
    region.w = (Uint32)w;
    region.h = (Uint32)h;
    region.d = 1;
    SDL_UploadToGPUTexture(copy, &source, &region, true);
    SDL_EndGPUCopyPass(copy);
    return 1;
}

static void bind(present_video_t* g, SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, int ps, SDL_GPUTexture* input) {
    SDL_GPUTextureSamplerBinding binding = { input, g->point };
    SDL_BindGPUGraphicsPipeline(pass, g->pipeline[ps]);
    SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
    SDL_PushGPUFragmentUniformData(cmd, 0, &g->constants, sizeof g->constants);
}

static int picture_pass(present_video_t* g, SDL_GPUCommandBuffer* cmd, int ps, SDL_GPUTexture* input, target_t* out) {
    SDL_GPUColorTargetInfo target;
    SDL_zero(target);
    target.texture = out->texture;
    target.load_op = SDL_GPU_LOADOP_DONT_CARE;
    target.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &target, 1, NULL);
    if (!pass) return fail("video render pass");
    SDL_GPUViewport vp = { 0.0f, 0.0f, (float)out->w, (float)out->h, 0.0f, 1.0f };
    SDL_SetGPUViewport(pass, &vp);
    bind(g, cmd, pass, ps, input);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    return 1;
}

int present_video_prepare(present_video_t* g, struct SDL_GPUCommandBuffer* cmd, const uint32_t* xrgb, int w, int h,
                          int passes, int vivid, int dst_x, int dst_y, int dst_w, int dst_h) {
    if (!g || !cmd || !xrgb || w <= 0 || h <= 0 || w > SK_VIDEO_MAX_SIDE || h > SK_VIDEO_MAX_SIDE || dst_w <= 0 || dst_h <= 0) {
        snprintf(s_error, sizeof s_error, "video frame outside the supported sizes");
        return 0;
    }
    if (!ensure_target(g, &g->frame, w, h) || (passes && !ensure_target(g, &g->spare, w, h))) return 0;
    if (!upload(g, cmd, xrgb, w, h)) return 0;
    sk_video_constants(&g->constants, w, h, vivid, dst_x, dst_y, dst_w, dst_h);
    target_t* picture = &g->frame;
    target_t* spare = &g->spare;
    if (!picture_pass(g, cmd, PS_CONVERT, g->decoded, picture)) return 0;
    static const int k_order[] = { PS_DEBLOCK_X, PS_DEBLOCK_Y, PS_SMOOTH };
    for (int i = 0; i < 3; i++) {
        const int wanted = k_order[i] == PS_SMOOTH ? (passes & SK_VIDEO_PASS_SMOOTH) : (passes & SK_VIDEO_PASS_DEBLOCK);
        if (!wanted) continue;
        if (!picture_pass(g, cmd, k_order[i], picture->texture, spare)) return 0;
        target_t* done = spare;
        spare = picture;
        picture = done;
    }
    g->picture = picture;
    return 1;
}

void present_video_finish(present_video_t* g, struct SDL_GPUCommandBuffer* cmd, struct SDL_GPURenderPass* pass) {
    if (!g || !g->picture) return;
    SDL_GPUViewport vp = { g->constants.video[0], g->constants.video[1], g->constants.video[2], g->constants.video[3],
                           0.0f, 1.0f };
    SDL_SetGPUViewport(pass, &vp);
    bind(g, cmd, pass, PS_FINAL, g->picture->texture);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    g->picture = NULL;
}
