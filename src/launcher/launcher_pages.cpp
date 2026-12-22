#include "launcher_pages.h"

#include <imgui.h>

#include <cfloat>
#include <system_error>

#include "core/paths.h"
#include "core/settings.h"
#include "core/text_language.h"
#include "core/ui_text.h"
#include "core/version.h"
#include "runtime/gamepad.h"

namespace sk {
namespace {

namespace keys = settings;

#ifdef _WIN32
#define SK_GPU_API "Direct3D 11"
constexpr char kNoGraphicsCard[] = "No Direct3D 11 graphics card was found: the game draws with WARP or GDI.";
constexpr char kAboutDescription[] =
    "Stonekeep Recompiled. PC port powered by static recompilation: the 1995 DOS game runs as native x64 code on "
    "modern Windows, presented with Direct3D 11. No game files are included; the game runs from the player's own "
    "installation. Port by saulob, recompiled with pcrecomp by sp00nz. Original game by Interplay.";
constexpr char kAboutRenderer[] = "Direct3D 11 (the original 320x200 picture, scaled)";
#else
#define SK_GPU_API "Vulkan"
constexpr char kNoGraphicsCard[] = "No Vulkan graphics card was found: the game draws with the SDL renderer.";
constexpr char kAboutDescription[] =
    "Stonekeep Recompiled. PC port powered by static recompilation: the 1995 DOS game runs as native x86_64 code on "
    "Linux, presented with Vulkan through SDL3. No game files are included; the game runs from the player's own "
    "installation. Port by saulob, recompiled with pcrecomp by sp00nz. Original game by Interplay.";
constexpr char kAboutRenderer[] = "Vulkan through SDL3 (the original 320x200 picture, scaled)";
#endif

constexpr char kGameFilesHelp[] =
    "Import your original Stonekeep installation, CD image, ZIP archive or GOG.com installer. Reinstalling preserves your "
    "saves and settings.";
constexpr char kSupportedFormats[] = "ISO, BIN, CUE, ZIP, GOG.com installer (EXE) or the game folder";
constexpr const char* kSupportedVersions[] = {"GOG - English", "GOG - French", "GOG - German", "GOG - Brazilian Portuguese",
                                              "Original CD-ROM - English", "Original CD-ROM - French", "Russian"};
constexpr char kGameplayF10Help[] =
    "Press F10 in-game to open the settings menu. Compatible options can be changed there while you play.";
constexpr char kDisplayModeHelp[] = "Borderless Fullscreen fills the monitor. F11 or Alt+Enter switches while playing.";
constexpr char kWindowSizeHelp[] =
    "The game window's size in pixels in Windowed mode. Auto opens the window where and as large as it was last left. "
    "This is only the output size: the game still draws its original 320x200 picture (640x480 for movies) and it is "
    "scaled to the window.";
constexpr char kMonitorHelp[] = "The display the game opens on.";
constexpr char kGraphicsCardHelp[] =
    "Selects which graphics card presents the game. If the selected card is no longer available, the first available "
    "card is used.";
constexpr char kVSyncHelp[] = "On prevents tearing. Off allows it, for the lowest latency and G-Sync/FreeSync.";
constexpr char kPresentationHelp[] =
    "How the picture fits a window or display of another shape. Letterbox keeps the original 4:3 shape (movies their "
    "own) with black bars; Stretch fills the window.";
constexpr char kRendererHelp[] =
    "Original shows the picture the game draws at 320 x 200. Enhanced composes the dungeon from the game's own decompressed "
    "sprites on the GPU at the Render resolution, so scaled sprites keep the detail the 320 x 200 picture drops; the "
    "interface and anything else the game draws are shown as it draws them. Needs " SK_GPU_API "; Original is used when it "
    "cannot run.";
constexpr char kRenderResolutionHelp[] =
    "The size the Enhanced renderer composes the picture at, always 4:3. The 1920 x 1080, 2560 x 1440 and 3840 x 2160 "
    "choices compose the 4:3 picture at that monitor height (1440 x 1080, 1920 x 1440, 2880 x 2160). The Filter then "
    "scales it to the window.";
constexpr char kFilterHelp[] =
    "How the picture is scaled. Nearest Neighbor shows the original pixels, hard-edged. Bilinear is a plain smooth "
    "scale with no sharpening. Sharp is the best quality: the interface and text stay crisp (sharp-bilinear) and, with "
    "the Enhanced renderer, sprites are enlarged once with Catmull-Rom and FidelityFX CAS. F12 switches while playing.";
constexpr char kIntegerHelp[] =
    "Scales the picture by whole multiples of its pixels, so every pixel is the same size, with black borders around "
    "it. Square pixels: the picture is a little wider than its original 4:3 shape.";
constexpr char kVividHelp[] = "More saturated colors and a little more contrast. F9 switches while playing.";
constexpr char kVideoEnhanceHelp[] =
    "Movies are scaled once from the frame the game decodes (432 x 320), not from the picture it widens to 576 x 320: the "
    "codec's 8 x 8 block edges are softened where the picture is smooth, the palette's dither is smoothed and the scale is "
    "Catmull-Rom. Off shows the player's own picture through the Filter. Needs " SK_GPU_API ".";
constexpr char kFpsTitleHelp[] =
    "Shows the frame rate the window presents in its title: Stonekeep Recompiled | FPS: 60.00";
constexpr char kResolutionTitleHelp[] =
    "Shows the resolution the picture is drawn at in the window title: Stonekeep Recompiled | 1440x1080. It is the Enhanced "
    "renderer's composition size, or the game's own framebuffer (320x200, 640x480 in movies) with the Original renderer; "
    "never the size of the window.";
constexpr char kFrameCounterHelp[] =
    "Shows the presented frame rate and frame time in a corner of the game. F6 shows or hides it while playing.";
constexpr char kLanguageHelp[] = "Select the language used for game text and subtitles.";
constexpr char kSkipDialogueHelp[] = "Press A or Space to advance dialogue pages or skip videos.";
constexpr char kVideoSubtitlesHelp[] = "Shows subtitles in the chosen language over the movies, where people speak.";
constexpr char kOriginalFmHelp[] = "Classic Sound Blaster FM music synthesis.";
constexpr char kShowEnemyHealthHelp[] = "Shows the health of the enemies in reach as a bar. Display only: the game is not changed.";
constexpr char kModernInventoryHelp[] =
    "Shows the backpack as a grid of the items' own pictures with categories, search, sorting and drag and drop when the "
    "inventory opens. Every move is made by the game's own inventory; C switches to the original screen.";
constexpr char kItemHighlightHelp[] =
    "Outlines the items on the floor that the party can see, marks the ones seen on the minimap and names the one under "
    "the cursor. Holding the highlight key "
    "shows them while it is off. Display only: the game is not changed.";
constexpr char kHighlightKeyHelp[] = "Hold it to show Item Highlight while the option is off. The game still receives the key.";
constexpr char kUnarmedDamageHelp[] =
    "Makes unarmed attacks deal damage even against armored enemies. Works with Damage Multiplier.";
constexpr char kDamageMultiplierHelp[] =
    "Multiplies the damage Drake deals to enemies after armor. Hits that deal no damage stay at zero. 1x is the original game.";
constexpr char kNoClipHelp[] = "Walk through walls, closed doors and solid obstacles.";
constexpr char kInfiniteHealthHelp[] = "Prevents the player from losing health or dying from damage.";
constexpr char kInfiniteAllyHealthHelp[] = "Prevents the companions in your party from losing health or dying from damage.";
constexpr char kUnlockAllDoorsHelp[] = "Allows locked doors to be opened without keys while preserving essential story events.";
constexpr char kCompassHelp[] = "Shows a compass at the top of the game picture that turns with the party.";
constexpr char kMinimapHelp[] =
    "Shows a minimap of the explored dungeon in the bottom left corner of the game picture, turning with the party.";
constexpr char kRevealMapHelp[] = "Reveals unexplored areas on the minimap without changing your save or in-game exploration progress.";
constexpr char kWaypointsHelp[] =
    "Marks the current objective on the compass and the minimap, with its distance in steps under the compass. The game sets "
    "the objectives itself; F1 (View on the controller) shows the Map & Objectives panel at any time.";
constexpr char kWaypointRouteHelp[] =
    "Draws the way to the current objective on the minimap and shows which way the next step goes. Needs Enable Waypoints.";
constexpr char kObjectiveTextHelp[] = "Shows the current objective under the compass, hidden while a character speaks.";
constexpr char kControllerHelp[] =
    "Xbox, PlayStation and other controllers work without setup, at the same time as the keyboard and mouse, and can be "
    "connected or disconnected at any time.";
constexpr char kCursorSpeedHelp[] = "How fast the right stick moves the mouse cursor, in percent of the default speed.";
constexpr char kStickDeadzoneHelp[] =
    "How far a stick moves before it counts. Raise it if the cursor or the party drifts with the stick at rest.";
constexpr char kTriggerHelp[] = "How far LT and RT are pressed before they click.";
constexpr char kBindingHelp[] =
    "Choosing a button another action uses gives that action this one's button. The sticks and the d-pad are fixed.";
constexpr char kKeyboardHelp[] =
    "The game's own keyboard and mouse controls. They keep working while a controller is connected. Mouse speed is the "
    "game's own Mouse Sensitivity in its Options menu.";

std::string Dimensions(int width, int height) { return std::to_string(width) + " x " + std::to_string(height); }

std::vector<trg::Option> Options(const sk_choice_t* choices, int count) {
    std::vector<trg::Option> options;
    for (int i = 0; i < count; ++i) options.push_back({choices[i].key, choices[i].label});
    return options;
}

void WindowSizeCombo(trg::Ui& ui, const sk_monitor_t* monitor) {
    trg::SettingsStore& settings = ui.settings();
    const sk_window_size_t* selected = &sk_window_sizes[sk_window_size_index(settings.Get(keys::kWindowSize).c_str())];
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::BeginCombo("##window_size", WindowSizeLabel(*selected).c_str())) {
        for (const sk_window_size_t& size : sk_window_sizes) {
            const bool is_selected = &size == selected;
            if (!is_selected && monitor && !WindowSizeFits(size, *monitor)) continue;
            if (ImGui::Selectable(WindowSizeLabel(size).c_str(), is_selected) && !is_selected)
                settings.Set(keys::kWindowSize, size.key);
        }
        ImGui::EndCombo();
    }
}

void MonitorCombo(trg::Ui& ui, const std::vector<sk_monitor_t>& monitors) {
    trg::SettingsStore& settings = ui.settings();
    const int current = settings.GetInt(keys::kMonitor, keys::kDefaultMonitor);
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::BeginCombo("##monitor", MonitorLabel(current, monitors).c_str())) {
        for (int i = 1; i <= static_cast<int>(monitors.size()); ++i) {
            if (ImGui::Selectable(MonitorLabel(i, monitors).c_str(), i == current) && i != current)
                settings.SetInt(keys::kMonitor, i);
        }
        ImGui::EndCombo();
    }
}

