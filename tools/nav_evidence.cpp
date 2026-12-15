// The compass, the minimap, the objective's waypoint and the Map & Objectives panel as the game draws them: a capture's guest
// memory (SKMEM001) through the navigation source, the waypoint's route search and the real overlay (op_draw) on a WARP device
// (Windows) or SDL GPU's offscreen Vulkan device (Linux) with no window, over the capture's own picture. Writes a BMP and prints the snapshot and the route as JSON. Never writes the
// capture.
//   stonekeep_nav_evidence <memory.bin> <out.bmp> [--background original.bmp] [--size WxH] [--no-compass] [--no-minimap]
//                          [--reveal] [--menu] [--direction 0-3] [--turn delta,phase] [--poke VA=hexbytes]...
//                          [--waypoint x,y[,facing] | --objective ID] [--done ID,...] [--lang tag] [--route] [--text]
//                          [--enemies] [--notice updated|completed] [--seen-open x,y,side]... [--map] [--centre x,y] [--zoom 0-3]
//   stonekeep_nav_evidence --self-test [dir]   the same overlay over a level of its own, checked pixel by pixel
// An <out.bmp> of "-" prints the JSON and draws nothing.
#ifdef _WIN32
#include <d3d11.h>
#include <windows.h>
#else
#include <SDL3/SDL.h>
#endif

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include "runtime/compass_policy.h"
#include "runtime/minimap.h"
#include "runtime/navigation.h"
#include "runtime/objective_policy.h"
#include "runtime/objectives.h"
#include "runtime/overlay_panel.h"
#include "runtime/route.h"
#include "runtime/settings_menu.h"
#include "runtime/waypoint.h"

namespace {

struct Dump {
    std::map<uint32_t, std::vector<uint8_t>> pages;
    std::deque<std::vector<uint8_t>> spans;
};

bool LoadDump(const char* path, Dump* d) {
    std::ifstream f(path, std::ios::binary);
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), {});
    if (data.size() < 8 || std::memcmp(data.data(), "SKMEM001", 8)) return false;
    for (size_t at = 8; at + 8 <= data.size();) {
        uint32_t va, length;
        std::memcpy(&va, &data[at], 4);
        std::memcpy(&length, &data[at + 4], 4);
        if (length != 4096 || at + 8 + length > data.size()) return false;
        d->pages[va].assign(data.begin() + static_cast<long>(at + 8), data.begin() + static_cast<long>(at + 8 + length));
        at += 8 + length;
    }
    return true;
}

uint8_t* Byte(Dump* d, uint32_t va) {
    std::vector<uint8_t>& page = d->pages[va & ~0xFFFu];
    if (page.empty()) page.assign(4096, 0);
    return &page[va & 0xFFFu];
}

const uint8_t* MapDump(void* user, uint32_t va, uint32_t size) {
    Dump* d = static_cast<Dump*>(user);
    if (va < 0x1000 || size == 0 || static_cast<uint64_t>(va) + size > 0x04000000u - 0x10000u) return nullptr;
    // The planner holds one mapping while it reads others: each must stay valid.
    if ((va & 0xFFFu) + size <= 4096u) return Byte(d, va);
    std::vector<uint8_t>& span = d->spans.emplace_back(size);
    for (uint32_t i = 0; i < size; ++i) span[i] = *Byte(d, va + i);
    return span.data();
}

bool ReadBmp(const char* path, std::vector<uint32_t>* px, int* w, int* h) {
    std::ifstream f(path, std::ios::binary);
    std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), {});
    if (b.size() < 54 || b[0] != 'B' || b[1] != 'M') return false;
    uint32_t offset;
    int32_t width, height;
    uint16_t bpp;
    std::memcpy(&offset, &b[10], 4);
    std::memcpy(&width, &b[18], 4);
    std::memcpy(&height, &b[22], 4);
    std::memcpy(&bpp, &b[28], 2);
    if (bpp != 24 || width <= 0 || height == 0) return false;
    const int rows = height < 0 ? -height : height, row = (width * 3 + 3) & ~3;
    if (b.size() < offset + static_cast<size_t>(row) * rows) return false;
    px->assign(static_cast<size_t>(width) * rows, 0);
    for (int y = 0; y < rows; ++y) {
        const uint8_t* line = &b[offset + static_cast<size_t>(height < 0 ? y : rows - 1 - y) * row];
        for (int x = 0; x < width; ++x)
            (*px)[static_cast<size_t>(y) * width + x] = 0xFF000000u | line[x * 3] << 16 | line[x * 3 + 1] << 8 | line[x * 3 + 2]; // R8G8B8A8
    }
    *w = width;
    *h = rows;
    return true;
}

bool WriteBmp(const char* path, const std::vector<uint32_t>& rgba, int w, int h) {
    const int row = (w * 3 + 3) & ~3, size = 54 + row * h;
    uint8_t header[54] = {'B', 'M'};
    std::memcpy(&header[2], &size, 4);
    header[10] = 54;
    header[14] = 40;
    std::memcpy(&header[18], &w, 4);
    std::memcpy(&header[22], &h, 4);
    header[26] = 1;
    header[28] = 24;
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(reinterpret_cast<const char*>(header), 54);
    std::vector<uint8_t> line(static_cast<size_t>(row));
    for (int y = h - 1; y >= 0; --y) {
        std::fill(line.begin(), line.end(), 0);
        for (int x = 0; x < w; ++x) {
            const uint32_t c = rgba[static_cast<size_t>(y) * w + x]; // R8G8B8A8 in memory: 0xAABBGGRR
            line[x * 3] = static_cast<uint8_t>(c >> 16);
            line[x * 3 + 1] = static_cast<uint8_t>(c >> 8);
            line[x * 3 + 2] = static_cast<uint8_t>(c);
        }
        f.write(reinterpret_cast<const char*>(line.data()), row);
    }
    return static_cast<bool>(f);
}

void PrintJson(const nav_snapshot_t& s) {
    int visited = 0, open = 0, walls = 0, closed = 0, opened = 0;
    for (int i = 0; i < s.width * s.height; ++i) {
        visited += (s.cells[i].flags & NAV_CELL_VISITED) && !(s.cells[i].flags & NAV_CELL_VOID);
        open += nav_cell_open(s.cells[i]);
        for (int d = 0; d < 4; ++d) {
            const nav_edge_t e = nav_edge(s.cells[i].walls, d);
            walls += e == NAV_EDGE_WALL;
            closed += e == NAV_EDGE_DOOR_CLOSED;
            opened += e == NAV_EDGE_DOOR_OPEN;
        }
    }
    std::printf("{\"valid\":%d,\"reason\":%d,\"level\":%d,\"x\":%d,\"y\":%d,\"direction\":%d,\"heading\":%.3f,\"turning\":%d,"
                "\"width\":%d,\"height\":%d,\"visited\":%d,\"open\":%d,\"wall_sides\":%d,\"closed_door_sides\":%d,"
                "\"open_door_sides\":%d}\n",
                s.valid, static_cast<int>(s.reason), s.level, s.x, s.y, s.direction, s.heading, s.turning, s.width, s.height,
                visited, open, walls, closed, opened);
}

void PrintRouteJson(const wp_state_t& w, const nav_snapshot_t& s) {
    static const char* const kStatus[] = {"none", "other floor", "route", "no route"};
    const route_t& r = w.route;
    const wp_status_t status = wp_status(&w, &s);
    const bool found = status == WP_STATUS_ROUTE;
    std::printf("{\"waypoint\":[%d,%d],\"goals\":%d,\"status\":\"%s\",\"steps\":%d,\"tier\":%d,\"goal\":%d,\"doors\":%d,"
                "\"locked\":%d,\"unproven\":%d,\"unlocked\":%d,\"unexplored\":%d,\"scripted\":%d,\"examined\":%d,\"turn\":%d,"
                "\"cells\":[",
                w.target.x, w.target.y, w.target.goals.count, kStatus[status], found ? r.steps : -1, r.tier, found ? r.goal : -1,
                r.doors, r.locked, r.unproven, r.unlocked, r.unexplored, r.scripted, r.examined, wp_next_turn(&w, &s));
    for (int i = 0; status == WP_STATUS_ROUTE && i < r.count; ++i)
        std::printf("%s[%d,%d,%u]", i ? "," : "", r.x[i], r.y[i], static_cast<unsigned>(r.step[i]));
    std::printf("]}\n");
}

