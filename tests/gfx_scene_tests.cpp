// The enhanced renderer without a window: the sprites' run streams, the recorder that follows the blitter, and the GPU
// composition on a WARP device (Windows) or a Vulkan device behind SDL's offscreen video driver (Linux).
#ifdef _WIN32
#include <windows.h>
#include <d3d11.h>
#endif

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <set>
#include <vector>

#include "runtime/gfx_scene.h"
#include "runtime/present/present_scene.h"
#include "pixel_dump.h"
#include "runtime/sprite_decode.h"

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(condition)                                                      \
    do {                                                                      \
        ++g_checks;                                                           \
        if (!(condition)) {                                                   \
            ++g_failures;                                                     \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        }                                                                     \
    } while (0)

// The first four rows of a 14-pixel-wide wall sprite as the game left it in its scratch buffer: each run is its length,
// or its length with bit 7 set for pixels that are skipped; runs cross rows.
const uint8_t kWallRows[] = {
    4,   140, 148, 151, 161, 138,
    6,   139, 140, 142, 140, 144, 149, 136,
    8,   142, 148, 142, 142, 142, 140, 148, 149, 134,
    9,   140, 140, 149, 140, 144, 144, 142, 140, 151, 133,
};
const int kWallDrawn[4] = {4, 6, 8, 9};

void TestDecodeRealRows() {
    uint16_t texels[14 * 4];
    const long used = sk_sprite_decode(kWallRows, sizeof kWallRows, 14, 4, texels);
    CHECK(used == static_cast<long>(sizeof kWallRows));
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 14; ++x) CHECK(((texels[y * 14 + x] & SK_TEXEL_OPAQUE) != 0) == (x < kWallDrawn[y]));
    CHECK(texels[0] == (140 | SK_TEXEL_OPAQUE) && texels[14 + 5] == (149 | SK_TEXEL_OPAQUE));
    CHECK(texels[2 * 14 + 7] == (149 | SK_TEXEL_OPAQUE) && texels[3 * 14 + 8] == (151 | SK_TEXEL_OPAQUE));
}

void TestDecodeLimits() {
    uint16_t texels[16];
    std::vector<uint8_t> opaque = {0x7F};
    for (int i = 0; i < 127; ++i) opaque.push_back(static_cast<uint8_t>(i));
    std::vector<uint16_t> big(127);
    CHECK(sk_sprite_decode(opaque.data(), opaque.size(), 127, 1, big.data()) == 128);
    CHECK(big[126] == (126 | SK_TEXEL_OPAQUE) && big[0] == (0 | SK_TEXEL_OPAQUE));
    const uint8_t truncated[] = {3, 1, 2};
    CHECK(sk_sprite_decode(truncated, sizeof truncated, 4, 1, texels) == -1);
    const uint8_t ends_early[] = {0x82, 1, 9};
    CHECK(sk_sprite_decode(ends_early, sizeof ends_early, 4, 1, texels) == -1);
    const uint8_t overshoot[] = {0x90, 0x00, 0x84};
    CHECK(sk_sprite_decode(overshoot, sizeof overshoot, 4, 1, texels) == 1);
    CHECK(sk_sprite_decode(overshoot, sizeof overshoot, 0, 1, texels) == -1);
}

// A stand-in for the blitter: it draws a sprite into the surface the way the executor does, reporting each store.
struct Surface {
    std::vector<uint8_t> px = std::vector<uint8_t>(GS_PIXELS, 0);
};

struct Sprite {
    std::vector<uint8_t> stream;
    int w, h;
};

Sprite MakeSprite(int w, int h, const std::vector<int>& pixels) {
    Sprite s{{}, w, h};
    size_t i = 0;
    while (i < pixels.size()) {
        const bool skip = pixels[i] < 0;
        size_t run = 0;
        while (i + run < pixels.size() && run < 127 && (pixels[i + run] < 0) == skip) ++run;
        s.stream.push_back(static_cast<uint8_t>(run | (skip ? 0x80 : 0)));
        if (!skip)
            for (size_t k = 0; k < run; ++k) s.stream.push_back(static_cast<uint8_t>(pixels[i + k]));
        i += run;
    }
    return s;
}

uint8_t IdentityLut[256];

// The visible window of the sprite is `visible_w` x `visible_h` from (skip_x, skip_y), as the blitter's clip leaves it.
void Draw(Surface& surface, const Sprite& sprite, int x, int y, int dw, int dh, bool mirror, const uint8_t* lut,
          int skip_x = 0, int skip_y = 0, int visible_w = 0, int visible_h = 0, int mask = 0) {
    if (!visible_w) visible_w = sprite.w;
    if (!visible_h) visible_h = sprite.h;
    const gs_blit blit = {visible_w, visible_h, dw, dh, mirror ? 1 : 0, x, y, lut, surface.px.data(), mask};
    const int followed = gs_blit_begin(&blit);
    std::vector<uint16_t> texels(GS_PIXELS);
    sk_sprite_decode(sprite.stream.data(), sprite.stream.size(), sprite.w, sprite.h, texels.data());
    for (int j = 0; j < dh; ++j)
        for (int i = 0; i < dw; ++i) {
            const int64_t sx_step = ((static_cast<int64_t>(visible_w) << 16) / dw) + 1;
            const int64_t sy_step = ((static_cast<int64_t>(visible_h) << 16) / dh) + 1;
            const bool shrunk = dw < visible_w;
            int sx = std::min<int>(static_cast<int>(((mirror && shrunk ? dw - 1 - i : i) * sx_step) >> 16), visible_w - 1);
            if (mirror && !shrunk) sx = visible_w - 1 - sx;
            sx += skip_x;
            const int sy = skip_y + std::min<int>(static_cast<int>((j * sy_step) >> 16), visible_h - 1);
            const uint16_t t = texels[sy * sprite.w + sx];
            if (!(t & SK_TEXEL_OPAQUE)) continue;
            const uint8_t value = lut[(t & 0xFF) & (mask ? mask : 0xFF)];
            const uint32_t at = static_cast<uint32_t>((y + j) * GS_W + x + i);
            surface.px[at] = value;
            if (followed) gs_store(at, value, 1);
        }
    const gs_source source = {sprite.stream.data(), sprite.stream.size(), sprite.w, skip_x, skip_y};
    if (followed) gs_blit_end(&source);
}

void TestRecorderTakesSpritesOut() {
    gs_reset();
    for (int i = 0; i < 256; ++i) IdentityLut[i] = static_cast<uint8_t>(i);
    Surface surface;
    std::fill(surface.px.begin(), surface.px.end(), 5);
    const Sprite a = MakeSprite(4, 2, {10, 11, 12, 13, 14, 15, 16, 17});
    const Sprite b = MakeSprite(2, 2, {30, -1, 31, 32});
    Draw(surface, a, 10, 10, 4, 2, false, IdentityLut);
    Draw(surface, b, 11, 10, 2, 2, false, IdentityLut);
    surface.px[11 * GS_W + 10] = 99; // something that is not followed draws over the sprite
    gs_present(surface.px.data());

    gs_frame frame;
    CHECK(gs_acquire(&frame, 0));
    CHECK(frame.count == 2);
    CHECK(frame.base[10 * GS_W + 10] == 5 && frame.base[10 * GS_W + 11] == 5 && frame.base[11 * GS_W + 12] == 5);
    CHECK(frame.base[0] == 5);
    CHECK(frame.foreign[11 * GS_W + 10] == (99 | SK_TEXEL_OPAQUE));
    CHECK(frame.foreign[10 * GS_W + 10] == 0);
    CHECK(std::memcmp(frame.presented, surface.px.data(), GS_PIXELS) == 0);
    std::vector<uint8_t> out(GS_PIXELS);
    gs_raster(&frame, out.data());
    CHECK(out == surface.px); // the parts put together are the picture the game drew
    CHECK(frame.cmds[1].clip_l == 11 && frame.cmds[1].clip_r == 13 && frame.cmds[1].clip_t == 10);
    CHECK(frame.cmds[0].texture->w == 4 && frame.cmds[0].lut[7] == 7);
    gs_release(&frame);
    CHECK(!gs_acquire(&frame, 1)); // nothing newer

    Draw(surface, a, 10, 10, 4, 2, false, IdentityLut);
    gs_present(surface.px.data());
    CHECK(gs_get_stats().textures_decoded == 2 && gs_get_stats().textures_reused == 1);
    gs_reset();
}