void GraphicsCardCombo(trg::Ui& ui, const std::vector<std::string>& cards) {
    if (cards.empty()) {
        ImGui::TextWrapped("%s", sk::Tr(kNoGraphicsCard));
        return;
    }
    trg::SettingsStore& settings = ui.settings();
    const std::string current = GraphicsCardToShow(cards, settings.Get(keys::kGraphicsCard));
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::BeginCombo("##graphics_card", current.c_str())) {
        for (const std::string& name : cards) {
            if (ImGui::Selectable(name.c_str(), name == current) && name != current) settings.Set(keys::kGraphicsCard, name);
        }
        ImGui::EndCombo();
    }
}

void BindingRow(trg::Ui& ui, int action) {
    const std::string key = std::string("input.") + sk_pad_actions[action].key;
    trg::SettingsStore& settings = ui.settings();
    const char* def = sk_pad_control_keys[sk_pad_actions[action].default_control];
    const std::string before = settings.Get(key, def);
    std::vector<trg::Option> options;
    for (int control = 0; control < SK_PAD_CONTROL_COUNT; ++control)
        options.push_back({sk_pad_control_keys[control], sk_pad_control_names[control]});
    if (!ui.Combo(sk_pad_actions[action].name, nullptr, key.c_str(), def, options)) return;
    const std::string chosen = settings.Get(key, def);
    if (chosen == "none") return;
    for (int other = 0; other < SK_PAD_ACT_COUNT; ++other) {
        const std::string other_key = std::string("input.") + sk_pad_actions[other].key;
        const char* other_def = sk_pad_control_keys[sk_pad_actions[other].default_control];
        if (other != action && settings.Get(other_key, other_def) == chosen) settings.Set(other_key, before);
    }
}

