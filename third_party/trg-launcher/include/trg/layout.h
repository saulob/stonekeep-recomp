// The launcher's metrics, with no dependency on Dear ImGui.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string_view>
#include <vector>

namespace trg {

// ----------------------------------------------------------------- layout ---
// Logical pixels: geometry is multiplied by Ui::scale(), and PushFont applies
// the display scale to text sizes itself.
namespace layout {
inline constexpr float kTextBody = 16.0f;  // buttons, combos, Fonts::size
inline constexpr float kTextLabel = 17.0f;
inline constexpr float kTextHelp = 15.0f;
inline constexpr float kTextSection = 19.0f;
inline constexpr float kTextPage = 30.0f;
inline constexpr float kTextSidebar = 17.0f;
inline constexpr float kTextFooter = 15.0f;

// Opaque, so that a line keeps its contrast on the page, on a panel and on a card.
inline constexpr float kRowBorder[3] = {46.0f / 255.0f, 59.0f / 255.0f, 84.0f / 255.0f};
inline constexpr float kPanelBorder[3] = {58.0f / 255.0f, 74.0f / 255.0f, 102.0f / 255.0f};

inline constexpr float kControlHeight = 34.0f;
inline constexpr float kItemGap = 6.0f;
inline constexpr float kRowPadding = 8.0f;  // above and below a row's content
inline constexpr float kLabelGap = 3.0f;    // between a row's label and help text
inline constexpr float kInfoGridPadding = 5.0f;
inline constexpr float kSectionGap = 10.0f;  // added above a section title, on top of the item spacing

inline constexpr float kMargin = 14.0f;
inline constexpr float kBodyGap = 6.0f;  // between the header and the panels
inline constexpr float kContentPadding = 18.0f;
inline constexpr float kContentTop = 12.0f;
inline constexpr float kContentBottom = 6.0f;

inline constexpr float kSidebarPadding = 6.0f;
inline constexpr float kSidebarRow = 42.0f;
inline constexpr float kSidebarRowMin = 32.0f;
inline constexpr float kSidebarIcon = 21.0f;
inline constexpr float kSidebarIconInset = 12.0f;  // from the row's left edge
inline constexpr float kSidebarIconGap = 11.0f;    // between the icon box and the label
inline constexpr float kSidebarGap = 2.0f;

inline constexpr float kSupportIconBlock = 40.0f;
inline constexpr float kSupportIconHeart = 22.0f;
inline constexpr float kSupportIconGap = 14.0f;  // between the block and the card's text

inline constexpr float kFooterHeight = 60.0f;
inline constexpr float kFooterButtonHeight = 36.0f;
inline constexpr float kFooterButtonWidth = 108.0f;
inline constexpr float kFooterGap = 10.0f;
inline constexpr float kPlayWidth = 190.0f;
inline constexpr float kPlayHeight = 42.0f;
inline constexpr float kKeycapHeight = 26.0f;
inline constexpr float kKeycapPadding = 8.0f;
inline constexpr float kKeycapRounding = 6.0f;
inline constexpr float kKeycapGap = 6.0f;     // between a keycap and its action
inline constexpr float kKeyHintGap = 12.0f;   // between two shortcuts
inline constexpr float kFooterSeparator = 28.0f;
inline constexpr float kFooterSeparatorGap = 10.0f;
inline constexpr float kFooterHelpLine = 18.0f;  // between the helper lines' centres

inline float HeaderHeight(float viewport_height, float scale) {
  return std::clamp(viewport_height * 0.145f, 88.0f * scale, 140.0f * scale);
}

inline float SidebarWidth(float viewport_width, float scale) {
  return std::clamp(viewport_width * 0.15f, 168.0f * scale, 176.0f * scale);
}

inline float SidebarHeight(int pages, float row = kSidebarRow) {
  return kSidebarPadding * 2.0f + float(pages) * row + float(pages - 1) * kSidebarGap;
}

// The full row while every page fits, less in a window too short for that.
inline float SidebarRowFor(int pages, float body_height) {
  const float rows = body_height - SidebarHeight(pages, 0.0f);
  return std::clamp(std::floor(rows / float(pages)), kSidebarRowMin, kSidebarRow);
}

inline float ControlColumnWidth(float row_width, float scale) {
  return std::clamp(row_width * 0.34f, 280.0f * scale, 360.0f * scale);
}

// A whole number of pixels, so that lines stay crisp at any display scale.
inline float LineThickness(float scale) { return std::max(1.0f, std::floor(scale + 0.5f)); }
inline float PassiveLineThickness(float scale) { return std::max(1.0f, std::floor(scale)); }
// The panel drawn over a border softens one pixel of it.
inline float PanelBorderWidth(float scale) { return LineThickness(scale) + 1.0f; }

// The action edge: `width` logical pixels, in whole pixels at this scale and never thinner than one.
inline float ActionEdgeThickness(float width, float scale) { return std::max(1.0f, std::floor(width * scale + 0.5f)); }

// A page's width with room for its scrollbar, so that the bar appearing moves nothing.
inline float StableContentWidth(float body_width, float scrollbar_size) { return body_width - scrollbar_size; }

inline constexpr float SidebarLabelX() { return kSidebarIconInset + kSidebarIcon + kSidebarIconGap; }

// Where to place a line so that the point `visual_center` below its top lands on `center`.
inline float CenteredTop(float center, float visual_center) { return std::floor(center - visual_center + 0.5f); }

struct KeyHint {
  std::string_view key;  // empty when the text has no key
  std::string_view action;
};

// "Enter  Play     Esc  Quit": two spaces inside a shortcut, more between shortcuts.
inline std::vector<KeyHint> ParseKeyHints(std::string_view text) {
  std::vector<KeyHint> hints;
  while (!text.empty()) {
    const size_t begin = text.find_first_not_of(' ');
    if (begin == std::string_view::npos) break;
    text.remove_prefix(begin);
    const size_t end = text.find("   ");
    std::string_view item = text.substr(0, end);
    text.remove_prefix(item.size());
    const size_t gap = item.find("  ");
    if (gap == std::string_view::npos) {
      hints.push_back({{}, item});
    } else {
      hints.push_back({item.substr(0, gap), item.substr(item.find_first_not_of(' ', gap))});
    }
  }
  return hints;
}

// The footer's helper text, one sentence per line.
inline std::vector<std::string_view> SplitSentences(std::string_view text) {
  std::vector<std::string_view> lines;
  while (!text.empty()) {
    const size_t end = text.find(". ");
    if (end == std::string_view::npos) {
      lines.push_back(text);
      break;
    }
    lines.push_back(text.substr(0, end + 1));
    text.remove_prefix(end + 2);
  }
  return lines;
}
}  // namespace layout

}  // namespace trg