void TestRecorderFollowsLightingMirrorAndScale() {
    gs_reset();
    Surface surface;
    uint8_t dim[256];
    for (int i = 0; i < 256; ++i) dim[i] = static_cast<uint8_t>(255 - i);
    std::vector<int> pixels;
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) pixels.push_back((x + y) & 1 ? 20 : 21);
    const Sprite checker = MakeSprite(8, 8, pixels);
    Draw(surface, checker, 30, 40, 4, 4, true, dim);
    Draw(surface, checker, 60, 40, 12, 12, false, IdentityLut);
    gs_present(surface.px.data());
    gs_frame frame;
    CHECK(gs_acquire(&frame, 0));
    std::vector<uint8_t> out(GS_PIXELS);
    gs_raster(&frame, out.data());
    CHECK(out == surface.px);
    CHECK(frame.cmds[0].mirror == 1 && frame.cmds[0].dw == 4 && frame.cmds[0].texture->w == 8);
    CHECK(frame.cmds[0].texture == frame.cmds[1].texture); // one decoded texture serves both sizes
    gs_release(&frame);
    gs_reset();
}

void TestRecorderFollowsClippedSprites() {
    gs_reset();
    Surface surface;
    std::vector<int> pixels;
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 6; ++x) pixels.push_back(x == 3 ? -1 : 50 + y * 6 + x);
    const Sprite wide = MakeSprite(6, 3, pixels);
    Draw(surface, wide, 10, 10, 3, 2, false, IdentityLut, 2, 1, 3, 2); // 3x2 of the 6x3 sprite from (2,1)
    Draw(surface, wide, 40, 10, 3, 2, true, IdentityLut, 2, 1, 3, 2);
    gs_present(surface.px.data());
    gs_frame frame;
    CHECK(gs_acquire(&frame, 0) && frame.count == 2);
    CHECK(frame.cmds[0].win_x == 2 && frame.cmds[0].win_y == 1 && frame.cmds[0].win_w == 3 && frame.cmds[0].win_h == 2);
    CHECK(frame.cmds[0].texture->w == 6 && frame.cmds[0].texture->h == 3);
    CHECK(surface.px[10 * GS_W + 10] == 50 + 6 + 2 && surface.px[10 * GS_W + 11] == 0); // texel (3,1) is transparent
    std::vector<uint8_t> out(GS_PIXELS);
    gs_raster(&frame, out.data());
    CHECK(out == surface.px);
    gs_release(&frame);
    gs_reset();
}

void TestRecorderAppliesThePixelMask() {
    gs_reset();
    Surface surface;
    uint8_t lut[256];
    for (int i = 0; i < 256; ++i) lut[i] = static_cast<uint8_t>(i < 128 ? 200 + (i & 15) : 10);
    const Sprite sprite = MakeSprite(4, 2, {0x81, 0x01, 0xFF, 0x7F, 5, -1, 0x80, 1});
    Draw(surface, sprite, 10, 10, 4, 2, false, lut, 0, 0, 0, 0, 0x7F);
    Draw(surface, sprite, 40, 10, 4, 2, false, lut);
    gs_present(surface.px.data());
    gs_frame frame;
    CHECK(gs_acquire(&frame, 0) && frame.count == 2);
    CHECK(frame.cmds[0].lut[0x81] == lut[0x01] && frame.cmds[0].lut[0xFF] == lut[0x7F] && frame.cmds[0].lut[5] == lut[5]);
    CHECK(frame.cmds[1].lut[0x81] == lut[0x81]);
    CHECK(surface.px[10 * GS_W + 10] == 201 && surface.px[40 + 10 * GS_W] == 10);
    std::vector<uint8_t> out(GS_PIXELS);
    gs_raster(&frame, out.data());
    CHECK(out == surface.px);
    gs_release(&frame);
    gs_reset();
}

void TestRecorderRefusesWhatItCannotFollow() {
    gs_reset();
    Surface surface;
    const Sprite a = MakeSprite(2, 2, {1, 2, 3, 4});
    Draw(surface, a, 10, 10, 2, 2, false, IdentityLut);
    const gs_blit broken = {2, 2, 2, 2, 0, 20, 20, IdentityLut, surface.px.data(), 0};
    CHECK(gs_blit_begin(&broken) == 1);
    gs_store(20 * GS_W + 20, 1, 1);
    const gs_source cut = {a.stream.data(), 1, 2, 0, 0};
    gs_blit_end(&cut); // the stream ends before the sprite does
    Draw(surface, a, 30, 30, 2, 2, false, IdentityLut);
    gs_present(surface.px.data());
    gs_frame frame;
    CHECK(!gs_acquire(&frame, 0)); // an incomplete picture is never offered
    CHECK(gs_get_stats().untracked_frames == 1 && gs_get_stats().untracked_by[GS_UNTRACKED_SOURCE] == 1); // and the reason is counted
    Draw(surface, a, 10, 10, 2, 2, false, IdentityLut);
    gs_present(surface.px.data());
    CHECK(gs_acquire(&frame, 0) && frame.count == 1); // and the next one is followed again
    gs_release(&frame);
    gs_store(7, 1, 1); // a store with no blit open is ignored
    gs_reset();
}

void TestFlipFromAnotherSurfaceIsNotFollowedAndRecovers() {
    gs_reset();
    Surface surface;
    const Sprite a = MakeSprite(2, 2, {1, 2, 3, 4});
    gs_frame frame;
    Draw(surface, a, 10, 10, 2, 2, false, IdentityLut);
    gs_present(surface.px.data());
    CHECK(gs_acquire(&frame, 0) && frame.count == 1);
    const uint32_t serial = frame.serial;
    gs_release(&frame);

    Draw(surface, a, 40, 40, 2, 2, false, IdentityLut);
    gs_untracked(); // the game presents a picture shifted from its back buffer, as in its screen shake
    gs_present(surface.px.data());
    CHECK(!gs_acquire(&frame, serial)); // the shifted picture is never offered as parts
    CHECK(gs_get_stats().untracked_by[GS_UNTRACKED_EXTERNAL] == 1);
    Draw(surface, a, 10, 10, 2, 2, false, IdentityLut);
    gs_present(surface.px.data());
    CHECK(gs_acquire(&frame, serial) && frame.count == 1 && frame.serial != serial); // the next flip is followed again
    gs_release(&frame);
    gs_reset();
}

#ifdef _WIN32
struct Gpu {
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    Gpu() {
        D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_10_0;
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &level, 1, D3D11_SDK_VERSION, &device,
                                     nullptr, &context)))
            device = nullptr;
    }
    ~Gpu() {
        if (context) context->Release();
        if (device) device->Release();
    }
    present_scene_t* Scene() const { return device ? present_scene_create(device, context) : nullptr; }
};
#else
struct Gpu {
    bool device = false;
    Gpu() {
        present_scene_t* probe = present_scene_create_headless();
        device = probe != nullptr;
        present_scene_destroy(probe);
    }
    present_scene_t* Scene() const { return device ? present_scene_create_headless() : nullptr; }
};
#endif

uint32_t PaletteColor(int i) { return static_cast<uint32_t>((i * 3) & 255) << 16 | static_cast<uint32_t>((i * 7) & 255) << 8 | static_cast<uint32_t>((i * 11) & 255); }

uint32_t Rgb(uint32_t c) { return c & 0xFFFFFF; }

// llvmpipe filters and blends in 8 bits, so a filtered pixel may land one level off the D3D11 reference.
#ifdef _WIN32
constexpr int kBlendSlack = 0;
#else
constexpr int kBlendSlack = 1;
#endif

bool Near(uint32_t a, uint32_t b) {
    for (int shift = 0; shift < 24; shift += 8)
        if (std::abs(static_cast<int>(a >> shift & 255) - static_cast<int>(b >> shift & 255)) > kBlendSlack) return false;
    return true;
}

