// Where assets/launcher/header-art.png goes in the launcher's header, and how it gets there.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

#include "trg/launcher.h"

namespace sk {

inline constexpr char kHeaderArtFile[] = "header-art.png";
inline constexpr float kHeaderArtAspect = 3840.0f / 432.0f;
inline constexpr float kHeaderArtFadeStart = 0.48f;  // the PNG's alpha mask, tools/make-header-art.ps1
inline constexpr int kHeaderArtStripWidth = 128;

struct HeaderArtRect {
    float min_x, min_y, max_x, max_y;
};

struct HeaderArtStrip {
    float min_x, max_x, min_u, max_u;
};

struct HeaderArtImage {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
};

// Full header height, whole pixels, flush with the header's top and right; only the left is cut when the window is narrow.
HeaderArtRect PlaceHeaderArt(float top, float right, float bottom, float aspect);

// SDL's software renderer, the launcher's fallback on Windows, drops triangles whose texture width times area overflows an int.
std::vector<HeaderArtStrip> SplitHeaderArt(const HeaderArtRect& rect);

// Area-averaged RGBA at the size it is shown: that renderer samples without filtering. Empty on bad input.
std::vector<uint8_t> ScaleArtRgba(const uint8_t* rgba, int width, int height, int out_width, int out_height);

bool DecodeHeaderArt(const uint8_t* png, size_t size, HeaderArtImage& image);
// The PNG compiled into the launcher; false when it is missing or does not decode.
bool LoadHeaderArt(HeaderArtImage& image);

// The header's gradient with the art over it; `art` returns the texture for a size in pixels, or none.
trg::HeaderPainter LauncherHeader(std::function<ImTextureID(int, int)> art, float art_aspect);

} // namespace sk
