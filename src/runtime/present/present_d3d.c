/*
 * present_d3d.c - the presenter's GPU half (pcrecomp's present_d3d.c). The picture goes into a Direct3D 11 texture
 * and a pixel shader scales it into the rect present_fit chose:
 *
 *   nearest   plain pixels
 *   bilinear  bilinear
 *   sharp     sharp-bilinear: whole texels stay crisp, only their edges blend
 *
 * and the vivid look. Then the title's overlay is drawn over the finished picture at the window's own pixels, so
 * neither the filters nor the scaling touch it. The device is made on the Graphics card setting's adapter, else the
 * default one, else WARP. Any failure returns 0, and present_win.c draws with GDI.
 */
#define COBJMACROS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "../../common/sk_gpu.h"
#include "../../common/sk_video_pass.h"
#include "present_int.h"
#include "present_scene.h"
#include "present_video.h"

typedef HRESULT(WINAPI* compile_fn)(LPCVOID, SIZE_T, LPCSTR, const void*, void*, LPCSTR, LPCSTR, UINT, UINT,
                                    ID3DBlob**, ID3DBlob**);

/* Theme Park's shader, to the character (pcrecomp). */
static const char k_hlsl[] =
"Texture2D t0 : register(t0);\n"
"SamplerState s_lin : register(s0);\n"
"SamplerState s_pt : register(s1);\n"
"cbuffer C : register(b0) { float2 src; float2 dst; int mode; int look; int2 pad; };\n"
"struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
"V vs(uint id : SV_VertexID) {\n"
"  V o; float2 p = float2((id << 1) & 2, id & 2);\n"
"  o.pos = float4(p * float2(2, -2) + float2(-1, 1), 0, 1); o.uv = p; return o;\n"
"}\n"
"float3 sharp(float2 uv) {\n"
"  float2 scale = max(dst / src, 1.0);\n"
"  float2 texel = uv * src, fl = floor(texel), c = frac(texel) - 0.5;\n"
"  float2 range = 0.5 - 0.5 / scale;\n"
"  float2 f = (c - clamp(c, -range, range)) * scale + 0.5;\n"
"  return t0.Sample(s_lin, (fl + f) / src).rgb;\n"
"}\n"
"float4 ps(V i) : SV_Target {\n"
"  float3 c;\n"
"  if (mode == 0) c = sharp(i.uv);\n"
"  else if (mode == 1) c = t0.Sample(s_lin, i.uv).rgb;\n"
"  else c = t0.Sample(s_pt, i.uv).rgb;\n"
"  if (look == 1) {\n"
"    float l = dot(c, float3(0.299, 0.587, 0.114));\n"
"    c = lerp(float3(l, l, l), c, 1.3);\n"
"    c = saturate((c - 0.5) * 1.08 + 0.5);\n"
"  }\n"
"  return float4(saturate(c), 1);\n"
"}\n";

/* The shader's modes for PRESENT_NEAREST, _BILINEAR and _SHARP. */
static const int k_shader_mode[PRESENT_FILTERS] = { 3, 1, 0 };

static struct {
    int failed;
    ID3D11Device* dev;
    ID3D11DeviceContext* ctx;
    ID3D11VertexShader* vs;
    ID3D11PixelShader* ps;
    ID3D11SamplerState* samp[2];
    ID3D11Buffer* cb;
    ID3D11Texture2D* tex;
    ID3D11ShaderResourceView* srv;
    int tw, th, no565;
    DXGI_FORMAT tfmt;
    HWND hwnd;
    IDXGISwapChain* sc;
    ID3D11RenderTargetView* rtv;
    int cw, ch;
    present_video_t* video;
    int video_failed;
    present_scene_t* scene;
    int scene_failed, scene_logged;
} d;

#define RELEASE(p, kind) do { if (p) { kind##_Release(p); (p) = NULL; } } while (0)

static int fail(const char* what, HRESULT hr) {
    fprintf(stderr, "[present] Direct3D 11 unavailable (%s, 0x%08lX): using GDI\n", what, (unsigned long)hr);
    d.failed = 1;
    return 0;
}