int Usage() {
    std::fprintf(stderr, "usage: stonekeep_nav_evidence <memory.bin> <out.bmp> [--background bmp] [--size WxH] [--no-compass]"
                         " [--no-minimap] [--reveal] [--menu] [--direction 0-3] [--turn delta,phase] [--poke VA=hex]..."
                         " [--waypoint x,y[,facing] | --objective ID] [--done ID,...] [--lang tag] [--route] [--text]"
                         " [--notice updated|completed] [--seen-open x,y,side]... [--unlock-doors] [--map] [--centre x,y]"
                         " [--zoom 0-3] [--enemies]\n"
                         "       stonekeep_nav_evidence --self-test [existing directory for its pictures]\n");
    return 2;
}

void Put16(Dump* d, uint32_t va, int v) {
    *Byte(d, va) = static_cast<uint8_t>(v);
    *Byte(d, va + 1) = static_cast<uint8_t>(v >> 8);
}

nav_snapshot_t Settle(Dump* dump) {
    nav_source_t source;
    nav_source_reset(&source);
    const nav_memory_t memory{MapDump, dump};
    nav_source_update(&source, &memory);
    nav_source_update(&source, &memory);
    return source.snap;
}

struct View {
    int width = 1440, height = 1080;
    int px = 0, py = 0, pw = 0, ph = 0; // the picture as the presenter letterboxes a 4:3 game into the window
    std::vector<uint32_t> canvas;

    explicit View(int w, int h) : width(w), height(h), pw(w), ph(h) {
        if (static_cast<long long>(w) * 3 > static_cast<long long>(h) * 4) pw = h * 4 / 3;
        else ph = w * 3 / 4;
        px = (w - pw) / 2;
        py = (h - ph) / 2;
        canvas.assign(static_cast<size_t>(w) * h, 0xFF000000u);
    }
    uint32_t& At(int x, int y) { return canvas[static_cast<size_t>(y) * width + x]; }
};

op_hud_t Hud(const View& v, const nav_snapshot_t* snapshot, int compass, int minimap, int reveal) {
    op_hud_t hud{};
    hud.compass = compass;
    hud.minimap = minimap;
    hud.reveal = reveal;
    hud.heading = snapshot->heading;
    hud.picture_x = static_cast<float>(v.px);
    hud.picture_y = static_cast<float>(v.py);
    hud.picture_w = static_cast<float>(v.pw);
    hud.picture_h = static_cast<float>(v.ph);
    hud.compass_alpha = hud.minimap_alpha = hud.waypoint_alpha = hud.notice_alpha = 1.0f;
    hud.nav = snapshot;
    return hud;
}

// The frame the overlay draws: the HUD (NULL for none; not drawn without `draw_hud`), with `menu` the F10 panel showing the
// HUD's settings, and the map panel when one is given.
struct Frame {
    sm_state_t state{};
    sm_values_t values{};
    sm_row_t rows[SM_ROWS_MAX];
    op_frame_t frame{};
    Frame(const View& v, const op_hud_t* hud, bool menu, bool draw_hud, const op_map_t* map) {
        frame.view_w = static_cast<float>(v.width);
        frame.view_h = static_cast<float>(v.height);
        frame.dpi_scale = 1.0f;
        frame.hud = draw_hud ? hud : nullptr;
        frame.map = map;
        if (!menu) return;
        sm_open(&state);
        values.compass = hud && hud->compass;
        values.minimap = hud && hud->minimap;
        values.reveal_map = hud && hud->reveal;
        values.waypoints = hud && hud->waypoint;
        values.waypoint_route = hud && hud->route;
        values.objective_text = hud && hud->objective[0];
        frame.menu = 1;
        frame.title = "Stonekeep Recompiled";
        frame.row_count = sm_rows(&state, &values, rows, SM_ROWS_MAX);
        frame.rows = rows;
        frame.help = sm_help();
        frame.help_lines = OP_HELP_LINES;
    }
    Frame(const Frame&) = delete;
};

// One frame of the overlay over the view's canvas, read back.
#ifdef _WIN32
bool Render(const View& v, const op_hud_t* hud, bool menu, std::vector<uint32_t>* out, bool draw_hud = true,
            const op_map_t* map = nullptr) {
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr,
                                 &context))) {
        std::fprintf(stderr, "nav_evidence: no WARP device\n");
        return false;
    }
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(v.width);
    desc.Height = static_cast<UINT>(v.height);
    desc.MipLevels = desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    D3D11_SUBRESOURCE_DATA init{v.canvas.data(), static_cast<UINT>(v.width * 4), 0};
    ID3D11Texture2D* target = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    ID3D11Texture2D* staging = nullptr;
    bool ok = SUCCEEDED(device->CreateTexture2D(&desc, &init, &target)) &&
              SUCCEEDED(device->CreateRenderTargetView(target, nullptr, &rtv));
    if (ok) {
        const Frame frame(v, hud, menu, draw_hud, map);
        op_draw(device, context, rtv, v.width, v.height, &frame.frame);
        desc.BindFlags = 0;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        D3D11_MAPPED_SUBRESOURCE mapped{};
        ok = SUCCEEDED(device->CreateTexture2D(&desc, nullptr, &staging));
        if (ok) context->CopyResource(staging, target);
        ok = ok && SUCCEEDED(context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped));
        if (ok) {
            out->resize(static_cast<size_t>(v.width) * v.height);
            for (int y = 0; y < v.height; ++y)
                std::memcpy(&(*out)[static_cast<size_t>(y) * v.width],
                            static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch,
                            static_cast<size_t>(v.width) * 4);
            context->Unmap(staging, 0);
        }
    }
    op_release();
    if (staging) staging->Release();
    if (rtv) rtv->Release();
    if (target) target->Release();
    context->Release();
    device->Release();
    if (op_imgui_errors()) std::fprintf(stderr, "nav_evidence: %d Dear ImGui errors\n", op_imgui_errors());
    return ok && !op_imgui_errors();
}
#else
bool Render(const View& v, const op_hud_t* hud, bool menu, std::vector<uint32_t>* out, bool draw_hud = true,
            const op_map_t* map = nullptr) {
    if (!SDL_GetHint(SDL_HINT_VIDEO_DRIVER)) SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    SDL_GPUDevice* device = SDL_InitSubSystem(SDL_INIT_VIDEO) ? SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, nullptr) : nullptr;
    if (!device) {
        std::fprintf(stderr, "nav_evidence: no Vulkan device (%s)\n", SDL_GetError());
        return false;
    }
    const Uint32 bytes = static_cast<Uint32>(v.width) * static_cast<Uint32>(v.height) * 4;
    SDL_GPUTextureCreateInfo texture;
    SDL_zero(texture);
    texture.type = SDL_GPU_TEXTURETYPE_2D;
    texture.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    texture.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    texture.width = static_cast<Uint32>(v.width);
    texture.height = static_cast<Uint32>(v.height);
    texture.layer_count_or_depth = 1;
    texture.num_levels = 1;
    SDL_GPUTexture* target = SDL_CreateGPUTexture(device, &texture);
    SDL_GPUTransferBufferCreateInfo buffer;
    SDL_zero(buffer);
    buffer.size = bytes;
    buffer.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    SDL_GPUTransferBuffer* upload = SDL_CreateGPUTransferBuffer(device, &buffer);
    buffer.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    SDL_GPUTransferBuffer* download = SDL_CreateGPUTransferBuffer(device, &buffer);
    void* canvas = target && upload && download ? SDL_MapGPUTransferBuffer(device, upload, false) : nullptr;
    SDL_GPUCommandBuffer* cmd = canvas ? SDL_AcquireGPUCommandBuffer(device) : nullptr;
    bool ok = false;
    if (cmd) {
        std::memcpy(canvas, v.canvas.data(), bytes);
        SDL_UnmapGPUTransferBuffer(device, upload);
        SDL_GPUTextureTransferInfo memory;
        SDL_GPUTextureRegion region;
        SDL_zero(memory);
        SDL_zero(region);
        region.texture = target;
        region.w = texture.width;
        region.h = texture.height;
        region.d = 1;
        SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
        memory.transfer_buffer = upload;
        SDL_UploadToGPUTexture(copy, &memory, &region, false);
        SDL_EndGPUCopyPass(copy);
        const Frame frame(v, hud, menu, draw_hud, map);
        op_draw(device, cmd, target, texture.format, v.width, v.height, &frame.frame);
        copy = SDL_BeginGPUCopyPass(cmd);
        memory.transfer_buffer = download;
        SDL_DownloadFromGPUTexture(copy, &region, &memory);
        SDL_EndGPUCopyPass(copy);
        SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        const void* pixels = fence && SDL_WaitForGPUFences(device, true, &fence, 1) ? SDL_MapGPUTransferBuffer(device, download, false) : nullptr;
        if (pixels) {
            out->resize(static_cast<size_t>(v.width) * v.height);
            std::memcpy(out->data(), pixels, bytes);
            SDL_UnmapGPUTransferBuffer(device, download);
            ok = true;
        }
        if (fence) SDL_ReleaseGPUFence(device, fence);
    }
    op_release();
    if (download) SDL_ReleaseGPUTransferBuffer(device, download);
    if (upload) SDL_ReleaseGPUTransferBuffer(device, upload);
    if (target) SDL_ReleaseGPUTexture(device, target);
    SDL_DestroyGPUDevice(device);
    if (op_imgui_errors()) std::fprintf(stderr, "nav_evidence: %d Dear ImGui errors\n", op_imgui_errors());
    return ok && !op_imgui_errors();
}
#endif