std::string BoundControl(trg::SettingsStore& settings, int action) {
    const char* def = sk_pad_control_keys[sk_pad_actions[action].default_control];
    const int control = sk_pad_control_from_key(settings.Get(std::string("input.") + sk_pad_actions[action].key, def).c_str());
    return sk_pad_control_names[control >= 0 ? control : sk_pad_actions[action].default_control];
}

} // namespace

std::string WindowSizeLabel(const sk_window_size_t& size) {
    if (size.width <= 0) return Tr("Auto (the last window size)");
    return Dimensions(size.width, size.height);
}

bool WindowSizeFits(const sk_window_size_t& size, const sk_monitor_t& monitor) {
    if (size.width <= 0) return true;
    const sk_size_t requested{size.width, size.height};
    const sk_size_t fitted = sk_fit_window(requested, 0, 0, monitor.work.right - monitor.work.left,
                                           monitor.work.bottom - monitor.work.top);
    return fitted.width == requested.width && fitted.height == requested.height;
}

std::string MonitorLabel(int monitor, const std::vector<sk_monitor_t>& monitors) {
    if (monitor < 1 || monitor > static_cast<int>(monitors.size())) return TrFormat("Display %d (not connected)", monitor);
    const sk_monitor_t& m = monitors[static_cast<size_t>(monitor - 1)];
    std::string label = TrFormat(m.primary ? "Display %d (primary)" : "Display %d", monitor) + "   " +
                        Dimensions(m.bounds.right - m.bounds.left, m.bounds.bottom - m.bounds.top);
    if (m.name[0] && std::string(m.name) != "Generic PnP Monitor") label += std::string("   ") + m.name;
    return label;
}

