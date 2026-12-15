#include "folder_browser.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iterator>
#include <sstream>
#include <system_error>
#include <utility>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "core/paths.h"
#include "core/ui_text.h"

namespace fs = std::filesystem;

namespace sk {
namespace {

constexpr std::string_view kGameExtensions[] = {".iso", ".bin", ".cue", ".zip", ".exe"};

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

std::string GameFilePatterns() {
    std::string patterns;
    for (const auto extension : kGameExtensions) {
#ifdef _WIN32
        constexpr unsigned variants = 1;
#else
        const unsigned variants = 1U << (extension.size() - 1);
#endif
        for (unsigned mask = 0; mask < variants; ++mask) {
            if (!patterns.empty()) patterns += ';';
            patterns += "*.";
            for (size_t i = 1; i < extension.size(); ++i) {
                const char c = extension[i];
                patterns += (mask & (1U << (i - 1))) ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
            }
        }
    }
    return patterns;
}

FolderListing ListFolders(const fs::path& folder, bool show_hidden, bool game_files) {
    FolderListing listing;
    listing.folder = folder;
    if (folder.empty() || HasLinkComponent(folder)) return listing;
    std::error_code ec;
    fs::directory_iterator it(folder, ec), end;
    if (ec) return listing;
    listing.readable = true;
    for (; it != end; it.increment(ec)) {
        if (ec) break;
        std::error_code type_ec;
        FolderEntry entry{PathToUtf8(it->path().filename())};
        if (entry.name.empty() || (!show_hidden && entry.name.front() == '.')) continue;
        const fs::file_status status = it->symlink_status(type_ec);
        if (type_ec) continue;
        entry.directory = fs::is_directory(status);
        if (!entry.directory) {
            if (!game_files || !fs::is_regular_file(status)) continue;
            const std::string extension = Lower(PathToUtf8(it->path().extension()));
            if (std::find(std::begin(kGameExtensions), std::end(kGameExtensions), extension) == std::end(kGameExtensions)) continue;
        }
        listing.entries.push_back(std::move(entry));
    }
    std::sort(listing.entries.begin(), listing.entries.end(), [](const FolderEntry& a, const FolderEntry& b) {
        if (a.directory != b.directory) return a.directory;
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
#ifdef _WIN32
    const DWORD drives = GetLogicalDrives();
    for (unsigned i = 0; i < 26; ++i) {
        if (!(drives & (1UL << i))) continue;
        const std::string drive = std::string(1, static_cast<char>('A' + i)) + ":\\";
        places.push_back({drive, PathFromUtf8(drive)});
    }
#else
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

void FolderBrowser::Open(const fs::path& program_folder, std::string title, bool game_files) {
    title_ = std::move(title);
    game_files_ = game_files;
    places_ = StandardPlaces(program_folder);
    active_ = true;
    popup_open_ = false;
    std::error_code ec;
    if (folder_.empty() || !fs::is_directory(folder_, ec)) folder_ = places_.empty() ? fs::current_path(ec) : places_.front().path;
    Go(folder_);
}

void FolderBrowser::Go(const fs::path& folder) {
    folder_ = folder.lexically_normal();
    listing_ = ListFolders(folder_, false, game_files_);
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

    const char* hint = Tr(game_files_ ? "Choose the file. Controller: D-pad to move, A to choose, B to cancel."
                                     : "Open the folder, then choose it. Controller: D-pad to move, A to open, B to cancel.");
    const float hint_height = ImGui::CalcTextSize(hint, nullptr, false, ImGui::GetContentRegionAvail().x).y;
    const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y + hint_height;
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
        else if (listing_.entries.empty())
            ImGui::TextDisabled("%s", Tr(game_files_ ? "No matching files or folders here." : "No folders here."));
        if (!parent.empty() && parent != folder_ && ImGui::Selectable(Tr("../  (parent folder)"))) enter = parent;
        for (size_t i = 0; i < listing_.entries.size(); ++i) {
            if (focus_list_) {
                ImGui::SetKeyboardFocusHere();
                ImGui::SetNavCursorVisible(true);
                focus_list_ = false;
            }
            ImGui::PushID(static_cast<int>(i));
            const FolderEntry& entry = listing_.entries[i];
            const std::string label = entry.directory ? entry.name + "/" : entry.name;
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            const float width = ImGui::GetContentRegionAvail().x;
            if (ImGui::Selectable("##path", false, ImGuiSelectableFlags_NoAutoClosePopups, ImVec2(0, ImGui::GetTextLineHeight()))) {
                const fs::path path = folder_ / PathFromUtf8(entry.name);
                if (entry.directory) enter = path;
                else picked = path;
            }
            if (ImGui::IsItemVisible()) {
                ImGui::GetWindowDrawList()->AddText(origin, ImGui::GetColorU32(ImGuiCol_Text), label.c_str());
                if ((ImGui::IsItemHovered() || ImGui::IsItemFocused()) && ImGui::CalcTextSize(label.c_str()).x > width &&
                    ImGui::BeginTooltip()) {
                    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
                    ImGui::TextUnformatted(label.c_str());
                    ImGui::PopTextWrapPos();
                    ImGui::EndTooltip();
                }
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();

    if (!game_files_) {
        ImGui::BeginDisabled(!listing_.readable);
        if (ImGui::Button(Tr("Choose this folder"))) picked = folder_;
        ImGui::EndDisabled();
        ImGui::SameLine();
    }
    if (ImGui::Button(Tr("Cancel"))) keep = false;
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
        (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)))
        keep = false;
    ImGui::PushStyleColor(ImGuiCol_Text, theme.dim);
    ImGui::TextWrapped("%s", hint);
    ImGui::PopStyleColor();

    if (!keep) picked.reset();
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