// ---- the self-test: a level of its own, no game data

int g_failures, g_checks;

void Check(bool ok, const char* what) {
    ++g_checks;
    if (ok) return;
    ++g_failures;
    std::fprintf(stderr, "FAIL %s\n", what);
}

int Luma(uint32_t c) { return static_cast<int>((c & 0xFF) * 3 + (c >> 8 & 0xFF) * 6 + (c >> 16 & 0xFF)) / 10; }

constexpr uint32_t kGrid = 0x00700000u;
constexpr int kSide = 9;

uint8_t* Cell(Dump* d, int x, int y) { return Byte(d, kGrid + static_cast<uint32_t>((y * kSide + x) * NAV_CELL_BYTES)); }

void Wall(Dump* d, int x, int y, int direction, bool door) {
    static const uint8_t bit[4] = {0x08, 0x02, 0x04, 0x01};
    static const int dx[4] = {0, -1, 0, 1}, dy[4] = {-1, 0, 1, 0};
    Cell(d, x, y)[2] |= static_cast<uint8_t>(bit[direction] | (door ? bit[direction] << 4 : 0));
    Cell(d, x + dx[direction], y + dy[direction])[2] |= static_cast<uint8_t>(bit[(direction + 2) % 4] | (door ? bit[(direction + 2) % 4] << 4 : 0));
}

// A 7 x 7 room inside a void border. Rows 4..7 are explored, the player stands in (4, 6) facing north; rows 1..3 are not.
// A wall and a closed door part the two halves, another closed door lies inside the unexplored half.
void SyntheticLevel(Dump* d) {
    Put16(d, NAV_MAP_WIDTH_VA, kSide);
    Put16(d, NAV_MAP_HEIGHT_VA, kSide);
    Put16(d, NAV_PLAYER_LEVEL_VA, 1);
    *Byte(d, NAV_GRID_POINTER_VA) = kGrid & 0xFF;
    *Byte(d, NAV_GRID_POINTER_VA + 1) = kGrid >> 8 & 0xFF;
    *Byte(d, NAV_GRID_POINTER_VA + 2) = kGrid >> 16 & 0xFF;
    *Byte(d, NAV_GRID_POINTER_VA + 3) = kGrid >> 24 & 0xFF;
    for (int y = 0; y < kSide; ++y)
        for (int x = 0; x < kSide; ++x) {
            uint8_t* c = Cell(d, x, y);
            std::memset(c, 0, NAV_CELL_BYTES);
            const bool inside = x >= 1 && y >= 1 && x <= 7 && y <= 7;
            c[0] = inside ? (y >= 4 ? NAV_CELL_VISITED : 0) : NAV_CELL_VOID;
        }
    for (int i = 1; i <= 7; ++i) {
        Wall(d, i, 1, NAV_NORTH, false);
        Wall(d, i, 7, NAV_SOUTH, false);
        Wall(d, 1, i, NAV_WEST, false);
        Wall(d, 7, i, NAV_EAST, false);
    }
    Wall(d, 2, 3, NAV_SOUTH, false);
    Wall(d, 6, 3, NAV_SOUTH, true);
    Wall(d, 3, 2, NAV_EAST, true);
    Put16(d, NAV_PLAYER_X_VA, 4);
    Put16(d, NAV_PLAYER_Y_VA, 6);
    Put16(d, NAV_PLAYER_DIR_VA, NAV_NORTH);
}

// A page the reader only materialised (all zero) is the same memory as a page that was never created.
uint64_t Checksum(const Dump& d) {
    uint64_t h = 1469598103934665603ull;
    for (const auto& page : d.pages) {
        bool blank = true;
        for (uint8_t b : page.second) blank = blank && b == 0;
        if (blank) continue;
        h = (h ^ page.first) * 1099511628211ull;
        for (uint8_t b : page.second) h = (h ^ b) * 1099511628211ull;
    }
    return h;
}

// Where the centre of cell (x, y), or a point on one of its sides, lands on the screen.
void CellPoint(const op_hud_t& hud, const nav_snapshot_t& s, float wx, float wy, int* sx, int* sy) {
    float cx, cy, r, px, py, fx, fy;
    op_hud_minimap_circle(&hud, &cx, &cy, &r);
    const minimap_rect_t picture{hud.picture_x, hud.picture_y, hud.picture_w, hud.picture_h};
    minimap_frame_t frame;
    minimap_cell_centre(s.x, s.y, &px, &py);
    minimap_place_facing(&picture, px, py, hud.heading, MM_ZOOM, &frame);
    minimap_to_screen(&frame, wx, -wy, &fx, &fy);
    *sx = static_cast<int>(fx);
    *sy = static_cast<int>(fy);
}

bool InsidePolygon(const minimap_point_t* p, int n, float x, float y) {
    bool in = false;
    for (int i = 0, j = n - 1; i < n; j = i++)
        if ((p[i].y > y) != (p[j].y > y) && x < (p[j].x - p[i].x) * (y - p[i].y) / (p[j].y - p[i].y) + p[i].x) in = !in;
    return in;
}

void Keep(const char* dir, const char* name, const std::vector<uint32_t>& img, const View& v) {
    if (dir) WriteBmp((std::string(dir) + "/" + name + ".bmp").c_str(), img, v.width, v.height);
}

bool Gold(uint32_t c) {
    const int r = static_cast<int>(c & 0xFF), g = static_cast<int>(c >> 8 & 0xFF), b = static_cast<int>(c >> 16 & 0xFF);
    return r > 170 && g > 130 && b < 130 && r > b + 70;
}

int GoldIn(const std::vector<uint32_t>& img, const View& v, float x0, float y0, float x1, float y1) {
    int n = 0;
    for (int y = std::max(0, static_cast<int>(y0)); y < std::min(v.height, static_cast<int>(y1) + 1); ++y)
        for (int x = std::max(0, static_cast<int>(x0)); x < std::min(v.width, static_cast<int>(x1) + 1); ++x)
            n += Gold(img[static_cast<size_t>(y) * v.width + x]);
    return n;
}

