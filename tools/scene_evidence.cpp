// Replays one captured frame of blits (SKBLIT04, from stonekeep --gfx-trace) through the enhanced renderer on a WARP
// device, with no window, and writes the picture four ways from the same state: the 320x200 framebuffer, that
// framebuffer enlarged by Bilinear and by Catmull-Rom, and the sprites composed at the render resolution.
//   stonekeep_scene_evidence <blits.bin> <mem.bin> <palette.bin> <out-dir> [tick]
//   stonekeep_scene_evidence --capture <scene_capture_N> <out-dir> [render-size index]
#include <d3d11.h>
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include "runtime/gfx_scene.h"
#include "runtime/present/present_scene.h"
#include "runtime/sprite_decode.h"

namespace {

constexpr uint32_t kBackBuffer = 0x663070;

std::vector<uint8_t> ReadFile(const char* path) {
    std::ifstream f(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), {});
}

struct Record {
    uint32_t tick, x, y, w, h;
    uint32_t desc[16], globals[48];
    std::vector<uint8_t> before, after, stream;
    struct Store {
        uint32_t source, dest;
        uint8_t pixel, stored, count, pad;
    };
    std::vector<Store> stores;
};

bool ParseTrace(const std::vector<uint8_t>& d, std::vector<Record>* out) {
    if (d.size() < 8 || std::memcmp(d.data(), "SKBLIT04", 8) != 0) return false;
    size_t p = 8;
    while (p + 7 * 4 + 0x40 + 0xC0 <= d.size()) {
        Record r;
        uint32_t head[7];
        std::memcpy(head, &d[p], sizeof head);
        r.tick = head[0];
        r.x = head[3];
        r.y = head[4];
        r.w = head[5];
        r.h = head[6];
        std::memcpy(r.desc, &d[p + 28], sizeof r.desc);
        std::memcpy(r.globals, &d[p + 28 + 0x40], sizeof r.globals);
        p += 7 * 4 + 0x40 + 0xC0;
        const size_t n = static_cast<size_t>(r.w) * r.h;
        if (p + 2 * n + 4 > d.size()) return false;
        r.before.assign(d.begin() + p, d.begin() + p + n);
        r.after.assign(d.begin() + p + n, d.begin() + p + 2 * n);
        p += 2 * n;
        uint32_t count;
        std::memcpy(&count, &d[p], 4);
        p += 4;
        if (p + static_cast<size_t>(count) * 12 > d.size()) return false;
        r.stores.resize(count);
        std::memcpy(r.stores.data(), &d[p], static_cast<size_t>(count) * 12);
        p += static_cast<size_t>(count) * 12;
        const size_t source = static_cast<uint64_t>(r.desc[6]) * r.desc[7] <= 64000 ? r.desc[6] * r.desc[7] : 0;
        if (p + source > d.size()) return false;
        r.stream.assign(d.begin() + p, d.begin() + p + source);
        p += source;
        out->push_back(std::move(r));
    }
    return true;
}

struct Memory {
    std::vector<uint8_t> bytes;
    std::vector<std::pair<uint32_t, size_t>> pages;
    bool Load(const char* path) {
        bytes = ReadFile(path);
        if (bytes.size() < 8 || std::memcmp(bytes.data(), "SKMEM001", 8) != 0) return false;
        for (size_t p = 8; p + 8 <= bytes.size();) {
            uint32_t va, n;
            std::memcpy(&va, &bytes[p], 4);
            std::memcpy(&n, &bytes[p + 4], 4);
            pages.emplace_back(va, p + 8);
            p += 8 + n;
        }
        return true;
    }
    void Read(uint32_t va, uint8_t* out, size_t n) const {
        for (size_t i = 0; i < n; ++i) {
            const uint32_t at = va + static_cast<uint32_t>(i), base = at & ~0xFFFu;
            out[i] = 0;
            for (const auto& page : pages)
                if (page.first == base) out[i] = bytes[page.second + (at - base)];
        }
    }
};