static void release_all(void) {
    if (present_title.overlay_release) present_title.overlay_release();
    present_video_destroy(d.video);
    d.video = NULL;
    d.video_failed = 0;
    present_scene_destroy(d.scene);
    d.scene = NULL;
    d.scene_failed = 0;
    RELEASE(d.rtv, ID3D11RenderTargetView); RELEASE(d.sc, IDXGISwapChain);
    RELEASE(d.srv, ID3D11ShaderResourceView); RELEASE(d.tex, ID3D11Texture2D);
    RELEASE(d.cb, ID3D11Buffer); RELEASE(d.samp[0], ID3D11SamplerState); RELEASE(d.samp[1], ID3D11SamplerState);
    RELEASE(d.ps, ID3D11PixelShader); RELEASE(d.vs, ID3D11VertexShader);
    RELEASE(d.ctx, ID3D11DeviceContext); RELEASE(d.dev, ID3D11Device);
    d.tw = d.th = d.cw = d.ch = 0;
    d.hwnd = NULL;
}

void present_d3d_release(void) { release_all(); }

/* A driver reset, update or GPU switch: the next frame creates the device again (WARP, then GDI, as at start). */
static int device_lost(HRESULT hr) {
    if (hr != DXGI_ERROR_DEVICE_REMOVED && hr != DXGI_ERROR_DEVICE_RESET) return 0;
    const HRESULT reason = d.dev ? ID3D11Device_GetDeviceRemovedReason(d.dev) : hr;
    fprintf(stderr, "[present] Direct3D 11 device lost (0x%08lX, reason 0x%08lX): creating it again\n", (unsigned long)hr,
            (unsigned long)reason);
    release_all();
    return 1;
}

/* Compiles the scaling shader without a device: 1 when both stages build. */
int present_d3d_shader_check(void) {
    ID3DBlob *vb = NULL, *pb = NULL;
    HMODULE dc = LoadLibraryA("d3dcompiler_47.dll");
    compile_fn compile = dc ? (compile_fn)(void (*)(void))GetProcAddress(dc, "D3DCompile") : NULL;
    int ok = 0;
    if (compile && SUCCEEDED(compile(k_hlsl, sizeof k_hlsl - 1, "present", NULL, NULL, "vs", "vs_4_0", 0, 0, &vb, NULL)) &&
        SUCCEEDED(compile(k_hlsl, sizeof k_hlsl - 1, "present", NULL, NULL, "ps", "ps_4_0", 0, 0, &pb, NULL)))
        ok = 1;
    if (vb) ID3D10Blob_Release(vb);
    if (pb) ID3D10Blob_Release(pb);
    return ok;
}

/* The Graphics card setting's adapter, else NULL for the default one. */
static IDXGIAdapter* chosen_adapter(void) {
    sk_gpu_t gpus[SK_GPU_MAX];
    IDXGIFactory1* factory = NULL;
    IDXGIAdapter1* adapter = NULL;
    const int count = sk_gpu_list(gpus, SK_GPU_MAX);
    const int index = sk_gpu_resolve(gpus, count, g_present.graphics_card);
    if (index < 0 || FAILED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void**)&factory))) return NULL;
    if (FAILED(IDXGIFactory1_EnumAdapters1(factory, (UINT)index, &adapter))) adapter = NULL;
    IDXGIFactory1_Release(factory);
    if (g_present.graphics_card[0] && sk_gpu_find(gpus, count, g_present.graphics_card) < 0)
        fprintf(stderr, "[present] graphics card \"%s\" not found: using \"%s\"\n", g_present.graphics_card,
                gpus[index].label);
    return (IDXGIAdapter*)adapter;
}

