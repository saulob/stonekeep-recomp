/*
 * present_sdl.c - the window on Linux: present_win.c and present_d3d.c on SDL3. The picture is scaled by SDL GPU
 * (Vulkan) with present_d3d.c's shader (shaders/present.frag), the Enhanced scene and the enhanced movie passes come
 * from present_scene.c and present_video_sdl.c, and the title's overlay is drawn over the finished picture. The keys,
 * the hotkeys, the F10 menu's routing, the mouse and the window's place follow present_win.c. When SDL GPU cannot draw,
 * SDL's own renderer takes GDI's place: nearest or bilinear, no overlay.
 */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../common/sk_display.h"
#include "../../common/sk_gpu.h"
#include "../../common/sk_monitors.h"
#include "../../common/sk_video_pass.h"
#include "core/version.h"
#include "../hotkeys.h"
#include "fullscreen_vert.spv.h"
#include "pointer_follow.h"
#include "present_frag.spv.h"
#include "present_int.h"
#include "present_scene.h"
#include "present_video.h"
#include "sdl_keys.h"

static SDL_Window* s_wnd;
static present_frame s_frame = { NULL, 320, 200, 32, 0, NULL, 4, 3, NULL, 0, 0, NULL };
static present_rect s_dst;
static int s_cw, s_ch;
static int s_buttons, s_pad_buttons, s_enter_taken, s_captured;
static volatile int s_closing;
static sk_pointer_t s_pointer;
static int s_last_x, s_last_y; /* the OS pointer's last handled point */
static int s_moved;            /* a motion event waits to be handled */
static Uint64 s_sent_at;       /* when the game was last sent its pointer */
/* Wayland places no pointer, so there it is captured while over the picture. */
static int s_wayland, s_relative, s_capture_failed;
static Uint64 s_last_tick;

present_hooks present_title;

void* present_window(void) { return s_wnd; }
void present_client(int* w, int* h) {
    *w = s_cw;
    *h = s_ch;
}

void present_dpi_aware(void) {}

unsigned present_dpi(void) {
    const float scale = s_wnd ? SDL_GetWindowDisplayScale(s_wnd) : 0.0f;
    return scale > 0.0f ? (unsigned)(scale * 96.0f + 0.5f) : 96;
}

int present_refresh_rate(void) {
    const SDL_DisplayMode* mode = s_wnd ? SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(s_wnd)) : NULL;
    return mode && mode->refresh_rate > 1.0f ? (int)(mode->refresh_rate + 0.5f) : 0;
}

static int menu_open(void) { return present_title.overlay_open && present_title.overlay_open(); }

static void layout(void) {
    present_fit(s_cw, s_ch, &s_frame, g_present.integer && !present_frame_enhanced(&s_frame), g_present.stretch, &s_dst);
    if (!s_relative) sk_pointer_untrack(&s_pointer);
}

void present_relayout(void) { layout(); }

static int buttons(void) { return s_buttons | s_pad_buttons; }

int present_visual_pointer(double* x, double* y) {
    *x = s_pointer.x;
    *y = s_pointer.y;
    return s_pointer.anchored;
}

/* The picture as the pointer sees it now, the game's limits and its own cursor moves taken in. */
static sk_pointer_view_t pointer_view(void) {
    sk_pointer_view_t v;
    sk_game_pointer_t g;
    sk_pointer_view(&v, s_dst.left, s_dst.top, s_dst.right, s_dst.bottom, s_frame.w, s_frame.h);
    if (present_title.game_pointer && present_title.game_pointer(&g))
        sk_pointer_game(&s_pointer, &v, &g, SDL_GetTicks() - s_sent_at >= SK_POINTER_SETTLE_MS);
    return v;
}

static int pointer_percent(void) { return present_title.pointer_percent ? present_title.pointer_percent() : 100; }

static int press_accepted(int x, int y) {
    sk_pointer_view_t v;
    sk_pointer_view(&v, s_dst.left, s_dst.top, s_dst.right, s_dst.bottom, s_frame.w, s_frame.h);
    return sk_pointer_press_accepted(&v, x, y, s_buttons, s_relative);
}

static void send_mouse(void) {
    s_sent_at = SDL_GetTicks();
    if (present_title.mouse) present_title.mouse((int)s_pointer.x, (int)s_pointer.y, buttons());
}

static float pixel_density(void) {
    const float density = s_wnd ? SDL_GetWindowPixelDensity(s_wnd) : 1.0f;
    return density > 0.0f ? density : 1.0f;
}

static void warp(int px, int py) {
    const float density = pixel_density();
    SDL_WarpMouseInWindow(s_wnd, (px + 0.5f) / density, (py + 0.5f) / density);
}