void WriteBmp(const std::string& path, const std::vector<uint32_t>& px, int w, int h) {
    const int row = (w * 3 + 3) & ~3;
    unsigned char hd[54] = {'B', 'M'};
    *reinterpret_cast<uint32_t*>(&hd[2]) = 54 + row * h;
    *reinterpret_cast<uint32_t*>(&hd[10]) = 54;
    *reinterpret_cast<uint32_t*>(&hd[14]) = 40;
    *reinterpret_cast<int32_t*>(&hd[18]) = w;
    *reinterpret_cast<int32_t*>(&hd[22]) = h;
    *reinterpret_cast<uint16_t*>(&hd[26]) = 1;
    *reinterpret_cast<uint16_t*>(&hd[28]) = 24;
    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<char*>(hd), 54);
    std::vector<unsigned char> line(static_cast<size_t>(row));
    for (int y = h - 1; y >= 0; --y) {
        for (int x = 0; x < w; ++x) {
            const uint32_t c = px[static_cast<size_t>(y) * w + x];
            line[x * 3] = c & 255;
            line[x * 3 + 1] = (c >> 8) & 255;
            line[x * 3 + 2] = (c >> 16) & 255;
        }
        f.write(reinterpret_cast<char*>(line.data()), row);
    }
}

using Image = std::vector<uint32_t>;

Image ToRgb(const uint8_t* indices, const uint32_t* palette) {
    Image out(GS_PIXELS);
    for (int i = 0; i < GS_PIXELS; ++i) out[i] = palette[indices[i]];
    return out;
}

float Channel(uint32_t c, int s) { return static_cast<float>((c >> s) & 255); }

// The scaling shader's Bilinear and Catmull-Rom (present_d3d.c) in the same arithmetic, on the CPU.
Image Enlarge(const Image& src, int w, int h, bool catmull) {
    Image out(static_cast<size_t>(w) * h);
    auto fetch = [&](int x, int y, int s) {
        x = std::clamp(x, 0, GS_W - 1);
        y = std::clamp(y, 0, GS_H - 1);
        return Channel(src[static_cast<size_t>(y) * GS_W + x], s);
    };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float u = (x + 0.5f) * static_cast<float>(GS_W) / w, v = (y + 0.5f) * static_cast<float>(GS_H) / h;
            const float tx = u - 0.5f, ty = v - 0.5f;
            const int bx = static_cast<int>(std::floor(tx)), by = static_cast<int>(std::floor(ty));
            const float ax = tx - bx, ay = ty - by;
            uint32_t rgb = 0;
            for (int s = 16; s >= 0; s -= 8) {
                float value;
                if (!catmull) {
                    value = (fetch(bx, by, s) * (1 - ax) + fetch(bx + 1, by, s) * ax) * (1 - ay) +
                            (fetch(bx, by + 1, s) * (1 - ax) + fetch(bx + 1, by + 1, s) * ax) * ay;
                } else {
                    const float wx[4] = {((-0.5f * ax + 1.0f) * ax - 0.5f) * ax, (1.5f * ax - 2.5f) * ax * ax + 1.0f,
                                         ((-1.5f * ax + 2.0f) * ax + 0.5f) * ax, (0.5f * ax - 0.5f) * ax * ax};
                    const float wy[4] = {((-0.5f * ay + 1.0f) * ay - 0.5f) * ay, (1.5f * ay - 2.5f) * ay * ay + 1.0f,
                                         ((-1.5f * ay + 2.0f) * ay + 0.5f) * ay, (0.5f * ay - 0.5f) * ay * ay};
                    float sum = 0, lo = 1e9f, hi = -1e9f;
                    for (int j = 0; j < 4; ++j) {
                        float row = 0;
                        for (int k = 0; k < 4; ++k) {
                            const float c = fetch(bx + k - 1, by + j - 1, s);
                            row += c * wx[k];
                            if ((j == 1 || j == 2) && (k == 1 || k == 2)) {
                                lo = std::min(lo, c);
                                hi = std::max(hi, c);
                            }
                        }
                        sum += row * wy[j];
                    }
                    value = std::clamp(sum, lo, hi);
                }
                rgb = rgb << 8 | static_cast<uint32_t>(std::clamp(value + 0.5f, 0.0f, 255.0f));
            }
            out[static_cast<size_t>(y) * w + x] = rgb;
        }
    return out;
}