int ReadBack(present_scene_t* scene, uint32_t* out) {
    const int ok = present_scene_readback(scene, out);
    int w = 0, h = 0;
    present_scene_target_size(scene, &w, &h);
    if (ok) sk_test::DumpPixels("scene", w, h, out);
    return ok;
}

void TestGpuComposesSpritesAtTheRenderResolution() {
    CHECK(present_scene_compile());
    Gpu gpu;
    if (!gpu.device) {
        std::printf("no headless GPU device (WARP or Vulkan): the scene shaders ran compile-only (%s)\n", present_scene_error());
        CHECK(std::getenv("STONEKEEP_REQUIRE_GPU") == nullptr);
        return;
    }
    present_scene_t* scene = gpu.Scene();
    CHECK(scene != nullptr);
    if (!scene) return;
    uint32_t palette[256];
    for (int i = 0; i < 256; ++i) palette[i] = PaletteColor(i);

    gs_reset();
    Surface surface;
    std::fill(surface.px.begin(), surface.px.end(), 5);
    uint8_t shade[256];
    for (int i = 0; i < 256; ++i) shade[i] = static_cast<uint8_t>(i);
    shade[20] = 70;
    shade[21] = 90;
    std::vector<int> checker;
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) checker.push_back(x & 1 ? 20 : 21);
    const Sprite sprite = MakeSprite(8, 8, checker);
    Draw(surface, sprite, 20, 20, 4, 4, false, shade); // 8x8 source drawn 4x4: the raster keeps every other column
    const Sprite masked = MakeSprite(2, 1, {-1, 40});
    Draw(surface, masked, 100, 50, 2, 1, false, IdentityLut);
    surface.px[22 * GS_W + 22] = 77; // drawn over the checker by something that is not followed
    const uint8_t caption_mask[7] = {0, 31, 4, 4, 4, 4, 0};
    shade[5] = 9;
    gs_caption_record(8, 176, 'T', 80, caption_mask, shade, surface.px.data());
    for (int j = 0; j < 7; ++j)
        for (int i = 0; i < 6; ++i)
            surface.px[(177 + j) * GS_W + 8 + i] = (caption_mask[j] & (1 << i)) ? 80 : 9;
    gs_present(surface.px.data());
    gs_frame frame;
    CHECK(gs_acquire(&frame, 0));

    present_scene_input input = {&frame, palette, 800, 600, 0, nullptr, nullptr, nullptr};
    CHECK(present_scene_render(scene, &input) != nullptr);
    std::vector<uint32_t> rt(800 * 600);
    CHECK(ReadBack(scene, rt.data()));
    auto at = [&](double lx, double ly) { return rt[static_cast<size_t>(ly * 3.0) * 800 + static_cast<size_t>(lx * 2.5)]; };

    CHECK(Rgb(at(50.5, 100.5)) == PaletteColor(5)); // the background the sprites were taken off
    // The shading table applies to the index first, then the palette: texel 21 -> 90 -> palette[90], texel 20 -> 70.
    int seen70 = 0, seen90 = 0;
    for (int x = 20 * 25 / 10; x < 24 * 25 / 10; ++x) {
        const uint32_t c = Rgb(rt[static_cast<size_t>(21 * 3 + 1) * 800 + x]);
        seen70 += c == PaletteColor(70);
        seen90 += c == PaletteColor(90);
    }
    CHECK(seen70 > 0 && seen90 > 0); // both columns of the 8x8 source reach the 800x600 picture
    // The 320x200 raster of the same blit lost one of them.
    std::vector<uint8_t> raster(GS_PIXELS);
    gs_raster(&frame, raster.data());
    std::vector<int> raster_colors;
    for (int x = 20; x < 24; ++x) raster_colors.push_back(raster[21 * GS_W + x]);
    CHECK(std::all_of(raster_colors.begin(), raster_colors.end(), [&](int v) { return v == raster_colors[0]; }));
    CHECK(Rgb(at(100.2, 50.5)) == PaletteColor(5)); // a transparent texel shows what is under it
    CHECK(Rgb(at(101.5, 50.5)) == PaletteColor(40));
    CHECK(Rgb(at(22.5, 22.5)) == PaletteColor(77)); // what drew over a sprite stays on top of it
    CHECK(Rgb(at(8.5, 178.5)) == PaletteColor(80));
    frame.caption.glyphs[0].replacement = 'T';
    CHECK(present_scene_render(scene, &input) != nullptr);
    CHECK(ReadBack(scene, rt.data()));
    CHECK(Rgb(at(8.5, 178.5)) == PaletteColor(9));
    CHECK(Rgb(at(10.5, 182.5)) == PaletteColor(9));
    CHECK(Rgb(at(7.5, 178.5)) == PaletteColor(5));
    CHECK(frame.presented[178 * GS_W + 8] == 80);
    frame.caption.glyphs[0].replacement = 0;
    // What the game drew on the screen after the frame was published (its cursor) is laid over the composition.
    std::vector<uint8_t> shown(frame.presented, frame.presented + GS_PIXELS);
    shown[100 * GS_W + 150] = 99;
    present_scene_input with_cursor = {&frame, palette, 800, 600, 0, shown.data(), nullptr, nullptr};
    CHECK(present_scene_render(scene, &with_cursor) != nullptr);
    std::vector<uint32_t> cursor_rt(800 * 600);
    CHECK(ReadBack(scene, cursor_rt.data()));
    CHECK(Rgb(cursor_rt[static_cast<size_t>(100.5 * 3.0) * 800 + static_cast<size_t>(150.5 * 2.5)]) == PaletteColor(99));
    CHECK(Rgb(cursor_rt[static_cast<size_t>(100.5 * 3.0) * 800 + static_cast<size_t>(151.5 * 2.5)]) == PaletteColor(5));
    CHECK(present_scene_render(scene, &input) != nullptr); // and nothing is left of it once the screen matches again
    CHECK(ReadBack(scene, rt.data()));
    CHECK(Rgb(at(150.5, 100.5)) == PaletteColor(5));
    CHECK(!present_scene_render_preview(scene, nullptr, 1));
    CHECK(!present_scene_render_preview(scene, &input, PRESENT_SCENE_SIZES));
    CHECK(present_scene_render_preview(scene, &with_cursor, present_scene_size_index("1024x768")));
    int preview_w, preview_h;
    present_scene_target_size(scene, &preview_w, &preview_h);
    CHECK(preview_w == 1024 && preview_h == 768);
    if (preview_w == 1024 && preview_h == 768) {
        std::vector<uint32_t> preview(1024 * 768);
        CHECK(present_scene_readback(scene, preview.data()));
        CHECK(Rgb(preview[385 * 1024 + 481]) == PaletteColor(5));
        CHECK(Rgb(preview[86 * 1024 + 72]) == PaletteColor(77));
    }
    // Every render resolution is the same renderer: the picture keeps its shape and its content at each size.
    for (int i = 0; i < PRESENT_SCENE_SIZES; ++i) {
        const present_scene_size& size = present_scene_sizes[i];
        CHECK(size.width * 3 == size.height * 4);
        present_scene_input sized = {&frame, palette, size.width, size.height, SCENE_QUALITY_SHARP, nullptr, nullptr, nullptr};
        CHECK(present_scene_render(scene, &sized) != nullptr);
        std::vector<uint32_t> big(static_cast<size_t>(size.width) * size.height);
        CHECK(ReadBack(scene, big.data()));
        const size_t background = static_cast<size_t>(100.5 * size.height / double{GS_H}) * size.width + static_cast<size_t>(50.5 * size.width / double{GS_W});
        const size_t foreign = static_cast<size_t>(22.5 * size.height / double{GS_H}) * size.width + static_cast<size_t>(22.5 * size.width / double{GS_W});
        CHECK(Rgb(big[background]) == PaletteColor(5));
        CHECK(Rgb(big[foreign]) == PaletteColor(77));
    }
    // Filtered, the interface layers keep hard texels and the sprites are reconstructed inside the colours they hold.
    {
        const present_scene_size& size = present_scene_sizes[4];
        present_scene_input filtered = {&frame, palette, size.width, size.height, SCENE_QUALITY_SHARP, nullptr, nullptr, nullptr};
        CHECK(present_scene_render(scene, &filtered) != nullptr);
        std::vector<uint32_t> big(static_cast<size_t>(size.width) * size.height);
        CHECK(ReadBack(scene, big.data()));
        const double sx = size.width / double{GS_W}, sy = size.height / double{GS_H};
        auto pick = [&](double lx, double ly) { return Rgb(big[static_cast<size_t>(ly * sy) * size.width + static_cast<size_t>(lx * sx)]); };
        CHECK(pick(22.65, 22.5) == PaletteColor(77) && pick(22.35, 22.5) == PaletteColor(77));
        CHECK(pick(100.2, 50.5) == PaletteColor(5) && Near(pick(101.5, 50.5), PaletteColor(40)));
        const int held[] = {5, 70, 90, 77};
        for (int shift = 0; shift < 24; shift += 8) {
            int lo = 255, hi = 0;
            for (int index : held) {
                const int channel = static_cast<int>(PaletteColor(index) >> shift & 255);
                lo = std::min(lo, channel);
                hi = std::max(hi, channel);
            }
            int outside = 0;
            for (int y = 20 * 6; y < 24 * 6; ++y)
                for (int x = 20 * 5; x < 24 * 5; ++x) {
                    const int channel = static_cast<int>(big[static_cast<size_t>(y) * size.width + x] >> shift & 255);
                    outside += channel < lo || channel > hi;
                }
            CHECK(outside == 0);
        }
    }
    CHECK(!present_scene_render(scene, nullptr)); // no frame, no picture
    gs_release(&frame);
    gs_reset();
    present_scene_destroy(scene);
}

