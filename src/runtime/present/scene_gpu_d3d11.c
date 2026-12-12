/* The scene's Direct3D 11 half: the HLSL below, compiled at start by d3dcompiler_47, and the device work present_scene.c
 * asks for through scene_gpu.h. */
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

#include "scene_gpu.h"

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


struct scene_tex {
    ID3D11Texture2D* tex;
    ID3D11ShaderResourceView* srv;
    ID3D11RenderTargetView* rtv;
};

struct scene_gpu {
    ID3D11Device* dev;
    ID3D11DeviceContext* ctx;
    ID3D11VertexShader* vs;
    ID3D11PixelShader* ps[3];
    ID3D11SamplerState* linear;
    ID3D11BlendState* replace;
    ID3D11BlendState* blend;
    ID3D11Buffer* cb;
    ID3D11RasterizerState* raster;
};

enum { SHADER_VS, SHADER_PS, SHADER_ENHANCE, SHADER_DRAW, SHADERS };
static ID3DBlob* s_code[SHADERS];
static int s_compiled;

static int fail(const char* what, HRESULT hr) {
    char message[192];
    snprintf(message, sizeof message, "%s (HRESULT 0x%08lX)", what, (unsigned long)hr);
    return present_scene_fail(message);
}

int scene_gpu_compile(void) {
    typedef HRESULT(WINAPI * compile_fn)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR,
                                         UINT, UINT, ID3DBlob**, ID3DBlob**);
    static const char* const entries[SHADERS] = { "vs", "ps", "ps_enhance", "ps_draw" };
    char message[192];
    if (s_compiled) return 1;
    HMODULE dll = LoadLibraryA("d3dcompiler_47.dll");
    compile_fn compile = dll ? (compile_fn)(void (*)(void))GetProcAddress(dll, "D3DCompile") : NULL;
    if (!compile) {
        snprintf(message, sizeof message, "d3dcompiler_47.dll has no D3DCompile");
        present_scene_fail(message);
        return 0;
    }
    for (int i = 0; i < SHADERS; i++) {
        ID3DBlob* errors = NULL;
        HRESULT hr = compile(k_source, sizeof k_source - 1, "stonekeep_scene", NULL, NULL, entries[i],
                             i ? "ps_4_0" : "vs_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &s_code[i], &errors);
        if (FAILED(hr)) {
            snprintf(message, sizeof message, "shader %s: %.120s", entries[i],
                     errors ? (const char*)ID3D10Blob_GetBufferPointer(errors) : "no message");
            if (errors) ID3D10Blob_Release(errors);
            present_scene_fail(message);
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

void scene_gpu_destroy(scene_gpu* g) {
    if (!g) return;
    drop(&g->blend);
    drop(&g->replace);
    drop(&g->linear);
    drop(&g->raster);
    drop(&g->cb);
    for (int i = 2; i >= 0; i--) drop(&g->ps[i]);
    drop(&g->vs);
    if (g->ctx) ID3D11DeviceContext_Release(g->ctx);
    if (g->dev) ID3D11Device_Release(g->dev);
    free(g);
}

scene_gpu* scene_gpu_create(void* device_ptr, void* context_ptr) {
    ID3D11Device* device = (ID3D11Device*)device_ptr;
    ID3D11DeviceContext* context = (ID3D11DeviceContext*)context_ptr;
    D3D11_BUFFER_DESC b;
    D3D11_RASTERIZER_DESC r;
    D3D11_BLEND_DESC bd;
    HRESULT hr;
    if (!device || !context || !scene_gpu_compile()) return NULL;
    scene_gpu* g = (scene_gpu*)calloc(1, sizeof *g);
    if (!g) return NULL;
    g->dev = device;
    g->ctx = context;
    ID3D11Device_AddRef(device);
    ID3D11DeviceContext_AddRef(context);
    hr = ID3D11Device_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(s_code[SHADER_VS]),
                                         ID3D10Blob_GetBufferSize(s_code[SHADER_VS]), NULL, &g->vs);
    for (int i = 0; i < 3 && SUCCEEDED(hr); i++)
        hr = ID3D11Device_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(s_code[SHADER_PS + i]),
                                            ID3D10Blob_GetBufferSize(s_code[SHADER_PS + i]), NULL, &g->ps[i]);
    if (SUCCEEDED(hr)) {
        memset(&b, 0, sizeof b);
        b.ByteWidth = sizeof(scene_constants);
        b.Usage = D3D11_USAGE_DEFAULT;
        b.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        hr = ID3D11Device_CreateBuffer(device, &b, NULL, &g->cb);
    }
    if (SUCCEEDED(hr)) {
        memset(&r, 0, sizeof r);
        r.FillMode = D3D11_FILL_SOLID;
        r.CullMode = D3D11_CULL_NONE;
        r.DepthClipEnable = TRUE;
        hr = ID3D11Device_CreateRasterizerState(device, &r, &g->raster);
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
        hr = ID3D11Device_CreateBlendState(device, &bd, &g->blend);
    }
    if (SUCCEEDED(hr)) {
        D3D11_SAMPLER_DESC sd;
        memset(&sd, 0, sizeof sd);
        sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        hr = ID3D11Device_CreateSamplerState(device, &sd, &g->linear);
    }
    if (SUCCEEDED(hr)) {
        memset(&bd, 0, sizeof bd);
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        hr = ID3D11Device_CreateBlendState(device, &bd, &g->replace);
    }
    if (FAILED(hr)) {
        fail("scene shader or state", hr);
        scene_gpu_destroy(g);
        return NULL;
    }
    return g;
}

scene_gpu* scene_gpu_create_headless(void) {
    ID3D11Device* device = NULL;
    ID3D11DeviceContext* context = NULL;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_10_0;
    HRESULT hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, &level, 1, D3D11_SDK_VERSION, &device, NULL, &context);
    if (FAILED(hr)) {
        fail("WARP device", hr);
        return NULL;
    }
    scene_gpu* g = scene_gpu_create(device, context);
    ID3D11DeviceContext_Release(context);
    ID3D11Device_Release(device);
    return g;
}