static void set_relative(int on) {
    if (on == s_relative) return;
    if (!SDL_SetWindowRelativeMouseMode(s_wnd, on ? true : false)) {
        fprintf(stderr, "[present] the pointer cannot be captured here, the game pointer follows the system's: %s\n",
                SDL_GetError());
        s_capture_failed = 1;
        on = 0;
    }
    s_relative = on;
}

/* Ends the capture with the system pointer on the game pointer. */
static void let_go(void) {
    if (!s_relative) return;
    const sk_pointer_view_t v = pointer_view();
    int x, y;
    sk_pointer_client(&s_pointer, &v, &x, &y);
    warp(x, y);
    set_relative(0);
}

static void capture(int on) {
    if (on == s_captured) return;
    s_captured = on;
    SDL_CaptureMouse(on ? true : false);
}

void present_release_input(void) {
    if (s_buttons || s_pad_buttons) {
        s_buttons = s_pad_buttons = 0;
        capture(0);
        send_mouse();
    }
    let_go();
    sk_pointer_untrack(&s_pointer);
    present_release_held();
}

void present_pad_pointer(double dx, double dy) {
    const sk_pointer_view_t v = pointer_view();
    sk_pointer_nudge(&s_pointer, &v, dx, dy);
    send_mouse();
}

void present_pad_buttons(int b) {
    if (b == s_pad_buttons) return;
    s_pad_buttons = b;
    send_mouse();
}

/* ---- the window's place: SDL's window size is the client area; Wayland neither reports nor takes a position ---- */

static void monitor_area(sk_rect_t* work) {
    sk_monitor_t m;
    SDL_Rect r;
    const SDL_DisplayID display = s_wnd ? SDL_GetDisplayForWindow(s_wnd) : 0;
    if (display && SDL_GetDisplayUsableBounds(display, &r)) {
        work->left = r.x;
        work->top = r.y;
        work->right = r.x + r.w;
        work->bottom = r.y + r.h;
    } else if (sk_find_monitor(g_present.monitor, &m)) {
        work->left = m.work.left;
        work->top = m.work.top;
        work->right = m.work.right;
        work->bottom = m.work.bottom;
    } else {
        work->left = work->top = 0;
        work->right = 1280;
        work->bottom = 960;
    }
}

static sk_rect_t centered(int cw, int ch, const sk_rect_t* wa) {
    sk_size_t client = { cw, ch };
    client = sk_fit_window(client, 0, 0, wa->right - wa->left, wa->bottom - wa->top);
    sk_rect_t r;
    r.left = wa->left + (wa->right - wa->left - client.width) / 2;
    r.top = wa->top + (wa->bottom - wa->top - client.height) / 2;
    r.right = r.left + client.width;
    r.bottom = r.top + client.height;
    return r;
}

static sk_rect_t first_place(void) {
    sk_rect_t wa;
    monitor_area(&wa);
    if (g_present.window_w > 0 && g_present.window_h > 0) return centered(g_present.window_w, g_present.window_h, &wa);
    if (g_present.place_w >= 160 && g_present.place_h >= 120) {
        const int left = g_present.place_x > wa.left ? g_present.place_x : wa.left;
        const int top = g_present.place_y > wa.top ? g_present.place_y : wa.top;
        const int right = g_present.place_x + g_present.place_w < wa.right ? g_present.place_x + g_present.place_w : wa.right;
        const int bottom = g_present.place_y + g_present.place_h < wa.bottom ? g_present.place_y + g_present.place_h : wa.bottom;
        if (right - left >= 160 && bottom - top >= 120) {
            sk_rect_t r = { g_present.place_x, g_present.place_y, g_present.place_x + g_present.place_w,
                            g_present.place_y + g_present.place_h };
            return r;
        }
    }
    const int h = (wa.bottom - wa.top) * 85 / 100;
    return centered(h * 4 / 3, h, &wa);
}

static void remember_place(void) {
    int x = 0, y = 0, w = 0, h = 0;
    if (!s_wnd || g_present.fullscreen || (SDL_GetWindowFlags(s_wnd) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_MAXIMIZED)))
        return;
    if (!SDL_GetWindowPosition(s_wnd, &x, &y) || !SDL_GetWindowSize(s_wnd, &w, &h)) return;
    if (g_present.place_x == x && g_present.place_y == y && g_present.place_w == w && g_present.place_h == h) return;
    g_present.place_x = x;
    g_present.place_y = y;
    g_present.place_w = w;
    g_present.place_h = h;
    if (present_title.changed) present_title.changed();
}

void present_set_fullscreen(int on) {
    if (!s_wnd) {
        g_present.fullscreen = on;
        return;
    }
    if (on && !g_present.fullscreen) remember_place();
    /* No exclusive mode: borderless over the window's own monitor, as on Windows. */
    SDL_SetWindowFullscreenMode(s_wnd, NULL);
    SDL_SetWindowFullscreen(s_wnd, on ? true : false);
    g_present.fullscreen = on;
}