void TestGpuMirrorsSprites() {
    Gpu gpu;
    present_scene_t* scene = gpu.Scene();
    if (!scene) return;
    uint32_t palette[256];
    for (int i = 0; i < 256; ++i) palette[i] = PaletteColor(i);
    std::vector<int> halves;
    for (int i = 0; i < 8 * 4; ++i) halves.push_back(i % 8 < 4 ? 40 : 60);
    const Sprite sprite = MakeSprite(8, 4, halves);
    for (const int width : {4, 8, 16})
        for (const bool mirror : {false, true}) {
            gs_reset();
            Surface surface;
            std::fill(surface.px.begin(), surface.px.end(), 5);
            Draw(surface, sprite, 20, 20, width, 4, mirror, IdentityLut);
            gs_present(surface.px.data());
            const auto frame = std::make_unique<gs_frame>();
            CHECK(gs_acquire(frame.get(), 0));
            present_scene_input input = {frame.get(), palette, 800, 600, 0, nullptr, nullptr, nullptr};
            CHECK(present_scene_render(scene, &input) != nullptr);
            std::vector<uint32_t> rt(800 * 600);
            CHECK(ReadBack(scene, rt.data()));
            auto at = [&](double lx) { return Rgb(rt[size_t{22} * 3 * 800 + static_cast<size_t>(lx * 2.5)]); };
            CHECK(at(20.5 + width * 0.25) == PaletteColor(mirror ? 60 : 40));
            CHECK(at(20.5 + width * 0.75) == PaletteColor(mirror ? 40 : 60));
            gs_release(frame.get());
        }
    present_scene_destroy(scene);
}

// The enhanced copy of a sprite is made once per sprite, shading table and palette: it is reused, and it follows each of them.
void TestEnhancedSpritesAreCachedAndFollowPaletteShadingAndFrames() {
    Gpu gpu;
    if (!gpu.device) return;
    present_scene_t* scene = gpu.Scene();
    CHECK(scene != nullptr);
    if (!scene) return;
    uint32_t palette[256];
    for (int i = 0; i < 256; ++i) palette[i] = PaletteColor(i);
    uint8_t shaded[256];
    for (int i = 0; i < 256; ++i) shaded[i] = static_cast<uint8_t>(i);
    shaded[120] = 130;
    const present_scene_size& size = present_scene_sizes[4];
    const double sx = size.width / double{GS_W}, sy = size.height / double{GS_H};
    std::vector<uint32_t> out(static_cast<size_t>(size.width) * size.height);
    gs_reset();
    for (int i = 0; i < 256; ++i) IdentityLut[i] = static_cast<uint8_t>(i);
    auto render = [&](const uint8_t* lut, int index, const uint32_t* colors, int* built_by) {
        Surface surface;
        std::fill(surface.px.begin(), surface.px.end(), 5);
        const Sprite block = MakeSprite(12, 12, std::vector<int>(144, index));
        Draw(surface, block, 40, 40, 12, 12, false, lut);
        gs_present(surface.px.data());
        gs_frame frame;
        CHECK(gs_acquire(&frame, 0));
        const present_scene_stats before = present_scene_get_stats();
        present_scene_input input = {&frame, colors, size.width, size.height, SCENE_QUALITY_SHARP, nullptr, nullptr, nullptr};
        CHECK(present_scene_render(scene, &input) != nullptr);
        CHECK(ReadBack(scene, out.data()));
        *built_by = static_cast<int>(present_scene_get_stats().built - before.built);
        gs_release(&frame);
    };
    auto centre = [&]() { return Rgb(out[static_cast<size_t>(46.0 * sy) * size.width + static_cast<size_t>(46.0 * sx)]); };
    auto outside = [&]() { return Rgb(out[static_cast<size_t>(60.0 * sy) * size.width + static_cast<size_t>(60.0 * sx)]); };
    int built = 0;
    render(IdentityLut, 120, palette, &built);
    CHECK(built == 1 && centre() == PaletteColor(120) && outside() == PaletteColor(5));
    const present_scene_stats first = present_scene_get_stats();
    // A frame drawing the same sprite again with the same table and palette builds nothing: it is a hit.
    render(IdentityLut, 120, palette, &built);
    CHECK(built == 0 && present_scene_get_stats().hits > first.hits && centre() == PaletteColor(120));
    // Another shading table for the same sprite is another copy; the old one is not shown.
    render(shaded, 120, palette, &built);
    CHECK(built == 1 && centre() == PaletteColor(130));
    // A palette change (a fade) is never answered with the colours baked before it.
    uint32_t faded[256];
    std::memcpy(faded, palette, sizeof faded);
    faded[120] = 0x123456;
    render(IdentityLut, 120, faded, &built);
    CHECK(built == 1 && centre() == 0x123456);
    // Another frame of an animation is another picture.
    render(IdentityLut, 121, palette, &built);
    CHECK(built == 1 && centre() == PaletteColor(121));
    // A palette or shading table that changes only colours the sprite does not hold leaves its copy valid.
    uint32_t other_entry[256];
    std::memcpy(other_entry, palette, sizeof other_entry);
    other_entry[200] = 0xABCDEF;
    render(IdentityLut, 121, other_entry, &built);
    CHECK(built == 0 && centre() == PaletteColor(121));
    uint8_t other_table[256];
    std::memcpy(other_table, IdentityLut, sizeof other_table);
    other_table[7] = 9;
    render(other_table, 121, other_entry, &built);
    CHECK(built == 0 && centre() == PaletteColor(121));
    // A fade (most of the palette changing) draws every sprite plainly, builds nothing, and the copies come once it settles.
    uint32_t fade[256];
    const present_scene_stats before_fade = present_scene_get_stats();
    for (int step = 1; step <= 3; ++step) {
        for (int i = 0; i < 256; ++i) fade[i] = (palette[i] & 0xFEFEFE) >> step;
        render(IdentityLut, 121, fade, &built);
        CHECK(built == 0 && centre() == fade[121]);
    }
    CHECK(present_scene_get_stats().bypass_fade > before_fade.bypass_fade);
    render(IdentityLut, 121, fade, &built);
    CHECK(built == 1 && centre() == fade[121]);
    const present_scene_stats done = present_scene_get_stats();
    CHECK(done.enhanced_draws > 0 && done.deferred == 0);
    gs_reset();
    present_scene_destroy(scene);
}