std::string ControllersText(const std::vector<std::string>& names) {
    std::string text;
    for (const std::string& name : names) text += (text.empty() ? "" : ", ") + (name.empty() ? Tr("Controller") : name);
    return text.empty() ? Tr("None connected") : text;
}

std::string GraphicsCardToShow(const std::vector<std::string>& cards, const std::string& saved) {
    for (const std::string& card : cards)
        if (card == saved) return card;
    return cards.empty() ? std::string() : cards.front();
}

void PlayRows(trg::Ui& ui, const PlayPageView& view, const PlayPageActions& actions) {
    ui.StatusCard(view.ready ? trg::Status::kReady : trg::Status::kAttention, view.title.c_str(), view.detail.c_str());
    if (view.running) {
        ui.Spacer(4);
        ui.StatusCard(trg::Status::kAttention, "The game is running", "Close it before starting it again.");
    }
    if (!view.failure_title.empty()) {
        ui.Spacer(4);
        ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().warn_dot);
        ImGui::TextUnformatted(Tr(view.failure_title).c_str());
        ImGui::PopStyleColor();
        ui.Help((TrMessage(view.failure_text) + "\n" + Tr("The installed game was not changed.")).c_str());
        ui.Spacer(4);
        if (view.failure_reportable &&
            ui.ButtonRow("Bug Report", "Sends the technical details of this selection to the developer, after a privacy filter. Nothing is sent without your confirmation.",
                         "Report this edition") &&
            actions.report)
            actions.report();
    } else if (!view.notice_title.empty()) {
        ui.Spacer(4);
        ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().good_dot);
        ImGui::TextUnformatted(view.notice_title.c_str());
        ImGui::PopStyleColor();
        if (!view.notice_text.empty()) ui.Help(view.notice_text.c_str());
        ui.Spacer(4);
    }
    if (!view.crash_lines.empty()) {
        std::string detail;
        for (size_t i = 1; i < view.crash_lines.size(); ++i)
            detail += view.crash_lines[i] + (i + 1 < view.crash_lines.size() ? "\n" : "");
        ui.Spacer(4);
        ui.StatusCard(trg::Status::kAttention, view.crash_lines.front().c_str(), detail.c_str());
        if (ui.ButtonRow("Session log", "The previous session's log stays in the logs folder.", "Open logs folder") &&
            actions.open_logs)
            actions.open_logs();
        if (ui.ButtonRow("Bug Report", "Sends the previous session's log to the developer, after a privacy filter.",
                         "Report this problem") &&
            actions.report)
            actions.report();
    }
    if (view.releases.size() > 1) {
        ui.Row("Game version", "Each imported release keeps its own files and saves. Play starts the one chosen here.");
        ImGui::SetNextItemWidth(-FLT_MIN);
        const int current = view.selected_release;
        const char* shown = current >= 0 && current < static_cast<int>(view.releases.size())
                                ? view.releases[static_cast<size_t>(current)].c_str() : "";
        if (ImGui::BeginCombo("##game_version", shown)) {
            for (int i = 0; i < static_cast<int>(view.releases.size()); ++i) {
                if (ImGui::Selectable(view.releases[static_cast<size_t>(i)].c_str(), i == current) && i != current &&
                    view.choose_release)
                    view.choose_release(i);
            }
            ImGui::EndCombo();
        }
    }
    ui.Row("Game files");
    if (!view.install || !ui.TaskProgress(*view.install)) {
        const char* label = "Import Game File or Folder...";
        const bool clicked = view.ready ? ImGui::Button(Tr(label), ImVec2(-FLT_MIN, 0)) : ui.AccentButton(label);
        const ImVec2 button_min = ImGui::GetItemRectMin(), button_max = ImGui::GetItemRectMax();
        if (clicked) ImGui::OpenPopup("install_source");
        const float gap = ImGui::GetStyle().ItemSpacing.y;
        const float popup_height = 2 * (ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().WindowPadding.y);
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        const bool above = button_max.y + popup_height + gap > viewport->WorkPos.y + viewport->WorkSize.y;
        ImGui::SetNextWindowPos(ImVec2(button_min.x, above ? button_min.y - gap : button_max.y + gap),
                                ImGuiCond_Always, ImVec2(0, above ? 1.0f : 0.0f));
        ImGui::SetNextWindowSizeConstraints(ImVec2(button_max.x - button_min.x, 0.0f), ImVec2(FLT_MAX, FLT_MAX));
        if (ImGui::BeginPopup("install_source")) {
            std::optional<InstallSource> chosen;
            for (const InstallSource source : {InstallSource::kFile, InstallSource::kFolder}) {
                const char* name = source == InstallSource::kFile ? "Import Game File" : "Import Game Folder";
                if (ImGui::Selectable(Tr(name))) chosen = source;
                if (source == InstallSource::kFile) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndPopup();
            if (chosen && actions.import) actions.import(*chosen);
        }
    }
    ui.EndRows();
    ui.Help(kGameFilesHelp);
    ui.Info("Supported file formats", Tr(kSupportedFormats));
    ui.EndRows();
    std::string supported;
    for (const char* name : kSupportedVersions) supported += std::string(supported.empty() ? "" : ", ") + Tr(name);
    ui.Info("Supported versions", supported.c_str());
    ui.EndRows();
    if (!view.source.empty()) {
        ui.Info("Last imported from", view.source.c_str());
        ui.EndRows();
    }
}