scene_tex* scene_gpu_texture(scene_gpu* g, int kind, int w, int h, const void* data, int pitch) {
    static const DXGI_FORMAT formats[] = { DXGI_FORMAT_R16_UINT, DXGI_FORMAT_R8_UINT, DXGI_FORMAT_B8G8R8A8_UNORM,
                                           DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM };
    const int target = kind == SCENE_TEX_TARGET || kind == SCENE_TEX_ENHANCED;
    D3D11_TEXTURE2D_DESC d;
    D3D11_SUBRESOURCE_DATA init;
    memset(&d, 0, sizeof d);
    d.Width = (UINT)w;
    d.Height = (UINT)h;
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = formats[kind];
    d.SampleDesc.Count = 1;
    d.Usage = data ? D3D11_USAGE_IMMUTABLE : D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | (target ? D3D11_BIND_RENDER_TARGET : 0);
    init.pSysMem = data;
    init.SysMemPitch = (UINT)pitch;
    init.SysMemSlicePitch = 0;
    scene_tex* t = (scene_tex*)calloc(1, sizeof *t);
    if (!t) return NULL;
    HRESULT hr = ID3D11Device_CreateTexture2D(g->dev, &d, data ? &init : NULL, &t->tex);
    if (FAILED(hr)) {
        free(t);
        fail("scene texture", hr);
        return NULL;
    }
    hr = ID3D11Device_CreateShaderResourceView(g->dev, (ID3D11Resource*)t->tex, NULL, &t->srv);
    if (SUCCEEDED(hr) && target) hr = ID3D11Device_CreateRenderTargetView(g->dev, (ID3D11Resource*)t->tex, NULL, &t->rtv);
    if (FAILED(hr)) {
        scene_gpu_release(g, &t);
        fail("scene texture view", hr);
        return NULL;
    }
    return t;
}

void scene_gpu_release(scene_gpu* g, scene_tex** t) {
    (void)g;
    if (!*t) return;
    drop(&(*t)->rtv);
    drop(&(*t)->srv);
    drop(&(*t)->tex);
    free(*t);
    *t = NULL;
}

