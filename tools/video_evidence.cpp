// Runs the enhanced movie passes (WARP, no window) on captured 640x480 movie frames and writes BMPs of the same frame
// scaled by Catmull-Rom alone and through the deblock and smoothing passes: stonekeep_video_evidence <in.bmp> <out-prefix>.
#include <d3d11.h>
#include <windows.h>

#include <cstdio>
#include <cstdint>
#include <fstream>
#include <vector>

#include "common/sk_display.h"
#include "common/sk_video_pass.h"
#include "present/present_video.h"

namespace {

bool ReadBmp(const char* path, std::vector<uint32_t>* px, int* w, int* h) {
    std::ifstream f(path, std::ios::binary);
    unsigned char hd[54];
    if (!f.read(reinterpret_cast<char*>(hd), 54)) return false;
    *w = *reinterpret_cast<int32_t*>(&hd[18]);
    *h = *reinterpret_cast<int32_t*>(&hd[22]);
    const int row = (*w * 3 + 3) & ~3;
    std::vector<unsigned char> line(static_cast<size_t>(row));
    px->assign(static_cast<size_t>(*w) * *h, 0);
    for (int y = *h - 1; y >= 0; --y) {
        if (!f.read(reinterpret_cast<char*>(line.data()), row)) return false;
        for (int x = 0; x < *w; ++x)
            (*px)[static_cast<size_t>(y) * *w + x] = line[x * 3 + 2] << 16 | line[x * 3 + 1] << 8 | line[x * 3];
    }
    return true;
}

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

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    std::vector<uint32_t> screen;
    int w = 0, h = 0;
    if (!ReadBmp(argv[1], &screen, &w, &h) || w != 640 || h != 480) return 3;
    std::vector<uint32_t> widened(576 * 320), decoded(SK_MOVIE_SRC_W * SK_MOVIE_SRC_H);
    for (int y = 0; y < 320; ++y)
        for (int x = 0; x < 576; ++x) widened[static_cast<size_t>(y) * 576 + x] = screen[static_cast<size_t>(y + 15) * 640 + x + 32];
    sk_movie_unwiden(widened.data(), 576, decoded.data());
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_10_0;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &level, 1, D3D11_SDK_VERSION, &device, nullptr, &context)))
        return 4;
    const int ow = 1152, oh = 640;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = ow;
    d.Height = oh;
    d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_RENDER_TARGET;
    ID3D11Texture2D *target = nullptr, *staging = nullptr;
    device->CreateTexture2D(&d, nullptr, &target);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    device->CreateTexture2D(&d, nullptr, &staging);
    ID3D11RenderTargetView* view = nullptr;
    device->CreateRenderTargetView(target, nullptr, &view);
    present_video_t* video = present_video_create(device, context);
    if (!video || !view) return 5;
    const struct { const char* name; int passes; } kinds[] = {
        {"catmull", 0}, {"enhanced", SK_VIDEO_PASS_DEBLOCK | SK_VIDEO_PASS_SMOOTH}};
    for (const auto& kind : kinds) {
        const float black[4] = {0, 0, 0, 1};
        context->ClearRenderTargetView(view, black);
        if (!present_video_draw(video, decoded.data(), SK_MOVIE_SRC_W, SK_MOVIE_SRC_H, kind.passes, 0, 0, 0, ow, oh, view)) return 6;
        context->CopyResource(staging, target);
        D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(context->Map(staging, 0, D3D11_MAP_READ, 0, &m))) return 7;
        std::vector<uint32_t> out(static_cast<size_t>(ow) * oh);
        for (int y = 0; y < oh; ++y) std::memcpy(&out[static_cast<size_t>(y) * ow], static_cast<uint8_t*>(m.pData) + static_cast<size_t>(y) * m.RowPitch, ow * 4);
        context->Unmap(staging, 0);
        WriteBmp(std::string(argv[2]) + "_" + kind.name + ".bmp", out, ow, oh);
    }
    WriteBmp(std::string(argv[2]) + "_decoded.bmp", decoded, SK_MOVIE_SRC_W, SK_MOVIE_SRC_H);
    present_video_destroy(video);
    view->Release();
    staging->Release();
    target->Release();
    context->Release();
    device->Release();
    return 0;
}