int Differ(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    int n = 0;
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) n += a[i] != b[i];
    return n;
}

// What main.cpp shows for an objective: its goal on the floor, and the texts of the HUD and of the map panel.
struct Shown {
    int current = -1;
    ob_lang_t lang = OB_LANG_EN;
    ob_goal_t goal{};
    std::vector<int> done;
};

void SetWaypoint(op_hud_t* hud, const wp_state_t& w, const nav_snapshot_t& s, const Shown& o, bool route) {
    op_hud_set_waypoint(hud, &w, &s, route, ob_text(OB_TEXT_NO_ROUTE, o.lang), ob_text(OB_TEXT_HERE, o.lang),
                        ob_text(OB_TEXT_STEP, o.lang), ob_text(OB_TEXT_STEPS, o.lang));
}

std::string Distance(const wp_state_t& w, const nav_snapshot_t& s, const Shown& o) {
    char steps[48];
    if (wp_status(&w, &s) != WP_STATUS_ROUTE) return ob_text(OB_TEXT_NO_ROUTE, o.lang);
    if (wp_arrived(&w, &s)) return ob_text(OB_TEXT_HERE, o.lang);
    ob_format_steps(w.route.steps, o.lang, steps, sizeof steps);
    return steps;
}

void ObjectiveLine(op_hud_t* hud, const wp_state_t& w, const nav_snapshot_t& s, const Shown& o) {
    std::string line = o.current >= 0 ? ob_title(o.current, o.lang) : ob_text(OB_TEXT_NONE, o.lang);
    if (!hud->waypoint && o.current >= 0 && wp_active(&w, &s)) line += "  \xC2\xB7  " + Distance(w, s, o);
    else if (!hud->waypoint && o.current >= 0 && (o.goal.kind == OB_GOAL_UNKNOWN || o.goal.kind == OB_GOAL_NONE)) {
        char help[96];
        ob_goal_help(o.goal.reason, o.lang, 1, help, sizeof help);
        line += std::string("  \xC2\xB7  ") + help;
    }
    std::snprintf(hud->objective, sizeof hud->objective, "%s", line.c_str());
}

void MapTexts(op_map_t* m, const wp_state_t& w, const nav_snapshot_t& s, const Shown& o) {
    std::snprintf(m->title, sizeof m->title, "%s", ob_text(OB_TEXT_PANEL_TITLE, o.lang));
    m->help = ob_text(OB_TEXT_HELP, o.lang);
    if (o.current < 0) {
        std::snprintf(m->objective, sizeof m->objective, "%s", ob_text(OB_TEXT_NONE, o.lang));
    } else {
        std::snprintf(m->objective, sizeof m->objective, "%s: %s", ob_text(OB_TEXT_OBJECTIVE, o.lang), ob_title(o.current, o.lang));
        std::snprintf(m->instruction, sizeof m->instruction, "%s", ob_instruction(o.current, o.lang));
    }
    std::string note;
    if (o.goal.kind == OB_GOAL_STAIRS) note = std::string(ob_text(OB_TEXT_STAIRS, o.lang)) + ": ";
    if (o.current >= 0 && (o.goal.kind == OB_GOAL_UNKNOWN || o.goal.kind == OB_GOAL_NONE)) {
        char help[192];
        ob_goal_help(o.goal.reason, o.lang, 0, help, sizeof help);
        note = help;
    } else if (wp_status(&w, &s) == WP_STATUS_ROUTE) {
        note += Distance(w, s, o);
        if (w.route.doors) note += std::string(", ") + ob_text(OB_TEXT_DOOR, o.lang);
        if (w.route.unproven) note += std::string(", ") + ob_text(OB_TEXT_LOCKED, o.lang);
        if (w.route.unexplored) note += std::string(", ") + ob_text(OB_TEXT_UNEXPLORED, o.lang);
    } else if (w.target.set) note += std::string(ob_text(OB_TEXT_NO_ROUTE, o.lang)) + ". " + ob_text(OB_TEXT_EXPLORE, o.lang);
    std::snprintf(m->note, sizeof m->note, "%s", note.c_str());
    std::string done;
    for (size_t i = 0; i < o.done.size() && i < 3; ++i) done += (i ? ", " : "") + std::string(ob_title(o.done[i], o.lang));
    if (!done.empty()) std::snprintf(m->done, sizeof m->done, "%s: %s", ob_text(OB_TEXT_DONE_LIST, o.lang), done.c_str());
}

// main.cpp's MarkerCell: the object, or the stairway, the goal the route reached faces.
void MarkerCell(const wp_state_t& w, const nav_snapshot_t& s, const Shown& o, int* x, int* y) {
    *x = w.target.x;
    *y = w.target.y;
    const int goal = w.route.goal;
    if (wp_status(&w, &s) != WP_STATUS_ROUTE || w.route.count <= 0 || goal < 0 || goal >= o.goal.goals.count) return;
    if (o.goal.kind == OB_GOAL_STAIRS || (o.goal.kind == OB_GOAL_HERE && o.goal.goals.facing[goal] >= 0))
        nav_neighbour(o.goal.goals.x[goal], o.goal.goals.y[goal], o.goal.goals.facing[goal], x, y);
}

route_goals_t OneGoal(const nav_snapshot_t& s, int x, int y, int facing) {
    route_goals_t g{};
    route_goals_add(&g, &s, x, y, facing);
    return g;
}