void scene_gpu_upload(scene_gpu* g, scene_tex* t, const void* data, int pitch) {
    ID3D11DeviceContext_UpdateSubresource(g->ctx, (ID3D11Resource*)t->tex, 0, NULL, data, (UINT)pitch, 0);
}

void scene_gpu_begin(scene_gpu* g, scene_tex* target, int w, int h, int blend, int clear) {
    static const float black[4] = { 0, 0, 0, 1 };
    D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f };
    ID3D11RenderTargetView* rtv = target->rtv;
    ID3D11DeviceContext_RSSetState(g->ctx, g->raster);
    ID3D11DeviceContext_OMSetDepthStencilState(g->ctx, NULL, 0);
    ID3D11DeviceContext_IASetInputLayout(g->ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(g->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ID3D11DeviceContext_VSSetShader(g->ctx, g->vs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(g->ctx, 0, 1, &g->cb);
    ID3D11DeviceContext_PSSetConstantBuffers(g->ctx, 0, 1, &g->cb);
    ID3D11DeviceContext_PSSetSamplers(g->ctx, 0, 1, &g->linear);
    if (clear) ID3D11DeviceContext_ClearRenderTargetView(g->ctx, rtv, black);
    ID3D11DeviceContext_OMSetRenderTargets(g->ctx, 1, &rtv, NULL);
    ID3D11DeviceContext_RSSetViewports(g->ctx, 1, &vp);
    ID3D11DeviceContext_OMSetBlendState(g->ctx, blend == SCENE_BLEND_ALPHA ? g->blend : g->replace, NULL, 0xFFFFFFFFu);
}

static ID3D11ShaderResourceView* srv_of(scene_tex* t) { return t ? t->srv : NULL; }

void scene_gpu_draw(scene_gpu* g, int shader, const scene_constants* c, scene_tex* indices, scene_tex* shade,
                    scene_tex* palette, scene_tex* enhanced) {
    ID3D11ShaderResourceView* views[4] = { srv_of(indices), srv_of(shade), srv_of(palette), srv_of(enhanced) };
    const UINT count = shader == SCENE_SHADER_ENHANCE ? 3 : 4;
    ID3D11DeviceContext_UpdateSubresource(g->ctx, (ID3D11Resource*)g->cb, 0, NULL, c, 0, 0);
    ID3D11DeviceContext_PSSetShader(g->ctx, g->ps[shader], NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(g->ctx, 0, count, views);
    ID3D11DeviceContext_Draw(g->ctx, 4, 0);
}

void scene_gpu_end(scene_gpu* g) {
    ID3D11ShaderResourceView* none[4] = { NULL, NULL, NULL, NULL };
    ID3D11DeviceContext_PSSetShaderResources(g->ctx, 0, 4, none);
    ID3D11DeviceContext_OMSetRenderTargets(g->ctx, 0, NULL, NULL);
}

void scene_gpu_finish(scene_gpu* g) { (void)g; }

int scene_gpu_readback(scene_gpu* g, scene_tex* target, int w, int h, uint32_t* out) {
    D3D11_TEXTURE2D_DESC d;
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11Texture2D* staging = NULL;
    ID3D11Texture2D_GetDesc(target->tex, &d);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(ID3D11Device_CreateTexture2D(g->dev, &d, NULL, &staging))) return 0;
    ID3D11DeviceContext_CopyResource(g->ctx, (ID3D11Resource*)staging, (ID3D11Resource*)target->tex);
    if (FAILED(ID3D11DeviceContext_Map(g->ctx, (ID3D11Resource*)staging, 0, D3D11_MAP_READ, 0, &m))) {
        ID3D11Texture2D_Release(staging);
        return 0;
    }
    for (int y = 0; y < h; y++) {
        const uint32_t* row = (const uint32_t*)((const uint8_t*)m.pData + (size_t)y * m.RowPitch);
        for (int x = 0; x < w; x++) out[(size_t)y * w + x] = row[x] & 0x00FFFFFFu;
    }
    ID3D11DeviceContext_Unmap(g->ctx, (ID3D11Resource*)staging, 0);
    ID3D11Texture2D_Release(staging);
    return 1;
}

void* scene_gpu_view(scene_tex* t) { return t ? t->srv : NULL; }
