// The compass and the minimap as the game draws them: a capture's guest memory (SKMEM001) through the navigation source and
// the real overlay (op_draw) on a WARP device with no window, over the capture's own picture. Writes a BMP and prints the
// snapshot as JSON. Never writes the capture.
//   stonekeep_nav_evidence <memory.bin> <out.bmp> [--background original.bmp] [--size WxH] [--no-compass] [--no-minimap]
//                          [--reveal] [--menu] [--direction 0-3] [--turn delta,phase] [--poke VA=hexbytes]...
//   stonekeep_nav_evidence --self-test [dir]   the same overlay over a level of its own, checked pixel by pixel
#include <d3d11.h>
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include "runtime/compass_policy.h"
#include "runtime/minimap.h"
#include "runtime/navigation.h"
#include "runtime/overlay_panel.h"
#include "runtime/settings_menu.h"

namespace {

struct Dump {
    std::map<uint32_t, std::vector<uint8_t>> pages;
    std::vector<uint8_t> scratch;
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
    d->scratch.resize(size);
    for (uint32_t i = 0; i < size; ++i) {
        const auto page = d->pages.find((va + i) & ~0xFFFu);
        d->scratch[i] = page == d->pages.end() ? 0 : page->second[(va + i) & 0xFFFu];
    }
    return d->scratch.data();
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

int Usage() {
    std::fprintf(stderr, "usage: stonekeep_nav_evidence <memory.bin> <out.bmp> [--background bmp] [--size WxH] [--no-compass]"
                         " [--no-minimap] [--reveal] [--menu] [--direction 0-3] [--turn delta,phase] [--poke VA=hex]...\n"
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
    hud.compass_alpha = hud.minimap_alpha = 1.0f;
    hud.nav = snapshot;
    return hud;
}

// One frame of the overlay over the view's canvas: the HUD (NULL for none; not drawn without `draw_hud`) and, with `menu`, the
// F10 panel showing the HUD's settings.
bool Render(const View& v, const op_hud_t* hud, bool menu, std::vector<uint32_t>* out, bool draw_hud = true) {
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
        sm_state_t state{};
        sm_values_t values{};
        sm_row_t rows[SM_ROWS_MAX];
        op_frame_t frame{};
        frame.view_w = static_cast<float>(v.width);
        frame.view_h = static_cast<float>(v.height);
        frame.dpi_scale = 1.0f;
        frame.hud = draw_hud ? hud : nullptr;
        if (menu) {
            sm_open(&state);
            values.compass = hud && hud->compass;
            values.minimap = hud && hud->minimap;
            values.reveal_map = hud && hud->reveal;
            frame.menu = 1;
            frame.title = "Stonekeep Recompiled";
            frame.row_count = sm_rows(&state, &values, rows, SM_ROWS_MAX);
            frame.rows = rows;
            frame.help = sm_help();
            frame.help_lines = OP_HELP_LINES;
        }
        op_draw(device, context, rtv, v.width, v.height, &frame);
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

uint64_t Checksum(const Dump& d) {
    uint64_t h = 1469598103934665603ull;
    for (const auto& page : d.pages)
        for (uint8_t b : page.second) h = (h ^ b) * 1099511628211ull;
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
    bool menu = false;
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
        } else {
            return Usage();
        }
    }
    if (width < 64 || height < 64 || width > 7680 || height > 4320) return Usage();

    static nav_snapshot_t snapshot;
    snapshot = Settle(&dump);
    PrintJson(snapshot);
    View view(width, height);
    std::vector<uint32_t> picture;
    int bw = 0, bh = 0;
    if (background && ReadBmp(background, &picture, &bw, &bh))
        for (int y = 0; y < view.ph; ++y)
            for (int x = 0; x < view.pw; ++x) view.At(view.px + x, view.py + y) = picture[static_cast<size_t>(y * bh / view.ph) * bw + x * bw / view.pw];
    const op_hud_t hud = Hud(view, &snapshot, compass, minimap, reveal);
    std::vector<uint32_t> result;
    return Render(view, snapshot.valid ? &hud : nullptr, menu, &result) && WriteBmp(out, result, width, height) ? 0 : 1;
}
