/*
 * The enhanced renderer's GPU half: the dungeon picture drawn from its parts at the render resolution. Sprites are
 * their decompressed index textures; the shading table and then the DAC palette are applied by the pixel shader, in the
 * order the blitter applies them, and a sprite is sampled from its own source size, not from the 320x200 raster. What
 * the sprites were drawn over is the framebuffer with them taken out, and what the game drew over a sprite afterwards
 * goes on top.
 */
#define COBJMACROS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../sprite_decode.h"
#include "present_scene.h"

const present_scene_size present_scene_sizes[PRESENT_SCENE_SIZES] = {
    { "640x480", 640, 480 },     { "800x600", 800, 600 },     { "1024x768", 1024, 768 }, { "1280x960", 1280, 960 },
    { "1600x1200", 1600, 1200 }, { "1920x1080", 1440, 1080 }, { "2560x1440", 1920, 1440 }, { "3840x2160", 2880, 2160 },
};

int present_scene_size_index(const char* key) {
    for (int i = 0; key && i < PRESENT_SCENE_SIZES; ++i)
        if (strcmp(key, present_scene_sizes[i].key) == 0) return i;
    return 1;
}

enum { TEXTURE_SLOTS = 256, LUT_SLOTS = 64 };
/* Sprites are digitised art; the framebuffer layers are hard-edged interface and text. */
enum { SCENE_NEAREST, SCENE_SPRITE, SCENE_SHARP, SCENE_BILINEAR };
enum { EVICTED_MEMORY = 512, FADE_ENTRIES = 64, SETTLE_FRAMES = 3, SETTLE_BUDGET = 4 };
enum { ENHANCED_SLOTS = 192, ENHANCE_PIXEL_BUDGET = 1 << 20, ENHANCED_VRAM_BYTES = 96 << 20, ENHANCED_MAX_EDGE = 4096 };
static const float k_cas_sharpness = 0.4f;

