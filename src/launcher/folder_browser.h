// The launcher's own folder picker, for desktops without zenity or kdialog and for Gamescope (Steam Deck Gaming Mode),
// where a desktop dialog cannot be shown. Usable with the mouse, the keyboard and a controller.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <imgui.h>

#include "trg/launcher.h"

namespace sk {

struct FolderEntry {
    std::string name;
};

struct FolderListing {
    std::filesystem::path folder;
    std::vector<FolderEntry> entries;  // subfolders only, sorted case-insensitively
    bool readable = false;
};

struct Place {
    std::string label;
    std::filesystem::path path;
};

FolderListing ListFolders(const std::filesystem::path& folder, bool show_hidden);
std::vector<Place> StandardPlaces(const std::filesystem::path& program_folder);

// "native", "builtin", or "" from STONEKEEP_FILE_CHOOSER.
std::string_view FileChooserPreference();
bool UseBuiltInFileChooser(bool is_windows, bool is_gamescope, bool native_picker_available, std::string_view preference);
bool InGamescope();
bool NativePickerAvailable();

class FolderBrowser {
public:
    void Open(const std::filesystem::path& program_folder, std::string title);
    bool active() const { return active_; }

    // The chosen folder, once; nullopt while the window is open or after it is cancelled.
    std::optional<std::filesystem::path> Draw(ImFont* font, float font_size, const trg::Theme& theme);

private:
    void Go(const std::filesystem::path& folder);

    bool active_ = false;
    bool popup_open_ = false;
    bool focus_list_ = false;
    std::string title_;
    std::filesystem::path folder_;
    std::vector<Place> places_;
    FolderListing listing_;
};

} // namespace sk
