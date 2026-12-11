#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace sk {

enum class PageId { kPlay, kDisplay, kGraphics, kGameplay, kCheats, kSaveEditor, kControls, kBugReport, kAbout };

inline constexpr PageId kPageOrder[] = {PageId::kPlay,     PageId::kDisplay,    PageId::kGraphics,
                                        PageId::kGameplay, PageId::kCheats,     PageId::kSaveEditor,
                                        PageId::kControls, PageId::kBugReport,  PageId::kAbout};

struct PageIconAsset {
    PageId page;
    const char* file;
    float optical_scale;
};

std::span<const PageIconAsset> PageIconAssets();
const PageIconAsset* FindPageIcon(PageId page);

std::vector<uint8_t> RasterizeIcon(const uint8_t* svg, size_t size, float optical_scale, int pixels);
std::vector<uint8_t> RenderPageIcon(PageId page, int pixels);
// The heart of the Sponsor on GitHub buttons (sponsor-heart.svg, the other ports' own), white on transparent.
std::vector<uint8_t> RenderSponsorHeart(int pixels);

}