static int init(int warp) {
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_10_0;
    IDXGIAdapter* adapter = warp ? NULL : chosen_adapter();
    HRESULT hr = D3D11CreateDevice(adapter, warp ? D3D_DRIVER_TYPE_WARP : adapter ? D3D_DRIVER_TYPE_UNKNOWN
                                                                                  : D3D_DRIVER_TYPE_HARDWARE,
                                   NULL, 0, &fl, 1, D3D11_SDK_VERSION, &d.dev, NULL, &d.ctx);
    if (FAILED(hr) && adapter) /* the chosen card failed: the default one */
        hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &fl, 1, D3D11_SDK_VERSION, &d.dev, NULL, &d.ctx);
    if (adapter) IDXGIAdapter_Release(adapter);
    if (FAILED(hr)) return 0;
    HMODULE dc = LoadLibraryA("d3dcompiler_47.dll");
    compile_fn compile = dc ? (compile_fn)(void (*)(void))GetProcAddress(dc, "D3DCompile") : NULL;
    if (!compile) return fail("d3dcompiler_47.dll", 0);
    ID3DBlob *vb = NULL, *pb = NULL, *err = NULL;
    hr = compile(k_hlsl, sizeof k_hlsl - 1, "present", NULL, NULL, "vs", "vs_4_0", 0, 0, &vb, &err);
    if (SUCCEEDED(hr)) hr = compile(k_hlsl, sizeof k_hlsl - 1, "present", NULL, NULL, "ps", "ps_4_0", 0, 0, &pb, &err);
    if (FAILED(hr)) {
        if (err) fprintf(stderr, "[present] %s\n", (const char*)ID3D10Blob_GetBufferPointer(err));
        return fail("shader", hr);
    }
    ID3D11Device_CreateVertexShader(d.dev, ID3D10Blob_GetBufferPointer(vb), ID3D10Blob_GetBufferSize(vb), NULL, &d.vs);
    ID3D11Device_CreatePixelShader(d.dev, ID3D10Blob_GetBufferPointer(pb), ID3D10Blob_GetBufferSize(pb), NULL, &d.ps);
    ID3D10Blob_Release(vb);
    ID3D10Blob_Release(pb);

    D3D11_SAMPLER_DESC s;
    memset(&s, 0, sizeof s);
    s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    s.MaxLOD = D3D11_FLOAT32_MAX;
    s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    ID3D11Device_CreateSamplerState(d.dev, &s, &d.samp[0]);
    s.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    ID3D11Device_CreateSamplerState(d.dev, &s, &d.samp[1]);

    D3D11_BUFFER_DESC b;
    memset(&b, 0, sizeof b);
    b.ByteWidth = 32;
    b.Usage = D3D11_USAGE_DEFAULT;
    b.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    ID3D11Device_CreateBuffer(d.dev, &b, NULL, &d.cb);
    {
        IDXGIDevice* xd = NULL;
        IDXGIAdapter* ad = NULL;
        DXGI_ADAPTER_DESC desc;
        memset(&desc, 0, sizeof desc);
        if (SUCCEEDED(ID3D11Device_QueryInterface(d.dev, &IID_IDXGIDevice, (void**)&xd)) &&
            SUCCEEDED(IDXGIDevice_GetAdapter(xd, &ad)))
            IDXGIAdapter_GetDesc(ad, &desc);
        if (ad) IDXGIAdapter_Release(ad);
        if (xd) IDXGIDevice_Release(xd);
        fprintf(stderr, "[present] Direct3D 11%s: %ls\n", warp ? " (WARP)" : "", desc.Description);
    }
    return 1;
}

static int ready(void) {
    if (d.failed) return 0;
    if (d.dev) return 1;
    if (init(0) || (!d.failed && init(1))) return 1; /* no GPU: WARP */
    return d.failed ? 0 : fail("device", 0);
}