// Nearest, Bilinear and Sharp are three different renders of one frame, and only Sharp builds enhanced sprites.
void TestTheThreeFiltersRenderDifferently() {
    Gpu gpu;
    if (!gpu.device) return;
    present_scene_t* scene = gpu.Scene();
    CHECK(scene != nullptr);
    if (!scene) return;
    uint32_t palette[256];
    for (int i = 0; i < 256; ++i) palette[i] = PaletteColor(i);
    for (int i = 0; i < 256; ++i) IdentityLut[i] = static_cast<uint8_t>(i);
    gs_reset();
    Surface surface;
    std::fill(surface.px.begin(), surface.px.end(), 5);
    std::vector<int> halves;
    for (int y = 0; y < 12; ++y)
        for (int x = 0; x < 12; ++x) halves.push_back(x < 6 ? 30 : 200);
    Draw(surface, MakeSprite(12, 12, halves), 40, 40, 12, 12, false, IdentityLut);
    gs_present(surface.px.data());
    gs_frame frame;
    CHECK(gs_acquire(&frame, 0));
    const present_scene_size& size = present_scene_sizes[4];
    std::vector<uint32_t> out[3];
    present_scene_stats stats[3];
    for (int quality = SCENE_QUALITY_NEAREST; quality <= SCENE_QUALITY_SHARP; ++quality) {
        const present_scene_stats before = present_scene_get_stats();
        present_scene_input input = {&frame, palette, size.width, size.height, quality, nullptr, nullptr, nullptr};
        CHECK(present_scene_render(scene, &input) != nullptr);
        out[quality].resize(static_cast<size_t>(size.width) * size.height);
        CHECK(ReadBack(scene, out[quality].data()));
        const present_scene_stats after = present_scene_get_stats();
        stats[quality] = {};
        stats[quality].enhanced_draws = after.enhanced_draws - before.enhanced_draws;
        stats[quality].built = after.built - before.built;
        stats[quality].bypass_unfiltered = after.bypass_unfiltered - before.bypass_unfiltered;
        stats[quality].bypass_bilinear = after.bypass_bilinear - before.bypass_bilinear;
    }
    CHECK(out[0] != out[1] && out[1] != out[2] && out[0] != out[2]);
    CHECK(stats[SCENE_QUALITY_SHARP].built == 1 && stats[SCENE_QUALITY_SHARP].enhanced_draws == 1);
    CHECK(stats[SCENE_QUALITY_BILINEAR].built == 0 && stats[SCENE_QUALITY_BILINEAR].enhanced_draws == 0 &&
          stats[SCENE_QUALITY_BILINEAR].bypass_bilinear > 0);
    CHECK(stats[SCENE_QUALITY_NEAREST].built == 0 && stats[SCENE_QUALITY_NEAREST].bypass_unfiltered > 0);
    // Nearest keeps exactly the palette's colours; the smooth ones blend across the sprite's edge.
    const double sx = size.width / double{GS_W}, sy = size.height / double{GS_H};
    std::set<uint32_t> colours[3];
    for (int q = 0; q < 3; ++q)
        for (int y = static_cast<int>(40 * sy); y < static_cast<int>(52 * sy); ++y)
            for (int x = static_cast<int>(40 * sx); x < static_cast<int>(52 * sx); ++x)
                colours[q].insert(Rgb(out[q][static_cast<size_t>(y) * size.width + x]));
    CHECK(colours[0].size() == 2 && colours[1].size() > 2 && colours[2].size() > 2);
    gs_release(&frame);
    gs_reset();
    present_scene_destroy(scene);
}

gs_cursor_state HandAt(int x, int y, uint8_t index) {
    gs_cursor_state state;
    std::memset(&state, 0, sizeof state);
    state.visible = 1;
    state.x = x;
    state.y = y;
    for (int j = 10; j < 15; ++j)
        for (int i = 10; i < 15; ++i) state.canvas[j * GS_CURSOR_SIZE + i] = index;
    return state;
}

// The game draws its cursor itself: a canvas whose pixel (10,10) is the mouse position, copied onto the screen. The GPU draws the
// canvas, and only the screen pixels that are the canvas's own are left out of the foreign layer.
void TestCursorIsDrawnFromTheGamesOwnCanvas() {
    Gpu gpu;
    if (!gpu.device) return;
    present_scene_t* scene = gpu.Scene();
    CHECK(scene != nullptr);
    if (!scene) return;
    uint32_t palette[256];
    for (int i = 0; i < 256; ++i) palette[i] = PaletteColor(i);
    gs_reset();
    Surface surface;
    std::fill(surface.px.begin(), surface.px.end(), 5);
    gs_present(surface.px.data());
    gs_frame frame;
    CHECK(gs_acquire(&frame, 0));

    const gs_cursor_state hand = HandAt(150, 100, 120);
    gs_cursor_update(&hand);
    gs_overlay overlay;
    CHECK(gs_overlay_acquire(&overlay) == 1);
    CHECK(overlay.cmds[0].x == 150 && overlay.cmds[0].y == 100 && overlay.cmds[0].dw == 5 && overlay.cmds[0].dh == 5);
    int covered = 0;
    for (int i = 0; i < GS_PIXELS; ++i) covered += overlay.mask[i] == 120;
    CHECK(covered == 25 && overlay.mask[100 * GS_W + 150] == 120 && overlay.mask[104 * GS_W + 154] == 120); // the hotspot is the canvas's (10,10)

    std::vector<uint8_t> shown(frame.presented, frame.presented + GS_PIXELS);
    for (int j = 0; j < 5; ++j)
        for (int i = 0; i < 5; ++i) shown[static_cast<size_t>((100 + j) * GS_W + 150 + i)] = 120; // what the game copied onto the screen
    const present_scene_size& size = present_scene_sizes[4];
    const double sx = size.width / double{GS_W}, sy = size.height / double{GS_H};
    std::vector<uint32_t> out(static_cast<size_t>(size.width) * size.height);
    auto at = [&](double lx, double ly) { return Rgb(out[static_cast<size_t>(ly * sy) * size.width + static_cast<size_t>(lx * sx)]); };
    const float* pointer = nullptr;
    auto render = [&](const gs_overlay* with, const uint8_t* screen) {
        present_scene_input input = {&frame, palette, size.width, size.height, SCENE_QUALITY_SHARP, screen, with, pointer};
        CHECK(present_scene_render(scene, &input) != nullptr);
        CHECK(ReadBack(scene, out.data()));
    };
    const uint32_t drawn_before = present_scene_get_stats().overlay_draws;
    render(&overlay, shown.data());
    CHECK(present_scene_get_stats().overlay_draws == drawn_before + 1); // the GPU drew the sprite, once
    CHECK(at(152.5, 102.5) == PaletteColor(120) && at(140.0, 102.0) == PaletteColor(5));
    // The pointer is between the game's pixels: the cursor moves by the fraction, the screen's own pixels do not.
    const float right[2] = {151.0f, 100.5f}, left[2] = {150.0f, 100.5f};
    pointer = right;
    render(&overlay, shown.data());
    CHECK(at(155.3, 102.5) == PaletteColor(120) && at(150.2, 102.5) == PaletteColor(5));
    pointer = left;
    render(&overlay, shown.data());
    CHECK(at(149.7, 102.5) == PaletteColor(120) && at(154.8, 102.5) == PaletteColor(5));
    {
        present_scene_input plain = {&frame, palette, size.width, size.height, SCENE_QUALITY_NEAREST, shown.data(), &overlay, left};
        CHECK(present_scene_render(scene, &plain) != nullptr && ReadBack(scene, out.data()));
        CHECK(at(149.7, 102.5) == PaletteColor(5) && at(150.2, 102.5) == PaletteColor(120)); // Nearest keeps the game's grid
    }
    pointer = nullptr;
    render(&overlay, shown.data());
    render(nullptr, shown.data());
    CHECK(present_scene_get_stats().overlay_draws == drawn_before + 5);
    CHECK(at(152.5, 102.5) == PaletteColor(120)); // with no sprite the screen's own pixels show the cursor, as before

    // The cursor moved after the canvas was read: the screen does not match it, so nothing is taken from the screen's pixels and
    // nothing is drawn twice.
    std::vector<uint8_t> moved(frame.presented, frame.presented + GS_PIXELS);
    for (int j = 0; j < 5; ++j)
        for (int i = 0; i < 5; ++i) moved[static_cast<size_t>((100 + j) * GS_W + 200 + i)] = 120;
    const uint32_t rejected = present_scene_get_stats().cursor_incomplete;
    render(&overlay, moved.data());
    CHECK(present_scene_get_stats().cursor_incomplete == rejected + 1);
    CHECK(at(202.5, 102.5) == PaletteColor(120) && at(152.5, 102.5) == PaletteColor(5));
    gs_overlay_release(&overlay);

    // Unchanged, the same cursor is not rebuilt; moved, it keeps its texture; another picture is another texture.
    const gs_stats before = gs_get_stats();
    gs_cursor_update(&hand);
    CHECK(gs_get_stats().cursor_updates == before.cursor_updates);
    const gs_cursor_state moved_hand = HandAt(60, 40, 120);
    gs_cursor_update(&moved_hand);
    CHECK(gs_get_stats().cursor_updates == before.cursor_updates + 1 && gs_get_stats().textures_reused == before.textures_reused + 1);
    const gs_cursor_state other = HandAt(60, 40, 121);
    gs_cursor_update(&other);
    CHECK(gs_get_stats().textures_decoded == before.textures_decoded + 1);

    // Partly off the screen: only the pixels on it are the cursor's.
    const gs_cursor_state edge = HandAt(318, 198, 120);
    gs_cursor_update(&edge);
    CHECK(gs_overlay_acquire(&overlay) == 1 && overlay.cmds[0].clip_r == GS_W && overlay.cmds[0].clip_b == GS_H && overlay.cmds[0].dw == 5);
    covered = 0;
    for (int i = 0; i < GS_PIXELS; ++i) covered += overlay.mask[i] != 0;
    CHECK(covered == 4);
    gs_overlay_release(&overlay);

    // Hidden, or an empty canvas: no cursor.
    gs_cursor_state hidden = HandAt(150, 100, 120);
    hidden.visible = 0;
    gs_cursor_update(&hidden);
    CHECK(gs_overlay_acquire(&overlay) == 0);
    gs_cursor_state empty;
    std::memset(&empty, 0, sizeof empty);
    empty.visible = 1;
    empty.x = 9;
    gs_cursor_update(&empty);
    CHECK(gs_overlay_acquire(&overlay) == 0);

    // A published frame does not take the cursor away: it is the screen's, not the frame's.
    gs_cursor_update(&hand);
    gs_present(surface.px.data());
    CHECK(gs_overlay_acquire(&overlay) == 1);
    gs_overlay_release(&overlay);
    gs_release(&frame);
    gs_reset();
    present_scene_destroy(scene);
}