void DisplayRows(trg::Ui& ui, const DisplayPageView& view) {
    ui.Choice("Display mode", kDisplayModeHelp, keys::kDisplayMode, keys::kWindowed,
              Options(sk_display_modes, SK_COUNT_OF(sk_display_modes)), 2);
    const std::vector<sk_monitor_t>& monitors = view.monitors;
    const sk_monitor_t* monitor = monitors.empty() ? nullptr
                                  : &monitors[static_cast<size_t>(sk_monitor_index(
                                        ui.settings().GetInt(keys::kMonitor, keys::kDefaultMonitor),
                                        static_cast<int>(monitors.size())))];
    ui.Row("Window size", kWindowSizeHelp);
    WindowSizeCombo(ui, monitor);
    ui.Row("Monitor", kMonitorHelp);
    MonitorCombo(ui, monitors);
    ui.Row("Graphics card", kGraphicsCardHelp);
    GraphicsCardCombo(ui, view.graphics_cards);
    ui.Toggle("VSync", kVSyncHelp, keys::kVSync, true, "Off", "On");
    ui.Choice("Presentation", kPresentationHelp, keys::kPresentation, keys::kLetterbox,
              Options(sk_presentations, SK_COUNT_OF(sk_presentations)), 2);
    ui.EndRows();
}