Image Crop(const Image& src, int w, int x0, int y0, int cw, int ch) {
    Image out(static_cast<size_t>(cw) * ch);
    for (int y = 0; y < ch; ++y)
        std::memcpy(&out[static_cast<size_t>(y) * cw], &src[static_cast<size_t>(y0 + y) * w + x0], static_cast<size_t>(cw) * 4);
    return out;
}

// The source columns (or rows) a blit's own 320x200 raster samples when it maps `source` of them onto `dest`.
int Sampled(int source, int dest) {
    std::vector<bool> used(static_cast<size_t>(source), false);
    const int64_t step = ((static_cast<int64_t>(source) << 16) / dest) + 1;
    for (int i = 0; i < dest; ++i) used[static_cast<size_t>(std::min<int64_t>((i * step) >> 16, source - 1))] = true;
    return static_cast<int>(std::count(used.begin(), used.end(), true));
}

bool Replay(const std::vector<Record>& records, const Memory& memory, uint32_t tick, std::vector<uint8_t>* surface_out, int* followed_out,
            int* skipped_out) {
    std::vector<uint8_t>& surface = *surface_out;
    int& followed = *followed_out;
    int& skipped = *skipped_out;
    gs_reset();
    for (const Record& r : records) {
        if (r.tick != tick) continue;
        const int dx = static_cast<int>(r.x), dy = static_cast<int>(r.y), w = static_cast<int>(r.w), h = static_cast<int>(r.h);
        for (int row = 0; row < h; ++row) std::memcpy(&surface[static_cast<size_t>(dy + row) * GS_W + dx], &r.before[static_cast<size_t>(row) * w], static_cast<size_t>(w));
        uint8_t lut[256];
        memory.Read(r.desc[10] & ~0xFFu, lut, 256);
        // The capture kept w*h source bytes; the run stream of an opaque sprite is a few bytes longer. The bytes past
        // the copy are the pixels the executor read, so they are taken from its stores.
        std::vector<uint8_t> stream = r.stream;
        for (const auto& s : r.stores) {
            const size_t at = s.source - r.desc[0];
            if (at >= stream.size() && at < 70000) stream.resize(at + 1, 0);
            if (at >= r.stream.size() && at < stream.size()) stream[at] = s.pixel;
        }
        const gs_blit blit = {static_cast<int>(r.desc[6]), static_cast<int>(r.desc[7]), w, h, static_cast<int>(r.desc[11] & 1),
                              dx, dy, lut, surface.data()};
        const int stride = static_cast<int>(r.globals[10]), skip_x = static_cast<int>(r.globals[11]), skip_y = static_cast<int>(r.globals[12]);
        static uint16_t trial[GS_PIXELS];
        const int rows = skip_y + static_cast<int>(r.desc[7]);
        const bool decodes = stride > 0 && static_cast<size_t>(stride) * rows <= GS_PIXELS &&
                             sk_sprite_decode_prefix(stream.data(), stream.size(), stride, rows,
                                                     static_cast<size_t>(rows - 1) * stride + skip_x + r.desc[6], trial) >= 0;
        const bool ok = decodes && gs_blit_begin(&blit) != 0;
        for (const auto& s : r.stores) {
            for (int i = 0; i < s.count; ++i) surface[s.dest - kBackBuffer + i] = s.stored;
            if (ok) gs_store(s.dest - kBackBuffer, s.stored, s.count);
        }
        if (ok) {
            const gs_source source = {stream.data(), stream.size(), stride, skip_x, skip_y};
            gs_blit_end(&source);
            ++followed;
        } else {
            ++skipped;
        }
    }
    gs_present(surface.data());
    return true;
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


// ---- a capture folder of the running game (Alt+F8): blits.bin + memory.bin + palette.bin + original.bmp, and scene.bin when the
// game that wrote it had one. The pictures are made with the compositor the window uses.

bool ReadBmpRgb(const std::string& path, std::vector<uint32_t>* rgb) {
    const std::vector<uint8_t> d = ReadFile(path.c_str());
    if (d.size() < 54 || d[0] != 'B' || d[1] != 'M') return false;
    uint32_t offset;
    int32_t w, h;
    uint16_t bpp;
    std::memcpy(&offset, &d[10], 4);
    std::memcpy(&w, &d[18], 4);
    std::memcpy(&h, &d[22], 4);
    std::memcpy(&bpp, &d[28], 2);
    if (bpp != 24 || w != GS_W || h != GS_H) return false;
    const size_t row = (static_cast<size_t>(w) * 3 + 3) & ~static_cast<size_t>(3);
    rgb->assign(GS_PIXELS, 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint8_t* p = &d[offset + static_cast<size_t>(h - 1 - y) * row + static_cast<size_t>(x) * 3];
            (*rgb)[static_cast<size_t>(y) * w + x] = static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[1]) << 8 | p[0];
        }
    return true;
}

