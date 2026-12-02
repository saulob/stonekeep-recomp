/*
 * The enhanced movie passes (Trespasser's video_gpu.c, MIT, same author): the decoded 432x320 frame, the codec's block
 * edges softened where the picture is smooth, a light smoothing of the palette's dither, and one Catmull-Rom scale onto
 * the window. Interplay MVE codes 8x8 blocks from the frame's origin, where Smacker codes 4x4.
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

#include "../../common/sk_video_pass.h"
#include "present_video.h"

enum { PS_CONVERT, PS_SMOOTH, PS_DEBLOCK_X, PS_DEBLOCK_Y, PS_FINAL, PS_COUNT };

static const char* const k_entries[1 + PS_COUNT] = { "vs_full", "ps_convert", "ps_smooth", "ps_deblock_x", "ps_deblock_y",
                                                     "ps_final" };

static const char k_source[] =
    "cbuffer Video : register(b0) { int4 src; float4 video; float4 tune; float4 deblock; };\n"
    "Texture2D<float4> decoded : register(t0);\n"
    "Texture2D<float4> frame : register(t2);\n"
    "#define BLOCK 8\n"
    "float4 vs_full(uint id : SV_VertexID) : SV_Position {\n"
    "  float2 t = float2((id << 1) & 2, id & 2);\n"
    "  return float4(t.x * 2.0 - 1.0, 1.0 - t.y * 2.0, 0.0, 1.0);\n"
    "}\n"
    "float luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }\n"
    "float4 ps_convert(float4 pos : SV_Position) : SV_Target { return float4(decoded.Load(int3(int2(pos.xy), 0)).rgb, 1.0); }\n"
    /* The palette's dither: a pixel above or below both neighbours of a pair by up to its step. Such pairs are averaged
     * in (fading out before real edges), ramps and edges never; the weights halve a 2x2 dither checkerboard. */
    "float smooth_weight(float3 c, float3 n) {\n"
    "  float3 e = abs(n - c);\n"
    "  return saturate((tune.y - max(e.r, max(e.g, e.b))) / (tune.y - tune.x));\n"
    "}\n"
    "float4 ps_smooth(float4 pos : SV_Position) : SV_Target {\n"
    "  static const int2 pairs[4] = { int2(1, 0), int2(0, 1), int2(1, 1), int2(1, -1) };\n"
    "  int2 p = int2(pos.xy), last = int2(src.x - 1, src.y - 1);\n"
    "  float3 c = frame.Load(int3(p, 0)).rgb, sum = c;\n"
    "  float lc = luma(c), total = 1.0;\n"
    "  [unroll] for (int i = 0; i < 4; i++) {\n"
    "    float3 a = frame.Load(int3(clamp(p - pairs[i], int2(0, 0), last), 0)).rgb;\n"
    "    float3 b = frame.Load(int3(clamp(p + pairs[i], int2(0, 0), last), 0)).rgb;\n"
    "    float da = luma(a) - lc, db = luma(b) - lc, k = i < 2 ? 1.0 / 6.0 : 0.25;\n"
    "    bool extremum = da * db > 0.0;\n"
    "    float wa = (extremum || abs(da) < 0.002) ? smooth_weight(c, a) * k : 0.0;\n"
    "    float wb = (extremum || abs(db) < 0.002) ? smooth_weight(c, b) * k : 0.0;\n"
    "    sum += a * wa + b * wb;\n"
    "    total += wa + wb;\n"
    "  }\n"
    "  return float4(sum / total, 1.0);\n"
    "}\n"
    "float3 px(int2 p) { return frame.Load(int3(clamp(p, int2(0, 0), int2(src.x - 1, src.y - 1)), 0)).rgb; }\n"
    "float chmax(float3 v) { return max(v.r, max(v.g, v.b)); }\n"
    "float calm(float3 a, float3 b, float3 c) { return max(chmax(abs(b - a)), chmax(abs(c - b))); }\n"
    /* An edge between two blocks is judged over its lines: a small step, larger than every change inside both blocks and
     * never against black (text and its background), is spread over them as between their centres; real edges and busy
     * blocks keep theirs. */
    "float3 block_step(int2 e, int2 d) {\n"
    "  int2 along = d.yx, first = e - (dot(e, along) & (BLOCK - 1)) * along;\n"
    "  float step = 0.0, inner = 0.0, darkest = 1.0;\n"
    "  [unroll] for (int k = 0; k < BLOCK; k++) {\n"
    "    int2 l = first + k * along;\n"
    "    float3 p0 = px(l - d), p1 = px(l - 2 * d), p2 = px(l - 3 * d);\n"
    "    float3 q0 = px(l), q1 = px(l + d), q2 = px(l + 2 * d);\n"
    "    step = max(step, chmax(abs(q0 - p0)));\n"
    "    inner = max(inner, max(calm(p0, p1, p2), calm(q0, q1, q2)));\n"
    "    darkest = min(darkest, min(chmax(p0), chmax(q0)));\n"
    "  }\n"
    "  if (darkest <= 0.0 || step <= inner) return 0.0;\n"
    "  float w = (1.0 - smoothstep(deblock.x, deblock.y, step)) * (1.0 - smoothstep(deblock.z, deblock.w, inner));\n"
    "  return (px(e) - px(e - d)) * w;\n"
    "}\n"
    "float4 deblock_along(int2 p, int2 d) {\n"
    "  int i = dot(p, d) & (BLOCK - 1), n = dot(int2(src.x, src.y), d);\n"
    "  int2 first = p - i * d;\n"
    "  float3 c = px(p);\n"
    "  if (i < 2 && dot(first, d) > 0) c -= (i == 0 ? 0.375 : 0.125) * block_step(first, d);\n"
    "  if (i >= BLOCK - 2 && dot(first, d) + BLOCK < n) c += (i == BLOCK - 1 ? 0.375 : 0.125) * block_step(first + BLOCK * d, d);\n"
    "  return float4(c, 1.0);\n"
    "}\n"
    "float4 ps_deblock_x(float4 pos : SV_Position) : SV_Target { return deblock_along(int2(pos.xy), int2(1, 0)); }\n"
    "float4 ps_deblock_y(float4 pos : SV_Position) : SV_Target { return deblock_along(int2(pos.xy), int2(0, 1)); }\n"
    /* Catmull-Rom, kept inside the four nearest texels so edges get no halo. */
    "float3 catmull(float2 s) {\n"
    "  float2 t = s - 0.5, f = floor(t), a = t - f;\n"
    "  int2 b = int2(f), last = int2(src.x - 1, src.y - 1);\n"
    "  float2 w0 = ((-0.5 * a + 1.0) * a - 0.5) * a, w1 = (1.5 * a - 2.5) * a * a + 1.0;\n"
    "  float2 w2 = ((-1.5 * a + 2.0) * a + 0.5) * a, w3 = (0.5 * a - 0.5) * a * a;\n"
    "  float4 wx = float4(w0.x, w1.x, w2.x, w3.x), wy = float4(w0.y, w1.y, w2.y, w3.y);\n"
    "  float3 sum = 0.0, lo = 1e9, hi = -1e9;\n"
    "  [unroll] for (int j = 0; j < 4; j++) {\n"
    "    float3 row = 0.0;\n"
    "    [unroll] for (int k = 0; k < 4; k++) {\n"
    "      float3 c = frame.Load(int3(clamp(b + int2(k - 1, j - 1), int2(0, 0), last), 0)).rgb;\n"
    "      row += c * wx[k];\n"
    "      if ((j == 1 || j == 2) && (k == 1 || k == 2)) { lo = min(lo, c); hi = max(hi, c); }\n"
    "    }\n"
    "    sum += row * wy[j];\n"
    "  }\n"
    "  return clamp(sum, lo, hi);\n"
    "}\n"
    "float4 ps_final(float4 pos : SV_Position) : SV_Target {\n"
    "  float3 c = saturate(catmull((pos.xy - video.xy) * float2(src.x, src.y) / video.zw));\n"
    "  if (src.z == 1) {\n"
    "    float l = dot(c, float3(0.299, 0.587, 0.114));\n"
    "    c = saturate(lerp(float3(l, l, l), c, 1.3));\n"
    "    c = saturate((c - 0.5) * 1.08 + 0.5);\n"
    "  }\n"
    "  return float4(c, 1.0);\n"
    "}\n";

