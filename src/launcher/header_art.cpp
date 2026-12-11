#include "launcher/header_art.h"

#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_surface.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "launcher/embedded_file.h"
#include "trg/headers.h"

namespace sk {

extern const EmbeddedFile kHeaderArtFiles[];

namespace {

struct Weight {
    int source;
    float amount;
};

std::vector<std::vector<Weight>> AreaWeights(int source, int target) {
    std::vector<std::vector<Weight>> weights(static_cast<size_t>(target));
    const double ratio = double(source) / double(target);
    for (int i = 0; i < target; ++i) {
        const double begin = i * ratio, end = (i + 1) * ratio;
        for (int s = int(begin); s < source && s < end; ++s) {
            const double covered = std::min(end, s + 1.0) - std::max(begin, double(s));
            if (covered > 0.0) {
                weights[size_t(i)].push_back({s, float(covered / ratio)});
            }
        }
    }
    return weights;
}

} // namespace

HeaderArtRect PlaceHeaderArt(float top, float right, float bottom, float aspect) {
    const float height = std::ceil(bottom - top);
    const float width = std::round(height * aspect);
    return {right - width, top, right, top + height};
}

std::vector<HeaderArtStrip> SplitHeaderArt(const HeaderArtRect& rect) {
    std::vector<HeaderArtStrip> strips;
    const float width = rect.max_x - rect.min_x;
    for (float x = 0.0f; x < width; x += float(kHeaderArtStripWidth)) {
        const float end = std::min(x + float(kHeaderArtStripWidth), width);
        strips.push_back({rect.min_x + x, rect.min_x + end, x / width, end / width});
    }
    return strips;
}

std::vector<uint8_t> ScaleArtRgba(const uint8_t* rgba, int width, int height, int out_width, int out_height) {
    if (!rgba || width <= 0 || height <= 0 || out_width <= 0 || out_height <= 0) {
        return {};
    }
    const auto across = AreaWeights(width, out_width);
    const auto down = AreaWeights(height, out_height);
    const size_t out_w = size_t(out_width), src_w = size_t(width);

    // Premultiplied, so that transparent texels add no colour to the faded edge.
    std::vector<float> rows(out_w * size_t(height) * 4);
    for (size_t y = 0; y < size_t(height); ++y) {
        const uint8_t* source = rgba + y * src_w * 4;
        float* row = rows.data() + y * out_w * 4;
        for (size_t x = 0; x < out_w; ++x) {
            float* pixel = row + x * 4;
            for (const Weight& weight : across[x]) {
                const uint8_t* texel = source + size_t(weight.source) * 4;
                const float alpha = texel[3] / 255.0f * weight.amount;
                pixel[0] += texel[0] * alpha;
                pixel[1] += texel[1] * alpha;
                pixel[2] += texel[2] * alpha;
                pixel[3] += alpha;
            }
        }
    }

    std::vector<uint8_t> out(out_w * size_t(out_height) * 4);
    std::vector<float> sum(out_w * 4);
    for (size_t y = 0; y < size_t(out_height); ++y) {
        std::fill(sum.begin(), sum.end(), 0.0f);
        for (const Weight& weight : down[y]) {
            const float* row = rows.data() + size_t(weight.source) * out_w * 4;
            for (size_t i = 0; i < sum.size(); ++i) {
                sum[i] += row[i] * weight.amount;
            }
        }
        uint8_t* target = out.data() + y * out_w * 4;
        for (size_t x = 0; x < out_w; ++x) {
            const float* pixel = sum.data() + x * 4;
            const float alpha = std::clamp(pixel[3], 0.0f, 1.0f);
            for (size_t c = 0; c < 3; ++c) {
                target[x * 4 + c] = alpha > 0.0f ? uint8_t(std::clamp(pixel[c] / alpha + 0.5f, 0.0f, 255.0f)) : 0;
            }
            target[x * 4 + 3] = uint8_t(alpha * 255.0f + 0.5f);
        }
    }
    return out;
}

bool DecodeHeaderArt(const uint8_t* png, size_t size, HeaderArtImage& image) {
    image = {};
    if (!png || size == 0) {
        return false;
    }
    SDL_IOStream* stream = SDL_IOFromConstMem(png, size);
    SDL_Surface* loaded = stream ? SDL_LoadPNG_IO(stream, true) : nullptr;
    SDL_Surface* rgba = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : nullptr;
    SDL_DestroySurface(loaded);
    if (!rgba) {
        return false;
    }
    if (rgba->w > 0 && rgba->h > 0) {
        image.width = rgba->w;
        image.height = rgba->h;
        image.rgba.resize(size_t(rgba->w) * size_t(rgba->h) * 4);
        const uint8_t* pixels = static_cast<const uint8_t*>(rgba->pixels);
        for (int y = 0; y < rgba->h; ++y) {
            std::memcpy(image.rgba.data() + size_t(y) * size_t(rgba->w) * 4, pixels + size_t(y) * size_t(rgba->pitch),
                        size_t(rgba->w) * 4);
        }
    }
    SDL_DestroySurface(rgba);
    return !image.rgba.empty();
}

bool LoadHeaderArt(HeaderArtImage& image) {
    for (const EmbeddedFile* file = kHeaderArtFiles; file->name; ++file) {
        if (std::strcmp(file->name, kHeaderArtFile) == 0) {
            return DecodeHeaderArt(file->data, file->size, image);
        }
    }
    image = {};
    return false;
}

trg::HeaderPainter LauncherHeader(std::function<ImTextureID(int, int)> art, float art_aspect) {
    const trg::HeaderPainter gradient = trg::headers::Gradient(
        IM_COL32(26, 14, 8, 255), IM_COL32(74, 38, 14, 255), IM_COL32(40, 21, 10, 255), IM_COL32(12, 8, 5, 255));
    return [gradient, art = std::move(art), art_aspect](const trg::HeaderContext& c) {
        gradient(c);
        const HeaderArtRect rect = PlaceHeaderArt(c.min.y, c.max.x, c.max.y, art_aspect);
        const float framebuffer = std::max(ImGui::GetIO().DisplayFramebufferScale.x, 1.0f);
        const ImTextureID texture = art(static_cast<int>((rect.max_x - rect.min_x) * framebuffer + 0.5f),
                                        static_cast<int>((rect.max_y - rect.min_y) * framebuffer + 0.5f));
        if (texture == ImTextureID{}) {
            return;
        }
        for (const HeaderArtStrip& strip : SplitHeaderArt(rect)) {
            c.draw->AddImage(ImTextureRef(texture), ImVec2(strip.min_x, rect.min_y), ImVec2(strip.max_x, rect.max_y),
                             ImVec2(strip.min_u, 0.0f), ImVec2(strip.max_u, 1.0f));
        }
    };
}

} // namespace sk