// ---- the cursor as the game composites it before presenting, and redraws it when the mouse moves ----

constexpr uint8_t kCross = 120, kHeld = 121, kDark = 40, kLight = 200;

// A crosshair with arms one pixel wide and, below and right of the hotspot, a held item; `holes` leaves every other pixel of
// the item transparent.
gs_cursor_state CursorAt(int x, int y, bool holes = false) {
    gs_cursor_state c;
    std::memset(&c, 0, sizeof c);
    c.visible = 1;
    c.x = x;
    c.y = y;
    auto put = [&](int dx, int dy, uint8_t v) { c.canvas[(GS_CURSOR_HOTSPOT + dy) * GS_CURSOR_SIZE + GS_CURSOR_HOTSPOT + dx] = v; };
    for (int d = -5; d <= 5; ++d) {
        put(d, 0, kCross);
        put(0, d, kCross);
    }
    for (int j = 4; j < 14; ++j)
        for (int i = 4; i < 14; ++i)
            if (!holes || (i + j) % 2) put(i, j, kHeld);
    return c;
}

std::vector<uint8_t> Scenery() {
    std::vector<uint8_t> px(GS_PIXELS);
    for (int y = 0; y < GS_H; ++y)
        for (int x = 0; x < GS_W; ++x) px[static_cast<size_t>(y) * GS_W + x] = (x / 3 + y / 5) % 2 ? kDark : kLight;
    return px;
}

template <typename Visit>
void ForCursorRect(const gs_cursor_state& c, Visit visit) {
    const int left = std::max(c.x - GS_CURSOR_HOTSPOT, 0), right = std::min<int>(c.x - GS_CURSOR_HOTSPOT + GS_CURSOR_SIZE, GS_W);
    const int top = std::max(c.y - GS_CURSOR_HOTSPOT, 0), bottom = std::min<int>(c.y - GS_CURSOR_HOTSPOT + GS_CURSOR_SIZE, GS_H);
    int packed = 0;
    for (int y = top; y < bottom; ++y)
        for (int x = left; x < right; ++x)
            visit(y * GS_W + x, (y - c.y + GS_CURSOR_HOTSPOT) * GS_CURSOR_SIZE + x - c.x + GS_CURSOR_HOTSPOT, packed++);
}

// 0x400510, and the mouse handler's draw.
void DrawCursor(std::vector<uint8_t>& screen, const gs_cursor_state& c) {
    ForCursorRect(c, [&](int at, int texel, int) {
        if (c.canvas[texel]) screen[at] = c.canvas[texel];
    });
}

// The flip (0x4007C0): saves what is under the cursor's rectangle, rows packed, then composites the canvas.
struct Flipped {
    gs_cursor_state cursor;
    std::vector<uint8_t> picture;
    std::vector<uint8_t> under = std::vector<uint8_t>(GS_CURSOR_SIZE * GS_CURSOR_SIZE);
    Flipped(const std::vector<uint8_t>& clean, const gs_cursor_state& c) : cursor(c), picture(clean) {
        ForCursorRect(c, [&](int at, int, int packed) { under[packed] = clean[at]; });
        DrawCursor(picture, c);
    }
    void Present() const {
        const gs_flip_cursor call = {cursor.x, cursor.y, cursor.canvas, under.data()};
        gs_present_with_cursor(picture.data(), &call);
    }
    // The screen after the mouse handler restored the saved rectangle and drew the cursor at `to`.
    std::vector<uint8_t> MovedTo(const gs_cursor_state& to) const {
        std::vector<uint8_t> screen = picture;
        ForCursorRect(cursor, [&](int at, int, int packed) { screen[at] = under[packed]; });
        DrawCursor(screen, to);
        return screen;
    }
};

struct Redraw {
    gs_overlay overlay;
    explicit Redraw(const gs_cursor_state& c) {
        gs_cursor_update(&c);
        gs_overlay_acquire(&overlay);
    }
    ~Redraw() { gs_overlay_release(&overlay); }
    Redraw(const Redraw&) = delete;
};

struct Frame {
    gs_frame f;
    Frame() { CHECK(gs_acquire(&f, 0)); }
    ~Frame() { gs_release(&f); }
    Frame(const Frame&) = delete;
};

struct Composer {
    Gpu gpu;
    present_scene_t* scene = nullptr;
    uint32_t palette[256];
    Composer() {
        for (int i = 0; i < 256; ++i) palette[i] = PaletteColor(i);
        scene = gpu.Scene();
    }
    ~Composer() { present_scene_destroy(scene); }
    std::vector<uint32_t> Render(const gs_frame& frame, int quality, int size_index, const std::vector<uint8_t>& shown,
                                 const gs_overlay* redraw, const float* pointer = nullptr) {
        const present_scene_size& size = present_scene_sizes[size_index];
        std::vector<uint32_t> out(static_cast<size_t>(size.width) * size.height);
        const present_scene_input input = {&frame, palette, size.width, size.height, quality, shown.data(), redraw, pointer};
        CHECK(present_scene_render(scene, &input) != nullptr);
        CHECK(ReadBack(scene, out.data()));
        for (uint32_t& c : out) c = Rgb(c);
        return out;
    }
};