static void caption(void) {
    static char shown[256];
    char t[256];
    const char* name = present_title.name ? present_title.name : "";
    const char* note = present_title.note ? present_title.note() : NULL;
    if (note && *note) snprintf(t, sizeof t, "%s | %s", name, note);
    else snprintf(t, sizeof t, "%s", name);
    if (strcmp(t, shown)) {
        SDL_SetWindowTitle(s_wnd, t);
        snprintf(shown, sizeof shown, "%s", t);
    }
}

/* ---- the GPU half (present_d3d.c) ------------------------------------------------ */

static const int k_shader_mode[PRESENT_FILTERS] = { 3, 1, 0 };

static struct {
    int failed;
    SDL_GPUDevice* dev;
    int claimed, mode;
    SDL_GPUTextureFormat format;
    SDL_GPUGraphicsPipeline* pipe;
    SDL_GPUSampler* samp[2];
    SDL_GPUTexture* tex;
    int tw, th;
    SDL_GPUTransferBuffer* up;
    Uint32 up_size;
    present_video_t* video;
    int video_failed;
    present_scene_t* scene;
    int scene_failed, scene_logged;
} d;

static int fail(const char* what) {
    fprintf(stderr, "[present] SDL GPU unavailable (%s: %s): using SDL's renderer\n", what, SDL_GetError());
    d.failed = 1;
    return 0;
}

static void release_all(void) {
    if (present_title.overlay_release) present_title.overlay_release();
    if (d.dev) SDL_WaitForGPUIdle(d.dev);
    present_video_destroy(d.video);
    present_scene_destroy(d.scene);
    if (d.dev) {
        if (d.tex) SDL_ReleaseGPUTexture(d.dev, d.tex);
        if (d.up) SDL_ReleaseGPUTransferBuffer(d.dev, d.up);
        for (int i = 0; i < 2; i++)
            if (d.samp[i]) SDL_ReleaseGPUSampler(d.dev, d.samp[i]);
        if (d.pipe) SDL_ReleaseGPUGraphicsPipeline(d.dev, d.pipe);
        if (d.claimed && s_wnd) SDL_ReleaseWindowFromGPUDevice(d.dev, s_wnd);
        SDL_DestroyGPUDevice(d.dev);
    }
    const int failed = d.failed;
    memset(&d, 0, sizeof d);
    d.failed = failed;
}

static SDL_GPUShader* shader(const uint32_t* code, size_t size, SDL_GPUShaderStage stage, Uint32 samplers, Uint32 uniforms) {
    SDL_GPUShaderCreateInfo info;
    SDL_zero(info);
    info.code = (const Uint8*)code;
    info.code_size = size;
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.stage = stage;
    info.num_samplers = samplers;
    info.num_uniform_buffers = uniforms;
    return SDL_CreateGPUShader(d.dev, &info);
}

static int init(void) {
    char card[SK_GPU_LABEL_MAX];
    sk_gpu_prepare(g_present.graphics_card, card, sizeof card);
    d.dev = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, NULL);
    if (!d.dev) return fail("device");
    if (!SDL_ClaimWindowForGPUDevice(d.dev, s_wnd)) return fail("window");
    d.claimed = 1;
    d.format = SDL_GetGPUSwapchainTextureFormat(d.dev, s_wnd);
    SDL_GPUShader* vs = shader(k_fullscreen_vert, sizeof k_fullscreen_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    SDL_GPUShader* ps = shader(k_present_frag, sizeof k_present_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);
    if (vs && ps) {
        SDL_GPUColorTargetDescription target;
        SDL_GPUGraphicsPipelineCreateInfo info;
        SDL_zero(target);
        SDL_zero(info);
        target.format = d.format;
        info.vertex_shader = vs;
        info.fragment_shader = ps;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.target_info.color_target_descriptions = &target;
        info.target_info.num_color_targets = 1;
        d.pipe = SDL_CreateGPUGraphicsPipeline(d.dev, &info);
    }
    if (vs) SDL_ReleaseGPUShader(d.dev, vs);
    if (ps) SDL_ReleaseGPUShader(d.dev, ps);
    for (int i = 0; i < 2; i++) {
        SDL_GPUSamplerCreateInfo s;
        SDL_zero(s);
        s.min_filter = s.mag_filter = i == 0 ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
        s.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        s.address_mode_u = s.address_mode_v = s.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        s.max_lod = 1000.0f;
        d.samp[i] = SDL_CreateGPUSampler(d.dev, &s);
    }
    if (!d.pipe || !d.samp[0] || !d.samp[1]) return fail("shader");
    const char* name = SDL_GetStringProperty(SDL_GetGPUDeviceProperties(d.dev), SDL_PROP_GPU_DEVICE_NAME_STRING, NULL);
    fprintf(stderr, "[present] SDL GPU (%s): %s\n", SDL_GetGPUDeviceDriver(d.dev), name ? name : card);
    d.mode = -1;
    return 1;
}