gs_cursor_state CursorFromMemory(const Memory& memory) {
    gs_cursor_state state;
    uint16_t drawn;
    uint32_t surface, x, y;
    memory.Read(GS_CURSOR_DRAWN_VA, reinterpret_cast<uint8_t*>(&drawn), 2);
    memory.Read(GS_CURSOR_SURFACE_VA, reinterpret_cast<uint8_t*>(&surface), 4);
    memory.Read(GS_CURSOR_X_VA, reinterpret_cast<uint8_t*>(&x), 4);
    memory.Read(GS_CURSOR_Y_VA, reinterpret_cast<uint8_t*>(&y), 4);
    state.visible = drawn != 0 && surface == GS_VGA_VA;
    state.x = static_cast<int>(x);
    state.y = static_cast<int>(y);
    memory.Read(GS_CURSOR_CANVAS_VA, state.canvas, sizeof state.canvas);
    return state;
}

gs_texture* NewTexture(int w, int h) {
    static uint32_t next_id = 0x40000000u;
    gs_texture* t = static_cast<gs_texture*>(std::calloc(1, sizeof *t + (static_cast<size_t>(w) * h) * sizeof t->texels[0]));
    t->refs = 1;
    t->id = next_id++;
    t->w = w;
    t->h = h;
    return t;
}

// SKSCENE01, as gs_write_scene writes it.
bool LoadSceneFile(const std::string& path, gs_frame* frame, std::vector<uint8_t>* shown, gs_cursor_state* cursor) {
    const std::vector<uint8_t> d = ReadFile(path.c_str());
    if (d.size() < 16 || std::memcmp(d.data(), "SKSCENE01", 8) != 0) return false;
    size_t p = 8;
    auto take = [&](void* out, size_t n) {
        if (p + n > d.size()) return false;
        std::memcpy(out, &d[p], n);
        p += n;
        return true;
    };
    uint32_t head[2];
    if (!take(head, 8) || head[1] > GS_MAX_CMDS) return false;
    std::memset(frame, 0, sizeof *frame);
    frame->serial = head[0];
    frame->count = static_cast<int>(head[1]);
    for (int k = 0; k < frame->count; ++k) {
        gs_cmd& c = frame->cmds[k];
        int32_t g[15];
        if (!take(g, sizeof g) || !take(c.lut, GS_LUT) || g[13] <= 0 || g[14] <= 0 || g[13] * g[14] > GS_PIXELS) return false;
        c.x = g[0]; c.y = g[1]; c.dw = g[2]; c.dh = g[3]; c.win_x = g[4]; c.win_y = g[5]; c.win_w = g[6]; c.win_h = g[7];
        c.mirror = g[8]; c.clip_l = g[9]; c.clip_t = g[10]; c.clip_r = g[11]; c.clip_b = g[12];
        c.texture = NewTexture(g[13], g[14]);
        if (!take(c.texture->texels, static_cast<size_t>(g[13]) * g[14] * 2)) return false;
    }
    shown->assign(GS_PIXELS, 0);
    return take(frame->base, GS_PIXELS) && take(frame->foreign, GS_PIXELS * 2) && take(frame->presented, GS_PIXELS) &&
           take(shown->data(), GS_PIXELS) && take(cursor, sizeof *cursor);
}