// The waypoint on the synthetic level: the HUD and the map panel through the same calls main.cpp makes.
void SelfTestWaypoint(Dump* dump, const char* dir) {
    static wp_state_t w;
    static wp_map_t map;
    static nav_source_t source;
    const nav_memory_t memory{MapDump, dump};
    const nav_snapshot_t& s = source.snap;
    wp_why_t why;
    Shown shown;
    nav_source_reset(&source);
    nav_source_update(&source, &memory);
    nav_source_update(&source, &memory);
    View view(1440, 1080);
    for (uint32_t& p : view.canvas) p = 0xFF283038u;
    wp_reset(&w);
    const route_goals_t goal = OneGoal(s, 1, 4, -1);
    Check(wp_aim(&w, &s, &goal, 1, 4) && (wp_update(&w, &s, &why) & WP_EVENT_SEARCHED) && wp_status(&w, &s) == WP_STATUS_ROUTE &&
              w.route.steps == 5 && w.route.tier == 1,
          "a goal on an explored cell: five steps");
    Check(!wp_aim(&w, &s, &goal, 1, 4) && !(wp_update(&w, &s, &why) & WP_EVENT_SEARCHED), "the same goal: no search again");
    std::vector<uint32_t> plain, marked, routed, none, blocked, panel, panel_bare, text;
    op_hud_t hud = Hud(view, &s, 1, 1, 0);
    Check(Render(view, &hud, false, &plain), "the HUD without a waypoint");
    op_hud_t with = hud;
    SetWaypoint(&with, w, s, shown, false);
    Check(with.waypoint && !with.route && std::strcmp(with.distance, "5 steps") == 0, "the HUD's waypoint: 5 steps");
    Check(Render(view, &with, false, &marked), "the waypoint is drawn");
    SetWaypoint(&with, w, s, shown, true);
    Check(Render(view, &with, false, &routed), "the waypoint and its route are drawn");
    Keep(dir, "self_waypoint", marked, view);
    Keep(dir, "self_waypoint_route", routed, view);
    float cx, cy, r, x0, y0, x1, y1;
    op_hud_minimap_circle(&hud, &cx, &cy, &r);
    int tx, ty;
    CellPoint(hud, s, 1.5f, 4.5f, &tx, &ty);
    const float k = r * MM_WAYPOINT_K;
    Check(GoldIn(marked, view, tx - k, ty - k, tx + k, ty + k) > 10 && !GoldIn(plain, view, tx - k, ty - k, tx + k, ty + k),
          "the minimap's diamond on the waypoint's cell");
    op_hud_compass_box(&hud, &x0, &y0, &x1, &y1);
    Check(GoldIn(marked, view, x0, y0, x1, y1) > 10 && !GoldIn(plain, view, x0, y0, x1, y1), "the compass shows the waypoint");
    op_hud_waypoint_box(&hud, &x0, &y0, &x1, &y1);
    Check(Differ(marked, plain) > 0 && GoldIn(marked, view, x0, y0, x1, y1) > 10, "the distance under the strip");
    const int route_gold = GoldIn(routed, view, cx - r, cy - r, cx + r, cy + r), mark_gold = GoldIn(marked, view, cx - r, cy - r, cx + r, cy + r);
    char what[120];
    std::snprintf(what, sizeof what, "Show Waypoint Route: the dashed route on the minimap (%d gold pixels, %d without)", route_gold,
                  mark_gold);
    Check(route_gold > mark_gold + 40, what);
    {
        int outside = 0;
        for (int y = 0; y < view.height; ++y)
            for (int x = 0; x < view.width; ++x) {
                const float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                const size_t i = static_cast<size_t>(y) * view.width + x;
                const bool line = x >= x0 && x <= x1 && y >= y0 && y <= y1; // the next step's chevron beside the distance
                if (dx * dx + dy * dy > (r + 3.0f) * (r + 3.0f) && !line && routed[i] != marked[i]) ++outside;
            }
        std::snprintf(what, sizeof what, "the route stays inside the minimap's circle (%d pixels; line %.0f,%.0f-%.0f,%.0f)", outside,
                      x0, y0, x1, y1);
        Check(outside == 0, what);
    }
    Check(Render(view, &hud, false, &none) && none == plain, "Enable Waypoints off: the HUD is as without one");

    // Show Objective Text alone: the objective under the strip, no marker.
    shown.current = ob_index_of("ruins.journal");
    shown.goal.kind = OB_GOAL_HERE;
    shown.goal.goals = goal;
    op_hud_t texted = hud;
    ObjectiveLine(&texted, w, s, shown);
    Check(shown.current >= 0 && std::strstr(texted.objective, ob_title(shown.current, OB_LANG_EN)) &&
              std::strstr(texted.objective, "5 steps") && Render(view, &texted, false, &text),
          "Show Objective Text alone: the title and the distance");
    Check(Differ(text, plain) > 0 && !GoldIn(text, view, tx - k, ty - k, tx + k, ty + k), "the text is drawn, no diamond");
    Keep(dir, "self_objective_text", text, view);

    // Walled in: the waypoint stays, without a route.
    Wall(dump, 1, 4, NAV_NORTH, false);
    Wall(dump, 1, 4, NAV_EAST, false);
    Wall(dump, 1, 4, NAV_SOUTH, false);
    for (int i = 0; i < NAV_SCAN_INTERVAL; ++i) nav_source_update(&source, &memory); // the walls show by the next scan
    Check((wp_update(&w, &s, &why) & WP_EVENT_SEARCHED) && why == WP_WHY_CELLS && wp_status(&w, &s) == WP_STATUS_NO_ROUTE &&
              w.target.set,
          "walled in: searched again, no known route, the waypoint kept");
    op_hud_t lost = Hud(view, &s, 1, 1, 0);
    SetWaypoint(&lost, w, s, shown, true);
    Check(lost.waypoint && !lost.path && std::strcmp(lost.distance, "No known route") == 0 && Render(view, &lost, false, &blocked),
          "the HUD says there is no known route");
    Check(GoldIn(blocked, view, cx - r, cy - r, cx + r, cy + r) < route_gold && GoldIn(blocked, view, tx - k, ty - k, tx + k, ty + k) > 10,
          "no route drawn, the diamond still is");
    Keep(dir, "self_waypoint_no_route", blocked, view);

    // The map panel on the objective without a route.
    wp_map_open(&map, &s);
    op_map_t m;
    Check(op_map_build(&m, &map, &w, &s, 0, static_cast<float>(view.px), static_cast<float>(view.py), static_cast<float>(view.pw),
                       static_cast<float>(view.ph)),
          "the map panel is laid out");
    MapTexts(&m, w, s, shown);
    Check(m.target && !m.path && std::strstr(m.note, "No known route") && m.instruction[0] && m.help,
          "the map panel names the objective and says there is no known route");
    Check(Render(view, &lost, false, &panel, true, &m) && Render(view, &lost, false, &panel_bare), "the map panel is drawn");
    const float mx = m.view.x0 + (1 + 0.5f) * m.view.cell, my = m.view.y0 + (4 + 0.5f) * m.view.cell, mk = m.view.cell * 0.5f;
    Check(GoldIn(panel, view, mx - mk, my - mk, mx + mk, my + mk) > 4, "the map panel marks the waypoint's cell");
    {
        int changed = 0, outside = 0;
        for (int y = 0; y < view.height; ++y)
            for (int x = 0; x < view.width; ++x) {
                const size_t i = static_cast<size_t>(y) * view.width + x;
                if (panel[i] == panel_bare[i]) continue;
                const float edge = 2.0f; // the border's stroke straddles the rectangle
                const bool in = x + 0.5f >= m.layout.panel.x - edge && x + 0.5f <= m.layout.panel.x + m.layout.panel.w + edge &&
                                y + 0.5f >= m.layout.panel.y - edge && y + 0.5f <= m.layout.panel.y + m.layout.panel.h + edge;
                ++changed;
                outside += !in;
            }
        std::snprintf(what, sizeof what, "the map panel draws inside its own rectangle only (%d of %d pixels outside)", outside, changed);
        Check(changed > 1000 && outside == 0, what);
    }
    Keep(dir, "self_map_panel", panel, view);

    // Portuguese lays the panel out; every other game language keeps the English one.
    Check(ob_language("fr-FR") == OB_LANG_EN && ob_language("de-DE") == OB_LANG_EN, "other languages show English");
    for (const char* tag : {"pt-BR"}) {
        shown.lang = ob_language(tag);
        op_map_t local;
        std::vector<uint32_t> img;
        op_map_build(&local, &map, &w, &s, 0, static_cast<float>(view.px), static_cast<float>(view.py), static_cast<float>(view.pw),
                     static_cast<float>(view.ph));
        MapTexts(&local, w, s, shown);
        std::snprintf(what, sizeof what, "the map panel in %s", tag);
        Check(shown.lang != OB_LANG_EN && Render(view, &lost, false, &img, true, &local) && Differ(img, panel) > 0, what);
        Keep(dir, (std::string("self_map_panel_") + tag).c_str(), img, view);
    }
}

bool Red(uint32_t c) {
    const int r = static_cast<int>(c & 0xFF), g = static_cast<int>(c >> 8 & 0xFF), b = static_cast<int>(c >> 16 & 0xFF);
    return r > 150 && g < 50 && b < 50;
}

int RedIn(const std::vector<uint32_t>& img, const View& v, float x0, float y0, float x1, float y1) {
    int n = 0;
    for (int y = std::max(0, static_cast<int>(y0)); y < std::min(v.height, static_cast<int>(y1) + 1); ++y)
        for (int x = std::max(0, static_cast<int>(x0)); x < std::min(v.width, static_cast<int>(x1) + 1); ++x)
            n += Red(img[static_cast<size_t>(y) * v.width + x]);
    return n;
}

// The game's creature record as far as the reader looks: a type, a class, a cell, a state and the health.
void PokeActor(Dump* d, int index, int type, int klass, int x, int y, int health, int state = -1) {
    const uint32_t a = EH_ACTORS_VA + static_cast<uint32_t>(index) * EH_ACTOR_SIZE;
    Put16(d, a + EH_ACTOR_TYPE, type);
    Put16(d, a + EH_ACTOR_X, x);
    Put16(d, a + EH_ACTOR_Y, y);
    Put16(d, a + EH_ACTOR_STATE, state);
    Put16(d, a + EH_ACTOR_HEALTH, health);
    Put16(d, a + EH_ACTOR_CLASS, klass);
}