static int ready(void) {
    if (d.failed) return 0;
    if (d.dev) return 1;
    if (init()) return 1;
    release_all();
    return 0;
}

static void present_mode(int vsync) {
    SDL_GPUPresentMode mode = SDL_GPU_PRESENTMODE_VSYNC;
    if (!vsync && SDL_WindowSupportsGPUPresentMode(d.dev, s_wnd, SDL_GPU_PRESENTMODE_MAILBOX)) mode = SDL_GPU_PRESENTMODE_MAILBOX;
    else if (!vsync && SDL_WindowSupportsGPUPresentMode(d.dev, s_wnd, SDL_GPU_PRESENTMODE_IMMEDIATE)) mode = SDL_GPU_PRESENTMODE_IMMEDIATE;
    if ((int)mode == d.mode) return;
    if (SDL_SetGPUSwapchainParameters(d.dev, s_wnd, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode)) d.mode = (int)mode;
    else fprintf(stderr, "[present] present mode %d refused: %s\n", (int)mode, SDL_GetError());
}

static int upload(SDL_GPUCommandBuffer* cmd, const present_frame* f) {
    const uint32_t* px = f->bpp == 32 && (!f->pitch || f->pitch == f->w * 4) ? (const uint32_t*)f->px : present_xrgb(f);
    const Uint32 bytes = (Uint32)f->w * (Uint32)f->h * 4;
    if (!px) return 0;
    if (!d.tex || d.tw != f->w || d.th != f->h) {
        if (d.tex) SDL_ReleaseGPUTexture(d.dev, d.tex);
        SDL_GPUTextureCreateInfo info;
        SDL_zero(info);
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
        info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        info.width = (Uint32)f->w;
        info.height = (Uint32)f->h;
        info.layer_count_or_depth = 1;
        info.num_levels = 1;
        d.tex = SDL_CreateGPUTexture(d.dev, &info);
        if (!d.tex) return 0;
        d.tw = f->w;
        d.th = f->h;
    }
    if (bytes > d.up_size) {
        if (d.up) SDL_ReleaseGPUTransferBuffer(d.dev, d.up);
        SDL_GPUTransferBufferCreateInfo info;
        SDL_zero(info);
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        info.size = bytes;
        d.up = SDL_CreateGPUTransferBuffer(d.dev, &info);
        d.up_size = d.up ? bytes : 0;
        if (!d.up) return 0;
    }
    void* mapped = SDL_MapGPUTransferBuffer(d.dev, d.up, true);
    if (!mapped) return 0;
    memcpy(mapped, px, bytes);
    SDL_UnmapGPUTransferBuffer(d.dev, d.up);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureTransferInfo source;
    SDL_GPUTextureRegion region;
    SDL_zero(source);
    SDL_zero(region);
    source.transfer_buffer = d.up;
    source.pixels_per_row = (Uint32)f->w;
    source.rows_per_layer = (Uint32)f->h;
    region.texture = d.tex;
    region.w = (Uint32)f->w;
    region.h = (Uint32)f->h;
    region.d = 1;
    SDL_UploadToGPUTexture(copy, &source, &region, true);
    SDL_EndGPUCopyPass(copy);
    return 1;
}

static int enhanced_video(SDL_GPUCommandBuffer* cmd, const present_frame* f, const present_rect* r, int vivid) {
    if (!present_frame_enhanced(f) || d.video_failed) return 0;
    if (!d.video) d.video = present_video_create(d.dev, (int)d.format);
    if (d.video && present_video_prepare(d.video, cmd, f->video_px, f->video_w, f->video_h,
                                         SK_VIDEO_PASS_DEBLOCK | SK_VIDEO_PASS_SMOOTH, vivid, r->left, r->top,
                                         r->right - r->left, r->bottom - r->top))
        return 1;
    fprintf(stderr, "[present] enhanced movie passes unavailable (%s): the original picture\n", present_video_error());
    d.video_failed = 1;
    return 0;
}

static int scene_w, scene_h;
static present_effective s_effective;

present_effective present_get_effective(void) { return s_effective; }
present_scene_t* present_window_scene(void) {
    if (d.scene_failed || !d.dev) return NULL;
    if (!d.scene) d.scene = present_scene_create(d.dev);
    return d.scene;
}