void GraphicsRows(trg::Ui& ui) {
    ui.Choice("Renderer", kRendererHelp, keys::kRenderer, keys::kDefaultRenderer,
              Options(sk_renderers, SK_COUNT_OF(sk_renderers)), 2);
    ui.Combo("Render resolution", kRenderResolutionHelp, keys::kRenderResolution, keys::kDefaultRenderResolution,
             Options(sk_render_resolutions, SK_COUNT_OF(sk_render_resolutions)));
    ui.Combo("Filter", kFilterHelp, keys::kFilter, keys::kDefaultFilter, Options(sk_filters, SK_COUNT_OF(sk_filters)));
    ui.Toggle("Integer scaling", kIntegerHelp, keys::kIntegerScaling, false, "Off", "On");
    ui.Toggle("Vivid color", kVividHelp, keys::kVivid, false, "Off", "On");
    ui.Toggle("Video enhancements", kVideoEnhanceHelp, keys::kVideoEnhance, true, "Off", "On");
    ui.EndRows();
}

void GameplayRows(trg::Ui& ui, const GameplayPageView& view) {
    ui.Help(kGameplayF10Help);
    ui.Combo("Language", kLanguageHelp, keys::kLanguage, view.language.c_str(), view.languages);
    ui.Toggle("Frame rate in title", kFpsTitleHelp, keys::kFpsInTitle, false, "Off", "On");
    ui.Toggle("Render resolution in title", kResolutionTitleHelp, keys::kResolutionInTitle, false, "Off", "On");
    ui.Toggle("Frame counter", kFrameCounterHelp, keys::kFrameCounter, false, "Hidden", "Shown");
    ui.Toggle("Skip Dialogue", kSkipDialogueHelp, keys::kSkipDialogue, false, "Off", "On");
    ui.Toggle("Video Subtitles", kVideoSubtitlesHelp, keys::kVideoSubtitles, true, "Off", "On");
    ui.Toggle("Original FM (OPL3)", kOriginalFmHelp, keys::kOriginalFm, true, "Off", "On");
    ui.Toggle("Modern Inventory", kModernInventoryHelp, keys::kModernInventory, true, "Off", "On");
    ui.Toggle("Item Highlight", kItemHighlightHelp, keys::kItemHighlight, false, "Off", "On");
    ui.Toggle("Enable Compass", kCompassHelp, keys::kCompass, false, "Off", "On");
    ui.Toggle("Enable Minimap", kMinimapHelp, keys::kMinimap, false, "Off", "On");
    ui.Toggle("Reveal Full Map", kRevealMapHelp, keys::kRevealMap, false, "Off", "On");
    ui.Toggle("Enable Waypoints", kWaypointsHelp, keys::kWaypoints, false, "Off", "On");
    ui.Toggle("Show Waypoint Route", kWaypointRouteHelp, keys::kWaypointRoute, false, "Off", "On");
    ui.Toggle("Show Objective Text", kObjectiveTextHelp, keys::kObjectiveText, false, "Off", "On");
    ui.Toggle("Show Enemy Health", kShowEnemyHealthHelp, keys::kShowEnemyHealth, false, "Off", "On");
    ui.EndRows();
}

void CheatsRows(trg::Ui& ui) {
    ui.Toggle("Infinite Health", kInfiniteHealthHelp, keys::kInfiniteHealth, false, "Off", "On");
    ui.Toggle("Infinite Ally Health", kInfiniteAllyHealthHelp, keys::kInfiniteAllyHealth, false, "Off", "On");
    ui.Toggle("Unlock All Doors", kUnlockAllDoorsHelp, keys::kUnlockAllDoors, false, "Off", "On");
    ui.Toggle("Unarmed Damage", kUnarmedDamageHelp, keys::kUnarmedDamage, false, "Off", "On");
    ui.Combo("Damage Multiplier", kDamageMultiplierHelp, keys::kDamageMultiplier, keys::kDefaultDamageMultiplier,
             Options(sk_damage_multipliers, SK_COUNT_OF(sk_damage_multipliers)));
    ui.Toggle("No Clip", kNoClipHelp, keys::kNoClip, false, "Off", "On");
    ui.EndRows();
}