void PokeTables(Dump* d) {
    const struct { int type; const char* name; } names[] = {{2, "ANT"}, {8, "SHARGA"}, {19, "WAHO_NPC"}, {22, "DRAKE"}};
    for (const auto& n : names)
        for (size_t i = 0; i <= std::strlen(n.name); ++i)
            *Byte(d, EH_TYPES_VA + static_cast<uint32_t>(n.type) * EH_TYPE_SIZE + static_cast<uint32_t>(i)) = static_cast<uint8_t>(n.name[i]);
    Put16(d, EH_CLASSES_VA + 29 * EH_CLASS_SIZE + 2, 40);
    Put16(d, EH_CLASSES_VA + 38 * EH_CLASS_SIZE + 2, 65);
    Put16(d, EH_CLASSES_VA + 12 * EH_CLASS_SIZE + 2, 30);
}

// Show Enemy Health through the reader and the real overlay: independent bars for two creatures, nothing for the rest.
void SelfTestEnemies(Dump* dump, const char* dir) {
    static nav_source_t source;
    const nav_memory_t memory{MapDump, dump};
    const nav_snapshot_t& s = source.snap;
    PokeTables(dump);
    PokeActor(dump, 3, 8, 29, 4, 6, 28);   // Sharga in the party's cell: 28 of 40
    PokeActor(dump, 4, 8, 38, 4, 5, 10);   // Sharga in the cell it faces: 10 of 65
    PokeActor(dump, 5, 19, 12, 4, 6, 30);  // an NPC beside them: never shown
    PokeActor(dump, 6, 2, 12, 4, 6, 0);    // dead
    PokeActor(dump, 7, 2, 12, 4, 6, 20, -0x30); // dying
    PokeActor(dump, 8, 2, 12, 2, 2, 20);   // another cell
    PokeActor(dump, 9, 22, 12, 4, 6, 60);  // Drake's own actor
    const uint64_t before = Checksum(*dump);
    nav_source_reset(&source);
    nav_source_update(&source, &memory);
    nav_source_update(&source, &memory);
    eh_view_t view{};
    eh_read(&memory, &s, &view);
    Check(view.count == 2 && view.enemy[0].actor == 3 && view.enemy[1].actor == 4, "two hostile creatures in reach, the cell's own first");
    Check(view.enemy[0].health == 28 && view.enemy[0].max_health == 40 && !view.enemy[0].ahead && std::strcmp(view.enemy[0].name, "Sharga") == 0,
          "the first is a Sharga with 28 of 40");
    Check(view.enemy[1].health == 10 && view.enemy[1].max_health == 65 && view.enemy[1].ahead, "the second is ahead with 10 of 65");
    Check(Checksum(*dump) == before, "reading the creatures never writes the game's memory");

    View v(1440, 1080);
    for (uint32_t& p : v.canvas) p = 0xFF283038u;
    op_hud_t hud = Hud(v, &s, 0, 0, 0);
    std::vector<uint32_t> none, two;
    Check(Render(v, &hud, false, &none), "no creature: the HUD draws nothing");
    hud.enemy_count = view.count;
    std::copy(view.enemy, view.enemy + view.count, hud.enemy);
    Check(Render(v, &hud, false, &two) && Differ(two, none) > 500, "two creatures: their bars are drawn");
    float x0, y0, x1, y1;
    Check(op_hud_enemy_box(&hud, &x0, &y0, &x1, &y1), "the bars have a box");
    const float row = (y1 - y0) / 2.0f;
    const int first = RedIn(two, v, x0, y0, x1, y0 + row), second = RedIn(two, v, x0, y0 + row, x1, y1);
    char what[120];
    std::snprintf(what, sizeof what, "each bar fills its own share (%d red pixels at 70%%, %d at 15%%)", first, second);
    Check(first > 0 && second > 0 && first > second * 3, what);
    Check(x0 >= v.px && x1 <= v.px + v.pw && y0 >= v.py && y1 <= v.py + v.ph, "the bars stay inside the picture");
    Keep(dir, "self_enemies_two", two, v);

    // A creature with more health than its class starts with: the current health alone, no bar.
    PokeActor(dump, 3, 8, 29, 4, 6, 55);
    eh_read(&memory, &s, &view);
    Check(view.count == 2 && view.enemy[0].max_health == -1, "health above the class health: the maximum is not claimed");
    hud.enemy_count = view.count;
    std::copy(view.enemy, view.enemy + view.count, hud.enemy);
    std::vector<uint32_t> unknown;
    Check(Render(v, &hud, false, &unknown), "the unproven maximum is drawn");
    Check(RedIn(unknown, v, x0, y0, x1, y0 + row) == 0 && RedIn(unknown, v, x0, y0 + row, x1, y1) > 0, "no bar for the first, a bar for the second");
    Keep(dir, "self_enemies_unknown_max", unknown, v);

    // A wall between the party and the cell ahead hides that creature.
    Wall(dump, 4, 6, NAV_NORTH, false);
    for (int i = 0; i < NAV_SCAN_INTERVAL; ++i) nav_source_update(&source, &memory);
    eh_read(&memory, &s, &view);
    Check(view.count == 1 && view.enemy[0].actor == 3, "behind a wall: only the creature in the cell remains");
}