// Output pixels differing between two renders inside the framebuffer rectangle [x, x + w) x [y, y + h).
size_t Differing(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b, int size_index, int x, int y, int w, int h) {
    const present_scene_size& size = present_scene_sizes[size_index];
    const double sx = size.width / double{GS_W}, sy = size.height / double{GS_H};
    size_t count = 0;
    for (int py = static_cast<int>(y * sy); py < static_cast<int>((y + h) * sy); ++py)
        for (int px = static_cast<int>(x * sx); px < static_cast<int>((x + w) * sx); ++px)
            count += a[static_cast<size_t>(py) * size.width + px] != b[static_cast<size_t>(py) * size.width + px];
    return count;
}

// Item icons on a panel, drawn by followed blits.
std::vector<uint8_t> Inventory() {
    Surface surface;
    surface.px = Scenery();
    std::vector<int> pixels;
    for (int j = 0; j < 16; ++j)
        for (int i = 0; i < 16; ++i) pixels.push_back((i - 8) * (i - 8) + (j - 8) * (j - 8) < 50 ? 60 + (i + j) % 20 : -1);
    const Sprite icon = MakeSprite(16, 16, pixels);
    for (int k = 0; k < 4; ++k) Draw(surface, icon, 250, 40 + 24 * k, 16, 16, false, IdentityLut);
    return surface.px;
}

void TestPresentedCursorIsTakenOutWhole() {
    gs_reset();
    const std::vector<uint8_t> clean = Scenery();
    std::vector<uint8_t> restored(GS_PIXELS);
    for (const gs_cursor_state& c : {CursorAt(150, 100), CursorAt(2, 198), CursorAt(316, 3, true)}) {
        const Flipped flip(clean, c);
        flip.Present();
        const Frame frame;
        gs_clean_picture(&frame.f, restored.data());
        CHECK(frame.f.flip == GS_FLIP_REMOVED && frame.f.composited_cmd.texture != nullptr);
        CHECK(restored == clean && std::memcmp(frame.f.base, clean.data(), GS_PIXELS) == 0);
        CHECK(std::memcmp(frame.f.presented, flip.picture.data(), GS_PIXELS) == 0);
    }
    CHECK(gs_get_stats().flip_removed == 3 && gs_get_stats().flip_kept == 0);

    // Over a sprite: the sprite is still followed, and nothing of the cursor is left in either layer.
    const std::vector<uint8_t> icons = Inventory();
    const Flipped over(icons, CursorAt(252, 66));
    over.Present();
    {
        const Frame frame;
        std::vector<uint8_t> raster(GS_PIXELS);
        gs_raster(&frame.f, raster.data());
        CHECK(frame.f.flip == GS_FLIP_REMOVED && raster == icons);
        int left = 0;
        for (int i = 0; i < GS_PIXELS; ++i)
            left += frame.f.base[i] == kCross || frame.f.base[i] == kHeld || (frame.f.foreign[i] & 255) == kCross || (frame.f.foreign[i] & 255) == kHeld;
        CHECK(left == 0);
    }

    // An empty canvas composites nothing.
    gs_cursor_state empty = CursorAt(150, 100);
    std::memset(empty.canvas, 0, sizeof empty.canvas);
    Flipped(clean, empty).Present();
    const Frame frame;
    CHECK(frame.f.flip == GS_FLIP_NONE && std::memcmp(frame.f.base, clean.data(), GS_PIXELS) == 0);
}

// The final picture must be the one composed from a frame that never held a cursor, with the cursor drawn once over it: any
// second silhouette left by the presented one differs from that.
void TestOneCursorInEveryFilterAndScale() {
    Composer composer;
    if (!composer.scene) return;
    gs_reset();
    const std::vector<uint8_t> clean = Inventory();
    for (const bool holes : {false, true}) {
        const gs_cursor_state c = CursorAt(120, 90, holes);
        const Flipped flip(clean, c);
        std::vector<uint8_t> screen = clean;
        DrawCursor(screen, c);
        const Redraw redraw(c);
        for (const int size : {0, 2, 4}) {
            for (int quality = SCENE_QUALITY_NEAREST; quality <= SCENE_QUALITY_SHARP; ++quality) {
                const float between[2] = {121.0f, 90.1f}, far_off[2] = {127.0f, 82.0f}, limit[2] = {121.0f, 90.0f};
                gs_reset();
                gs_present(clean.data());
                const Redraw truth_cursor(c);
                std::vector<uint32_t> truth, bare;
                {
                    const Frame never;
                    truth = composer.Render(never.f, quality, size, screen, &truth_cursor.overlay, between);
                    bare = composer.Render(never.f, quality, size, clean, nullptr);
                    // Further than half a pixel, the cursor stops at the edge of the pixel the game hit-tests.
                    CHECK(composer.Render(never.f, quality, size, screen, &truth_cursor.overlay, far_off) ==
                          composer.Render(never.f, quality, size, screen, &truth_cursor.overlay, limit));
                }
                gs_reset();
                flip.Present();
                const Frame frame;
                const Redraw latest(c);
                const uint32_t drawn = present_scene_get_stats().overlay_draws;
                const std::vector<uint32_t> composited = composer.Render(frame.f, quality, size, flip.picture, nullptr, between);
                const std::vector<uint32_t> redrawn = composer.Render(frame.f, quality, size, flip.picture, &latest.overlay, between);
                CHECK(present_scene_get_stats().overlay_draws == drawn + 2);
                CHECK(composited == truth);
                CHECK(redrawn == truth);
                CHECK(Differing(truth, bare, size, 115, 85, 20, 20) > 0);
                CHECK(Differing(redrawn, bare, size, 0, 0, 100, GS_H) == 0);
            }
        }
    }
}

void TestMouseRedrawMovesOneCursorOverTheIcons() {
    Composer composer;
    if (!composer.scene) return;
    const std::vector<uint8_t> clean = Inventory();
    const gs_cursor_state start = CursorAt(252, 40);
    const int size = 4;
    for (const int y : {64, 88, 112, 150}) {
        for (int quality = SCENE_QUALITY_NEAREST; quality <= SCENE_QUALITY_SHARP; ++quality) {
            const gs_cursor_state to = CursorAt(230, y);
            const float pointer[2] = {230.9f, static_cast<float>(y) + 0.2f};
            std::vector<uint8_t> screen = clean;
            DrawCursor(screen, to);
            gs_reset();
            Inventory();
            gs_present(clean.data());
            std::vector<uint32_t> truth, bare;
            {
                const Redraw cursor(to);
                const Frame never;
                truth = composer.Render(never.f, quality, size, screen, &cursor.overlay, pointer);
                bare = composer.Render(never.f, quality, size, clean, nullptr);
            }
            gs_reset();
            Inventory();
            const Flipped flip(clean, start);
            flip.Present();
            const Frame frame;
            const std::vector<uint8_t> moved = flip.MovedTo(to);
            CHECK(moved == screen);
            {
                const Redraw cursor(to);
                const std::vector<uint32_t> out = composer.Render(frame.f, quality, size, moved, &cursor.overlay, pointer);
                CHECK(out == truth);
                if (y >= 112) CHECK(Differing(out, bare, size, 245, 33, 25, 30) == 0); // where it was composited
            }
            // Moved on the screen before the redraw was read: no cursor is drawn apart, the screen's is the only one.
            const Redraw stale(start);
            const present_scene_stats before = present_scene_get_stats();
            const std::vector<uint32_t> kept = composer.Render(frame.f, quality, size, moved, &stale.overlay, pointer);
            const present_scene_stats after = present_scene_get_stats();
            CHECK(after.overlay_draws == before.overlay_draws && after.cursor_incomplete == before.cursor_incomplete + 1);
            CHECK(kept == composer.Render(frame.f, quality, size, moved, nullptr));
            if (y >= 112) CHECK(Differing(kept, bare, size, 245, 33, 25, 30) == 0);
        }
    }
}

