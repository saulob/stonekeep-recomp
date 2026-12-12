#include "folder_browser.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iterator>
#include <sstream>
#include <system_error>
#include <utility>

#ifndef _WIN32
#include <unistd.h>
#endif

#include "core/paths.h"
#include "core/ui_text.h"

namespace fs = std::filesystem;

namespace sk {
namespace {

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

fs::path HomeFolder() {
    for (const char* variable : {"HOME", "USERPROFILE"})
        if (const char* value = std::getenv(variable); value && *value) return PathFromUtf8(value);
    return {};
}

void AddIfFolder(std::vector<Place>& places, std::string label, const fs::path& path) {
    std::error_code ec;
    if (path.empty() || !fs::is_directory(path, ec)) return;
    for (const Place& place : places)
        if (place.path == path) return;
    places.push_back({std::move(label), path});
}

#ifndef _WIN32
void AddChildren(std::vector<Place>& places, const fs::path& parent) {
    std::error_code ec;
    std::vector<fs::path> children;
    for (fs::directory_iterator it(parent, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code type_ec;
        if (it->is_directory(type_ec) && PathToUtf8(it->path().filename()).rfind('.', 0) != 0) children.push_back(it->path());
    }
    std::sort(children.begin(), children.end());
    for (const fs::path& child : children) AddIfFolder(places, PathToUtf8(child.filename()), child);
}
#endif

} // namespace

FolderListing ListFolders(const fs::path& folder, bool show_hidden) {
    FolderListing listing;
    listing.folder = folder;
    std::error_code ec;
    fs::directory_iterator it(folder, ec), end;
    if (ec) return listing;
    listing.readable = true;
    for (; it != end; it.increment(ec)) {
        if (ec) break;
        std::error_code type_ec;
        FolderEntry entry{PathToUtf8(it->path().filename())};
        if (entry.name.empty() || (!show_hidden && entry.name.front() == '.') || !it->is_directory(type_ec)) continue;
        listing.entries.push_back(std::move(entry));
    }
    std::sort(listing.entries.begin(), listing.entries.end(), [](const FolderEntry& a, const FolderEntry& b) {
        const std::string left = Lower(a.name), right = Lower(b.name);
        return left != right ? left < right : a.name < b.name;
    });
    return listing;
}

std::vector<Place> StandardPlaces(const fs::path& program_folder) {
    std::vector<Place> places;
    AddIfFolder(places, "Program folder", program_folder);
    const fs::path home = HomeFolder();
    if (!home.empty()) {
        AddIfFolder(places, "Home", home);
        for (const char* name : {"Downloads", "Desktop", "Documents"}) AddIfFolder(places, name, home / name);
    }
#ifndef _WIN32
    // SteamOS mounts SD cards at /run/media/<device>; other desktops use /run/media/<user> or /media/<user>.
    AddChildren(places, "/run/media");
    if (const char* user = std::getenv("USER"); user && *user) {
        AddChildren(places, fs::path("/run/media") / user);
        AddChildren(places, fs::path("/media") / user);
    }
    AddChildren(places, "/media");
    AddChildren(places, "/mnt");
    AddIfFolder(places, "Computer", "/");
#endif
    return places;
}

std::string_view FileChooserPreference() {
    const char* value = std::getenv("STONEKEEP_FILE_CHOOSER");
    const std::string text = Lower(value ? value : "");
    return text == "builtin" ? "builtin" : text == "native" ? "native" : "";
}

bool UseBuiltInFileChooser(bool is_windows, bool is_gamescope, bool native_picker_available, std::string_view preference) {
    if (preference == "builtin") return true;
    if (preference == "native") return false;
    if (is_windows) return false;
    return is_gamescope || !native_picker_available;
}

bool InGamescope() {
#ifdef _WIN32
    return false;
#else
    const char* display = std::getenv("GAMESCOPE_WAYLAND_DISPLAY");
    return display && *display;
#endif
}

bool NativePickerAvailable() {
#ifdef _WIN32
    return true;
#else
    const char* path = std::getenv("PATH");
    std::stringstream folders(path ? path : "");
    std::string folder;
    while (std::getline(folders, folder, ':')) {
        for (const char* tool : {"zenity", "kdialog"}) {
            const std::string candidate = (folder.empty() ? std::string(".") : folder) + "/" + tool;
            if (access(candidate.c_str(), X_OK) == 0) return true;
        }
    }
    return false;
#endif
}

void FolderBrowser::Open(const fs::path& program_folder, std::string title) {
    title_ = std::move(title);
    places_ = StandardPlaces(program_folder);
    active_ = true;
    popup_open_ = false;
    std::error_code ec;
    if (folder_.empty() || !fs::is_directory(folder_, ec)) folder_ = places_.empty() ? fs::current_path(ec) : places_.front().path;
    Go(folder_);
}

void FolderBrowser::Go(const fs::path& folder) {
    std::error_code ec;
    const fs::path resolved = fs::weakly_canonical(folder, ec);
    folder_ = ec ? folder : resolved;
    listing_ = ListFolders(folder_, false);
    focus_list_ = true;
}

std::optional<fs::path> FolderBrowser::Draw(ImFont* font, float font_size, const trg::Theme& theme) {
    if (!active_) return std::nullopt;
    const std::string title = std::string(Tr(title_.c_str())) + "###folder_browser";
    if (!popup_open_) {
        ImGui::OpenPopup(title.c_str());
        popup_open_ = true;
    }
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(viewport->Size.x * 0.88f, viewport->Size.y * 0.86f), ImGuiCond_Always);
    bool keep = true;
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
    ImGui::PushFont(font, font_size);
    const std::pair<ImGuiCol, ImVec4> colors[] = {
        {ImGuiCol_WindowBg, theme.popup},           {ImGuiCol_PopupBg, theme.popup},
        {ImGuiCol_TitleBg, theme.panel},            {ImGuiCol_TitleBgActive, theme.panel},
        {ImGuiCol_ChildBg, theme.panel},            {ImGuiCol_FrameBg, theme.frame},
        {ImGuiCol_FrameBgHovered, theme.frame_hot}, {ImGuiCol_FrameBgActive, theme.frame_active},
        {ImGuiCol_Button, theme.frame},             {ImGuiCol_ButtonHovered, theme.frame_hot},
        {ImGuiCol_ButtonActive, theme.frame_active},
        {ImGuiCol_Header, ImVec4(theme.accent.x, theme.accent.y, theme.accent.z, 0.35f)},
        {ImGuiCol_HeaderHovered, theme.frame_hot},  {ImGuiCol_HeaderActive, theme.frame_active},
        {ImGuiCol_NavCursor, theme.accent},         {ImGuiCol_Text, theme.text},
        {ImGuiCol_TextDisabled, theme.dim}};
    for (const auto& [slot, color] : colors) ImGui::PushStyleColor(slot, color);
    const int pushed = static_cast<int>(std::size(colors));
    std::optional<fs::path> picked;
    if (!ImGui::BeginPopupModal(title.c_str(), &keep, kFlags)) {
        active_ = false;
        ImGui::PopStyleColor(pushed);
        ImGui::PopFont();
        return std::nullopt;
    }