static int make_swap_chain(HWND hw) {
    IDXGIDevice* xd = NULL;
    IDXGIAdapter* ad = NULL;
    IDXGIFactory* fa = NULL;
    DXGI_SWAP_CHAIN_DESC sd;
    memset(&sd, 0, sizeof sd);
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hw;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    HRESULT hr = ID3D11Device_QueryInterface(d.dev, &IID_IDXGIDevice, (void**)&xd);
    if (SUCCEEDED(hr)) hr = IDXGIDevice_GetAdapter(xd, &ad);
    if (SUCCEEDED(hr)) hr = IDXGIAdapter_GetParent(ad, &IID_IDXGIFactory, (void**)&fa);
    if (SUCCEEDED(hr)) hr = IDXGIFactory_CreateSwapChain(fa, (IUnknown*)d.dev, &sd, &d.sc);
    if (SUCCEEDED(hr)) /* Alt+Enter is ours (borderless), not DXGI's exclusive fullscreen */
        IDXGIFactory_MakeWindowAssociation(fa, hw, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
    if (fa) IDXGIFactory_Release(fa);
    if (ad) IDXGIAdapter_Release(ad);
    if (xd) IDXGIDevice_Release(xd);
    if (FAILED(hr)) return 0;
    d.hwnd = hw;
    return 1;
}

static int upload(const present_frame* f) {
    DXGI_FORMAT fmt = f->bpp == 16 && !d.no565 ? DXGI_FORMAT_B5G6R5_UNORM : DXGI_FORMAT_B8G8R8X8_UNORM;
    if (!d.tex || d.tw != f->w || d.th != f->h || d.tfmt != fmt) {
        RELEASE(d.srv, ID3D11ShaderResourceView);
        RELEASE(d.tex, ID3D11Texture2D);
        D3D11_TEXTURE2D_DESC td;
        memset(&td, 0, sizeof td);
        td.Width = (UINT)f->w;
        td.Height = (UINT)f->h;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = fmt;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(ID3D11Device_CreateTexture2D(d.dev, &td, NULL, &d.tex))) {
            if (fmt != DXGI_FORMAT_B5G6R5_UNORM) return 0;
            d.no565 = 1; /* not every GPU samples 5-6-5: convert instead */
            return upload(f);
        }
        ID3D11Device_CreateShaderResourceView(d.dev, (ID3D11Resource*)d.tex, NULL, &d.srv);
        d.tw = f->w;
        d.th = f->h;
        d.tfmt = fmt;
    }
    const void* px = f->px;
    UINT pitch = f->pitch ? (UINT)f->pitch : (UINT)(f->w * f->bpp / 8);
    if (fmt == DXGI_FORMAT_B8G8R8X8_UNORM && f->bpp != 32) {
        if (!(px = present_xrgb(f))) return 0;
        pitch = (UINT)f->w * 4;
    }
    ID3D11DeviceContext_UpdateSubresource(d.ctx, (ID3D11Resource*)d.tex, 0, NULL, px, pitch, 0);
    return 1;
}

static int window_target(HWND hw, int cw, int ch) {
    if (!d.sc && !make_swap_chain(hw)) {
        /* A GPU that will not present to this window (a remote session): WARP will. */
        release_all();
        if (!init(1) || !make_swap_chain(hw)) return fail("swap chain", 0);
    }
    if (hw != d.hwnd) return 0;
    if (!d.rtv || cw != d.cw || ch != d.ch) {
        RELEASE(d.rtv, ID3D11RenderTargetView);
        ID3D11DeviceContext_OMSetRenderTargets(d.ctx, 0, NULL, NULL);
        const HRESULT hr = IDXGISwapChain_ResizeBuffers(d.sc, 0, (UINT)cw, (UINT)ch, DXGI_FORMAT_UNKNOWN, 0);
        if (FAILED(hr)) {
            device_lost(hr);
            return 0;
        }
        ID3D11Texture2D* back = NULL;
        IDXGISwapChain_GetBuffer(d.sc, 0, &IID_ID3D11Texture2D, (void**)&back);
        if (!back) return 0;
        ID3D11Device_CreateRenderTargetView(d.dev, (ID3D11Resource*)back, NULL, &d.rtv);
        ID3D11Texture2D_Release(back);
        d.cw = cw;
        d.ch = ch;
    }
    return d.rtv != NULL;
}

/* A movie's decoded frame through the enhanced passes onto the rectangle; 0 draws the original picture instead (the passes
 * failed once: the original stays for the rest of the session). */
static int enhanced_video(const present_frame* f, const present_rect* r, int vivid) {
    if (!present_frame_enhanced(f) || d.video_failed) return 0;
    if (!d.video) d.video = present_video_create(d.dev, d.ctx);
    if (d.video && present_video_draw(d.video, f->video_px, f->video_w, f->video_h,
                                      SK_VIDEO_PASS_DEBLOCK | SK_VIDEO_PASS_SMOOTH, vivid, r->left, r->top,
                                      r->right - r->left, r->bottom - r->top, d.rtv))
        return 1;
    fprintf(stderr, "[present] enhanced movie passes unavailable (%s): the original picture\n", present_video_error());
    d.video_failed = 1;
    return 0;
}