void TestUnprovenCursorStaysTheGamesOwn() {
    Composer composer;
    if (!composer.scene) return;
    const std::vector<uint8_t> clean = Scenery();
    const gs_cursor_state c = CursorAt(150, 100);
    const float pointer[2] = {151.0f, 100.0f};
    const int size = 2;

    // A cursor pixel that is not the canvas's, or a saved pixel that is not under it: the removal is refused.
    for (const bool stale_save : {false, true}) {
        gs_reset();
        Flipped flip(clean, c);
        if (stale_save)
            flip.under[0] ^= 1;
        else
            flip.picture[100 * GS_W + 150] = kDark;
        flip.Present();
        const Frame frame;
        const Redraw redraw(c);
        std::vector<uint8_t> restored(GS_PIXELS);
        gs_clean_picture(&frame.f, restored.data());
        CHECK(frame.f.flip == GS_FLIP_KEPT && restored == flip.picture && gs_get_stats().flip_kept == 1);
        for (int quality = SCENE_QUALITY_NEAREST; quality <= SCENE_QUALITY_SHARP; ++quality) {
            const present_scene_stats before = present_scene_get_stats();
            const std::vector<uint32_t> out = composer.Render(frame.f, quality, size, flip.picture, &redraw.overlay, pointer);
            const present_scene_stats after = present_scene_get_stats();
            CHECK(after.overlay_draws == before.overlay_draws && after.cursor_unrestorable == before.cursor_unrestorable + 1);
            CHECK(out == composer.Render(frame.f, quality, size, flip.picture, nullptr));
        }
    }

    // The screen holds only part of the cursor.
    gs_reset();
    const Flipped flip(clean, c);
    flip.Present();
    const Frame frame;
    const gs_cursor_state to = CursorAt(60, 40);
    std::vector<uint8_t> part = flip.MovedTo(to);
    part[40 * GS_W + 55] = clean[40 * GS_W + 55] == kCross ? kDark : clean[40 * GS_W + 55];
    {
        const Redraw redraw(to);
        const present_scene_stats before = present_scene_get_stats();
        composer.Render(frame.f, SCENE_QUALITY_BILINEAR, size, part, &redraw.overlay, pointer);
        const present_scene_stats after = present_scene_get_stats();
        CHECK(after.overlay_draws == before.overlay_draws && after.cursor_incomplete == before.cursor_incomplete + 1);
    }
    // The canvas was read before the held item was composed into it: drawing it apart would mix it with the screen's item.
    gs_cursor_state bare_hand = to;
    int held = 0;
    for (uint8_t& v : bare_hand.canvas)
        if (v == kHeld) {
            v = 0;
            ++held;
        }
    const std::vector<uint8_t> screen = flip.MovedTo(to);
    const Redraw redraw(bare_hand);
    const present_scene_stats before = present_scene_get_stats();
    const std::vector<uint32_t> out = composer.Render(frame.f, SCENE_QUALITY_BILINEAR, size, screen, &redraw.overlay, pointer);
    const present_scene_stats after = present_scene_get_stats();
    CHECK(after.overlay_draws == before.overlay_draws && after.cursor_residue == before.cursor_residue + 1);
    CHECK(held == 100 && after.cursor_residue_pixels == before.cursor_residue_pixels + 100);
    CHECK(out == composer.Render(frame.f, SCENE_QUALITY_BILINEAR, size, screen, nullptr));

    // The same snapshot over the unmoved cursor: the frame's own composited cursor is whole and is used.
    const uint32_t drawn = present_scene_get_stats().overlay_draws;
    gs_cursor_state partial_here = bare_hand;
    partial_here.x = c.x;
    partial_here.y = c.y;
    const Redraw here(partial_here);
    composer.Render(frame.f, SCENE_QUALITY_BILINEAR, size, flip.picture, &here.overlay, pointer);
    CHECK(present_scene_get_stats().overlay_draws == drawn + 1);
}

// A box the screen no longer shows must not shine through the edges the filters blend.
void TestScreenChangesLeaveNoGhostUnderTheFilters() {
    Composer composer;
    if (!composer.scene) return;
    gs_reset();
    std::vector<uint8_t> boxed(GS_PIXELS, kLight);
    for (int i = 80; i < 120; ++i) boxed[60 * GS_W + i] = boxed[99 * GS_W + i] = kDark;
    for (int j = 60; j < 100; ++j) boxed[static_cast<size_t>(j) * GS_W + 80] = boxed[static_cast<size_t>(j) * GS_W + 119] = kDark;
    gs_present(boxed.data());
    const Frame frame;
    const std::vector<uint8_t> screen(GS_PIXELS, kLight);
    for (int quality = SCENE_QUALITY_NEAREST; quality <= SCENE_QUALITY_SHARP; ++quality)
        for (const int size : {0, 4, 6}) {
            const std::vector<uint32_t> out = composer.Render(frame.f, quality, size, screen, nullptr);
            CHECK(std::all_of(out.begin(), out.end(), [](uint32_t c) { return Near(c, Rgb(PaletteColor(kLight))); }));
        }
}

void TestSwitchingFiltersLeavesNothingBehind() {
    Composer composer;
    if (!composer.scene) return;
    gs_reset();
    const std::vector<uint8_t> clean = Inventory();
    const Flipped flip(clean, CursorAt(252, 66));
    flip.Present();
    const Frame frame;
    const float pointer[2] = {253.0f, 66.0f};
    const int size = 4;
    std::vector<uint32_t> fresh[3];
    for (int quality = SCENE_QUALITY_NEAREST; quality <= SCENE_QUALITY_SHARP; ++quality) {
        Composer alone;
        fresh[quality] = alone.Render(frame.f, quality, size, flip.picture, nullptr, pointer);
    }
    CHECK(fresh[0] != fresh[1] && fresh[1] != fresh[2]);
    for (const int quality : {SCENE_QUALITY_SHARP, SCENE_QUALITY_BILINEAR, SCENE_QUALITY_NEAREST, SCENE_QUALITY_SHARP,
                              SCENE_QUALITY_NEAREST, SCENE_QUALITY_BILINEAR, SCENE_QUALITY_SHARP})
        CHECK(composer.Render(frame.f, quality, size, flip.picture, nullptr, pointer) == fresh[quality]);

    // A palette that changed while another filter was on is not a fade when Sharp comes back.
    composer.Render(frame.f, SCENE_QUALITY_BILINEAR, size, flip.picture, nullptr);
    for (uint32_t& c : composer.palette) c ^= 0x010101;
    const uint32_t faded = present_scene_get_stats().bypass_fade;
    composer.Render(frame.f, SCENE_QUALITY_SHARP, size, flip.picture, nullptr);
    CHECK(present_scene_get_stats().bypass_fade == faded);
}

void TestRenderSizes() {
    CHECK(present_scene_size_index("640x480") == 0);
    CHECK(present_scene_size_index("800x600") == 1);
    CHECK(present_scene_size_index("3840x2160") == 7);
    CHECK(present_scene_size_index("nonsense") == 1);
    CHECK(present_scene_sizes[5].width == 1440 && present_scene_sizes[5].height == 1080);
    CHECK(present_scene_sizes[7].width == 2880 && present_scene_sizes[7].height == 2160);
}

}  // namespace

int main() {
    TestDecodeRealRows();
    TestDecodeLimits();
    TestRecorderTakesSpritesOut();
    TestRecorderFollowsLightingMirrorAndScale();
    TestRecorderFollowsClippedSprites();
    TestRecorderAppliesThePixelMask();
    TestRecorderRefusesWhatItCannotFollow();
    TestFlipFromAnotherSurfaceIsNotFollowedAndRecovers();
    TestGpuComposesSpritesAtTheRenderResolution();
    TestGpuMirrorsSprites();
    TestEnhancedSpritesAreCachedAndFollowPaletteShadingAndFrames();
    TestTheThreeFiltersRenderDifferently();
    TestCursorIsDrawnFromTheGamesOwnCanvas();
    TestPresentedCursorIsTakenOutWhole();
    TestOneCursorInEveryFilterAndScale();
    TestMouseRedrawMovesOneCursorOverTheIcons();
    TestUnprovenCursorStaysTheGamesOwn();
    TestScreenChangesLeaveNoGhostUnderTheFilters();
    TestSwitchingFiltersLeavesNothingBehind();
    TestRenderSizes();
    sk_test::FinishDump("scene");
    std::printf("gfx scene tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
