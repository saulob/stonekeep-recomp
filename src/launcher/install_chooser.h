// The window that lists several valid Stonekeep installations found in the selected folder; nothing is imported until the
// player confirms one. Usable with the mouse, the keyboard and a controller.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include <imgui.h>

#include "trg/launcher.h"

namespace sk {

struct ChooserEntry {
    std::string title;      // "GOG.com French v1.2"
    std::string languages;  // "Text French, voices French"
    std::string details;    // "Original v1.0, runs as v1.2, official patch added"
    std::string path;
    std::string state;      // "Ready", or why it cannot be imported
    bool ready = false;
};

class InstallChooser {
public:
    void Open(std::vector<ChooserEntry> entries, std::string folder);
    bool active() const { return active_; }

    // The confirmed entry's index, once; nullopt while the window is open or after it is cancelled.
    std::optional<size_t> Draw(ImFont* font, float font_size, const trg::Theme& theme);

private:
    bool active_ = false;
    bool popup_open_ = false;
    bool focus_list_ = false;
    int selected_ = -1;
    std::string folder_;
    std::vector<ChooserEntry> entries_;
};

} // namespace sk