void ControlsRows(trg::Ui& ui, const ControlsPageView& view) {
    trg::SettingsStore& settings = ui.settings();
    if (ui.Section("Gamepad", true)) {
        ui.Help(kControllerHelp);
        ui.Info("Connected controller", ControllersText(view.controllers).c_str());
        ui.Toggle("Controller", "Off ignores the controller.", keys::kController, true, "Off", "On");
        ui.SliderInt("Cursor speed", kCursorSpeedHelp, keys::kCursorSpeed, keys::kDefaultCursorSpeed,
                     keys::kCursorSpeedMin, keys::kCursorSpeedMax, "%d%%", 5);
        ui.SliderInt("Stick deadzone", kStickDeadzoneHelp, keys::kStickDeadzone, keys::kDefaultStickDeadzone,
                     keys::kStickDeadzoneMin, keys::kStickDeadzoneMax, "%d%%");
        ui.SliderInt("Trigger threshold", kTriggerHelp, keys::kTriggerThreshold, keys::kDefaultTriggerThreshold,
                     keys::kTriggerThresholdMin, keys::kTriggerThresholdMax, "%d%%");
        ui.EndRows();
    }
    if (ui.Section("Gamepad controls", true)) {
        ui.Info("Left stick", "Step forward and back, turn left and right (the arrow keys)");
        ui.Info("D-pad", "The arrow keys, as the left stick");
        ui.Info("Right stick", "Mouse cursor");
        for (int action = 0; action < SK_PAD_ACT_COUNT; ++action)
            ui.Info(sk_pad_actions[action].name, BoundControl(settings, action).c_str());
        ui.Info("Settings menu", "View + Menu together");
        ui.Info("F10 menu", "D-pad or left stick, A change, B close");
        ui.EndRows();
    }
    if (ui.Section("Gamepad bindings", false)) {
        ui.Help(kBindingHelp);
        for (int action = 0; action < SK_PAD_ACT_COUNT; ++action) BindingRow(ui, action);
        if (ui.ConfirmRow("Gamepad defaults", "Puts the gamepad buttons and settings back to their defaults.",
                          "Reset to defaults", "Put every gamepad setting back to its default?", "Reset")) {
            for (int action = 0; action < SK_PAD_ACT_COUNT; ++action)
                settings.Set(std::string("input.") + sk_pad_actions[action].key,
                             sk_pad_control_keys[sk_pad_actions[action].default_control]);
            settings.SetBool(keys::kController, true);
            settings.SetInt(keys::kCursorSpeed, keys::kDefaultCursorSpeed);
            settings.SetInt(keys::kStickDeadzone, keys::kDefaultStickDeadzone);
            settings.SetInt(keys::kTriggerThreshold, keys::kDefaultTriggerThreshold);
            ui.SetStatus("Gamepad settings reset to defaults.");
        }
        ui.EndRows();
    }
    if (ui.Section("Keyboard & Mouse", true)) {
        ui.Help(kKeyboardHelp);
        ui.Combo("Highlight items (hold)", kHighlightKeyHelp, keys::kHighlightKey, keys::kDefaultHighlightKey,
                 Options(sk_highlight_keys, SK_COUNT_OF(sk_highlight_keys)));
        ui.EndRows();
    }
    if (ui.Section("Port hotkeys", true)) {
        ui.Info("Map & Objectives", "F1");
        ui.Info("Frame counter", "F6");
        ui.Info("Settings menu", "F10");
        ui.Info("Windowed / Borderless Fullscreen", "F11 or Alt+Enter");
        ui.Info("Next filter", "F12");
        ui.Info("Vivid color", "F9");
        ui.Info("Exit", "Alt+F4");
        ui.EndRows();
    }
}

AboutPageView StonekeepAboutView(bool installed, const std::filesystem::path& game_dir, const std::string& edition,
                                 const std::string& game_version, const std::string& text_language,
                                 const std::string& voice_language, const std::string& libraries) {
    AboutPageView view;
    view.description = kAboutDescription;
    if (installed) view.game_folder = game_dir;
    view.user_folder = UserDataDir();
    view.logs_folder = LogsDir();
    view.settings_file = SettingsPath();
    const std::string missing = "Not installed";
    view.facts = {{"Port version", STONEKEEP_VERSION},
                  {"Game version", installed && !game_version.empty() ? game_version : missing},
                  {"Game edition", installed && !edition.empty() ? edition : missing},
                  {"Text language", installed && !text_language.empty() ? text_language : missing},
                  {"Voice language", installed && !voice_language.empty() ? voice_language : missing},
                  {"Renderer", kAboutRenderer},
                  {"Platform", STONEKEEP_PLATFORM_NAME}};
    view.libraries = libraries;
    return view;
}