Image NearestEnlarge(const Image& src, int w, int h) {
    Image out(static_cast<size_t>(w) * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) out[static_cast<size_t>(y) * w + x] = src[static_cast<size_t>(y * GS_H / h) * GS_W + x * GS_W / w];
    return out;
}

Image Region(const Image& src, int w, int x0, int y0, int cw, int ch) {
    Image out(static_cast<size_t>(cw) * ch, 0);
    for (int y = 0; y < ch; ++y)
        for (int x = 0; x < cw; ++x) {
            const int sx = x0 + x, sy = y0 + y;
            if (sx >= 0 && sx < w && sy >= 0 && static_cast<size_t>(sy) * w + sx < src.size()) out[static_cast<size_t>(y) * cw + x] = src[static_cast<size_t>(sy) * w + sx];
        }
    return out;
}

int RunCapture(const std::string& dir, const std::string& out, int size_index) {
    const present_scene_size& size = present_scene_sizes[size_index];
    const std::vector<uint8_t> pal = ReadFile((dir + "/palette.bin").c_str());
    if (pal.size() != 768) {
        std::fprintf(stderr, "palette.bin is missing or not 256 RGB triples\n");
        return 2;
    }
    uint32_t palette[256];
    for (int i = 0; i < 256; ++i) palette[i] = pal[i * 3] << 16 | pal[i * 3 + 1] << 8 | pal[i * 3 + 2];

    gs_frame frame;
    std::vector<uint8_t> shown;
    gs_cursor_state cursor;
    std::memset(&cursor, 0, sizeof cursor);
    std::string source;
    Memory memory;
    if (LoadSceneFile(dir + "/scene.bin", &frame, &shown, &cursor)) {
        source = "scene.bin (the last published frame, the screen and the cursor of one instant)";
    } else {
        std::vector<Record> records;
        if (!ParseTrace(ReadFile((dir + "/blits.bin").c_str()), &records) || !memory.Load((dir + "/memory.bin").c_str())) {
            std::fprintf(stderr, "cannot read blits.bin and memory.bin\n");
            return 2;
        }
        std::vector<uint8_t> surface(GS_PIXELS);
        memory.Read(kBackBuffer, surface.data(), GS_PIXELS);
        int followed = 0, skipped = 0;
        Replay(records, memory, records.empty() ? 0 : records.back().tick, &surface, &followed, &skipped);
        if (!gs_acquire(&frame, 0)) {
            std::fprintf(stderr, "no frame\n");
            return 1;
        }
        char text[160];
        std::snprintf(text, sizeof text, "blits.bin + memory.bin (%zu blits recorded, %d followed, %d kept as drawn)", records.size(), followed, skipped);
        source = text;
        cursor = CursorFromMemory(memory);
        std::vector<uint32_t> screen;
        if (!ReadBmpRgb(dir + "/original.bmp", &screen)) {
            std::fprintf(stderr, "original.bmp is not a 320x200 24-bit picture\n");
            return 2;
        }
        std::map<uint32_t, uint8_t> index_of;
        for (int i = 255; i >= 0; --i) index_of[palette[i]] = static_cast<uint8_t>(i);
        shown.assign(GS_PIXELS, 0);
        for (int i = 0; i < GS_PIXELS; ++i) shown[i] = index_of.count(screen[i]) ? index_of[screen[i]] : 0;
    }
    std::printf("%s: %s\n", dir.c_str(), source.c_str());

    // The cursor's pixels as the game drew them must be the screen's.
    gs_reset();
    gs_present(frame.presented);
    gs_cursor_update(&cursor);
    gs_overlay overlay;
    const bool cursor_known = gs_overlay_acquire(&overlay) != 0;
    int covered = 0, same = 0;
    if (cursor_known)
        for (int i = 0; i < GS_PIXELS; ++i)
            if (overlay.mask[i]) {
                ++covered;
                same += shown[i] == overlay.mask[i];
            }
    std::printf("cursor: %s at (%d,%d), %d canvas pixels on the screen, %d (%.1f%%) are the screen's\n", cursor.visible ? "drawn" : "not drawn",
                cursor.x, cursor.y, covered, same, covered ? 100.0 * same / covered : 100.0);

    // What the parts replay as, against the picture the game had published, and what changed on the screen after it.
    std::vector<uint8_t> raster(GS_PIXELS);
    gs_raster(&frame, raster.data());
    int replay_off = 0, screen_off = 0;
    Image divergence(GS_PIXELS);
    const Image shown_rgb = [&] {
        Image rgb(GS_PIXELS);
        for (int i = 0; i < GS_PIXELS; ++i) rgb[i] = palette[shown[i]];
        return rgb;
    }();
    for (int i = 0; i < GS_PIXELS; ++i) {
        const bool replay = raster[i] != frame.presented[i], screen_changed = shown[i] != frame.presented[i];
        replay_off += replay;
        screen_off += screen_changed;
        divergence[i] = replay && screen_changed ? 0xFFFF00u : replay ? 0xFF0000u : screen_changed ? 0x00FF00u : (shown_rgb[i] >> 1) & 0x7F7F7F;
    }
    std::printf("parts replay: %d of %d pixels differ from the published picture (red); the screen differs from it on %d (green)\n", replay_off,
                GS_PIXELS, screen_off);
    WriteBmp(out + "/D_divergence_320x200.bmp", divergence, GS_W, GS_H);

    Gpu gpu;
    if (!gpu.device) {
        std::printf("no WARP device\n");
        return 1;
    }
    present_scene_t* scene = present_scene_create(gpu.device, gpu.context);
    if (!scene) {
        std::printf("scene: %s\n", present_scene_error());
        return 1;
    }
    const int w = size.width, h = size.height;
    WriteBmp(out + "/A_original_" + size.key + ".bmp", NearestEnlarge(shown_rgb, w, h), w, h);
    Image before(static_cast<size_t>(w) * h), after(static_cast<size_t>(w) * h);
    present_scene_input input = {&frame, palette, w, h, 1, shown.data(), nullptr};
    if (!present_scene_render(scene, &input) || !present_scene_readback(scene, before.data())) {
        std::printf("render: %s\n", present_scene_error());
        return 1;
    }
    WriteBmp(out + "/B_enhanced_cursor_from_framebuffer_" + size.key + ".bmp", before, w, h);
    input.overlay = cursor_known ? &overlay : nullptr;
    if (!present_scene_render(scene, &input) || !present_scene_readback(scene, after.data())) {
        std::printf("render: %s\n", present_scene_error());
        return 1;
    }
    WriteBmp(out + "/C_enhanced_cursor_independent_" + size.key + ".bmp", after, w, h);
    const present_scene_stats stats = present_scene_get_stats();
    std::printf("enhanced %s: %u sprites drawn from the cache, %u directly, %u cursor draws, %u cursor frames rejected\n", size.key, stats.enhanced_draws,
                stats.direct_draws, stats.overlay_draws, stats.cursor_rejected);
    if (cursor_known) {
        const double sx = static_cast<double>(w) / double{GS_W}, sy = static_cast<double>(h) / double{GS_H};
        const int x0 = static_cast<int>((cursor.x - 14) * sx), y0 = static_cast<int>((cursor.y - 14) * sy);
        const int cw = static_cast<int>(36 * sx), ch = static_cast<int>(36 * sy);
        const Image a = Region(NearestEnlarge(shown_rgb, w, h), w, x0, y0, cw, ch), b = Region(before, w, x0, y0, cw, ch), c = Region(after, w, x0, y0, cw, ch);
        Image sheet(static_cast<size_t>(cw) * 3 * ch);
        for (int y = 0; y < ch; ++y) {
            std::memcpy(&sheet[static_cast<size_t>(y) * cw * 3], &a[static_cast<size_t>(y) * cw], static_cast<size_t>(cw) * 4);
            std::memcpy(&sheet[static_cast<size_t>(y) * cw * 3 + cw], &b[static_cast<size_t>(y) * cw], static_cast<size_t>(cw) * 4);
            std::memcpy(&sheet[static_cast<size_t>(y) * cw * 3 + 2 * cw], &c[static_cast<size_t>(y) * cw], static_cast<size_t>(cw) * 4);
        }
        WriteBmp(out + "/cursor_detail_original_before_after.bmp", sheet, cw * 3, ch);
    }
    if (cursor_known) gs_overlay_release(&overlay);
    gs_release(&frame);
    present_scene_destroy(scene);
    gs_reset();
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc >= 4 && std::strcmp(argv[1], "--capture") == 0) return RunCapture(argv[2], argv[3], argc > 4 ? std::clamp(std::atoi(argv[4]), 0, PRESENT_SCENE_SIZES - 1) : 5);
    if (argc < 5) {
        std::fprintf(stderr, "usage: %s <blits.bin> <mem.bin> <palette.bin> <out-dir> [tick]\n", argv[0]);
        return 2;
    }
    std::vector<Record> records;
    Memory memory;
    if (!ParseTrace(ReadFile(argv[1]), &records) || !memory.Load(argv[2])) {
        std::fprintf(stderr, "cannot read the capture\n");
        return 2;
    }
    const std::vector<uint8_t> pal = ReadFile(argv[3]);
    if (pal.size() != 768) {
        std::fprintf(stderr, "palette.bin is 256 RGB triples\n");
        return 2;
    }
    uint32_t palette[256];
    for (int i = 0; i < 256; ++i) palette[i] = pal[i * 3] << 16 | pal[i * 3 + 1] << 8 | pal[i * 3 + 2];
    const std::string out = argv[4];
    uint32_t tick = records.empty() ? 0 : records.back().tick;
    if (argc > 5) tick = static_cast<uint32_t>(std::atoi(argv[5]));

    std::vector<uint8_t> final_surface(GS_PIXELS);
    memory.Read(kBackBuffer, final_surface.data(), GS_PIXELS);
    std::vector<uint8_t> surface = final_surface;

    int followed = 0, skipped = 0;
    Replay(records, memory, tick, &surface, &followed, &skipped);
    std::printf("tick %u: %d blits followed from their decompressed sources, %d kept as the game drew them (the capture holds only a prefix of their source)\n", tick, followed, skipped);
    gs_frame frame;
    if (!gs_acquire(&frame, 0)) {
        std::printf("no frame\n");
        return 1;
    }
    std::vector<uint8_t> raster(GS_PIXELS);
    gs_raster(&frame, raster.data());
    int same_surface = 0, same_final = 0;
    for (int i = 0; i < GS_PIXELS; ++i) {
        same_surface += raster[i] == surface[i];
        same_final += raster[i] == final_surface[i];
    }
    std::printf("320x200 replay of the parts equals the executor's picture on %.3f%% of pixels (%d differ), the game's final framebuffer on %.3f%%\n",
                100.0 * same_surface / double{GS_PIXELS}, GS_PIXELS - same_surface, 100.0 * same_final / double{GS_PIXELS});
    for (int k = 0; k < frame.count; ++k) {
        const gs_cmd& c = frame.cmds[k];
        int match = 0, total = 0;
        for (int y = c.clip_t; y < c.clip_b; ++y)
            for (int x = c.clip_l; x < c.clip_r; ++x) {
                ++total;
                match += raster[y * GS_W + x] == surface[y * GS_W + x];
            }
        std::printf("  blit %2d  source %3dx%-3d -> %3dx%-3d at (%3d,%3d)%s  %s  %5.1f%% of its pixels replay exactly\n", k,
                    c.texture->w, c.texture->h, c.dw, c.dh, c.x, c.y, c.mirror ? " mirrored" : "         ",
                    (c.texture->w != c.dw || c.texture->h != c.dh) ? "scaled  " : "1:1     ", 100.0 * match / std::max(1, total));
    }

    Gpu gpu;
    if (!gpu.device) {
        std::printf("no WARP device\n");
        return 1;
    }
    present_scene_t* scene = present_scene_create(gpu.device, gpu.context);
    if (!scene) {
        std::printf("scene: %s\n", present_scene_error());
        return 1;
    }
    const Image original = ToRgb(surface.data(), palette);
    WriteBmp(out + "/original_320x200.bmp", original, GS_W, GS_H);
    const int sizes[] = {1, 3, 5, 7};
    for (int index : sizes) {
        const present_scene_size& size = present_scene_sizes[index];
        const present_scene_input input = {&frame, palette, size.width, size.height, 1, nullptr, nullptr};
        if (!present_scene_render(scene, &input)) {
            std::printf("render %s: %s\n", size.key, present_scene_error());
            return 1;
        }
        Image enhanced(static_cast<size_t>(size.width) * size.height);
        present_scene_readback(scene, enhanced.data());
        WriteBmp(out + "/enhanced_" + size.key + ".bmp", enhanced, size.width, size.height);
        std::printf("enhanced %s composed on the GPU as %dx%d\n", size.key, size.width, size.height);
        if (index != 1) continue;
        const Image bilinear = Enlarge(original, size.width, size.height, false);
        const Image catmull = Enlarge(original, size.width, size.height, true);
        WriteBmp(out + "/bilinear_800x600.bmp", bilinear, size.width, size.height);
        WriteBmp(out + "/catmull_800x600.bmp", catmull, size.width, size.height);
        for (int k = 0; k < frame.count; ++k) {
            const gs_cmd& c = frame.cmds[k];
            if (c.texture->w == c.dw && c.texture->h == c.dh) continue;
            const int x0 = static_cast<int>(c.clip_l * 2.5), y0 = c.clip_t * 3;
            const int cw = std::min(static_cast<int>((c.clip_r - c.clip_l) * 2.5), size.width - x0), ch = std::min((c.clip_b - c.clip_t) * 3, size.height - y0);
            const Image a = Crop(bilinear, size.width, x0, y0, cw, ch), b = Crop(catmull, size.width, x0, y0, cw, ch), e = Crop(enhanced, size.width, x0, y0, cw, ch);
            std::printf("  scaled blit %d: the 320x200 raster samples %d of the source's %d columns and %d of its %d rows; the render composes all of them\n", k,
                        Sampled(c.win_w, c.dw), c.win_w, Sampled(c.win_h, c.dh), c.win_h);
            Image sheet(static_cast<size_t>(cw) * 3 * ch);
            for (int y = 0; y < ch; ++y) {
                std::memcpy(&sheet[static_cast<size_t>(y) * cw * 3], &a[static_cast<size_t>(y) * cw], static_cast<size_t>(cw) * 4);
                std::memcpy(&sheet[static_cast<size_t>(y) * cw * 3 + cw], &b[static_cast<size_t>(y) * cw], static_cast<size_t>(cw) * 4);
                std::memcpy(&sheet[static_cast<size_t>(y) * cw * 3 + 2 * cw], &e[static_cast<size_t>(y) * cw], static_cast<size_t>(cw) * 4);
            }
            WriteBmp(out + "/detail_blit" + std::to_string(k) + "_bilinear_catmull_enhanced.bmp", sheet, cw * 3, ch);
        }
    }
    gs_release(&frame);
    present_scene_destroy(scene);
    gs_reset();
    return 0;
}
