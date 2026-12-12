/* The scene's SDL GPU half (Vulkan on Linux): the SPIR-V the build compiles from shaders/scene*.{vert,frag} and the
 * device work present_scene.c asks for through scene_gpu.h. Each render records one command buffer and submits it
 * before the presenter's own, so the presenter samples a finished target. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "scene_gpu.h"
#include "scene_frag.spv.h"
#include "scene_vert.spv.h"
#include "scene_draw_frag.spv.h"
#include "scene_enhance_frag.spv.h"

struct scene_tex {
    SDL_GPUTexture* texture;
    int kind, w, h;
};

struct scene_gpu {
    SDL_GPUDevice* device;
    int owns_device;
    SDL_GPUGraphicsPipeline* pipeline[3];
    SDL_GPUSampler* nearest;
    SDL_GPUSampler* linear;
    SDL_GPUTransferBuffer* upload;
    Uint32 upload_size;
    SDL_GPUCommandBuffer* cmd;
    SDL_GPURenderPass* pass;
    scene_tex* target;
    int target_w, target_h, bound;
};

static const SDL_GPUTextureFormat k_formats[] = {
    SDL_GPU_TEXTUREFORMAT_R16_UINT,       SDL_GPU_TEXTUREFORMAT_R8_UINT,        SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM,
    SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
};
static const int k_texel_bytes[] = { 2, 1, 4, 4, 4 };

static int fail(const char* what) {
    char message[192];
    snprintf(message, sizeof message, "%s (%s)", what, SDL_GetError());
    return present_scene_fail(message);
}

int scene_gpu_compile(void) { return 1; }

static SDL_GPUShader* make_shader(SDL_GPUDevice* device, const uint32_t* code, size_t size, SDL_GPUShaderStage stage,
                                  Uint32 samplers) {
    SDL_GPUShaderCreateInfo info;
    SDL_zero(info);
    info.code = (const Uint8*)code;
    info.code_size = size;
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.stage = stage;
    info.num_samplers = samplers;
    info.num_uniform_buffers = 1;
    return SDL_CreateGPUShader(device, &info);
}

static SDL_GPUGraphicsPipeline* make_pipeline(SDL_GPUDevice* device, SDL_GPUShader* vs, SDL_GPUShader* fs,
                                              SDL_GPUTextureFormat format, int blend) {
    SDL_GPUColorTargetDescription target;
    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_zero(target);
    SDL_zero(info);
    target.format = format;
    if (blend) {
        target.blend_state.enable_blend = true;
        target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        target.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
        target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    }
    info.vertex_shader = vs;
    info.fragment_shader = fs;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    info.target_info.color_target_descriptions = &target;
    info.target_info.num_color_targets = 1;
    return SDL_CreateGPUGraphicsPipeline(device, &info);
}

static SDL_GPUSampler* make_sampler(SDL_GPUDevice* device, SDL_GPUFilter filter) {
    SDL_GPUSamplerCreateInfo info;
    SDL_zero(info);
    info.min_filter = info.mag_filter = filter;
    info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    info.address_mode_u = info.address_mode_v = info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    info.max_lod = 1000.0f;
    return SDL_CreateGPUSampler(device, &info);
}

void scene_gpu_destroy(scene_gpu* g) {
    if (!g) return;
    for (int i = 0; i < 3; i++)
        if (g->pipeline[i]) SDL_ReleaseGPUGraphicsPipeline(g->device, g->pipeline[i]);
    if (g->nearest) SDL_ReleaseGPUSampler(g->device, g->nearest);
    if (g->linear) SDL_ReleaseGPUSampler(g->device, g->linear);
    if (g->upload) SDL_ReleaseGPUTransferBuffer(g->device, g->upload);
    if (g->owns_device) SDL_DestroyGPUDevice(g->device);
    free(g);
}

scene_gpu* scene_gpu_create(void* device_ptr, void* context) {
    (void)context;
    SDL_GPUDevice* device = (SDL_GPUDevice*)device_ptr;
    if (!device) return NULL;
    scene_gpu* g = (scene_gpu*)calloc(1, sizeof *g);
    if (!g) return NULL;
    g->device = device;
    SDL_GPUShader* vs = make_shader(device, k_scene_vert, sizeof k_scene_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0);
    SDL_GPUShader* ps = make_shader(device, k_scene_frag, sizeof k_scene_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 3);
    SDL_GPUShader* enhance =
        make_shader(device, k_scene_enhance_frag, sizeof k_scene_enhance_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 3);
    SDL_GPUShader* draw = make_shader(device, k_scene_draw_frag, sizeof k_scene_draw_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1);
    if (vs && ps && enhance && draw) {
        g->pipeline[SCENE_SHADER_PS] = make_pipeline(device, vs, ps, k_formats[SCENE_TEX_TARGET], 1);
        g->pipeline[SCENE_SHADER_ENHANCE] = make_pipeline(device, vs, enhance, k_formats[SCENE_TEX_ENHANCED], 0);
        g->pipeline[SCENE_SHADER_DRAW] = make_pipeline(device, vs, draw, k_formats[SCENE_TEX_TARGET], 1);
    }
    SDL_GPUShader* shaders[] = { vs, ps, enhance, draw };
    for (int i = 0; i < 4; i++)
        if (shaders[i]) SDL_ReleaseGPUShader(device, shaders[i]);
    g->nearest = make_sampler(device, SDL_GPU_FILTER_NEAREST);
    g->linear = make_sampler(device, SDL_GPU_FILTER_LINEAR);
    if (!g->pipeline[0] || !g->pipeline[1] || !g->pipeline[2] || !g->nearest || !g->linear) {
        fail("scene shader or state");
        scene_gpu_destroy(g);
        return NULL;
    }
    return g;
}

scene_gpu* scene_gpu_create_headless(void) {
    if (!SDL_WasInit(SDL_INIT_VIDEO)) {
        /* SDL loads Vulkan through a video driver; offscreen needs no display. */
        if (!SDL_GetHint(SDL_HINT_VIDEO_DRIVER)) SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
            fail("SDL video for a GPU without a window");
            return NULL;
        }
    }
    SDL_GPUDevice* device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, NULL);
    if (!device) {
        fail("SDL GPU device");
        return NULL;
    }
    scene_gpu* g = scene_gpu_create(device, NULL);
    if (!g) {
        SDL_DestroyGPUDevice(device);
        return NULL;
    }
    g->owns_device = 1;
    return g;
}