int SelfTest(const char* dir) {
    static Dump dump;
    SyntheticLevel(&dump);
    const uint64_t before = Checksum(dump);
    static nav_snapshot_t s;
    s = Settle(&dump);
    Check(s.valid && s.x == 4 && s.y == 6 && s.width == kSide, "the synthetic level is read");
    std::vector<uint32_t> off, fog, reveal, visited, menu_only, menu_hud;
    {
        View textured(1440, 1080);
        for (int y = 0; y < textured.height; ++y)
            for (int x = 0; x < textured.width; ++x) textured.At(x, y) = 0xFF000000u | static_cast<uint32_t>((x * 7 + y * 3) & 0x3F) << 8;
        op_hud_t none = Hud(textured, &s, 0, 0, 0);
        Check(Render(textured, &none, false, &off) && off == textured.canvas, "both off: the picture is untouched");
    }
    View view(1440, 1080);
    for (uint32_t& p : view.canvas) p = 0xFF283038u;

    op_hud_t hud = Hud(view, &s, 0, 1, 0);
    Check(Render(view, &hud, false, &fog), "the minimap is drawn");
    hud.reveal = 1;
    Check(Render(view, &hud, false, &reveal), "the minimap is drawn with Reveal Full Map");
    Keep(dir, "self_fog", fog, view);
    Keep(dir, "self_reveal", reveal, view);
    auto pixel = [&](const std::vector<uint32_t>& img, float wx, float wy) {
        int x, y;
        CellPoint(hud, s, wx, wy, &x, &y);
        return img[static_cast<size_t>(y) * view.width + x];
    };
    const int explored_off = Luma(pixel(fog, 3.5f, 5.5f)), explored_on = Luma(pixel(reveal, 3.5f, 5.5f));
    const int unknown_off = Luma(pixel(fog, 3.5f, 2.5f)), unknown_on = Luma(pixel(reveal, 3.5f, 2.5f));
    const int void_on = Luma(pixel(reveal, 0.5f, 5.5f));
    Check(explored_off == explored_on, "explored floor looks the same with Reveal on or off");
    Check(unknown_off == void_on, "Reveal off: an unexplored cell is not drawn");
    Check(unknown_on > void_on + 6 && unknown_on + 20 < explored_on, "Reveal on: unexplored floor between nothing and explored");
    Check(pixel(fog, 2.5f, 4.0f) == pixel(reveal, 2.5f, 4.0f), "the explored side of a wall is never dimmed");
    Check(pixel(fog, 6.5f, 4.0f) == pixel(reveal, 6.5f, 4.0f), "nor of a door");
    {
        const uint32_t known = pixel(reveal, 6.5f, 4.0f), unknown = pixel(reveal, 4.0f, 2.5f);
        Check(Luma(unknown) < Luma(known), "a door in unexplored cells is subdued");
        Check(Luma(pixel(reveal, 1.5f, 1.0f)) < Luma(pixel(reveal, 1.5f, 8.0f)) - 30, "and their walls");
    }
    Cell(&dump, 3, 2)[0] |= NAV_CELL_VISITED;
    s = Settle(&dump);
    Check(Render(view, &hud, false, &visited) && Luma(pixel(visited, 3.5f, 2.5f)) == explored_on,
          "a cell the game marks visited turns explored");
    Keep(dir, "self_reveal_after_visit", visited, view);
    Cell(&dump, 3, 2)[0] &= static_cast<uint8_t>(~NAV_CELL_VISITED);
    s = Settle(&dump);

    // The marker: nothing of it lighter than the floor outside its outline, whatever the map does under it.
    for (int heading = 0; heading < 4; ++heading) {
        Put16(&dump, NAV_PLAYER_DIR_VA, heading);
        s = Settle(&dump);
        op_hud_t h = Hud(view, &s, 0, 1, heading & 1);
        std::vector<uint32_t> img;
        float cx = 0.0f, cy = 0.0f, r = 0.0f, dx, dy;
        minimap_point_t arrow[4];
        Check(Render(view, &h, false, &img) && op_hud_minimap_circle(&h, &cx, &cy, &r), "the marker is drawn");
        minimap_heading_dir(0.0f, &dx, &dy);
        minimap_player_shape(cx, cy, dx, dy, r * MM_PLAYER_K, arrow);
        const int floor = Luma(img[static_cast<size_t>(cy + r * 0.15f) * view.width + static_cast<int>(cx - r * 0.12f)]);
        const int reach = static_cast<int>(r * MM_PLAYER_K * 2.0f);
        int stray = 0;
        for (int y = static_cast<int>(cy) - reach; y <= static_cast<int>(cy) + reach; ++y)
            for (int x = static_cast<int>(cx) - reach; x <= static_cast<int>(cx) + reach; ++x)
                if (!InsidePolygon(arrow, 4, x + 0.5f, y + 0.5f) && Luma(img[static_cast<size_t>(y) * view.width + x]) > floor + 4)
                    ++stray;
        char what[96];
        std::snprintf(what, sizeof what, "facing %d: no light pixel strays outside the player marker (%d)", heading, stray);
        Check(stray == 0, what);
        if (dir) {
            std::vector<uint32_t> zoom;
            const int x0 = static_cast<int>(cx) - reach, y0 = static_cast<int>(cy) - reach, n = reach * 2 + 1, k = 12;
            View z(n * k, n * k);
            for (int y = 0; y < n * k; ++y)
                for (int x = 0; x < n * k; ++x) z.At(x, y) = img[static_cast<size_t>(y0 + y / k) * view.width + x0 + x / k];
            const std::string name = "self_marker_" + std::to_string(heading);
            Keep(dir, name.c_str(), z.canvas, z);
        }
    }
    Put16(&dump, NAV_PLAYER_DIR_VA, NAV_NORTH);
    s = Settle(&dump);

    // F10 open: the HUD is previewed under the panel, which stays whole on top. A small window puts the panel over the compass.
    int covered = 0;
    for (const int size : {1440, 640}) {
        View small(size, size * 3 / 4);
        for (uint32_t& p : small.canvas) p = 0xFF283038u;
        hud = Hud(small, &s, 1, 1, 1);
        std::vector<uint32_t> bare;
        Check(Render(small, &hud, false, &bare) && Render(small, &hud, true, &menu_only, false) &&
                  Render(small, &hud, true, &menu_hud),
              "the menu is drawn with the HUD");
        const dml_hits_t* hits = op_hits();
        int through = 0, previewed = 0, worst = 0;
        for (int y = 0; y < small.height; ++y)
            for (int x = 0; x < small.width; ++x) {
                const size_t i = static_cast<size_t>(y) * small.width + x;
                const bool panel = dml_contains(&hits->panel, x + 0.5f, y + 0.5f) != 0;
                covered += panel && bare[i] != small.canvas[i];
                if (menu_only[i] == menu_hud[i]) continue;
                if (!panel) {
                    ++previewed;
                    continue;
                }
                int most = 0;
                for (int shift = 0; shift < 24; shift += 8)
                    most = std::max(most, std::abs(static_cast<int>(menu_only[i] >> shift & 0xFF) - static_cast<int>(menu_hud[i] >> shift & 0xFF)));
                worst = std::max(worst, most);
                through += most > 24; // the panel lets 8 % of what is under it through
            }
        Check(hits->valid && previewed > 0, "F10 open: the compass and the minimap are previewed");
        char what[96];
        std::snprintf(what, sizeof what, "F10 open: the panel stays on top of them (%d pixels, %d at most)", through, worst);
        Check(through == 0, what);
        const std::string name = "self_menu_preview_" + std::to_string(size);
        Keep(dir, name.c_str(), menu_hud, small);
    }
    Check(covered > 0, "the panel was tested over the HUD");
    Check(Checksum(dump) == before, "the game's memory is never written");
    {
        static Dump waypoint_level;
        SyntheticLevel(&waypoint_level);
        SelfTestWaypoint(&waypoint_level, dir);
    }
    {
        static Dump enemy_level;
        SyntheticLevel(&enemy_level);
        SelfTestEnemies(&enemy_level, dir);
    }
    std::printf("nav_evidence self-test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}

} // namespace

int main(int argc, char** argv) {
    if ((argc == 2 || argc == 3) && std::string(argv[1]) == "--self-test") return SelfTest(argc == 3 ? argv[2] : nullptr);
    if (argc < 3) return Usage();
    static Dump dump;
    if (!LoadDump(argv[1], &dump)) {
        std::fprintf(stderr, "nav_evidence: %s is not a guest memory dump\n", argv[1]);
        return 1;
    }
    const char* out = argv[2];
    const char* background = nullptr;
    int width = 1440, height = 1080, compass = 1, minimap = 1, reveal = 0;
    int waypoint_x = -1, waypoint_y = -1, waypoint_facing = -1, zoom = 0, route = 0, notice = OB_NOTICE_NONE;
    float centre_x = -1.0f, centre_y = -1.0f;
    bool menu = false, map_panel = false, objective_text = false, unlock_doors = false, enemies = false;
    std::vector<int> seen_open;
    Shown shown;
    const char* objective = nullptr;
    for (int i = 3; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--background" && i + 1 < argc) background = argv[++i];
        else if (a == "--size" && i + 1 < argc) std::sscanf(argv[++i], "%dx%d", &width, &height);
        else if (a == "--no-compass") compass = 0;
        else if (a == "--no-minimap") minimap = 0;
        else if (a == "--reveal") reveal = 1;
        else if (a == "--menu") menu = true;
        else if (a == "--direction" && i + 1 < argc) Put16(&dump, NAV_PLAYER_DIR_VA, std::atoi(argv[++i]));
        else if (a == "--turn" && i + 1 < argc) {
            int delta = 0, phase = 0;
            std::sscanf(argv[++i], "%d,%d", &delta, &phase);
            Put16(&dump, NAV_TURN_DELTA_VA, delta);
            Put16(&dump, NAV_TURN_PHASE_VA, phase);
        } else if (a == "--poke" && i + 1 < argc) {
            const std::string poke = argv[++i];
            const size_t eq = poke.find('=');
            if (eq == std::string::npos) return Usage();
            const uint32_t va = static_cast<uint32_t>(std::strtoul(poke.substr(0, eq).c_str(), nullptr, 0));
            const std::string hex = poke.substr(eq + 1);
            for (size_t k = 0; k + 1 < hex.size(); k += 2)
                *Byte(&dump, va + static_cast<uint32_t>(k / 2)) = static_cast<uint8_t>(std::strtoul(hex.substr(k, 2).c_str(), nullptr, 16));
        } else if (a == "--waypoint" && i + 1 < argc) {
            if (std::sscanf(argv[++i], "%d,%d,%d", &waypoint_x, &waypoint_y, &waypoint_facing) < 2) return Usage();
        } else if (a == "--objective" && i + 1 < argc) {
            objective = argv[++i];
            shown.current = ob_index_of(objective);
            if (shown.current < 0) {
                std::fprintf(stderr, "nav_evidence: no objective %s\n", objective);
                return 2;
            }
        } else if (a == "--done" && i + 1 < argc) {
            std::string list = argv[++i];
            for (size_t from = 0; from <= list.size();) {
                const size_t comma = std::min(list.find(',', from), list.size());
                const int index = ob_index_of(list.substr(from, comma - from).c_str());
                if (index < 0) return Usage();
                shown.done.push_back(index);
                from = comma + 1;
            }
        } else if (a == "--lang" && i + 1 < argc) shown.lang = ob_language(argv[++i]);
        else if (a == "--text") objective_text = true;
        else if (a == "--enemies") enemies = true;
        else if (a == "--notice" && i + 1 < argc) {
            const std::string kind = argv[++i];
            if (kind != "updated" && kind != "completed") return Usage();
            notice = kind == "updated" ? OB_NOTICE_UPDATED : OB_NOTICE_COMPLETED;
        } else if (a == "--route") route = 1;
        else if (a == "--seen-open" && i + 1 < argc) {
            int x, y, side;
            if (std::sscanf(argv[++i], "%d,%d,%d", &x, &y, &side) != 3 || side < 0 || side > 3) return Usage();
            seen_open.insert(seen_open.end(), {x, y, side});
        } else if (a == "--unlock-doors") unlock_doors = true;
        else if (a == "--map") map_panel = true;
        else if (a == "--centre" && i + 1 < argc) {
            if (std::sscanf(argv[++i], "%f,%f", &centre_x, &centre_y) != 2) return Usage();
        } else if (a == "--zoom" && i + 1 < argc) zoom = std::atoi(argv[++i]);
        else {
            return Usage();
        }
    }
    if (width < 64 || height < 64 || width > 7680 || height > 4320 || (objective && waypoint_x >= 0)) return Usage();

    static nav_snapshot_t snapshot;
    snapshot = Settle(&dump);
    PrintJson(snapshot);
    View view(width, height);
    std::vector<uint32_t> picture;
    int bw = 0, bh = 0;
    if (background && ReadBmp(background, &picture, &bw, &bh))
        for (int y = 0; y < view.ph; ++y)
            for (int x = 0; x < view.pw; ++x) view.At(view.px + x, view.py + y) = picture[static_cast<size_t>(y * bh / view.ph) * bw + x * bw / view.pw];
    op_hud_t hud = Hud(view, &snapshot, compass, minimap, reveal);
    static wp_state_t w;
    static wp_map_t map;
    op_map_t panel{};
    wp_reset(&w);
    wp_set_unlock_doors(&w, unlock_doors);
    if (snapshot.valid) {
        // A door the party saw open earlier in the level: the only proof the route accepts that a closed one opens.
        route_doors_observe(&w.doors, &snapshot);
        for (size_t k = 0; k + 2 < seen_open.size(); k += 3)
            if (nav_cell(&snapshot, seen_open[k], seen_open[k + 1]))
                w.doors.sides[seen_open[k + 1] * snapshot.width + seen_open[k]] |= static_cast<uint8_t>(1u << seen_open[k + 2]);
        if (objective) {
            static const char* const kKind[] = {"none", "here", "stairs", "unknown", "action"};
            static const char* const kLive[] = {"unknown", "on_floor", "off_cells", "absent"};
            const nav_memory_t memory{MapDump, &dump};
            static ob_source_t source;
            ob_source_reset(&source);
            source.pinned = shown.current + 1;
            ob_source_update(&source, &snapshot, &memory, nullptr, nullptr);
            if (!source.have) {
                std::fprintf(stderr, "nav_evidence: the objective state of the dump cannot be read\n");
                return 1;
            }
            static ob_view_t seen;
            ob_view_from(&source, &seen);
            static ob_aim_t aim;
            ob_aim_reset(&aim);
            ob_aim(&aim, &seen, &snapshot, &w);
            shown.goal = aim.goal;
            std::printf("{\"objective\":\"%s\",\"level\":%d,\"evidence\":%d,\"kind\":\"%s\",\"reason\":\"%s\",\"live\":\"%s\","
                        "\"from_items\":%d,\"how\":%d,\"via\":%d,\"action\":%d,\"goals\":[",
                        objective, ob_at(shown.current)->level, static_cast<int>(ob_at(shown.current)->evidence),
                        kKind[shown.goal.kind], ob_reason_text(shown.goal.reason), kLive[seen.live.state], shown.goal.live,
                        shown.goal.how, shown.goal.via, shown.goal.action);
            for (int g = 0; g < shown.goal.goals.count; ++g)
                std::printf("%s[%d,%d,%d]", g ? "," : "", shown.goal.goals.x[g], shown.goal.goals.y[g], shown.goal.goals.facing[g]);
            std::printf("],\"marker\":[%d,%d]}\n", shown.goal.marker_x, shown.goal.marker_y);
        } else if (waypoint_x >= 0) {
            const route_goals_t goal = OneGoal(snapshot, waypoint_x, waypoint_y, waypoint_facing);
            if (!goal.count) std::fprintf(stderr, "nav_evidence: (%d, %d) is not a cell to stand on\n", waypoint_x, waypoint_y);
            else wp_aim(&w, &snapshot, &goal, waypoint_x, waypoint_y);
        }
        if (w.target.set) {
            wp_why_t why;
            wp_update(&w, &snapshot, &why);
            SetWaypoint(&hud, w, snapshot, shown, route != 0);
            MarkerCell(w, snapshot, shown, &hud.target_x, &hud.target_y);
            hud.target_relative = cp_relative(cp_bearing_cells(snapshot.x, snapshot.y, hud.target_x, hud.target_y), snapshot.heading);
            PrintRouteJson(w, snapshot);
        }
        if (objective_text) ObjectiveLine(&hud, w, snapshot, shown);
        if (notice != OB_NOTICE_NONE)
            std::snprintf(hud.notice, sizeof hud.notice, "%s", ob_text(notice == OB_NOTICE_UPDATED ? OB_TEXT_UPDATED : OB_TEXT_COMPLETED, shown.lang));
        if (map_panel) {
            wp_map_open(&map, &snapshot);
            map.zoom = std::clamp(zoom, 0, WP_ZOOMS - 1);
            if (centre_x >= 0.0f) {
                map.centre_x = centre_x;
                map.centre_y = centre_y;
            }
            if (op_map_build(&panel, &map, &w, &snapshot, reveal, static_cast<float>(view.px), static_cast<float>(view.py),
                             static_cast<float>(view.pw), static_cast<float>(view.ph))) {
                MarkerCell(w, snapshot, shown, &panel.target_x, &panel.target_y);
                MapTexts(&panel, w, snapshot, shown);
            } else
                std::fprintf(stderr, "nav_evidence: the map panel has no room\n");
        }
    }
    if (enemies && snapshot.valid) {
        const nav_memory_t memory{MapDump, &dump};
        eh_view_t view{};
        eh_read(&memory, &snapshot, &view);
        hud.enemy_count = view.count;
        std::copy(view.enemy, view.enemy + view.count, hud.enemy);
        std::printf("{\"enemies\":[");
        for (int k = 0; k < view.count; ++k)
            std::printf("%s{\"actor\":%d,\"name\":\"%s\",\"cell\":[%d,%d],\"health\":%d,\"max\":%d,\"ahead\":%d}", k ? "," : "",
                        view.enemy[k].actor, view.enemy[k].name, view.enemy[k].x, view.enemy[k].y, view.enemy[k].health,
                        view.enemy[k].max_health, view.enemy[k].ahead);
        std::printf("]}\n");
    }
    if (std::strcmp(out, "-") == 0) return snapshot.valid ? 0 : 1; // the JSON alone
    std::vector<uint32_t> result;
    return Render(view, snapshot.valid ? &hud : nullptr, menu, &result, true, panel.nav ? &panel : nullptr) &&
                   WriteBmp(out, result, width, height)
               ? 0
               : 1;
}