static const char k_source[] =
    "cbuffer Draw : register(b0) { float4 quad; float4 dest; float4 win; int4 clip; float4 scale; float4 enh; };\n"
    "Texture2D<uint> indices : register(t0);\n"
    "Texture2D<uint> shade : register(t1);\n"
    "Texture2D<float4> palette : register(t2);\n"
    "Texture2D<float4> enhanced : register(t3);\n"
    "SamplerState linear_clamp : register(s0);\n"
    "float4 vs(uint id : SV_VertexID, out float2 px : TEXCOORD0) : SV_Position {\n"
    "  float2 c = float2(id & 1, id >> 1);\n"
    "  float2 p = float2(lerp(quad.x, quad.z, c.x), lerp(quad.y, quad.w, c.y));\n"
    "  px = p;\n"
    "  return float4(p.x / scale.x * 2.0 - 1.0, 1.0 - p.y / scale.y * 2.0, 0.0, 1.0);\n"
    "}\n"
    "float4 texel(int2 t) {\n"
    "  t = clamp(t, int2(win.xy), int2(win.xy + win.zw) - 1);\n"
    "  uint v = indices.Load(int3(t, 0));\n"
    "  uint lit = shade.Load(int3(int(v & 255u), 0, 0));\n"
    "  return float4(palette.Load(int3(int(lit), 0, 0)).rgb, float((v >> 8) & 1u));\n"
    "}\n"
    "float4 bilinear_texel(float2 u, float2 grow) {\n"
    "  float2 q = u - 0.5, f = frac(q);\n"
    "  int2 b = int2(floor(q));\n"
    "  f = saturate((f - 0.5) * max(grow, 1.0) + 0.5);\n"
    "  float4 a = texel(b), bb = texel(b + int2(1, 0)), cc = texel(b + int2(0, 1)), d = texel(b + int2(1, 1));\n"
    "  float4 w = float4((1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y);\n"
    "  float4 cover = w * float4(a.a, bb.a, cc.a, d.a);\n"
    "  float total = cover.x + cover.y + cover.z + cover.w;\n"
    "  float3 rgb = (a.rgb * cover.x + bb.rgb * cover.y + cc.rgb * cover.z + d.rgb * cover.w) / max(total, 1e-5);\n"
    "  return float4(rgb, total);\n"
    "}\n"
    "float4 smooth_texel(float2 u) {\n"
    "  float2 t = u - 0.5, a = frac(t);\n"
    "  int2 b = int2(floor(t));\n"
    "  float2 w0 = ((-0.5 * a + 1.0) * a - 0.5) * a, w1 = (1.5 * a - 2.5) * a * a + 1.0;\n"
    "  float2 w2 = ((-1.5 * a + 2.0) * a + 0.5) * a, w3 = (0.5 * a - 0.5) * a * a;\n"
    "  float4 wx = float4(w0.x, w1.x, w2.x, w3.x), wy = float4(w0.y, w1.y, w2.y, w3.y);\n"
    "  float4 bw = float4((1.0 - a.x) * (1.0 - a.y), a.x * (1.0 - a.y), (1.0 - a.x) * a.y, a.x * a.y);\n"
    "  float3 sum = 0.0, lo = 1e9, hi = -1e9, bsum = 0.0;\n"
    "  float weight = 0.0, cover = 0.0;\n"
    "  [unroll] for (int j = 0; j < 4; j++) {\n"
    "    [unroll] for (int k = 0; k < 4; k++) {\n"
    "      float4 c = texel(b + int2(k - 1, j - 1));\n"
    "      float w = wx[k] * wy[j] * c.a;\n"
    "      sum += c.rgb * w;\n"
    "      weight += w;\n"
    "      if ((j == 1 || j == 2) && (k == 1 || k == 2)) {\n"
    "        float bl = bw[(j - 1) * 2 + (k - 1)] * c.a;\n"
    "        bsum += c.rgb * bl;\n"
    "        cover += bl;\n"
    "        if (c.a > 0.0) { lo = min(lo, c.rgb); hi = max(hi, c.rgb); }\n"
    "      }\n"
    "    }\n"
    "  }\n"
    "  float3 edge = bsum / max(cover, 1e-5);\n"
    "  float3 rgb = weight > 0.5 ? clamp(sum / weight, lo, hi) : edge;\n"
    "  return float4(rgb, cover);\n"
    "}\n"
    "float4 ps(float4 pos : SV_Position, float2 px : TEXCOORD0) : SV_Target {\n"
    "  float2 logical = px * float2(320.0, 200.0) / scale.xy;\n"
    "  int2 cell = int2(floor(logical));\n"
    "  if (cell.x < clip.x || cell.y < clip.y || cell.x >= clip.z || cell.y >= clip.w) discard;\n"
    "  float2 u = (logical - dest.xy) / dest.zw * win.zw;\n"
    "  if (scale.w > 0.5) u.x = win.z - u.x;\n"
    "  u += win.xy;\n"
    "  float2 grow = scale.xy / float2(320.0, 200.0) * dest.zw / win.zw;\n"
    "  if (enh.w > 0.5 && (any(u < win.xy) || any(u >= win.xy + win.zw))) discard;\n"
    "  float4 c;\n"
    "  if (scale.z < 0.5) c = texel(int2(floor(u)));\n"
    "  else if (scale.z < 1.5) c = min(grow.x, grow.y) >= 1.5 ? smooth_texel(u) : bilinear_texel(u, float2(1.0, 1.0));\n"
    "  else if (scale.z < 2.5) c = bilinear_texel(u, grow);\n"
    "  else c = bilinear_texel(u, float2(1.0, 1.0));\n"
    "  if (c.a <= 0.0) discard;\n"
    "  return c;\n"
    "}\n"
    "float4 ps_enhance(float4 pos : SV_Position) : SV_Target {\n"
    "  float scale_up = enh.x, stride = 1.0 / enh.x;\n"
    "  float2 u = pos.xy / scale_up;\n"
    "  float4 e = smooth_texel(u);\n"
    "  if (e.a <= 0.0) return float4(0.0, 0.0, 0.0, 0.0);\n"
    "  float4 nb = smooth_texel(u + float2(0.0, -stride)), nd = smooth_texel(u + float2(-stride, 0.0));\n"
    "  float4 nf = smooth_texel(u + float2(stride, 0.0)), nh = smooth_texel(u + float2(0.0, stride));\n"
    "  float3 b = nb.a > 0.0 ? nb.rgb : e.rgb, d = nd.a > 0.0 ? nd.rgb : e.rgb;\n"
    "  float3 f = nf.a > 0.0 ? nf.rgb : e.rgb, h = nh.a > 0.0 ? nh.rgb : e.rgb;\n"
    "  float3 mn = min(min(min(d, e.rgb), min(f, b)), h), mx = max(max(max(d, e.rgb), max(f, b)), h);\n"
    "  float3 amp = sqrt(saturate(min(mn, 1.0 - mx) / max(mx, 1e-4)));\n"
    "  float w = amp.g * -(1.0 / lerp(8.0, 5.0, enh.w));\n"
    "  float3 rgb = clamp(saturate((b * w + d * w + f * w + h * w + e.rgb) / (1.0 + 4.0 * w)), mn, mx);\n"
    "  return float4(rgb * e.a, e.a);\n"
    "}\n"
    "float4 ps_draw(float4 pos : SV_Position, float2 px : TEXCOORD0) : SV_Target {\n"
    "  float2 logical = px * float2(320.0, 200.0) / scale.xy;\n"
    "  int2 cell = int2(floor(logical));\n"
    "  if (cell.x < clip.x || cell.y < clip.y || cell.x >= clip.z || cell.y >= clip.w) discard;\n"
    "  float2 u = (logical - dest.xy) / dest.zw * win.zw;\n"
    "  if (scale.w > 0.5) u.x = win.z - u.x;\n"
    "  u += win.xy;\n"
    "  if (enh.w > 0.5 && (any(u < win.xy) || any(u >= win.xy + win.zw))) discard;\n"
    "  float inset = 0.5 / enh.x;\n"
    "  u = clamp(u, win.xy + inset, win.xy + win.zw - inset);\n"
    "  float4 c = enhanced.SampleLevel(linear_clamp, u / enh.yz, 0.0);\n"
    "  if (c.a <= 0.0) discard;\n"
    "  return float4(saturate(c.rgb / c.a), saturate((c.a - 0.5) * 1.5 + 0.5));\n"
    "}\n";

typedef struct {
    uint32_t id;
    ID3D11ShaderResourceView* srv;
    uint64_t used;
} texture_slot;

typedef struct {
    uint8_t table[GS_LUT];
    ID3D11ShaderResourceView* srv;
    uint64_t used;
} lut_slot;

/* A sprite enlarged once (Catmull-Rom inside its neighbourhood, then CAS) with its shading table and the palette baked in. */
typedef struct {
    uint32_t texture_id;
    int scale;
    uint64_t colors_hash; /* the colours the sprite's indices resolve to through its shading table and the palette */
    ID3D11ShaderResourceView* srv;
    uint64_t used, frame;
    size_t bytes;
} enhanced_slot;