    const fs::path parent = folder_.parent_path();
    ImGui::BeginDisabled(parent.empty() || parent == folder_);
    if (ImGui::Button(Tr("Up"))) Go(parent);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", PathToUtf8(folder_).c_str());

    const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
    const float places_width = ImGui::GetContentRegionAvail().x * 0.24f;
    fs::path enter;
    if (ImGui::BeginChild("places", ImVec2(places_width, -footer), ImGuiChildFlags_Borders)) {
        for (size_t i = 0; i < places_.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(Tr(places_[i].label.c_str()), places_[i].path == folder_)) enter = places_[i].path;
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    ImGui::SameLine();
    if (ImGui::BeginChild("folders", ImVec2(0, -footer), ImGuiChildFlags_Borders)) {
        if (!listing_.readable) ImGui::TextDisabled("%s", Tr("This folder cannot be read."));
        else if (listing_.entries.empty()) ImGui::TextDisabled("%s", Tr("No folders here."));
        if (!parent.empty() && parent != folder_ && ImGui::Selectable(Tr("../  (parent folder)"))) enter = parent;
        for (size_t i = 0; i < listing_.entries.size(); ++i) {
            if (focus_list_) {
                ImGui::SetKeyboardFocusHere();
                focus_list_ = false;
            }
            ImGui::PushID(static_cast<int>(i));
            const std::string label = listing_.entries[i].name + "/";
            if (ImGui::Selectable(label.c_str())) enter = folder_ / PathFromUtf8(listing_.entries[i].name);
            ImGui::PopID();
        }
    }
    ImGui::EndChild();

    if (ImGui::Button(Tr("Choose this folder"))) picked = folder_;
    ImGui::SameLine();
    if (ImGui::Button(Tr("Cancel"))) keep = false;
    ImGui::SameLine();
    ImGui::TextDisabled("%s", Tr("Open the folder, then choose it. Controller: D-pad to move, A to open, B to cancel."));

    if (!enter.empty()) Go(enter);
    if (picked || !keep) {
        ImGui::CloseCurrentPopup();
        active_ = false;
    }
    ImGui::EndPopup();
    ImGui::PopStyleColor(pushed);
    ImGui::PopFont();
    return picked;
}

} // namespace sk
