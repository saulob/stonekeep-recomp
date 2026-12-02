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

static const char k_source[] =
    "cbuffer Draw : register(b0) { float4 quad; float4 dest; float4 win; int4 clip; float4 scale; };\n"
    "Texture2D<uint> indices : register(t0);\n"
    "Texture2D<uint> shade : register(t1);\n"
    "Texture2D<float4> palette : register(t2);\n"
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
    "float4 ps(float4 pos : SV_Position, float2 px : TEXCOORD0) : SV_Target {\n"
    "  float2 logical = px * float2(320.0, 200.0) / scale.xy;\n"
    "  int2 cell = int2(floor(logical));\n"
    "  if (cell.x < clip.x || cell.y < clip.y || cell.x >= clip.z || cell.y >= clip.w) discard;\n"
    "  float2 u = (logical - dest.xy) / dest.zw * win.zw;\n"
    "  if (scale.w > 0.5) u.x = win.z - u.x;\n"
    "  u += win.xy;\n"
    "  float4 c;\n"
    "  if (scale.z < 0.5) c = texel(int2(floor(u)));\n"
    "  else {\n"
    "    float2 q = u - 0.5, f = frac(q);\n"
    "    int2 b = int2(floor(q));\n"
    "    float4 a = texel(b), bb = texel(b + int2(1, 0)), cc = texel(b + int2(0, 1)), d = texel(b + int2(1, 1));\n"
    "    float4 w = float4((1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y);\n"
    "    w *= float4(a.a, bb.a, cc.a, d.a);\n"
    "    float total = w.x + w.y + w.z + w.w;\n"
    "    float3 rgb = (a.rgb * w.x + bb.rgb * w.y + cc.rgb * w.z + d.rgb * w.w) / max(total, 1e-5);\n"
    "    c = float4(rgb, total);\n"
    "  }\n"
    "  if (c.a <= 0.0) discard;\n"
    "  return c;\n"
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

struct present_scene {
    ID3D11Device* dev;
    ID3D11DeviceContext* ctx;
    ID3D11VertexShader* vs;
    ID3D11PixelShader* ps;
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
};

typedef struct {
    float quad[4], dest[4], win[4];
    int clip[4];
    float scale[4];
} draw_constants;

static ID3DBlob* s_code[2];
static int s_compiled;
static char s_error[192];

const char* present_scene_error(void) { return s_error; }

static int s_failures;

int present_scene_failures(void) { return s_failures; }

static int fail(const char* what, HRESULT hr) {
    snprintf(s_error, sizeof s_error, "%s (HRESULT 0x%08lX)", what, (unsigned long)hr);
    ++s_failures;
    return 0;
}