static SDL_GPUCommandBuffer* command_buffer(scene_gpu* g) {
    if (!g->cmd) g->cmd = SDL_AcquireGPUCommandBuffer(g->device);
    if (!g->cmd) fail("scene command buffer");
    return g->cmd;
}

static void open_pass(scene_gpu* g, int clear) {
    SDL_GPUColorTargetInfo target;
    SDL_zero(target);
    target.texture = g->target->texture;
    target.load_op = clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
    target.store_op = SDL_GPU_STOREOP_STORE;
    target.clear_color.a = 1.0f;
    g->pass = SDL_BeginGPURenderPass(g->cmd, &target, 1, NULL);
    g->bound = -1;
    if (!g->pass) {
        fail("scene render pass");
        return;
    }
    SDL_GPUViewport vp = { 0.0f, 0.0f, (float)g->target_w, (float)g->target_h, 0.0f, 1.0f };
    SDL_SetGPUViewport(g->pass, &vp);
}

/* Copies cannot happen inside a render pass: the pass ends, and opens again over what it drew. */
static void copy(scene_gpu* g, scene_tex* t, const void* data, int pitch) {
    const Uint32 bytes = (Uint32)pitch * (Uint32)t->h;
    if (!command_buffer(g)) return;
    if (bytes > g->upload_size) {
        if (g->upload) SDL_ReleaseGPUTransferBuffer(g->device, g->upload);
        SDL_GPUTransferBufferCreateInfo info;
        SDL_zero(info);
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        info.size = bytes < (1u << 20) ? (1u << 20) : bytes;
        g->upload = SDL_CreateGPUTransferBuffer(g->device, &info);
        g->upload_size = g->upload ? info.size : 0;
        if (!g->upload) {
            fail("scene upload buffer");
            return;
        }
    }
    void* mapped = SDL_MapGPUTransferBuffer(g->device, g->upload, true);
    if (!mapped) {
        fail("scene upload map");
        return;
    }
    memcpy(mapped, data, bytes);
    SDL_UnmapGPUTransferBuffer(g->device, g->upload);
    const int resume = g->pass != NULL;
    if (resume) {
        SDL_EndGPURenderPass(g->pass);
        g->pass = NULL;
    }
    SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(g->cmd);
    SDL_GPUTextureTransferInfo source;
    SDL_GPUTextureRegion region;
    SDL_zero(source);
    SDL_zero(region);
    source.transfer_buffer = g->upload;
    source.pixels_per_row = (Uint32)(pitch / k_texel_bytes[t->kind]);
    source.rows_per_layer = (Uint32)t->h;
    region.texture = t->texture;
    region.w = (Uint32)t->w;
    region.h = (Uint32)t->h;
    region.d = 1;
    SDL_UploadToGPUTexture(pass, &source, &region, false);
    SDL_EndGPUCopyPass(pass);
    if (resume) open_pass(g, 0);
}

