// The enhanced renderer without a window: the sprites' run streams, the recorder that follows the blitter, and the GPU
// composition on a WARP device.
#include <windows.h>
#include <d3d11.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "runtime/gfx_scene.h"
#include "runtime/present/present_scene.h"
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
          int skip_x = 0, int skip_y = 0, int visible_w = 0, int visible_h = 0) {
    if (!visible_w) visible_w = sprite.w;
    if (!visible_h) visible_h = sprite.h;
    const gs_blit blit = {visible_w, visible_h, dw, dh, mirror ? 1 : 0, x, y, lut, surface.px.data()};
    const int followed = gs_blit_begin(&blit);
    uint16_t texels[GS_PIXELS];
    sk_sprite_decode(sprite.stream.data(), sprite.stream.size(), sprite.w, sprite.h, texels);
    for (int j = 0; j < dh; ++j)
        for (int i = 0; i < dw; ++i) {
            const int64_t sx_step = ((static_cast<int64_t>(visible_w) << 16) / dw) + 1;
            const int64_t sy_step = ((static_cast<int64_t>(visible_h) << 16) / dh) + 1;
            int sx = std::min<int>(static_cast<int>((i * sx_step) >> 16), visible_w - 1);
            const int sy = skip_y + std::min<int>(static_cast<int>((j * sy_step) >> 16), visible_h - 1);
            if (mirror) sx = visible_w - 1 - sx;
            sx += skip_x;
            const uint16_t t = texels[sy * sprite.w + sx];
            if (!(t & SK_TEXEL_OPAQUE)) continue;
            const uint8_t value = lut[t & 0xFF];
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

void TestRecorderRefusesWhatItCannotFollow() {
    gs_reset();
    Surface surface;
    const Sprite a = MakeSprite(2, 2, {1, 2, 3, 4});
    Draw(surface, a, 10, 10, 2, 2, false, IdentityLut);
    const gs_blit broken = {2, 2, 2, 2, 0, 20, 20, IdentityLut, surface.px.data()};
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
};

uint32_t PaletteColor(int i) { return static_cast<uint32_t>((i * 3) & 255) << 16 | static_cast<uint32_t>((i * 7) & 255) << 8 | static_cast<uint32_t>((i * 11) & 255); }

uint32_t Rgb(uint32_t c) { return c & 0xFFFFFF; }

void TestGpuComposesSpritesAtTheRenderResolution() {
    CHECK(present_scene_compile());
    Gpu gpu;
    if (!gpu.device) {
        std::printf("no WARP device: the scene shader ran compile-only\n");
        return;
    }
    present_scene_t* scene = present_scene_create(gpu.device, gpu.context);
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
    gs_present(surface.px.data());
    gs_frame frame;
    CHECK(gs_acquire(&frame, 0));

    present_scene_input input = {&frame, palette, 800, 600, 0, nullptr};
    CHECK(present_scene_render(scene, &input) != nullptr);
    std::vector<uint32_t> rt(800 * 600);
    CHECK(present_scene_readback(scene, rt.data()));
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
    // What the game drew on the screen after the frame was published (its cursor) is laid over the composition.
    std::vector<uint8_t> shown(frame.presented, frame.presented + GS_PIXELS);
    shown[100 * GS_W + 150] = 99;
    present_scene_input with_cursor = {&frame, palette, 800, 600, 0, shown.data()};
    CHECK(present_scene_render(scene, &with_cursor) != nullptr);
    std::vector<uint32_t> cursor_rt(800 * 600);
    CHECK(present_scene_readback(scene, cursor_rt.data()));
    CHECK(Rgb(cursor_rt[static_cast<size_t>(100.5 * 3.0) * 800 + static_cast<size_t>(150.5 * 2.5)]) == PaletteColor(99));
    CHECK(Rgb(cursor_rt[static_cast<size_t>(100.5 * 3.0) * 800 + static_cast<size_t>(151.5 * 2.5)]) == PaletteColor(5));
    CHECK(present_scene_render(scene, &input) != nullptr); // and nothing is left of it once the screen matches again
    CHECK(present_scene_readback(scene, rt.data()));
    CHECK(Rgb(at(150.5, 100.5)) == PaletteColor(5));
    // Every render resolution is the same renderer: the picture keeps its shape and its content at each size.
    for (int i = 0; i < PRESENT_SCENE_SIZES; ++i) {
        const present_scene_size& size = present_scene_sizes[i];
        CHECK(size.width * 3 == size.height * 4);
        present_scene_input sized = {&frame, palette, size.width, size.height, 1, nullptr};
        CHECK(present_scene_render(scene, &sized) != nullptr);
        std::vector<uint32_t> big(static_cast<size_t>(size.width) * size.height);
        CHECK(present_scene_readback(scene, big.data()));
        const size_t background = static_cast<size_t>(100.5 * size.height / double{GS_H}) * size.width + static_cast<size_t>(50.5 * size.width / double{GS_W});
        const size_t foreign = static_cast<size_t>(22.5 * size.height / double{GS_H}) * size.width + static_cast<size_t>(22.5 * size.width / double{GS_W});
        CHECK(Rgb(big[background]) == PaletteColor(5));
        CHECK(Rgb(big[foreign]) == PaletteColor(77));
    }
    CHECK(!present_scene_render(scene, nullptr)); // no frame, no picture
    gs_release(&frame);
    gs_reset();
    present_scene_destroy(scene);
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
    TestRecorderRefusesWhatItCannotFollow();
    TestGpuComposesSpritesAtTheRenderResolution();
    TestRenderSizes();
    std::printf("gfx scene tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