int present_scene_compile(void) {
    typedef HRESULT(WINAPI * compile_fn)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR,
                                         UINT, UINT, ID3DBlob**, ID3DBlob**);
    static const char* const entries[2] = { "vs", "ps" };
    if (s_compiled) return 1;
    HMODULE dll = LoadLibraryA("d3dcompiler_47.dll");
    compile_fn compile = dll ? (compile_fn)(void (*)(void))GetProcAddress(dll, "D3DCompile") : NULL;
    if (!compile) {
        snprintf(s_error, sizeof s_error, "d3dcompiler_47.dll has no D3DCompile");
        return 0;
    }
    for (int i = 0; i < 2; i++) {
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
    drop(&s->raster);
    drop(&s->cb);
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
    hr = ID3D11Device_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(s_code[0]),
                                         ID3D10Blob_GetBufferSize(s_code[0]), NULL, &s->vs);
    if (SUCCEEDED(hr))
        hr = ID3D11Device_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(s_code[1]),
                                            ID3D10Blob_GetBufferSize(s_code[1]), NULL, &s->ps);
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
                      int mirror, const int clip[4], int filtered) {
    ID3D11ShaderResourceView* views[3] = { indices, shade, s->palette_srv };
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
    c.scale[2] = filtered ? 1.0f : 0.0f;
    c.scale[3] = (float)mirror;
    ID3D11DeviceContext_UpdateSubresource(s->ctx, (ID3D11Resource*)s->cb, 0, NULL, &c, 0, 0);
    ID3D11DeviceContext_PSSetShaderResources(s->ctx, 0, 3, views);
    ID3D11DeviceContext_Draw(s->ctx, 4, 0);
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

ID3D11ShaderResourceView* present_scene_render(present_scene_t* s, const present_scene_input* in) {
    static uint16_t picture[GS_PIXELS], foreign[GS_PIXELS];
    static const float black[4] = { 0, 0, 0, 1 };
    uint32_t palette[GS_LUT];
    ID3D11ShaderResourceView* none[3] = { NULL, NULL, NULL };
    ID3D11Buffer* cb = s ? s->cb : NULL;
    const int whole[4] = { 0, 0, GS_W, GS_H };
    const float whole_window[4] = { 0.0f, 0.0f, (float)GS_W, (float)GS_H };
    if (!s || !in || !in->frame || !in->palette || in->width < GS_W || in->height < GS_H) {
        fail("scene input", E_INVALIDARG);
        return NULL;
    }
    if (!ensure_target(s, in->width, in->height)) return NULL;
    for (int i = 0; i < GS_LUT; i++) palette[i] = 0xFF000000u | in->palette[i];
    ID3D11DeviceContext_UpdateSubresource(s->ctx, (ID3D11Resource*)s->palette_tex, 0, NULL, palette, GS_LUT * 4, 0);
    for (int i = 0; i < GS_PIXELS; i++) picture[i] = (uint16_t)(in->frame->base[i] | SK_TEXEL_OPAQUE);
    ID3D11DeviceContext_UpdateSubresource(s->ctx, (ID3D11Resource*)s->picture_tex, 0, NULL, picture, GS_W * 2, 0);
    for (int i = 0; i < GS_PIXELS; i++) {
        foreign[i] = in->frame->foreign[i];
        if (in->shown && in->shown[i] != in->frame->presented[i]) foreign[i] = (uint16_t)(in->shown[i] | SK_TEXEL_OPAQUE);
    }
    ID3D11DeviceContext_UpdateSubresource(s->ctx, (ID3D11Resource*)s->foreign_tex, 0, NULL, foreign, GS_W * 2, 0);

    D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)s->width, (float)s->height, 0.0f, 1.0f };
    ID3D11DeviceContext_ClearRenderTargetView(s->ctx, s->target_rtv, black);
    ID3D11DeviceContext_OMSetRenderTargets(s->ctx, 1, &s->target_rtv, NULL);
    ID3D11DeviceContext_RSSetViewports(s->ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(s->ctx, s->raster);
    ID3D11DeviceContext_OMSetBlendState(s->ctx, s->blend, NULL, 0xFFFFFFFFu);
    ID3D11DeviceContext_OMSetDepthStencilState(s->ctx, NULL, 0);
    ID3D11DeviceContext_IASetInputLayout(s->ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(s->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_VSSetShader(s->ctx, s->vs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(s->ctx, 0, 1, &cb);
    ID3D11DeviceContext_PSSetShader(s->ctx, s->ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(s->ctx, 0, 1, &cb);

    draw_part(s, s->picture_srv, s->identity, 0, 0, GS_W, GS_H, 0, 0, GS_W, GS_H, whole_window, 0, whole, in->filtered);
    for (int k = 0; k < in->frame->count; k++) {
        const gs_cmd* c = &in->frame->cmds[k];
        ID3D11ShaderResourceView* texture = texture_view(s, c->texture);
        ID3D11ShaderResourceView* shade = lut_view(s, c->lut);
        if (!texture || !shade) {
            ID3D11DeviceContext_PSSetShaderResources(s->ctx, 0, 3, none);
            return NULL;
        }
        const int clip[4] = { c->clip_l, c->clip_t, c->clip_r, c->clip_b };
        const float window[4] = { (float)c->win_x, (float)c->win_y, (float)c->win_w, (float)c->win_h };
        draw_part(s, texture, shade, (float)c->clip_l, (float)c->clip_t, (float)c->clip_r, (float)c->clip_b, (float)c->x,
                  (float)c->y, (float)c->dw, (float)c->dh, window, c->mirror, clip, in->filtered);
    }
    draw_part(s, s->foreign_srv, s->identity, 0, 0, GS_W, GS_H, 0, 0, GS_W, GS_H, whole_window, 0, whole, 0);
    ID3D11DeviceContext_PSSetShaderResources(s->ctx, 0, 3, none);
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
