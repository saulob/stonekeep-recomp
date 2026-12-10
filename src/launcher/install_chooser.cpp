#include "install_chooser.h"

#include <iterator>
#include <utility>

#include "core/ui_text.h"

namespace sk {
namespace {

constexpr char kTitle[] = "Several Stonekeep installations were found";

} // namespace

void InstallChooser::Open(std::vector<ChooserEntry> entries, std::string folder) {
    entries_ = std::move(entries);
    folder_ = std::move(folder);
    selected_ = -1;
    for (size_t i = 0; i < entries_.size() && selected_ < 0; ++i)
        if (entries_[i].ready) selected_ = static_cast<int>(i);
    active_ = true;
    popup_open_ = false;
    focus_list_ = true;
}

std::optional<size_t> InstallChooser::Draw(ImFont* font, float font_size, const trg::Theme& theme) {
    if (!active_) return std::nullopt;
    const std::string title = std::string(Tr(kTitle)) + "###installations_found";
    if (!popup_open_) {
        ImGui::OpenPopup(title.c_str());
        popup_open_ = true;
    }
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(viewport->Size.x * 0.88f, viewport->Size.y * 0.80f), ImGuiCond_Always);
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

    if (!ImGui::BeginPopupModal(title.c_str(), &keep, kFlags)) {
        active_ = false;
        ImGui::PopStyleColor(pushed);
        ImGui::PopFont();
        return std::nullopt;
    }

    ImGui::TextWrapped("%s", Tr("Choose the one to import. Only one is imported; the others stay where they are."));
    ImGui::TextDisabled("%s", folder_.c_str());
    ImGui::Spacing();

    const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
    std::optional<size_t> picked;
    if (ImGui::BeginChild("installations", ImVec2(0, -footer), ImGuiChildFlags_Borders)) {
        for (size_t i = 0; i < entries_.size(); ++i) {
            const ChooserEntry& entry = entries_[i];
            ImGui::PushID(static_cast<int>(i));
            if (focus_list_ && static_cast<int>(i) == selected_) {
                ImGui::SetKeyboardFocusHere();
                focus_list_ = false;
            }
            const float height = ImGui::GetTextLineHeightWithSpacing() * 4.0f;
            ImGui::BeginDisabled(!entry.ready);
            const bool chosen = ImGui::Selectable("##row", selected_ == static_cast<int>(i),
                                                  ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0, height));
            ImGui::EndDisabled();
            if (entry.ready && chosen) {
                selected_ = static_cast<int>(i);
                // A click selects; a double click, or Enter and the controller's A on the focused row, imports.
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) || !ImGui::IsMouseClicked(ImGuiMouseButton_Left)) picked = i;
            }
            if (entry.ready && ImGui::IsItemFocused()) selected_ = static_cast<int>(i);
            const ImVec2 min = ImGui::GetItemRectMin();
            const float line = ImGui::GetTextLineHeightWithSpacing();
            const float pad = ImGui::GetStyle().FramePadding.x;
            ImDrawList* draw = ImGui::GetWindowDrawList();
            const ImU32 text = ImGui::GetColorU32(entry.ready ? ImGuiCol_Text : ImGuiCol_TextDisabled);
            const ImU32 dim = ImGui::GetColorU32(ImGuiCol_TextDisabled);
            draw->AddText(ImVec2(min.x + pad, min.y), text, entry.title.c_str());
            const std::string facts = entry.languages.empty() ? entry.details : entry.languages + "  \xC2\xB7  " + entry.details;
            draw->AddText(ImVec2(min.x + pad, min.y + line), dim, facts.c_str());
            draw->AddText(ImVec2(min.x + pad, min.y + 2 * line), dim, entry.state.c_str());
            draw->AddText(ImVec2(min.x + pad, min.y + 3 * line), dim, entry.path.c_str());
            ImGui::PopID();
        }
    }
    ImGui::EndChild();

    // Escape and the controller's B go to the focused list first; they close the window from anywhere inside it.
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
        (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)))
        keep = false;
    const bool can_import = selected_ >= 0 && entries_[static_cast<size_t>(selected_)].ready;
    ImGui::BeginDisabled(!can_import);
    if (ImGui::Button((std::string(Tr("Import")) + "###import").c_str())) picked = static_cast<size_t>(selected_);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button((std::string(Tr("Cancel")) + "###cancel").c_str())) keep = false;
    const bool cancel_focused = ImGui::IsItemFocused();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", Tr("Enter or double click imports the highlighted one. Controller: D-pad to move, A to import, B to cancel."));

    if (can_import && !cancel_focused && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
        (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) ||
         ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false)))
        picked = static_cast<size_t>(selected_);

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