struct present_scene {
    ID3D11Device* dev;
    ID3D11DeviceContext* ctx;
    ID3D11VertexShader* vs;
    ID3D11PixelShader* ps;
    ID3D11PixelShader* ps_enhance;
    ID3D11PixelShader* ps_draw;
    ID3D11SamplerState* linear;
    ID3D11BlendState* replace;
    ID3D11Buffer* cb;
    ID3D11RasterizerState* raster;
    ID3D11BlendState* blend;
    ID3D11ShaderResourceView* identity;
    ID3D11Texture2D* palette_tex;
    ID3D11ShaderResourceView* palette_srv;
    ID3D11Texture2D* picture_tex;
    ID3D11ShaderResourceView* picture_srv;
    ID3D11Texture2D* foreign_tex;
    ID3D11ShaderResourceView* foreign_srv;
    ID3D11Texture2D* target;
    ID3D11ShaderResourceView* target_srv;
    ID3D11RenderTargetView* target_rtv;
    int width, height;
    uint64_t clock;
    texture_slot textures[TEXTURE_SLOTS];
    lut_slot luts[LUT_SLOTS];
    enhanced_slot enhanced[ENHANCED_SLOTS];
    size_t enhanced_bytes;
    uint64_t frame;
    int built_pixels;
    uint32_t last_palette[GS_LUT];
    int have_palette, settle_frames;
    uint64_t evicted_keys[EVICTED_MEMORY];
    int evicted_next;
};

typedef struct {
    float quad[4], dest[4], win[4];
    int clip[4];
    float scale[4];
    float enh[4];
} draw_constants;

enum { SHADER_VS, SHADER_PS, SHADER_ENHANCE, SHADER_DRAW, SHADERS };
static ID3DBlob* s_code[SHADERS];
static int s_compiled;
static char s_error[192];

const char* present_scene_error(void) { return s_error; }

void present_scene_target_size(const present_scene_t* s, int* w, int* h) {
    *w = s && s->target ? s->width : 0;
    *h = s && s->target ? s->height : 0;
}

static int s_failures;
static present_scene_stats s_stats;

present_scene_stats present_scene_get_stats(void) { return s_stats; }

int present_scene_failures(void) { return s_failures; }

static int fail(const char* what, HRESULT hr) {
    snprintf(s_error, sizeof s_error, "%s (HRESULT 0x%08lX)", what, (unsigned long)hr);
    ++s_failures;
    return 0;
}

int present_scene_compile(void) {
    typedef HRESULT(WINAPI * compile_fn)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR,
                                         UINT, UINT, ID3DBlob**, ID3DBlob**);
    static const char* const entries[SHADERS] = { "vs", "ps", "ps_enhance", "ps_draw" };
    if (s_compiled) return 1;
    HMODULE dll = LoadLibraryA("d3dcompiler_47.dll");
    compile_fn compile = dll ? (compile_fn)(void (*)(void))GetProcAddress(dll, "D3DCompile") : NULL;
    if (!compile) {
        snprintf(s_error, sizeof s_error, "d3dcompiler_47.dll has no D3DCompile");
        return 0;
    }
    for (int i = 0; i < SHADERS; i++) {
        ID3DBlob* errors = NULL;
        HRESULT hr = compile(k_source, sizeof k_source - 1, "stonekeep_scene", NULL, NULL, entries[i],
                             i ? "ps_4_0" : "vs_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &s_code[i], &errors);
        if (FAILED(hr)) {
            snprintf(s_error, sizeof s_error, "shader %s: %.120s", entries[i],
                     errors ? (const char*)ID3D10Blob_GetBufferPointer(errors) : "no message");
            if (errors) ID3D10Blob_Release(errors);
            return 0;
        }
        if (errors) ID3D10Blob_Release(errors);
    }
    s_compiled = 1;
    return 1;
}

static void drop(void* slot) {
    IUnknown** p = (IUnknown**)slot;
    if (*p) IUnknown_Release(*p);
    *p = NULL;
}

static int make_texture(present_scene_t* s, int w, int h, DXGI_FORMAT format, UINT bind, const void* data, UINT pitch,
                        ID3D11Texture2D** tex, ID3D11ShaderResourceView** srv, ID3D11RenderTargetView** rtv) {
    D3D11_TEXTURE2D_DESC d;
    D3D11_SUBRESOURCE_DATA init;
    memset(&d, 0, sizeof d);
    d.Width = (UINT)w;
    d.Height = (UINT)h;
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = format;
    d.SampleDesc.Count = 1;
    d.Usage = data ? D3D11_USAGE_IMMUTABLE : D3D11_USAGE_DEFAULT;
    d.BindFlags = bind;
    init.pSysMem = data;
    init.SysMemPitch = pitch;
    init.SysMemSlicePitch = 0;
    ID3D11Texture2D* local = NULL;
    HRESULT hr = ID3D11Device_CreateTexture2D(s->dev, &d, data ? &init : NULL, &local);
    if (FAILED(hr)) return fail("scene texture", hr);
    hr = ID3D11Device_CreateShaderResourceView(s->dev, (ID3D11Resource*)local, NULL, srv);
    if (SUCCEEDED(hr) && rtv) hr = ID3D11Device_CreateRenderTargetView(s->dev, (ID3D11Resource*)local, NULL, rtv);
    if (tex) *tex = local;
    else ID3D11Texture2D_Release(local);
    return SUCCEEDED(hr) || fail("scene texture view", hr);
}

void present_scene_destroy(present_scene_t* s) {
    if (!s) return;
    for (int i = 0; i < TEXTURE_SLOTS; i++) drop(&s->textures[i].srv);
    for (int i = 0; i < LUT_SLOTS; i++) drop(&s->luts[i].srv);
    for (int i = 0; i < ENHANCED_SLOTS; i++) drop(&s->enhanced[i].srv);
    drop(&s->target_rtv);
    drop(&s->target_srv);
    drop(&s->target);
    drop(&s->foreign_srv);
    drop(&s->foreign_tex);
    drop(&s->picture_srv);
    drop(&s->picture_tex);
    drop(&s->palette_srv);
    drop(&s->palette_tex);
    drop(&s->identity);
    drop(&s->blend);
    drop(&s->replace);
    drop(&s->linear);
    drop(&s->raster);
    drop(&s->cb);
    drop(&s->ps_draw);
    drop(&s->ps_enhance);
    drop(&s->ps);
    drop(&s->vs);
    if (s->ctx) ID3D11DeviceContext_Release(s->ctx);
    if (s->dev) ID3D11Device_Release(s->dev);
    free(s);
}