static SDL_GPUTexture* scene_view(const present_frame* f, int filter) {
    const present_scene_input* in = (const present_scene_input*)f->scene;
    if (!in || !g_present.renderer || d.scene_failed) return NULL;
    const present_scene_size* size =
        &present_scene_sizes[g_present.render_size >= 0 && g_present.render_size < PRESENT_SCENE_SIZES ? g_present.render_size : 1];
    present_scene_input input = *in;
    input.width = size->width;
    input.height = size->height;
    input.quality = filter == PRESENT_SHARP ? SCENE_QUALITY_SHARP : filter == PRESENT_BILINEAR ? SCENE_QUALITY_BILINEAR : SCENE_QUALITY_NEAREST;
    present_scene_t* scene = present_window_scene();
    double vx, vy;
    float pointer[2];
    if (present_visual_pointer(&vx, &vy)) {
        pointer[0] = (float)vx;
        pointer[1] = (float)vy;
        input.pointer = pointer;
    }
    SDL_GPUTexture* view = scene ? present_scene_render(scene, &input) : NULL;
    if (!view) {
        fprintf(stderr, "[present] enhanced renderer unavailable (%s): the original picture\n", present_scene_error());
        d.scene_failed = 1;
        return NULL;
    }
    if (!d.scene_logged) {
        fprintf(stderr, "[present] enhanced renderer: %s\n", size->key);
        d.scene_logged = 1;
    }
    scene_w = size->width;
    scene_h = size->height;
    return view;
}

int present_gpu_format(void) { return (int)d.format; }

static int gpu_draw(const present_frame* f, const present_rect* r, int filter, int vivid, int vsync) {
    if (!ready()) return 0;
    if (s_cw <= 0 || s_ch <= 0) return 1;
    present_mode(vsync);
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(d.dev);
    if (!cmd) return fail("command buffer");
    SDL_GPUTexture* scene = scene_view(f, filter);
    s_effective.filter = filter;
    s_effective.area_w = r->right - r->left;
    s_effective.area_h = r->bottom - r->top;
    s_effective.area_x = r->left;
    s_effective.area_y = r->top;
    if (scene) present_scene_target_size(d.scene, &s_effective.scene_w, &s_effective.scene_h);
    else s_effective.scene_w = s_effective.scene_h = 0;
    if (!scene && !upload(cmd, f)) {
        SDL_SubmitGPUCommandBuffer(cmd);
        return fail("texture");
    }
    const int video = enhanced_video(cmd, f, r, vivid);
    SDL_GPUTexture* swapchain = NULL;
    Uint32 sw = 0, sh = 0;
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, s_wnd, &swapchain, &sw, &sh)) {
        SDL_SubmitGPUCommandBuffer(cmd);
        return fail("swap chain");
    }
    if (!swapchain) { /* minimized or occluded */
        SDL_SubmitGPUCommandBuffer(cmd);
        return 1;
    }
    SDL_GPUColorTargetInfo target;
    SDL_zero(target);
    target.texture = swapchain;
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    target.store_op = SDL_GPU_STOREOP_STORE;
    target.clear_color.a = 1.0f;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &target, 1, NULL);
    if (pass) {
        if (video) {
            present_video_finish(d.video, cmd, pass);
        } else {
            struct {
                float src[2], dst[2];
                int mode, look, pad[2];
            } c = { { (float)(scene ? scene_w : f->w), (float)(scene ? scene_h : f->h) },
                    { (float)(r->right - r->left), (float)(r->bottom - r->top) },
                    k_shader_mode[filter >= 0 && filter < PRESENT_FILTERS ? filter : PRESENT_NEAREST],
                    vivid ? 1 : 0,
                    { 0, 0 } };
            SDL_GPUViewport vp = { (float)r->left, (float)r->top, (float)(r->right - r->left), (float)(r->bottom - r->top), 0, 1 };
            SDL_GPUTexture* source = scene ? scene : d.tex;
            SDL_GPUTextureSamplerBinding bindings[2] = { { source, d.samp[0] }, { source, d.samp[1] } };
            SDL_SetGPUViewport(pass, &vp);
            SDL_BindGPUGraphicsPipeline(pass, d.pipe);
            SDL_BindGPUFragmentSamplers(pass, 0, bindings, 2);
            SDL_PushGPUFragmentUniformData(cmd, 0, &c, sizeof c);
            SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        }
        SDL_EndGPURenderPass(pass);
    }
    if (present_title.overlay) present_title.overlay(d.dev, cmd, swapchain, (int)sw, (int)sh);
    if (!SDL_SubmitGPUCommandBuffer(cmd)) return fail("submit");
    return 1;
}

/* ---- SDL's renderer: GDI's place when SDL GPU cannot draw ------------------------ */

static SDL_Renderer* s_renderer;
static SDL_Texture* s_soft;
static int s_soft_w, s_soft_h;

static void soft_release(void) {
    if (s_soft) SDL_DestroyTexture(s_soft);
    if (s_renderer) SDL_DestroyRenderer(s_renderer);
    s_soft = NULL;
    s_renderer = NULL;
    s_soft_w = s_soft_h = 0;
}