scene_tex* scene_gpu_texture(scene_gpu* g, int kind, int w, int h, const void* data, int pitch) {
    SDL_GPUTextureCreateInfo info;
    SDL_zero(info);
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = k_formats[kind];
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    if (kind == SCENE_TEX_TARGET || kind == SCENE_TEX_ENHANCED) info.usage |= SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = (Uint32)w;
    info.height = (Uint32)h;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    scene_tex* t = (scene_tex*)calloc(1, sizeof *t);
    if (!t) return NULL;
    t->texture = SDL_CreateGPUTexture(g->device, &info);
    if (!t->texture) {
        free(t);
        fail("scene texture");
        return NULL;
    }
    t->kind = kind;
    t->w = w;
    t->h = h;
    if (data) copy(g, t, data, pitch);
    return t;
}

void scene_gpu_release(scene_gpu* g, scene_tex** t) {
    if (!*t) return;
    SDL_ReleaseGPUTexture(g->device, (*t)->texture);
    free(*t);
    *t = NULL;
}

void scene_gpu_upload(scene_gpu* g, scene_tex* t, const void* data, int pitch) { copy(g, t, data, pitch); }

void scene_gpu_begin(scene_gpu* g, scene_tex* target, int w, int h, int blend, int clear) {
    (void)blend; /* each shader's pipeline carries its blend */
    if (!command_buffer(g)) return;
    g->target = target;
    g->target_w = w;
    g->target_h = h;
    open_pass(g, clear);
}

void scene_gpu_draw(scene_gpu* g, int shader, const scene_constants* c, scene_tex* indices, scene_tex* shade,
                    scene_tex* palette, scene_tex* enhanced) {
    if (!g->pass) return;
    if (g->bound != shader) {
        SDL_BindGPUGraphicsPipeline(g->pass, g->pipeline[shader]);
        g->bound = shader;
    }
    SDL_GPUTextureSamplerBinding bindings[3];
    SDL_zero(bindings);
    Uint32 count = 1;
    if (shader == SCENE_SHADER_DRAW) {
        bindings[0].texture = enhanced->texture;
        bindings[0].sampler = g->linear;
    } else {
        scene_tex* views[3] = { indices, shade, palette };
        for (int i = 0; i < 3; i++) {
            bindings[i].texture = views[i]->texture;
            bindings[i].sampler = g->nearest;
        }
        count = 3;
    }
    SDL_BindGPUFragmentSamplers(g->pass, 0, bindings, count);
    SDL_PushGPUVertexUniformData(g->cmd, 0, c, sizeof *c);
    SDL_PushGPUFragmentUniformData(g->cmd, 0, c, sizeof *c);
    SDL_DrawGPUPrimitives(g->pass, 4, 1, 0, 0);
}

void scene_gpu_end(scene_gpu* g) {
    if (g->pass) SDL_EndGPURenderPass(g->pass);
    g->pass = NULL;
    g->target = NULL;
}

void scene_gpu_finish(scene_gpu* g) {
    if (g->pass) scene_gpu_end(g);
    if (g->cmd && !SDL_SubmitGPUCommandBuffer(g->cmd)) fail("scene submit");
    g->cmd = NULL;
}

int scene_gpu_readback(scene_gpu* g, scene_tex* target, int w, int h, uint32_t* out) {
    const Uint32 bytes = (Uint32)w * (Uint32)h * 4;
    scene_gpu_finish(g);
    SDL_GPUTransferBufferCreateInfo info;
    SDL_zero(info);
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    info.size = bytes;
    SDL_GPUTransferBuffer* download = SDL_CreateGPUTransferBuffer(g->device, &info);
    SDL_GPUCommandBuffer* cmd = download ? SDL_AcquireGPUCommandBuffer(g->device) : NULL;
    if (!cmd) {
        if (download) SDL_ReleaseGPUTransferBuffer(g->device, download);
        return fail("scene readback");
    }
    SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion region;
    SDL_GPUTextureTransferInfo destination;
    SDL_zero(region);
    SDL_zero(destination);
    region.texture = target->texture;
    region.w = (Uint32)w;
    region.h = (Uint32)h;
    region.d = 1;
    destination.transfer_buffer = download;
    destination.pixels_per_row = (Uint32)w;
    destination.rows_per_layer = (Uint32)h;
    SDL_DownloadFromGPUTexture(pass, &region, &destination);
    SDL_EndGPUCopyPass(pass);
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    int ok = fence && SDL_WaitForGPUFences(g->device, true, &fence, 1);
    if (fence) SDL_ReleaseGPUFence(g->device, fence);
    const uint32_t* pixels = ok ? (const uint32_t*)SDL_MapGPUTransferBuffer(g->device, download, false) : NULL;
    if (pixels) {
        for (size_t i = 0; i < (size_t)w * (size_t)h; i++) out[i] = pixels[i] & 0x00FFFFFFu;
        SDL_UnmapGPUTransferBuffer(g->device, download);
    }
    SDL_ReleaseGPUTransferBuffer(g->device, download);
    return pixels ? 1 : fail("scene readback");
}

void* scene_gpu_view(scene_tex* t) { return t ? t->texture : NULL; }