present_scene_t* present_scene_create(ID3D11Device* device, ID3D11DeviceContext* context) {
    uint8_t identity[GS_LUT];
    D3D11_BUFFER_DESC b;
    D3D11_RASTERIZER_DESC r;
    D3D11_BLEND_DESC bd;
    HRESULT hr;
    s_error[0] = 0;
    if (!device || !context || !present_scene_compile()) return NULL;
    present_scene_t* s = (present_scene_t*)calloc(1, sizeof *s);
    if (!s) return NULL;
    s->dev = device;
    s->ctx = context;
    ID3D11Device_AddRef(device);
    ID3D11DeviceContext_AddRef(context);
    hr = ID3D11Device_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(s_code[SHADER_VS]),
                                         ID3D10Blob_GetBufferSize(s_code[SHADER_VS]), NULL, &s->vs);
    ID3D11PixelShader** const pixel[3] = { &s->ps, &s->ps_enhance, &s->ps_draw };
    for (int i = 0; i < 3 && SUCCEEDED(hr); i++)
        hr = ID3D11Device_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(s_code[SHADER_PS + i]),
                                            ID3D10Blob_GetBufferSize(s_code[SHADER_PS + i]), NULL, pixel[i]);
    if (SUCCEEDED(hr)) {
        memset(&b, 0, sizeof b);
        b.ByteWidth = sizeof(draw_constants);
        b.Usage = D3D11_USAGE_DEFAULT;
        b.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        hr = ID3D11Device_CreateBuffer(device, &b, NULL, &s->cb);
    }
    if (SUCCEEDED(hr)) {
        memset(&r, 0, sizeof r);
        r.FillMode = D3D11_FILL_SOLID;
        r.CullMode = D3D11_CULL_NONE;
        r.DepthClipEnable = TRUE;
        hr = ID3D11Device_CreateRasterizerState(device, &r, &s->raster);
    }
    if (SUCCEEDED(hr)) {
        memset(&bd, 0, sizeof bd);
        bd.RenderTarget[0].BlendEnable = TRUE;
        bd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
        bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        hr = ID3D11Device_CreateBlendState(device, &bd, &s->blend);
    }
    if (SUCCEEDED(hr)) {
        D3D11_SAMPLER_DESC sd;
        memset(&sd, 0, sizeof sd);
        sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        hr = ID3D11Device_CreateSamplerState(device, &sd, &s->linear);
    }
    if (SUCCEEDED(hr)) {
        memset(&bd, 0, sizeof bd);
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        hr = ID3D11Device_CreateBlendState(device, &bd, &s->replace);
    }
    if (FAILED(hr)) {
        fail("scene shader or state", hr);
        present_scene_destroy(s);
        return NULL;
    }
    for (int i = 0; i < GS_LUT; i++) identity[i] = (uint8_t)i;
    if (!make_texture(s, GS_LUT, 1, DXGI_FORMAT_R8_UINT, D3D11_BIND_SHADER_RESOURCE, identity, GS_LUT, NULL, &s->identity,
                      NULL) ||
        !make_texture(s, GS_LUT, 1, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, NULL, 0, &s->palette_tex,
                      &s->palette_srv, NULL) ||
        !make_texture(s, GS_W, GS_H, DXGI_FORMAT_R16_UINT, D3D11_BIND_SHADER_RESOURCE, NULL, 0, &s->picture_tex,
                      &s->picture_srv, NULL) ||
        !make_texture(s, GS_W, GS_H, DXGI_FORMAT_R16_UINT, D3D11_BIND_SHADER_RESOURCE, NULL, 0, &s->foreign_tex,
                      &s->foreign_srv, NULL)) {
        present_scene_destroy(s);
        return NULL;
    }
    return s;
}

present_scene_t* present_scene_create_headless(void) {
    ID3D11Device* device = NULL;
    ID3D11DeviceContext* context = NULL;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_10_0;
    HRESULT hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, &level, 1, D3D11_SDK_VERSION, &device, NULL, &context);
    if (FAILED(hr)) {
        fail("WARP device", hr);
        return NULL;
    }
    present_scene_t* s = present_scene_create(device, context);
    ID3D11DeviceContext_Release(context);
    ID3D11Device_Release(device);
    return s;
}

static ID3D11ShaderResourceView* texture_view(present_scene_t* s, const gs_texture* t) {
    int victim = 0;
    for (int i = 0; i < TEXTURE_SLOTS; i++) {
        if (s->textures[i].srv && s->textures[i].id == t->id) {
            s->textures[i].used = ++s->clock;
            return s->textures[i].srv;
        }
    }
    for (int i = 0; i < TEXTURE_SLOTS; i++) {
        if (!s->textures[i].srv) {
            victim = i;
            break;
        }
        if (s->textures[i].used < s->textures[victim].used) victim = i;
    }
    drop(&s->textures[victim].srv);
    if (!make_texture(s, t->w, t->h, DXGI_FORMAT_R16_UINT, D3D11_BIND_SHADER_RESOURCE, t->texels, (UINT)t->w * 2, NULL,
                      &s->textures[victim].srv, NULL))
        return NULL;
    s->textures[victim].id = t->id;
    s->textures[victim].used = ++s->clock;
    return s->textures[victim].srv;
}