typedef struct {
    ID3D11Texture2D* tex;
    ID3D11ShaderResourceView* srv;
    ID3D11RenderTargetView* rtv;
    int w, h;
} target_t;

struct present_video {
    ID3D11Device* dev;
    ID3D11DeviceContext* ctx;
    ID3D11VertexShader* vs;
    ID3D11PixelShader* ps[PS_COUNT];
    ID3D11Buffer* cb;
    ID3D11RasterizerState* raster;
    ID3D11Texture2D* decoded;
    ID3D11ShaderResourceView* decoded_srv;
    int decoded_w, decoded_h;
    target_t frame, spare;
};

static ID3DBlob* s_code[1 + PS_COUNT];
static int s_compiled;
static char s_error[192];

const char* present_video_error(void) { return s_error; }

static int fail(const char* what, HRESULT hr) {
    snprintf(s_error, sizeof s_error, "%s (HRESULT 0x%08lX)", what, (unsigned long)hr);
    return 0;
}

int present_video_compile(void) {
    HMODULE dll;
    typedef HRESULT(WINAPI * compile_fn)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR,
                                         UINT, UINT, ID3DBlob**, ID3DBlob**);
    compile_fn compile;
    if (s_compiled) return 1;
    dll = LoadLibraryA("d3dcompiler_47.dll");
    compile = dll ? (compile_fn)(void (*)(void))GetProcAddress(dll, "D3DCompile") : NULL;
    if (!compile) {
        snprintf(s_error, sizeof s_error, "d3dcompiler_47.dll has no D3DCompile");
        return 0;
    }
    for (int i = 0; i < 1 + PS_COUNT; i++) {
        ID3DBlob* errors = NULL;
        HRESULT hr = compile(k_source, sizeof k_source - 1, "stonekeep_video", NULL, NULL, k_entries[i],
                             i ? "ps_4_0" : "vs_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &s_code[i], &errors);
        if (FAILED(hr)) {
            snprintf(s_error, sizeof s_error, "shader %s: %.120s", k_entries[i],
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

static void drop_target(target_t* t) {
    drop(&t->rtv);
    drop(&t->srv);
    drop(&t->tex);
    t->w = t->h = 0;
}

static int make_texture(present_video_t* g, int w, int h, DXGI_FORMAT format, UINT bind, ID3D11Texture2D** tex,
                        ID3D11ShaderResourceView** srv, ID3D11RenderTargetView** rtv) {
    D3D11_TEXTURE2D_DESC d;
    HRESULT hr;
    memset(&d, 0, sizeof d);
    d.Width = (UINT)w;
    d.Height = (UINT)h;
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = format;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = bind;
    hr = ID3D11Device_CreateTexture2D(g->dev, &d, NULL, tex);
    if (FAILED(hr)) return fail("video texture", hr);
    hr = ID3D11Device_CreateShaderResourceView(g->dev, (ID3D11Resource*)*tex, NULL, srv);
    if (FAILED(hr)) return fail("video texture view", hr);
    if (!rtv) return 1;
    hr = ID3D11Device_CreateRenderTargetView(g->dev, (ID3D11Resource*)*tex, NULL, rtv);
    return SUCCEEDED(hr) || fail("video render target", hr);
}

static int ensure_target(present_video_t* g, target_t* t, int w, int h) {
    if (t->tex && t->w == w && t->h == h) return 1;
    drop_target(t);
    if (!make_texture(g, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET,
                      &t->tex, &t->srv, &t->rtv)) {
        drop_target(t);
        return 0;
    }
    t->w = w;
    t->h = h;
    return 1;
}

void present_video_destroy(present_video_t* g) {
    if (!g) return;
    drop_target(&g->frame);
    drop_target(&g->spare);
    drop(&g->decoded_srv);
    drop(&g->decoded);
    drop(&g->raster);
    drop(&g->cb);
    for (int i = 0; i < PS_COUNT; i++) drop(&g->ps[i]);
    drop(&g->vs);
    if (g->ctx) ID3D11DeviceContext_Release(g->ctx);
    if (g->dev) ID3D11Device_Release(g->dev);
    free(g);
}

present_video_t* present_video_create(ID3D11Device* device, ID3D11DeviceContext* context) {
    present_video_t* g;
    D3D11_BUFFER_DESC b;
    D3D11_RASTERIZER_DESC r;
    HRESULT hr;
    s_error[0] = 0;
    if (!device || !context || !present_video_compile()) return NULL;
    g = (present_video_t*)calloc(1, sizeof *g);
    if (!g) return NULL;
    g->dev = device;
    g->ctx = context;
    ID3D11Device_AddRef(device);
    ID3D11DeviceContext_AddRef(context);
    hr = ID3D11Device_CreateVertexShader(device, ID3D10Blob_GetBufferPointer(s_code[0]),
                                         ID3D10Blob_GetBufferSize(s_code[0]), NULL, &g->vs);
    for (int i = 0; SUCCEEDED(hr) && i < PS_COUNT; i++)
        hr = ID3D11Device_CreatePixelShader(device, ID3D10Blob_GetBufferPointer(s_code[1 + i]),
                                            ID3D10Blob_GetBufferSize(s_code[1 + i]), NULL, &g->ps[i]);
    if (SUCCEEDED(hr)) {
        memset(&b, 0, sizeof b);
        b.ByteWidth = sizeof(sk_video_constants_t);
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
    if (FAILED(hr)) {
        fail("video shader or state", hr);
        present_video_destroy(g);
        return NULL;
    }
    return g;
}

static void pass(present_video_t* g, int ps, ID3D11RenderTargetView* target, int x, int y, int w, int h,
                 ID3D11ShaderResourceView* const views[3]) {
    D3D11_VIEWPORT vp;
    ID3D11ShaderResourceView* none[3] = { NULL, NULL, NULL };
    vp.TopLeftX = (float)x;
    vp.TopLeftY = (float)y;
    vp.Width = (float)w;
    vp.Height = (float)h;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_PSSetShaderResources(g->ctx, 0, 3, none);
    ID3D11DeviceContext_OMSetRenderTargets(g->ctx, 1, &target, NULL);
    ID3D11DeviceContext_RSSetViewports(g->ctx, 1, &vp);
    ID3D11DeviceContext_PSSetShader(g->ctx, g->ps[ps], NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(g->ctx, 0, 3, views);
    ID3D11DeviceContext_Draw(g->ctx, 3, 0);
}

static void picture_pass(present_video_t* g, int ps, target_t** picture, target_t** spare) {
    ID3D11ShaderResourceView* views[3] = { NULL, NULL, (*picture)->srv };
    target_t* out = *spare;
    pass(g, ps, out->rtv, 0, 0, out->w, out->h, views);
    *spare = *picture;
    *picture = out;
}

int present_video_draw(present_video_t* g, const uint32_t* xrgb, int w, int h, int passes, int vivid, int dst_x, int dst_y,
                       int dst_w, int dst_h, ID3D11RenderTargetView* target) {
    static const float blend[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    sk_video_constants_t c;
    ID3D11ShaderResourceView* views[3] = { NULL, NULL, NULL };
    ID3D11ShaderResourceView* none[3] = { NULL, NULL, NULL };
    ID3D11Buffer* buffer;
    target_t *picture, *spare;
    if (!g || !xrgb || !target || w <= 0 || h <= 0 || w > SK_VIDEO_MAX_SIDE || h > SK_VIDEO_MAX_SIDE || dst_w <= 0 ||
        dst_h <= 0)
        return fail("video frame outside the supported sizes", E_INVALIDARG);
    if (!g->decoded || g->decoded_w != w || g->decoded_h != h) {
        drop(&g->decoded_srv);
        drop(&g->decoded);
        if (!make_texture(g, w, h, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, &g->decoded, &g->decoded_srv,
                          NULL))
            return 0;
        g->decoded_w = w;
        g->decoded_h = h;
    }
    if (!ensure_target(g, &g->frame, w, h) || (passes && !ensure_target(g, &g->spare, w, h))) return 0;
    ID3D11DeviceContext_UpdateSubresource(g->ctx, (ID3D11Resource*)g->decoded, 0, NULL, xrgb, (UINT)w * 4, 0);
    sk_video_constants(&c, w, h, vivid, dst_x, dst_y, dst_w, dst_h);
    ID3D11DeviceContext_UpdateSubresource(g->ctx, (ID3D11Resource*)g->cb, 0, NULL, &c, 0, 0);
    buffer = g->cb;
    ID3D11DeviceContext_IASetInputLayout(g->ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(g->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(g->ctx, g->vs, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(g->ctx, 0, 1, &buffer);
    ID3D11DeviceContext_RSSetState(g->ctx, g->raster);
    ID3D11DeviceContext_OMSetBlendState(g->ctx, NULL, blend, 0xFFFFFFFFu);
    ID3D11DeviceContext_OMSetDepthStencilState(g->ctx, NULL, 0);
    picture = &g->frame;
    spare = &g->spare;
    views[0] = g->decoded_srv;
    pass(g, PS_CONVERT, g->frame.rtv, 0, 0, w, h, views);
    if (passes & SK_VIDEO_PASS_DEBLOCK) {
        picture_pass(g, PS_DEBLOCK_X, &picture, &spare);
        picture_pass(g, PS_DEBLOCK_Y, &picture, &spare);
    }
    if (passes & SK_VIDEO_PASS_SMOOTH) picture_pass(g, PS_SMOOTH, &picture, &spare);
    views[0] = NULL;
    views[2] = picture->srv;
    pass(g, PS_FINAL, target, dst_x, dst_y, dst_w, dst_h, views);
    ID3D11DeviceContext_PSSetShaderResources(g->ctx, 0, 3, none);
    return 1;
}
