// The enhanced movie passes without a window: a WARP device (Windows) or a Vulkan device behind SDL's offscreen video
// driver (Linux) draws into a texture that is read back.
#ifdef _WIN32
#include <windows.h>
#include <d3d11.h>
#else
#include <SDL3/SDL.h>
#endif

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "common/sk_video_pass.h"
#include "pixel_dump.h"
#include "runtime/present/present_video.h"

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

constexpr int kWidth = 160, kHeight = 96;

#ifdef _WIN32
struct Offscreen {
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    ID3D11Texture2D* target = nullptr;
    ID3D11Texture2D* staging = nullptr;
    ID3D11RenderTargetView* view = nullptr;
    present_video_t* video = nullptr;
    Offscreen() {
        D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_10_0;
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &level, 1, D3D11_SDK_VERSION, &device,
                                     nullptr, &context)))
            return;
        D3D11_TEXTURE2D_DESC d{};
        d.Width = kWidth;
        d.Height = kHeight;
        d.MipLevels = d.ArraySize = 1;
        d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        d.SampleDesc.Count = 1;
        d.BindFlags = D3D11_BIND_RENDER_TARGET;
        device->CreateTexture2D(&d, nullptr, &target);
        d.Usage = D3D11_USAGE_STAGING;
        d.BindFlags = 0;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        device->CreateTexture2D(&d, nullptr, &staging);
        if (target) device->CreateRenderTargetView(target, nullptr, &view);
        if (view && staging) video = present_video_create(device, context);
    }
    ~Offscreen() {
        present_video_destroy(video);
        if (view) view->Release();
        if (staging) staging->Release();
        if (target) target->Release();
        if (context) context->Release();
        if (device) device->Release();
    }
    bool available() const { return view && staging; }
    // Clears to black, draws, and returns the picture; empty when the passes refused the frame.
    std::vector<uint32_t> draw(const std::vector<uint32_t>& frame, int w, int h, int passes, int vivid, const int (&dst)[4]) {
        const float black[4] = {0, 0, 0, 1};
        context->ClearRenderTargetView(view, black);
        if (!present_video_draw(video, frame.data(), w, h, passes, vivid, dst[0], dst[1], dst[2], dst[3], view)) return {};
        std::vector<uint32_t> out(static_cast<size_t>(kWidth) * kHeight);
        context->CopyResource(staging, target);
        D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(context->Map(staging, 0, D3D11_MAP_READ, 0, &m))) return {};
        for (int y = 0; y < kHeight; ++y)
            std::memcpy(&out[static_cast<size_t>(y) * kWidth], static_cast<uint8_t*>(m.pData) + static_cast<size_t>(y) * m.RowPitch,
                        kWidth * 4);
        context->Unmap(staging, 0);
        sk_test::DumpPixels("video", kWidth, kHeight, out.data());
        return out;
    }
};
#else
struct Offscreen {
    SDL_GPUDevice* device = nullptr;
    SDL_GPUTexture* target = nullptr;
    SDL_GPUTransferBuffer* download = nullptr;
    present_video_t* video = nullptr;
    Offscreen() {
        if (!SDL_GetHint(SDL_HINT_VIDEO_DRIVER)) SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) return;
        device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, nullptr);
        if (!device) return;
        SDL_GPUTextureCreateInfo texture;
        SDL_zero(texture);
        texture.type = SDL_GPU_TEXTURETYPE_2D;
        texture.format = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
        texture.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        texture.width = kWidth;
        texture.height = kHeight;
        texture.layer_count_or_depth = 1;
        texture.num_levels = 1;
        target = SDL_CreateGPUTexture(device, &texture);
        SDL_GPUTransferBufferCreateInfo buffer;
        SDL_zero(buffer);
        buffer.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
        buffer.size = kWidth * kHeight * 4;
        download = SDL_CreateGPUTransferBuffer(device, &buffer);
        if (target && download) video = present_video_create(device, texture.format);
    }
    ~Offscreen() {
        present_video_destroy(video);
        if (download) SDL_ReleaseGPUTransferBuffer(device, download);
        if (target) SDL_ReleaseGPUTexture(device, target);
        if (device) SDL_DestroyGPUDevice(device);
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }
    bool available() const { return target && download; }
    std::vector<uint32_t> draw(const std::vector<uint32_t>& frame, int w, int h, int passes, int vivid, const int (&dst)[4]) {
        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device);
        if (!cmd) return {};
        if (!present_video_prepare(video, cmd, frame.data(), w, h, passes, vivid, dst[0], dst[1], dst[2], dst[3])) {
            SDL_CancelGPUCommandBuffer(cmd);
            return {};
        }
        SDL_GPUColorTargetInfo color;
        SDL_zero(color);
        color.texture = target;
        color.clear_color.a = 1.0f;
        color.load_op = SDL_GPU_LOADOP_CLEAR;
        color.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &color, 1, nullptr);
        present_video_finish(video, cmd, pass);
        SDL_EndGPURenderPass(pass);
        SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureRegion region;
        SDL_GPUTextureTransferInfo destination;
        SDL_zero(region);
        SDL_zero(destination);
        region.texture = target;
        region.w = kWidth;
        region.h = kHeight;
        region.d = 1;
        destination.transfer_buffer = download;
        SDL_DownloadFromGPUTexture(copy, &region, &destination);
        SDL_EndGPUCopyPass(copy);
        SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        if (!fence) return {};
        const bool done = SDL_WaitForGPUFences(device, true, &fence, 1);
        SDL_ReleaseGPUFence(device, fence);
        const void* mapped = done ? SDL_MapGPUTransferBuffer(device, download, false) : nullptr;
        if (!mapped) return {};
        std::vector<uint32_t> out(static_cast<size_t>(kWidth) * kHeight);
        std::memcpy(out.data(), mapped, out.size() * 4);
        SDL_UnmapGPUTransferBuffer(device, download);
        sk_test::DumpPixels("video", kWidth, kHeight, out.data());
        return out;
    }
};
#endif