static ID3D11ShaderResourceView* lut_view(present_scene_t* s, const uint8_t* table) {
    int victim = 0;
    for (int i = 0; i < LUT_SLOTS; i++) {
        if (s->luts[i].srv && memcmp(s->luts[i].table, table, GS_LUT) == 0) {
            s->luts[i].used = ++s->clock;
            return s->luts[i].srv;
        }
    }
    for (int i = 0; i < LUT_SLOTS; i++) {
        if (!s->luts[i].srv) {
            victim = i;
            break;
        }
        if (s->luts[i].used < s->luts[victim].used) victim = i;
    }
    drop(&s->luts[victim].srv);
    if (!make_texture(s, GS_LUT, 1, DXGI_FORMAT_R8_UINT, D3D11_BIND_SHADER_RESOURCE, table, GS_LUT, NULL,
                      &s->luts[victim].srv, NULL))
        return NULL;
    memcpy(s->luts[victim].table, table, GS_LUT);
    s->luts[victim].used = ++s->clock;
    return s->luts[victim].srv;
}

static void draw_part(present_scene_t* s, ID3D11ShaderResourceView* indices, ID3D11ShaderResourceView* shade,
                      float l, float t, float r, float b, float dx, float dy, float dw, float dh, const float win[4],
                      int mirror, const int clip[4], int mode, ID3D11ShaderResourceView* enhanced, const float enh[4]) {
    ID3D11ShaderResourceView* views[4] = { indices, shade, s->palette_srv, enhanced };
    draw_constants c;
    const float sx = (float)s->width / GS_W, sy = (float)s->height / GS_H;
    c.quad[0] = l * sx;
    c.quad[1] = t * sy;
    c.quad[2] = r * sx;
    c.quad[3] = b * sy;
    c.dest[0] = dx;
    c.dest[1] = dy;
    c.dest[2] = dw;
    c.dest[3] = dh;
    memcpy(c.win, win, sizeof c.win);
    memcpy(c.clip, clip, sizeof c.clip);
    c.scale[0] = (float)s->width;
    c.scale[1] = (float)s->height;
    c.scale[2] = (float)mode;
    c.scale[3] = (float)mirror;
    memcpy(c.enh, enh, sizeof c.enh);
    ID3D11DeviceContext_UpdateSubresource(s->ctx, (ID3D11Resource*)s->cb, 0, NULL, &c, 0, 0);
    ID3D11DeviceContext_PSSetShader(s->ctx, enhanced ? s->ps_draw : s->ps, NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(s->ctx, 0, 4, views);
    ID3D11DeviceContext_Draw(s->ctx, 4, 0);
}

static uint64_t hash64(const void* data, size_t n, uint64_t h) {
    const uint8_t* p = (const uint8_t*)data;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

static uint64_t enhanced_key(uint32_t id, int scale, uint64_t colors_hash) {
    return (uint64_t)id * 0x9E3779B97F4A7C15ull ^ colors_hash ^ (uint64_t)scale << 56;
}

static void evict_enhanced(present_scene_t* s, int i) {
    const enhanced_slot* e = &s->enhanced[i];
    s->evicted_keys[s->evicted_next++ % EVICTED_MEMORY] = enhanced_key(e->texture_id, e->scale, e->colors_hash);
    s->enhanced_bytes -= s->enhanced[i].bytes;
    drop(&s->enhanced[i].srv);
    memset(&s->enhanced[i], 0, sizeof s->enhanced[i]);
    ++s_stats.evicted;
}

static int enhanced_slot_for(present_scene_t* s, size_t need) {
    for (;;) {
        int free_slot = -1, oldest = -1;
        for (int i = 0; i < ENHANCED_SLOTS; i++) {
            if (!s->enhanced[i].srv) free_slot = free_slot < 0 ? i : free_slot;
            else if (s->enhanced[i].frame != s->frame && (oldest < 0 || s->enhanced[i].used < s->enhanced[oldest].used)) oldest = i;
        }
        if (free_slot >= 0 && s->enhanced_bytes + need <= ENHANCED_VRAM_BYTES) return free_slot;
        if (oldest < 0) return -1;
        if (free_slot >= 0) ++s_stats.evicted_for_bytes;
        else ++s_stats.evicted_for_slots;
        evict_enhanced(s, oldest);
    }
}

static int enhancement_scale(const present_scene_t* s, const gs_cmd* c) {
    const float gx = (float)s->width / GS_W * (float)c->dw / (float)c->win_w;
    const float gy = (float)s->height / GS_H * (float)c->dh / (float)c->win_h;
    const float grow = gx < gy ? gx : gy;
    return grow >= 4.5f ? 4 : grow >= 2.5f ? 3 : grow >= 1.5f ? 2 : 0;
}

static int build_enhanced(present_scene_t* s, const gs_texture* t, ID3D11ShaderResourceView* texture,
                          ID3D11ShaderResourceView* shade, int scale, uint64_t colors_hash) {
    ID3D11ShaderResourceView* none[3] = { NULL, NULL, NULL };
    ID3D11ShaderResourceView* views[3] = { texture, shade, s->palette_srv };
    ID3D11ShaderResourceView* srv = NULL;
    ID3D11RenderTargetView* rtv = NULL;
    const int w = t->w * scale, h = t->h * scale;
    const size_t bytes = (size_t)w * (size_t)h * 4;
    if (w > ENHANCED_MAX_EDGE || h > ENHANCED_MAX_EDGE) return -1;
    const int budget = s->settle_frames > 0 ? ENHANCE_PIXEL_BUDGET * SETTLE_BUDGET : ENHANCE_PIXEL_BUDGET;
    if (s->built_pixels && s->built_pixels + w * h > budget) {
        ++s_stats.deferred;
        return -1;
    }
    const int slot = enhanced_slot_for(s, bytes);
    if (slot < 0) {
        ++s_stats.deferred;
        return -1;
    }
    if (!make_texture(s, w, h, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, NULL, 0,
                      NULL, &srv, &rtv))
        return -1;
    draw_constants c;
    memset(&c, 0, sizeof c);
    c.quad[2] = (float)w;
    c.quad[3] = (float)h;
    c.win[2] = (float)t->w;
    c.win[3] = (float)t->h;
    c.clip[2] = GS_W;
    c.clip[3] = GS_H;
    c.scale[0] = (float)w;
    c.scale[1] = (float)h;
    c.enh[0] = (float)scale;
    c.enh[1] = (float)t->w;
    c.enh[2] = (float)t->h;
    c.enh[3] = k_cas_sharpness;
    D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f };
    ID3D11DeviceContext_OMSetRenderTargets(s->ctx, 1, &rtv, NULL);
    ID3D11DeviceContext_RSSetViewports(s->ctx, 1, &vp);
    ID3D11DeviceContext_OMSetBlendState(s->ctx, s->replace, NULL, 0xFFFFFFFFu);
    ID3D11DeviceContext_UpdateSubresource(s->ctx, (ID3D11Resource*)s->cb, 0, NULL, &c, 0, 0);
    ID3D11DeviceContext_PSSetShader(s->ctx, s->ps_enhance, NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(s->ctx, 0, 3, views);
    ID3D11DeviceContext_Draw(s->ctx, 4, 0);
    ID3D11DeviceContext_PSSetShaderResources(s->ctx, 0, 3, none);
    ID3D11DeviceContext_OMSetRenderTargets(s->ctx, 0, NULL, NULL);
    drop(&rtv);
    s->enhanced[slot].texture_id = t->id;
    s->enhanced[slot].scale = scale;
    s->enhanced[slot].colors_hash = colors_hash;
    const uint64_t key = enhanced_key(t->id, scale, colors_hash);
    for (int i = 0; i < EVICTED_MEMORY; i++)
        if (s->evicted_keys[i] == key) {
            s->evicted_keys[i] = 0;
            ++s_stats.rebuilt;
            break;
        }
    s->enhanced[slot].srv = srv;
    s->enhanced[slot].used = ++s->clock;
    s->enhanced[slot].frame = s->frame;
    s->enhanced[slot].bytes = bytes;
    s->enhanced_bytes += bytes;
    s->built_pixels += w * h;
    ++s_stats.built;
    if (s->enhanced_bytes > s_stats.vram_peak) s_stats.vram_peak = s->enhanced_bytes;
    return slot;
}

/* The colours a sprite shows: what each index it holds becomes through its shading table and the palette. Another palette or
 * table that leaves them alone leaves its enlarged copy valid. */
static uint64_t sprite_colors_hash(const gs_cmd* c, const uint32_t* palette) {
    uint64_t h = 1469598103934665603ull;
    for (int i = 0; i < GS_LUT; i++) {
        if (!(c->texture->used[i >> 3] >> (i & 7) & 1)) continue;
        const uint32_t color = palette[c->lut[i]];
        h = (h ^ (uint64_t)i) * 1099511628211ull;
        h = hash64(&color, sizeof color, h);
    }
    return h;
}

/* The slot holding this sprite as enlarged under this shading table and palette, built now when it is missing and the frame
 * still has budget; -1 draws it directly from its indices. */
static int resolve_enhanced(present_scene_t* s, const gs_cmd* c, const uint32_t* palette) {
    const int scale = enhancement_scale(s, c);
    if (!scale) {
        ++s_stats.bypass_small;
        return -1;
    }
    if (c->texture->w * scale > ENHANCED_MAX_EDGE || c->texture->h * scale > ENHANCED_MAX_EDGE) {
        ++s_stats.bypass_large;
        return -1;
    }
    const uint64_t colors_hash = sprite_colors_hash(c, palette);
    for (int i = 0; i < ENHANCED_SLOTS; i++) {
        enhanced_slot* e = &s->enhanced[i];
        if (e->srv && e->texture_id == c->texture->id && e->scale == scale && e->colors_hash == colors_hash) {
            e->used = ++s->clock;
            e->frame = s->frame;
            ++s_stats.hits;
            return i;
        }
    }
    ID3D11ShaderResourceView* texture = texture_view(s, c->texture);
    ID3D11ShaderResourceView* shade = lut_view(s, c->lut);
    if (!texture || !shade) {
        ++s_stats.bypass_view;
        return -1;
    }
    return build_enhanced(s, c->texture, texture, shade, scale, colors_hash);
}

static int layer_mode(int quality) {
    return quality == SCENE_QUALITY_SHARP ? SCENE_SHARP : quality == SCENE_QUALITY_BILINEAR ? SCENE_BILINEAR : SCENE_NEAREST;
}

static int sprite_mode(int quality) {
    return quality == SCENE_QUALITY_SHARP ? SCENE_SPRITE : quality == SCENE_QUALITY_BILINEAR ? SCENE_BILINEAR : SCENE_NEAREST;
}

static int draw_cmd(present_scene_t* s, const gs_cmd* c, int quality, int enhanced, float shift_x, float shift_y) {
    const int shifted = shift_x != 0.0f || shift_y != 0.0f;
    int clip[4] = { c->clip_l, c->clip_t, c->clip_r, c->clip_b };
    if (shifted) {
        clip[0] = clip[0] > 0 ? clip[0] - 1 : 0;
        clip[1] = clip[1] > 0 ? clip[1] - 1 : 0;
        clip[2] = clip[2] < GS_W ? clip[2] + 1 : GS_W;
        clip[3] = clip[3] < GS_H ? clip[3] + 1 : GS_H;
    }
    const float window[4] = { (float)c->win_x, (float)c->win_y, (float)c->win_w, (float)c->win_h };
    const float x = (float)c->x + shift_x, y = (float)c->y + shift_y;
    const float flag = shifted ? 1.0f : 0.0f;
    if (quality == SCENE_QUALITY_SHARP && enhanced >= 0) {
        const enhanced_slot* e = &s->enhanced[enhanced];
        const float enh[4] = { (float)e->scale, (float)c->texture->w, (float)c->texture->h, flag };
        draw_part(s, NULL, NULL, (float)clip[0], (float)clip[1], (float)clip[2], (float)clip[3], x, y, (float)c->dw,
                  (float)c->dh, window, c->mirror, clip, SCENE_SPRITE, e->srv, enh);
        ++s_stats.enhanced_draws;
        return 1;
    }
    const float direct[4] = { 0.0f, 0.0f, 0.0f, flag };
    ID3D11ShaderResourceView* texture = texture_view(s, c->texture);
    ID3D11ShaderResourceView* shade = lut_view(s, c->lut);
    if (!texture || !shade) return 0;
    draw_part(s, texture, shade, (float)clip[0], (float)clip[1], (float)clip[2], (float)clip[3], x, y, (float)c->dw,
              (float)c->dh, window, c->mirror, clip, sprite_mode(quality), NULL, direct);
    ++s_stats.direct_draws;
    return 1;
}

static int ensure_target(present_scene_t* s, int w, int h) {
    if (s->target && s->width == w && s->height == h) return 1;
    drop(&s->target_rtv);
    drop(&s->target_srv);
    drop(&s->target);
    if (!make_texture(s, w, h, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, NULL, 0,
                      &s->target, &s->target_srv, &s->target_rtv))
        return 0;
    s->width = w;
    s->height = h;
    return 1;
}

/* How far the cursor leaves the game's pixel toward the pointer: half a pixel at most, so it never leaves the pixel the game
 * hit-tests. */
static float pointer_offset(float pointer, int hot) {
    const float d = pointer - ((float)hot + 0.5f);
    return d < -0.5f ? -0.5f : d > 0.5f ? 0.5f : d;
}

static const gs_overlay* separate_cursor(const present_scene_input* in, const uint8_t* shown) {
    static gs_overlay chosen;
    int residue = 0;
    switch (gs_cursor_select(in->frame, shown, in->overlay, &chosen, &residue)) {
    case GS_CURSOR_SEPARATE: return &chosen;
    case GS_CURSOR_INCOMPLETE: ++s_stats.cursor_incomplete; break;
    case GS_CURSOR_RESIDUE:
        ++s_stats.cursor_residue;
        s_stats.cursor_residue_pixels += (uint64_t)residue;
        break;
    case GS_CURSOR_UNRESTORABLE: ++s_stats.cursor_unrestorable; break;
    case GS_CURSOR_ABSENT: break;
    }
    return NULL;
}

/* The picture and foreign layers for the screen `shown`. Wherever it differs from the picture without the cursor drawn apart,
 * both layers take the screen's pixel: a filter must not find an older one under it. */
static void build_layers(const gs_frame* frame, const uint8_t* shown, const gs_overlay* cursor, uint16_t* picture,
                         uint16_t* foreign) {
    static uint8_t clean[GS_PIXELS];
    gs_clean_picture(frame, clean);
    for (int i = 0; i < GS_PIXELS; i++) {
        picture[i] = (uint16_t)(frame->base[i] | SK_TEXEL_OPAQUE);
        foreign[i] = frame->foreign[i];
        if (shown[i] != clean[i] && !(cursor && cursor->mask[i] == shown[i]))
            picture[i] = foreign[i] = (uint16_t)(shown[i] | SK_TEXEL_OPAQUE);
    }
}

ID3D11ShaderResourceView* present_scene_render(present_scene_t* s, const present_scene_input* in) {
    static uint16_t picture[GS_PIXELS], foreign[GS_PIXELS];
    static const float black[4] = { 0, 0, 0, 1 };
    static const float k_none[4] = { 0, 0, 0, 0 };
    uint32_t palette[GS_LUT];
    ID3D11ShaderResourceView* none[4] = { NULL, NULL, NULL, NULL };
    ID3D11Buffer* cb = s ? s->cb : NULL;
    const int whole[4] = { 0, 0, GS_W, GS_H };
    const float whole_window[4] = { 0.0f, 0.0f, (float)GS_W, (float)GS_H };
    int slots[GS_MAX_CMDS + GS_MAX_OVERLAYS];
    if (!s || !in || !in->frame || !in->palette || in->width < GS_W || in->height < GS_H) {
        fail("scene input", E_INVALIDARG);
        return NULL;
    }
    if (!ensure_target(s, in->width, in->height)) return NULL;
    for (int i = 0; i < GS_LUT; i++) palette[i] = 0xFF000000u | in->palette[i];
    ID3D11DeviceContext_UpdateSubresource(s->ctx, (ID3D11Resource*)s->palette_tex, 0, NULL, palette, GS_LUT * 4, 0);
    const uint8_t* shown = in->shown ? in->shown : in->frame->presented;
    const gs_overlay* cursor = separate_cursor(in, shown);
    build_layers(in->frame, shown, cursor, picture, foreign);
    ID3D11DeviceContext_UpdateSubresource(s->ctx, (ID3D11Resource*)s->picture_tex, 0, NULL, picture, GS_W * 2, 0);
    ID3D11DeviceContext_UpdateSubresource(s->ctx, (ID3D11Resource*)s->foreign_tex, 0, NULL, foreign, GS_W * 2, 0);

    D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)s->width, (float)s->height, 0.0f, 1.0f };
    ID3D11DeviceContext_RSSetState(s->ctx, s->raster);
    ID3D11DeviceContext_OMSetDepthStencilState(s->ctx, NULL, 0);
    ID3D11DeviceContext_IASetInputLayout(s->ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(s->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_VSSetShader(s->ctx, s->vs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(s->ctx, 0, 1, &cb);
    ID3D11DeviceContext_PSSetConstantBuffers(s->ctx, 0, 1, &cb);
    ID3D11DeviceContext_PSSetSamplers(s->ctx, 0, 1, &s->linear);

    ++s->frame;
    s->built_pixels = 0;
    const int overlays = cursor ? cursor->count : 0;
    const int quality = in->quality;
    if (quality == SCENE_QUALITY_SHARP) {
        int changed = 0;
        for (int i = 0; s->have_palette && i < GS_LUT; i++) changed += s->last_palette[i] != in->palette[i];
        memcpy(s->last_palette, in->palette, sizeof s->last_palette);
        s->have_palette = 1;
        if (changed > FADE_ENTRIES) {
            /* A fade changes every colour every frame: all sprites are drawn directly, so the picture does not alternate between
             * enlarged and plain sprites, and the copies are made once the palette settles. */
            for (int k = 0; k < GS_MAX_CMDS + GS_MAX_OVERLAYS; k++) slots[k] = -1;
            s_stats.bypass_fade += (uint32_t)(in->frame->count + overlays);
            s->settle_frames = SETTLE_FRAMES;
        } else {
            for (int k = 0; k < in->frame->count; k++) slots[k] = resolve_enhanced(s, &in->frame->cmds[k], in->palette);
            for (int k = 0; k < overlays; k++) slots[GS_MAX_CMDS + k] = resolve_enhanced(s, &cursor->cmds[k], in->palette);
            if (s->settle_frames > 0) --s->settle_frames;
        }
    } else {
        s->have_palette = s->settle_frames = 0;
        for (int k = 0; k < GS_MAX_CMDS + GS_MAX_OVERLAYS; k++) slots[k] = -1;
        uint32_t* const counter = quality == SCENE_QUALITY_BILINEAR ? &s_stats.bypass_bilinear : &s_stats.bypass_unfiltered;
        *counter += (uint32_t)(in->frame->count + overlays);
    }

    ID3D11DeviceContext_ClearRenderTargetView(s->ctx, s->target_rtv, black);
    ID3D11DeviceContext_OMSetRenderTargets(s->ctx, 1, &s->target_rtv, NULL);
    ID3D11DeviceContext_RSSetViewports(s->ctx, 1, &vp);
    ID3D11DeviceContext_OMSetBlendState(s->ctx, s->blend, NULL, 0xFFFFFFFFu);

    draw_part(s, s->picture_srv, s->identity, 0, 0, GS_W, GS_H, 0, 0, GS_W, GS_H, whole_window, 0, whole,
              layer_mode(quality), NULL, k_none);
    for (int k = 0; k < in->frame->count; k++) {
        if (!draw_cmd(s, &in->frame->cmds[k], quality, slots[k], 0.0f, 0.0f)) {
            ID3D11DeviceContext_PSSetShaderResources(s->ctx, 0, 4, none);
            return NULL;
        }
    }
    draw_part(s, s->foreign_srv, s->identity, 0, 0, GS_W, GS_H, 0, 0, GS_W, GS_H, whole_window, 0, whole,
              layer_mode(quality), NULL, k_none);
    float shift_x = 0.0f, shift_y = 0.0f;
    if (cursor && in->pointer && quality != SCENE_QUALITY_NEAREST) {
        shift_x = pointer_offset(in->pointer[0], cursor->hot_x);
        shift_y = pointer_offset(in->pointer[1], cursor->hot_y);
        s_stats.cursor_shifted += shift_x != 0.0f || shift_y != 0.0f;
    }
    for (int k = 0; k < overlays; k++) {
        if (!draw_cmd(s, &cursor->cmds[k], quality, slots[GS_MAX_CMDS + k], shift_x, shift_y)) {
            ID3D11DeviceContext_PSSetShaderResources(s->ctx, 0, 4, none);
            return NULL;
        }
        ++s_stats.overlay_draws;
    }
    ID3D11DeviceContext_PSSetShaderResources(s->ctx, 0, 4, none);
    return s->target_srv;
}

int present_scene_readback(present_scene_t* s, uint32_t* out) {
    D3D11_TEXTURE2D_DESC d;
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11Texture2D* staging = NULL;
    if (!s || !s->target) return 0;
    ID3D11Texture2D_GetDesc(s->target, &d);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(ID3D11Device_CreateTexture2D(s->dev, &d, NULL, &staging))) return 0;
    ID3D11DeviceContext_CopyResource(s->ctx, (ID3D11Resource*)staging, (ID3D11Resource*)s->target);
    if (FAILED(ID3D11DeviceContext_Map(s->ctx, (ID3D11Resource*)staging, 0, D3D11_MAP_READ, 0, &m))) {
        ID3D11Texture2D_Release(staging);
        return 0;
    }
    for (int y = 0; y < s->height; y++) {
        const uint32_t* row = (const uint32_t*)((const uint8_t*)m.pData + (size_t)y * m.RowPitch);
        for (int x = 0; x < s->width; x++) out[(size_t)y * s->width + x] = row[x] & 0x00FFFFFFu;
    }
    ID3D11DeviceContext_Unmap(s->ctx, (ID3D11Resource*)staging, 0);
    ID3D11Texture2D_Release(staging);
    return 1;
}