static void soft_draw(void) {
    const uint32_t* px = present_xrgb(&s_frame);
    if (!px) return;
    if (!s_renderer) {
        s_renderer = SDL_CreateRenderer(s_wnd, NULL);
        if (!s_renderer) {
            fprintf(stderr, "[present] no renderer either: %s\n", SDL_GetError());
            return;
        }
        fprintf(stderr, "[present] SDL renderer: %s\n", SDL_GetRendererName(s_renderer));
    }
    if (!s_soft || s_soft_w != s_frame.w || s_soft_h != s_frame.h) {
        if (s_soft) SDL_DestroyTexture(s_soft);
        s_soft = SDL_CreateTexture(s_renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, s_frame.w, s_frame.h);
        if (!s_soft) return;
        s_soft_w = s_frame.w;
        s_soft_h = s_frame.h;
    }
    SDL_UpdateTexture(s_soft, NULL, px, s_frame.w * 4);
    SDL_SetTextureScaleMode(s_soft, g_present.filter == PRESENT_BILINEAR ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
    SDL_SetRenderDrawColor(s_renderer, 0, 0, 0, 255);
    SDL_RenderClear(s_renderer);
    const SDL_FRect dst = { (float)s_dst.left, (float)s_dst.top, (float)(s_dst.right - s_dst.left),
                            (float)(s_dst.bottom - s_dst.top) };
    SDL_RenderTexture(s_renderer, s_soft, NULL, &dst);
    SDL_RenderPresent(s_renderer);
}

static void draw(void) {
    if (!s_frame.px || s_cw <= 0 || s_ch <= 0) return;
    if (g_present.gdi || !gpu_draw(&s_frame, &s_dst, g_present.filter, g_present.vivid, g_present.vsync)) {
        if (!g_present.gdi) {
            g_present.gdi = 1;
            release_all();
        }
        soft_draw();
        if (present_title.presented) present_title.presented();
        SDL_Delay(16);
        return;
    }
    if (present_title.presented) present_title.presented();
    if (!g_present.vsync) SDL_Delay(1);
}

/* ---- the keys (present_win.c's our_key) ------------------------------------------- */

static void changed(void) {
    if (present_title.changed) present_title.changed();
}

static void act(sk_key_action_t action) {
    switch (action) {
    case SK_KEY_FULLSCREEN: present_set_fullscreen(!g_present.fullscreen); changed(); break;
    case SK_KEY_VIVID: g_present.vivid ^= 1; changed(); break;
    case SK_KEY_NEXT_FILTER: g_present.filter = (g_present.filter + 1) % PRESENT_FILTERS; changed(); break;
    case SK_KEY_FRAME_COUNTER: if (present_title.action) present_title.action(PRESENT_ACTION_FRAME_COUNTER); break;
    case SK_KEY_SCENE_CAPTURE: if (present_title.action) present_title.action(PRESENT_ACTION_SCENE_CAPTURE); break;
    case SK_KEY_MENU:
        present_release_input();
        if (present_title.action) present_title.action(PRESENT_ACTION_MENU);
        break;
    case SK_KEY_MAP:
        present_release_input();
        if (present_title.action) present_title.action(PRESENT_ACTION_MAP);
        break;
    default: break;
    }
}

static uint8_t s_menu_keys[256];
static int s_synthetic_keys;

int present_synthetic_keys(void) { return s_synthetic_keys; }

static int our_key(int down, unsigned vk, int set1, int repeat, int alt) {
    if (sk_key_is_synthetic(vk, (unsigned)(set1 & 0xFF))) {
        s_synthetic_keys++;
        return 1;
    }
    sk_key_action_t action = sk_key_policy(down ? SK_MSG_KEYDOWN : SK_MSG_KEYUP, vk, repeat, alt);
    if (action == SK_KEY_MAP && !(present_title.map_available && present_title.map_available())) action = SK_KEY_TO_GAME;
    if ((menu_open() || (!down && s_menu_keys[vk & 0xFF])) && !sk_key_passes_menu(action)) {
        s_menu_keys[vk & 0xFF] = (uint8_t)down;
        if (present_title.overlay_key) present_title.overlay_key(vk, down, repeat);
        return 1;
    }
    if (action == SK_KEY_SYSTEM) {
        if (down) s_closing = 1; /* Alt+F4: the window closes, as Windows closes it */
        return 1;
    }
    if (action == SK_KEY_TO_GAME) return 0;
    act(action);
    return 1;
}

static void on_key(const SDL_KeyboardEvent* k) {
    const int down = k->down ? 1 : 0;
    const unsigned vk = sk_sdl_vk((int)k->scancode);
    const int set1 = sk_sdl_set1((int)k->scancode);
    if (down) {
        if (our_key(1, vk, set1, k->repeat ? 1 : 0, (k->mod & SDL_KMOD_ALT) != 0)) {
            s_enter_taken |= vk == SK_VK_RETURN;
            return;
        }
        present_key(set1, 1);
        return;
    }
    if (vk == SK_VK_RETURN && s_enter_taken) {
        s_enter_taken = 0;
        return;
    }
    if (our_key(0, vk, set1, 0, (k->mod & SDL_KMOD_ALT) != 0)) return;
    present_key(set1, 0);
}

/* ---- the mouse ------------------------------------------------------------------- */

static void pixel_point(float x, float y, int* px, int* py) {
    const float density = pixel_density();
    *px = (int)(x * density);
    *py = (int)(y * density);
}

static int focused(void) { return s_wnd && (SDL_GetWindowFlags(s_wnd) & SDL_WINDOW_INPUT_FOCUS) != 0; }

static void update_cursor(void) {
    const int system = sk_pointer_system_cursor(focused(), menu_open());
    if (system && !SDL_CursorVisible()) SDL_ShowCursor();
    else if (!system && SDL_CursorVisible()) SDL_HideCursor();
}

static int from_touch(SDL_MouseID which) { return which == SDL_TOUCH_MOUSEID || which == SDL_PEN_MOUSEID; }

static void touch_pointer(int x, int y) {
    const sk_pointer_view_t v = pointer_view();
    sk_pointer_absolute(&s_pointer, &v, x, y);
}

/* 1 when the system pointer was put on the game pointer. */
static int move_pointer(int x, int y) {
    const sk_pointer_view_t v = pointer_view();
    int wx, wy;
    s_last_x = x;
    s_last_y = y;
    if (!sk_pointer_move(&s_pointer, &v, x, y, pointer_percent(), &wx, &wy)) return 0;
    warp(wx, wy);
    /* The warp's own motion and any queued from before it: positions are absolute, so nothing is lost. */
    SDL_PumpEvents();
    SDL_FlushEvent(SDL_EVENT_MOUSE_MOTION);
    s_last_x = wx;
    s_last_y = wy;
    return 1;
}

/* Queued motions carry points from before a warp, so only the pointer's latest point counts. */
static void apply_motion(void) {
    float fx, fy;
    int x, y;
    if (!s_moved) return;
    s_moved = 0;
    if (menu_open()) return;
    if (!focused()) {
        sk_pointer_untrack(&s_pointer);
        return;
    }
    SDL_GetMouseState(&fx, &fy);
    pixel_point(fx, fy, &x, &y);
    const int was_tracked = s_pointer.tracked;
    if (was_tracked && x == s_last_x && y == s_last_y) return;
    move_pointer(x, y);
    if (was_tracked || s_pointer.tracked) send_mouse(); /* over the bars the game keeps its pointer */
}

static void captured_motion(const SDL_MouseMotionEvent* m, int x, int y) {
    const sk_pointer_view_t v = pointer_view();
    const float density = pixel_density();
    if (s_relative) {
        if (sk_pointer_relative(&s_pointer, &v, m->xrel * density, m->yrel * density, pointer_percent())) let_go();
        send_mouse();
    } else if (focused() && sk_pointer_engage(&s_pointer, &v, x, y, m->xrel, m->yrel)) {
        set_relative(1);
        if (!s_relative) sk_pointer_untrack(&s_pointer);
    }
}

static void on_motion(const SDL_MouseMotionEvent* m) {
    int x, y;
    pixel_point(m->x, m->y, &x, &y);
    if (!s_relative) update_cursor();
    if (menu_open()) {
        sk_pointer_untrack(&s_pointer);
        if (present_title.overlay_pointer) present_title.overlay_pointer(PRESENT_POINTER_MOVE, x, y);
        return;
    }
    if (from_touch(m->which) || s_capture_failed) {
        touch_pointer(x, y);
        send_mouse();
    } else if (s_wayland) {
        captured_motion(m, x, y);
    } else {
        s_moved = 1;
    }
}

/* The system pointer left the window: the game pointer goes to the edge with it, or takes it back if it is not there yet. */
static void mouse_left(void) {
    if (s_relative) return;
    apply_motion();
    if (s_pointer.tracked && !menu_open() && focused()) {
        float gx, gy;
        int wx = 0, wy = 0, x, y;
        SDL_GetGlobalMouseState(&gx, &gy);
        SDL_GetWindowPosition(s_wnd, &wx, &wy);
        pixel_point(gx - wx, gy - wy, &x, &y);
        if (x < 0 || y < 0 || x >= s_cw || y >= s_ch) {
            const int pulled_back = move_pointer(x, y);
            send_mouse();
            if (pulled_back) return;
        }
    }
    sk_pointer_untrack(&s_pointer);
}

static int button_bit(Uint8 button) {
    return button == SDL_BUTTON_LEFT ? 1 : button == SDL_BUTTON_RIGHT ? 2 : button == SDL_BUTTON_MIDDLE ? 4 : 0;
}

static void on_button(const SDL_MouseButtonEvent* b) {
    int x, y;
    const int down = b->down ? 1 : 0;
    pixel_point(b->x, b->y, &x, &y);
    if (menu_open()) {
        const int event = b->button == SDL_BUTTON_LEFT    ? (down ? PRESENT_POINTER_LEFT : PRESENT_POINTER_LEFT_UP)
                          : b->button == SDL_BUTTON_RIGHT && down ? PRESENT_POINTER_RIGHT : -1;
        if (event >= 0 && present_title.overlay_pointer) present_title.overlay_pointer(event, x, y);
        return;
    }
    const int bit = button_bit(b->button);
    if (!bit) return;
    if (down && !press_accepted(x, y)) return;
    const int next = down ? s_buttons | bit : s_buttons & ~bit;
    if (next && !s_buttons) capture(1);
    else if (!next) capture(0);
    s_buttons = next;
    if (from_touch(b->which) || s_capture_failed) {
        touch_pointer(x, y);
    } else if (!s_wayland) {
        s_moved = 1;
        apply_motion();
    }
    send_mouse();
}

static void on_wheel(const SDL_MouseWheelEvent* w) {
    int x, y;
    if (!menu_open() || !present_title.overlay_pointer || w->y == 0.0f) return;
    pixel_point(w->mouse_x, w->mouse_y, &x, &y);
    const float amount = w->direction == SDL_MOUSEWHEEL_FLIPPED ? -w->y : w->y;
    present_title.overlay_pointer(amount > 0.0f ? PRESENT_POINTER_WHEEL_UP : PRESENT_POINTER_WHEEL_DOWN, x, y);
}

/* ---- the window ------------------------------------------------------------------ */

static void resized(void) {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(s_wnd, &w, &h);
    s_cw = w;
    s_ch = h;
    layout();
}

static void handle(const SDL_Event* e) {
    switch (e->type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED: s_closing = 1; break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED: resized(); break;
    case SDL_EVENT_WINDOW_MOVED:
        if (!s_relative) sk_pointer_untrack(&s_pointer);
        remember_place();
        break;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE: mouse_left(); break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        present_release_input();
        sk_pointer_untrack(&s_pointer);
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED: sk_pointer_untrack(&s_pointer); break;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: on_key(&e->key); break;
    case SDL_EVENT_MOUSE_MOTION: on_motion(&e->motion); break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: on_button(&e->button); break;
    case SDL_EVENT_MOUSE_WHEEL: on_wheel(&e->wheel); break;
    default: break;
    }
}

static void render(void) {
    present_frame f;
    const Uint64 now = SDL_GetPerformanceCounter();
    if (present_title.tick) {
        const double dt = s_last_tick ? (double)(now - s_last_tick) / (double)SDL_GetPerformanceFrequency() : 0.0;
        present_title.tick(dt > 0.25 ? 0.25 : dt);
    }
    s_last_tick = now;
    if (present_title.frame && present_title.frame(&f)) {
        const int moved = f.w != s_frame.w || f.h != s_frame.h || f.aspect_w != s_frame.aspect_w || f.aspect_h != s_frame.aspect_h;
        s_frame = f;
        if (moved) {
            layout();
            let_go();
            sk_pointer_reset(&s_pointer);
        }
    }
    if (menu_open()) let_go();
    else (void)pointer_view();
    caption();
    draw();
}

void present_run(void) {
    SDL_SetAppMetadata(STONEKEEP_PROJECT_NAME, STONEKEEP_VERSION, "stonekeep-recompiled");
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        fprintf(stderr, "[present] no video: %s\n", SDL_GetError());
        return;
    }
    const char* driver = SDL_GetCurrentVideoDriver();
    s_wayland = driver && !strcmp(driver, "wayland");
    SDL_SetHint(SDL_HINT_MOUSE_EMULATE_WARP_WITH_RELATIVE, "0");
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_SYSTEM_SCALE, "1");
    const sk_rect_t r = first_place();
    s_wnd = SDL_CreateWindow(present_title.name ? present_title.name : "", r.right - r.left, r.bottom - r.top,
                             SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
    if (!s_wnd) {
        fprintf(stderr, "[present] no window: %s\n", SDL_GetError());
        return;
    }
    SDL_SetWindowPosition(s_wnd, r.left, r.top);
    SDL_ShowWindow(s_wnd);
    resized();
    if (g_present.fullscreen) present_set_fullscreen(1);
    while (!s_closing) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) handle(&e);
        apply_motion();
        if (s_closing) break;
        if (SDL_GetWindowFlags(s_wnd) & SDL_WINDOW_MINIMIZED) {
            SDL_Delay(50);
            continue;
        }
        render();
    }
    remember_place();
    if (present_title.overlay_release) present_title.overlay_release();
    release_all();
    soft_release();
    SDL_DestroyWindow(s_wnd);
    s_wnd = NULL;
}

void present_close(void) { s_closing = 1; }