int MaxStep(const std::vector<uint32_t>& px, int y, int x0, int x1) {
    int worst = 0;
    for (int x = x0 + 1; x < x1; ++x)
        worst = std::max(worst, std::abs(static_cast<int>(px[static_cast<size_t>(y) * kWidth + x] & 0xFF) -
                                         static_cast<int>(px[static_cast<size_t>(y) * kWidth + x - 1] & 0xFF)));
    return worst;
}

void TestMoviePasses() {
    CHECK(present_video_compile());
    Offscreen gpu;
    if (!gpu.available()) {
        std::printf("no headless GPU device (WARP or Vulkan): the movie passes ran compile-only\n");
        CHECK(std::getenv("STONEKEEP_REQUIRE_GPU") == nullptr);
        return;
    }
    CHECK(gpu.video != nullptr);
    if (!gpu.video) return;
    // A 64x32 frame of 8x8 blocks of two nearly equal greys: the codec's block edges in a smooth picture.
    std::vector<uint32_t> frame(64 * 32);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x) {
            const uint32_t v = 100 + (((x / 8) + (y / 8)) & 1) * 6;
            frame[static_cast<size_t>(y) * 64 + x] = v << 16 | v << 8 | v;
        }
    const int dst[4] = {16, 8, 128, 64};
    const std::vector<uint32_t> plain = gpu.draw(frame, 64, 32, 0, 0, dst);
    const std::vector<uint32_t> deblocked = gpu.draw(frame, 64, 32, SK_VIDEO_PASS_DEBLOCK, 0, dst);
    const std::vector<uint32_t> full = gpu.draw(frame, 64, 32, SK_VIDEO_PASS_DEBLOCK | SK_VIDEO_PASS_SMOOTH, 0, dst);
    CHECK(plain.size() == static_cast<size_t>(kWidth) * kHeight && deblocked.size() == plain.size() && full.size() == plain.size());
    if (plain.empty() || deblocked.empty() || full.empty()) return;
    // The picture fills its rectangle and nothing outside it.
    auto at = [&](int x, int y) { return plain[static_cast<size_t>(y) * kWidth + x] & 0xFFFFFF; };
    CHECK(at(0, 0) == 0 && at(15, 40) == 0 && at(144, 40) == 0 && at(80, 7) == 0 && at(80, 72) == 0);
    CHECK(at(16, 8) != 0 && at(143, 71) != 0);
    std::printf("max block step: plain %d, deblocked %d, deblocked+smoothed %d\n", MaxStep(plain, 40, 16, 144),
                MaxStep(deblocked, 40, 16, 144), MaxStep(full, 40, 16, 144));
    CHECK(MaxStep(plain, 40, 16, 144) >= 2);
    CHECK(MaxStep(deblocked, 40, 16, 144) < MaxStep(plain, 40, 16, 144)); // the 8x8 edges are softened
    CHECK(MaxStep(full, 40, 16, 144) <= MaxStep(deblocked, 40, 16, 144));
    // A black-bordered edge (text on black) is never deblocked: the step stays.
    for (auto& p : frame) p = 0;
    for (int y = 0; y < 32; ++y)
        for (int x = 8; x < 16; ++x) frame[static_cast<size_t>(y) * 64 + x] = 0x00404040;
    const std::vector<uint32_t> text = gpu.draw(frame, 64, 32, SK_VIDEO_PASS_DEBLOCK, 0, dst);
    CHECK(!text.empty() && MaxStep(text, 40, 16, 144) >= 20);
    // Vivid colours spread the channels of a coloured picture and leave the plain one alone.
    std::fill(frame.begin(), frame.end(), 0x00A06040u);
    const std::vector<uint32_t> natural = gpu.draw(frame, 64, 32, 0, 0, dst);
    const std::vector<uint32_t> vivid = gpu.draw(frame, 64, 32, 0, 1, dst);
    CHECK(!natural.empty() && !vivid.empty());
    if (!natural.empty() && !vivid.empty()) {
        const uint32_t n = natural[40 * kWidth + 80], v = vivid[40 * kWidth + 80];
        CHECK((n & 0xFFFFFF) == 0xA06040);
        CHECK((v >> 16 & 255) > (n >> 16 & 255) && (v & 255) < (n & 255));
    }
    CHECK(gpu.draw(frame, 0, 32, 0, 0, dst).empty()); // an empty frame is refused
}

}  // namespace

int main() {
    TestMoviePasses();
    sk_test::FinishDump("video");
    std::printf("video pass tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