UpdateRow DescribeUpdate(const trg::update::UpdateSnapshot& update) {
    using trg::update::UpdateState;
    using Action = trg::update::UpdateUiAction;
    const char* latest = update.latest_version.c_str();
    switch (update.state) {
    case UpdateState::kChecking: return {Tr("Checking for updates")};
    case UpdateState::kNoUpdate:
        return {Tr(update.no_release ? "No release has been published yet." : "You have the latest version."),
                "Check for updates", Action::kCheck};
    case UpdateState::kAvailable:
        if (update.install_supported) return {TrFormat("Version %s is available", latest), "Update now", Action::kDownload};
        return {TrFormat("Version %s is available", latest) + ". " + TrMessage(update.install_unsupported_reason),
                "Check for updates", Action::kCheck};
    case UpdateState::kDownloading: {
        const int percent = static_cast<int>(std::max(update.progress, 0.0f) * 100.0f + 0.5f);
        return {TrFormat("Downloading update %d%%", percent), "Cancel", Action::kCancel};
    }
    case UpdateState::kVerifying: return {Tr("Checking the download and preparing the files."), "Cancel", Action::kCancel};
    case UpdateState::kReadyToRestart:
        return {TrFormat("Version %s is ready. The launcher will restart.", latest), "Restart to update", Action::kRestart};
    case UpdateState::kFailed:
        return {update.retry_check ? Tr("Check your connection and try again.") : TrMessage(update.error),
                update.retry_available ? "Retry" : nullptr, Action::kRetry};
    case UpdateState::kIdle: break;
    }
    return {Tr("Not checked yet."), "Check for updates", Action::kCheck};
}

namespace {

void UpdateRows(trg::Ui& ui, const trg::update::UpdateSnapshot& update, const AboutPageActions& actions) {
    ui.Heading("Updates");
    ui.Info("Installed version", update.current_version.c_str());
    const UpdateRow row = DescribeUpdate(update);
    if (!row.button)
        ui.Info("Update status", row.status.c_str());
    else if (ui.ButtonRow("Update status", row.status.c_str(), row.button) && actions.update)
        actions.update(row.action);
    if (!update.release_url.empty() && !update.latest_version.empty()) ui.Link("Release notes", update.release_url);
}

}  // namespace

void AboutRows(trg::Ui& ui, const AboutPageView& view, const AboutPageActions& actions) {
    ui.SponsorCard(
        "This open source PC port is maintained and developed in my free time. If you enjoy the project and would "
        "like to support its continued development, you can sponsor my work on GitHub.",
        "Support is completely optional and helps support ongoing improvements and future projects.");
    ui.Paragraph(view.description.c_str());
    ui.Spacer(4);
    const auto folder_row = [&](const char* label, const char* help, const char* button, const std::filesystem::path& path) {
        if (ui.ButtonRow(label, help, button) && actions.open_folder) actions.open_folder(path);
    };
    if (!view.game_folder.empty())
        folder_row("Game files", "The original files the installer prepared. The game never writes here.", "Open game folder",
                   view.game_folder);
    folder_row("Saves and settings", "Saved games, the game's own configuration and the settings file.",
               "Open saves and settings folder", view.user_folder);
    if (ui.ButtonRow("Settings file", "Launcher choices stored as plain text.", "Show settings file") && actions.show_file)
        actions.show_file(view.settings_file);
    if (ui.ConfirmRow("Reset settings", "Put the launcher and display settings back to their defaults. Saves and the "
                      "imported game are kept.",
                      "Reset all settings", "Put every setting back to its default?", "Reset") &&
        actions.reset_settings)
        actions.reset_settings();
    if (view.update) UpdateRows(ui, *view.update, actions);
    ui.Heading("Diagnostics");
    ui.Toggle("Detailed logging", "Keeps logs for normal sessions. A session that ends with an error, or has a crash report "
              "or a capture, keeps its log.", keys::kDetailedLogging, true);
    folder_row("Logs folder", "Session logs, crash reports, minidumps and Alt+F8 captures.", "Open logs folder",
               view.logs_folder);
    ui.InfoGrid(view.facts);
    ui.Info("Libraries", view.libraries.c_str());
    ui.Link(kPortRepository, std::string("https://") + kPortRepository);
}

} // namespace sk