static int scene_w, scene_h;
static present_effective s_effective;

present_effective present_get_effective(void) { return s_effective; }
present_scene_t* present_window_scene(void) {
    if (d.scene_failed || !d.dev || !d.ctx) return NULL;
    if (!d.scene) d.scene = present_scene_create(d.dev, d.ctx);
    return d.scene;
}

/* The dungeon picture composed from its sprites at the render resolution, as a texture for the scaling pass; NULL draws
 * the framebuffer instead (the renderer is Original, there are no parts for this frame, or the GPU cannot). */
static ID3D11ShaderResourceView* scene_view(const present_frame* f, int filter) {
    const present_scene_input* in = (const present_scene_input*)f->scene;
    if (!in || !g_present.renderer || d.scene_failed) return NULL;
    const present_scene_size* size = &present_scene_sizes[g_present.render_size >= 0 &&
                                                                  g_present.render_size < PRESENT_SCENE_SIZES
                                                              ? g_present.render_size
                                                              : 1];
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
    ID3D11ShaderResourceView* view = scene ? present_scene_render(scene, &input) : NULL;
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

int present_d3d_draw(HWND hw, const present_frame* f, const present_rect* r, int cw, int ch, int filter, int vivid,
                     int vsync) {
    if (!ready()) return 0;
    if (cw <= 0 || ch <= 0) return 1; /* minimized */
    if (!window_target(hw, cw, ch)) return d.failed ? 0 : 1;
    ID3D11ShaderResourceView* scene = scene_view(f, filter);
    s_effective.filter = filter;
    s_effective.area_w = r->right - r->left;
    s_effective.area_h = r->bottom - r->top;
    s_effective.area_x = r->left;
    s_effective.area_y = r->top;
    if (scene) present_scene_target_size(d.scene, &s_effective.scene_w, &s_effective.scene_h);
    else s_effective.scene_w = s_effective.scene_h = 0;
    if (!scene && !upload(f)) return fail("texture", 0);

    struct {
        float src[2], dst[2];
        int mode, look, pad[2];
    } c = { { (float)(scene ? scene_w : f->w), (float)(scene ? scene_h : f->h) },
            { (float)(r->right - r->left), (float)(r->bottom - r->top) },
            k_shader_mode[filter >= 0 && filter < PRESENT_FILTERS ? filter : PRESENT_NEAREST],
            vivid ? 1 : 0,
            { 0, 0 } };
    ID3D11DeviceContext_UpdateSubresource(d.ctx, (ID3D11Resource*)d.cb, 0, NULL, &c, 0, 0);

    static const float black[4] = { 0, 0, 0, 1 };
    ID3D11DeviceContext_ClearRenderTargetView(d.ctx, d.rtv, black);
    D3D11_VIEWPORT vp = { (float)r->left, (float)r->top, (float)(r->right - r->left), (float)(r->bottom - r->top), 0, 1 };
    ID3D11DeviceContext_RSSetViewports(d.ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(d.ctx, NULL);
    ID3D11DeviceContext_OMSetBlendState(d.ctx, NULL, NULL, 0xFFFFFFFFu);
    ID3D11DeviceContext_OMSetDepthStencilState(d.ctx, NULL, 0);
    ID3D11DeviceContext_OMSetRenderTargets(d.ctx, 1, &d.rtv, NULL);
    ID3D11DeviceContext_IASetInputLayout(d.ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(d.ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(d.ctx, d.vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(d.ctx, d.ps, NULL, 0);
    ID3D11ShaderResourceView* source = scene ? scene : d.srv;
    ID3D11DeviceContext_PSSetShaderResources(d.ctx, 0, 1, &source);
    ID3D11DeviceContext_PSSetSamplers(d.ctx, 0, 2, d.samp);
    ID3D11DeviceContext_PSSetConstantBuffers(d.ctx, 0, 1, &d.cb);
    if (!enhanced_video(f, r, vivid)) ID3D11DeviceContext_Draw(d.ctx, 3, 0);
    if (present_title.overlay) present_title.overlay(d.dev, d.ctx, d.rtv, cw, ch);
    device_lost(IDXGISwapChain_Present(d.sc, vsync ? 1 : 0, 0));
    return 1;
}
