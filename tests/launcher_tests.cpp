// The launcher's pages on real Dear ImGui and TRG without a window or renderer (Catherine Full Body's HeadlessPages),
// at 100, 150 and 225 percent, with a settings file in a private temporary folder.
#include <imgui.h>
#include <imgui_internal.h>

#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "core/game_version.h"
#include "core/paths.h"
#include "core/settings.h"
#include "launcher/launcher_pages.h"
#include "launcher/page_icons.h"
#include "launcher/settings_store.h"
#include "launcher/window_scale.h"
#include "runtime/gamepad.h"
#include "trg/launcher.h"

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

std::string ReadSource(const char* path) {
    std::ifstream file(std::string(STONEKEEP_SOURCE_DIR) + "/" + path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

// A folder of its own under the system's temporary directory; removed only when it is still that folder.
class TempFolder {
public:
    TempFolder() {
        std::random_device random;
        root_ = std::filesystem::temp_directory_path() / ("stonekeep-launcher-test-" + std::to_string(random()));
        std::filesystem::create_directories(root_);
    }
    ~TempFolder() {
        std::error_code ec;
        std::filesystem::path temp = std::filesystem::weakly_canonical(std::filesystem::temp_directory_path(), ec);
        if (!temp.has_filename()) temp = temp.parent_path();
        const std::filesystem::path mine = std::filesystem::weakly_canonical(root_, ec);
        const std::string name = mine.filename().string();
        if (!ec && mine.parent_path() == temp && name.rfind("stonekeep-launcher-test-", 0) == 0)
            std::filesystem::remove_all(mine, ec);
    }
    const std::filesystem::path& path() const { return root_; }

private:
    std::filesystem::path root_;
};

void TestWindowScaleAt100150And225() {
    int w = 0, h = 0;
    sk::ScaledWindowSize(1280, 720, 1.0f, 2560, 1440, w, h);
    Check(w == 1280 && h == 720, "100% opens at the logical size");
    sk::ScaledWindowSize(1280, 720, 1.5f, 2560, 1440, w, h);
    Check(w == 1920 && h == 1080, "150% opens at 1.5 times the logical size");
    sk::ScaledWindowSize(1280, 720, 2.25f, 3840, 2160, w, h);
    Check(w == 2880 && h == 1620, "225% opens at 2.25 times the logical size");
    sk::ScaledWindowSize(1280, 720, 2.25f, 1920, 1080, w, h);
    Check(w == 1728 && h == 972, "a window larger than the display is fitted to 90% of the usable area");
    Check(sk::ScaledMinimum(900, 1.5f, 1920) == 1350 && sk::ScaledMinimum(900, 2.25f, 1000) == 1000,
          "the minimum scales and never exceeds the window");
}

void TestPagesAndIcons() {
    const sk::PageId expected[] = {sk::PageId::kPlay, sk::PageId::kDisplay, sk::PageId::kGraphics,
                                   sk::PageId::kGameplay, sk::PageId::kControls, sk::PageId::kAbout};
    Check(std::size(sk::kPageOrder) == std::size(expected), "Play, Display, Graphics, Gameplay, Controls and About");
    for (size_t i = 0; i < std::size(expected); ++i) Check(sk::kPageOrder[i] == expected[i], "the pages keep their order");
    for (sk::PageId page : sk::kPageOrder) {
        Check(sk::FindPageIcon(page) != nullptr, "every page names an icon asset");
        std::vector<uint8_t> rgba = sk::RenderPageIcon(page, 48);
        Check(rgba.size() == 48u * 48u * 4u, "the icon renders at the requested size");
        size_t lit = 0;
        for (size_t i = 3; i < rgba.size(); i += 4) lit += rgba[i] > 0;
        Check(lit > 100, "the icon has artwork");
    }
    const std::vector<uint8_t> heart = sk::RenderSponsorHeart(64);
    size_t lit = 0;
    for (size_t i = 3; i < heart.size(); i += 4) lit += heart[i] > 0;
    Check(heart.size() == 64u * 64u * 4u && lit > 500, "the Sponsor heart renders");
}

void TestIncompleteFolderIsNotASupportedInstallation() {
    TempFolder folder;
    std::ofstream(folder.path() / "SK.EXE") << "not the game";
    sk::InstallCheck check = sk::ValidateSource(folder.path());
    Check(!check.ok && !check.error.empty(), "a folder with a foreign SK.EXE is rejected with a reason");
}

class HeadlessPages {
public:
    HeadlessPages(float scale, const std::filesystem::path& file) : scale_(scale), settings_(file) {
        context_ = ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_HasGamepad;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
        io.DisplaySize = ImVec2(1280.0f * scale, 720.0f * scale);
        fonts_.regular = io.Fonts->AddFontDefault();
        fonts_.size = 13.0f;
        trg::LauncherConfig config;
        config.settings = &settings_;
        config.fonts = fonts_;
        config.save_on_play = false;
        config.sponsor = {sk::kSponsorLabel, sk::kSponsorUrl, ImTextureID{}};
        config.note = sk::kFooterNote;
        config.hints = sk::kFooterHints;
        config.pages.push_back({"Play", "", [this](trg::Ui& ui) { sk::PlayRows(ui, play, PlayCalls()); }, nullptr, nullptr});
        config.pages.push_back({"Display", "", [this](trg::Ui& ui) { sk::DisplayRows(ui, display); }, nullptr, nullptr});
        config.pages.push_back({"Graphics", "", [](trg::Ui& ui) { sk::GraphicsRows(ui); }, nullptr, nullptr});
        config.pages.push_back({"Gameplay", "", [](trg::Ui& ui) { sk::GameplayRows(ui); }, nullptr, nullptr});
        config.pages.push_back({"Controls", "", [this](trg::Ui& ui) { sk::ControlsRows(ui, controls); }, nullptr, nullptr});
        config.pages.push_back({"About", "", [this](trg::Ui& ui) { sk::AboutRows(ui, about, AboutCalls()); }, nullptr, nullptr});
        launcher_ = std::make_unique<trg::Launcher>(std::move(config));
    }
    ~HeadlessPages() {
        launcher_.reset();
        ImGui::DestroyContext(context_);
    }
    HeadlessPages(const HeadlessPages&) = delete;
    HeadlessPages& operator=(const HeadlessPages&) = delete;

    sk::PlayPageView play;
    sk::DisplayPageView display;
    sk::ControlsPageView controls;
    sk::AboutPageView about;
    std::map<std::string, int> calls;

    void Frames(int count = 1) {
        for (int i = 0; i < count; ++i) {
            ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
            ImGui::GetStyle().FontScaleDpi = scale_;
            ImGui::NewFrame();
            launcher_->Frame();
            ImGui::Render();
        }
    }
    void GoTo(int page) {
        launcher_->GoToPage(page);
        Frames(3);
    }
    sk::IniSettingsStore& settings() { return settings_; }
    // 1 when the page body holds its widest row, 0 when a row runs past it, -1 when no page body was drawn.
    int BodyFits() const {
        for (ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
            if (!window->Active || !std::strstr(window->Name, "##page_body")) continue;
            return window->ContentSize.x <= window->Size.x + 1.0f ? 1 : 0;
        }
        return -1;
    }

private:
    sk::PlayPageActions PlayCalls() {
        return {[this](bool reinstall) { ++calls[reinstall ? "reinstall" : "import"]; }, [this] { ++calls["logs"]; }};
    }
    sk::AboutPageActions AboutCalls() {
        return {[this](const std::filesystem::path& folder) { ++calls["folder:" + folder.filename().string()]; },
                [this] { ++calls["settings_file"]; }, [this] { ++calls["reset"]; }, [this] { ++calls["logs"]; }};
    }

    float scale_;
    sk::IniSettingsStore settings_;
    ImGuiContext* context_ = nullptr;
    trg::Fonts fonts_;
    std::unique_ptr<trg::Launcher> launcher_;
};

void TestPagesDrawAt100150And225() {
    for (float scale : {1.0f, 1.5f, 2.25f}) {
        TempFolder folder;
        {
            std::ofstream file(folder.path() / "settings.ini");
            file << "[display]\nfullscreen = 1\nscale = smooth\n[audio]\nmute = 1\nmaster_volume = 0\n";
        }
        HeadlessPages pages(scale, folder.path() / "settings.ini");
        pages.play.ready = true;
        pages.play.title = "Ready to play";
        pages.play.crash_lines = {"The last session ended unexpectedly", "The game exited with code 3."};
        pages.controls.controllers = {"Xbox Controller"};
        pages.display.graphics_cards = {"Test GPU", "Test GPU (2)"};
        pages.about = sk::StonekeepAboutView(true, sk::InstallDir(), "GOG.com English", "1.2", "English", "English", "SDL  ImGui  TRG");
        for (int page = 0; page < 6; ++page) {
            pages.GoTo(page);
            Check(pages.BodyFits() == 1, "the page body holds its rows at 100, 150 and 225 percent");
        }
        Check(pages.settings().Get(sk::settings::kDisplayMode) == "borderless", "the old fullscreen key reached Display mode");
        Check(pages.settings().Get(sk::settings::kFilter) == "bilinear", "Smooth is shown as Bilinear");
        Check(pages.settings().Get("audio.mute").empty() && pages.settings().Get("audio.master_volume").empty(),
              "an old mute or volume can never silence the game");
        Check(pages.calls.empty(), "drawing the pages runs no action");
    }
}

void TestAboutButtonsUseStonekeepsFolders() {
    const sk::AboutPageView view = sk::StonekeepAboutView(true, sk::InstallDirFor("gog-ptbr"), "GOG.com Brazilian Portuguese", "1.2",
                                                          "Brazilian Portuguese", "English", "libraries");
    Check(view.game_folder == sk::InstallDirFor("gog-ptbr"), "Open game folder opens the selected release");
    Check(view.user_folder == sk::UserDataDir(), "Open user folder opens the user data folder");
    std::error_code ec;
    if (std::filesystem::is_directory(sk::InstallDirFor("gog-ptbr") / "savegame", ec))
        Check(view.saves_folder == sk::InstallDirFor("gog-ptbr") / "savegame", "Open save folder opens that release's saves");
    else
        Check(view.saves_folder.empty(), "no save folder row before the game has saved");
    Check(sk::StonekeepAboutView(false, sk::InstallDir(), "", "", "", "", "").game_folder.empty(), "no game folder row before an import");
    bool port = false, game = false, edition = false, platform = false;
    int languages = 0;
    for (const auto& fact : view.facts) {
        port |= fact.first == "Port version";
        game |= fact.first == "Game version" && fact.second == "1.2";
        edition |= fact.first == "Game edition" && fact.second == "GOG.com Brazilian Portuguese";
        languages += (fact.first == "Text language" && fact.second == "Brazilian Portuguese") +
                     (fact.first == "Voice language" && fact.second == "English");
        platform |= fact.first == "Platform" && fact.second == "Windows x64";
    }
    Check(languages == 2, "About names the text and voice languages");
    Check(port && game && edition && platform, "About names the port version, the game version and edition, the platform");
}

void TestLabelsAndChoices() {
    Check(sk::WindowSizeLabel(sk_window_sizes[0]).rfind("Auto", 0) == 0, "Auto comes first");
    Check(sk::WindowSizeLabel(sk_window_sizes[sk_window_size_index("1280x960")]) == "1280 x 960", "sizes read W x H");
    sk_monitor_t monitor{};
    monitor.work = {0, 0, 1920, 1040};
    monitor.bounds = {0, 0, 1920, 1080};
    monitor.primary = 1;
    std::snprintf(monitor.name, sizeof monitor.name, "%s", "Test Monitor");
    Check(sk::WindowSizeFits(sk_window_sizes[sk_window_size_index("1600x1200")], monitor) == false,
          "a size taller than the work area is not offered");
    Check(sk::WindowSizeFits(sk_window_sizes[sk_window_size_index("1280x960")], monitor), "a size that fits is offered");
    const std::string label = sk::MonitorLabel(1, {monitor});
    Check(label.find("Display 1 (primary)") == 0 && label.find("1920 x 1080") != std::string::npos &&
              label.find("Test Monitor") != std::string::npos,
          "the monitor is named with its resolution");
    Check(sk::MonitorLabel(2, {monitor}).find("not connected") != std::string::npos, "a missing monitor says so");
    Check(sk::GraphicsCardToShow({"A", "B"}, "B") == "B" && sk::GraphicsCardToShow({"A", "B"}, "gone") == "A",
          "a missing graphics card falls back to the first one");
    Check(sk::ControllersText({}) == "None connected", "no controller");
}

void TestResetKeepsTheGameAndSaves() {
    TempFolder folder;
    {
        std::ofstream file(folder.path() / "settings.ini");
        file << "[game]\nsource = D:\\SK\npath = C:\\install\n[graphics]\nfilter = crt\n";
    }
    sk::IniSettingsStore store(folder.path() / "settings.ini");
    store.ResetToDefaults();
    Check(store.Get(sk::settings::kGameSource) == "D:\\SK" && store.Get(sk::settings::kGamePath) == "C:\\install",
          "Reset all settings keeps the imported game");
    Check(store.Get(sk::settings::kFilter).empty(), "Reset all settings puts the filter back to its default");
}

void TestPagesOfferNoAudioCheatsOrExtraPages() {
    const std::string pages = ReadSource("src/launcher/launcher_pages.cpp") + ReadSource("src/launcher/main.cpp");
    for (const char* gone : {"\"audio.", "\"Mute\"", "volume\"", "Volume\"", "\"Audio\"", "Cheats", "Trophies",
                             "Bug Report", "Online"})
        Check(pages.find(gone) == std::string::npos, "no Audio, Cheats, Trophies, Bug Report or Online");
    for (const char* kept : {"SponsorCard", "kSponsorUrl", "Show settings file", "Reset all settings", "Detailed logging",
                             "Open logs folder", "Open save folder", "Open user folder", "Open game folder"})
        Check(pages.find(kept) != std::string::npos, "About and the footer keep the reference ports' rows");
    Check(std::string(sk::kSponsorUrl) == "https://github.com/sponsors/saulob", "the Sponsor link");
    Check(std::string(sk::kFooterNote) == "Play applies the changes. Save keeps them without starting.", "the footer note");
    for (const char* hotkey : {"\"F6\"", "\"F10\"", "\"F11 or Alt+Enter\"", "\"F12\"", "\"F9\"", "\"Alt+F4\""})
        Check(pages.find(hotkey) != std::string::npos, "Controls documents every hotkey the game has");
    Check(pages.find("\"F3\"") == std::string::npos, "F3 is the game's");
}

void TestGraphicsOffersTheRendererAndItsResolutions() {
    const std::string pages = ReadSource("src/launcher/launcher_pages.cpp");
    Check(pages.find("\"Renderer\"") != std::string::npos && pages.find("keys::kRenderer,") != std::string::npos,
          "Graphics offers the Renderer");
    Check(pages.find("\"Render resolution\"") != std::string::npos && pages.find("sk_render_resolutions") != std::string::npos,
          "Graphics offers the Render resolution");
    Check(std::string(sk::settings::kDefaultRenderer) == "original", "the Original renderer is the default");
    Check(std::string(sk::settings::kDefaultRenderResolution) == "800x600", "800x600 is the default render resolution");
    Check(std::string(sk::settings::kRenderer) == "graphics.renderer" &&
              std::string(sk::settings::kRenderResolution) == "graphics.render_resolution",
          "the settings.ini keys");
}

// UTF-8 read as Windows-1252 and written out again turns a middle dot into "A-circumflex, middle dot": the launcher showed it
// in the Ready to play card. No source may hold such a sequence.
void TestGameplayPageFollowsTheAlienationOne() {
    const std::string pages = ReadSource("src/launcher/launcher_pages.cpp");
    const size_t gameplay = pages.find("void GameplayRows");
    const size_t graphics = pages.find("void GraphicsRows");
    Check(gameplay != std::string::npos && graphics != std::string::npos, "both pages exist");
    const std::string graphics_rows = pages.substr(graphics, gameplay - graphics);
    const std::string gameplay_rows = pages.substr(gameplay, pages.find("void ControlsRows") - gameplay);
    Check(graphics_rows.find("Frame rate") == std::string::npos, "Graphics no longer holds the frame rate");
    size_t at = 0;
    Check(gameplay_rows.find("\"Frame rate\"") == std::string::npos && gameplay_rows.find("kFpsLimit") == std::string::npos,
          "there is no frame rate choice: the window follows the monitor");
    for (const char* row : {"\"Frame rate in title\"", "\"Render resolution in title\"", "\"Frame counter\"", "\"Skip Dialogue\"",
                            "\"Enable Compass\"", "\"Enable Minimap\"", "\"Reveal Full Map\"", "\"Enable Waypoints\"",
                            "\"Show Waypoint Route\"", "\"Show Objective Text\"", "\"Infinite Health\"",
                            "\"Unlock All Doors\""}) {
        const size_t found = gameplay_rows.find(row, at);
        Check(found != std::string::npos, "Gameplay holds the row, in the Alienation order");
        if (found != std::string::npos) at = found;
    }
    Check(gameplay_rows.find("\"Hidden\", \"Shown\"") != std::string::npos, "the frame counter is Hidden or Shown");
    Check(gameplay_rows.find("keys::kSkipDialogue, false, \"Off\", \"On\"") != std::string::npos, "Skip Dialogue is Off or On, Off by default");
    Check(pages.find("\"Press A or Space to advance dialogue pages or skip videos.\"") != std::string::npos,
          "Skip Dialogue says it also skips videos");
    Check(gameplay_rows.find("keys::kInfiniteHealth, false, \"Off\", \"On\"") != std::string::npos,
          "Infinite Health is Off or On, Off by default");
    Check(pages.find("\"Prevents the player from losing health or dying from damage.\"") != std::string::npos,
          "Infinite Health says what it does");
    Check(std::string(sk::settings::kInfiniteHealth) == "gameplay.infinite_health", "Infinite Health's settings.ini key");
    Check(gameplay_rows.find("keys::kUnlockAllDoors, false, \"Off\", \"On\"") != std::string::npos,
          "Unlock All Doors is Off or On, Off by default");
    const size_t health_row = gameplay_rows.find("ui.Toggle(\"Infinite Health\"");
    Check(health_row != std::string::npos &&
              gameplay_rows.find("ui.Toggle(", health_row + 1) == gameplay_rows.find("ui.Toggle(\"Unlock All Doors\""),
          "Unlock All Doors is the row right below Infinite Health");
    Check(pages.find("\"Allows locked doors to be opened without keys while preserving essential story events.\"") !=
              std::string::npos,
          "Unlock All Doors says what it does");
    Check(std::string(sk::settings::kUnlockAllDoors) == "gameplay.unlock_all_doors", "Unlock All Doors' settings.ini key");
    Check(pages.find("kMouseSensitivity") == std::string::npos && pages.find("\"Mouse sensitivity\"") == std::string::npos,
          "the launcher has no second Mouse Sensitivity: the game's Options menu owns it");
    Check(pages.find("ui.Toggle(\"Controller\"") != std::string::npos, "the Controller toggle stays in the launcher");
    Check(std::string(sk::settings::kSkipDialogue) == "gameplay.skip_dialogue", "Skip Dialogue's settings.ini key");
    for (const char* key : {"keys::kCompass, false, \"Off\", \"On\"", "keys::kMinimap, false, \"Off\", \"On\"",
                            "keys::kRevealMap, false, \"Off\", \"On\"", "keys::kWaypoints, false, \"Off\", \"On\"",
                            "keys::kWaypointRoute, false, \"Off\", \"On\"", "keys::kObjectiveText, false, \"Off\", \"On\""})
        Check(gameplay_rows.find(key) != std::string::npos,
              "the compass, minimap, Reveal Full Map, waypoints, their route and the objective text are Off or On, Off by default");
    Check(pages.find("the Map & Objectives panel at any time") != std::string::npos &&
              pages.find("hidden while a character speaks") != std::string::npos,
          "the waypoints say the game sets the objectives and F1 opens the panel; the objective text says when it hides");
    Check(pages.find("\"Reveals unexplored areas on the minimap without changing your save or in-game exploration progress.\"") !=
              std::string::npos,
          "Reveal Full Map says it changes nothing in the save");
    Check(std::string(sk::settings::kCompass) == "gameplay.compass" && std::string(sk::settings::kMinimap) == "gameplay.minimap" &&
              std::string(sk::settings::kRevealMap) == "gameplay.reveal_map",
          "the compass, minimap and Reveal Full Map settings.ini keys");
    Check(std::string(sk::settings::kWaypoints) == "gameplay.waypoints" &&
              std::string(sk::settings::kWaypointRoute) == "gameplay.waypoint_route" &&
              std::string(sk::settings::kObjectiveText) == "gameplay.objective_text",
          "the waypoint and objective text settings.ini keys");
    Check(std::string(sk::settings::kFpsInTitle) == "gameplay.fps_in_title" &&
              std::string(sk::settings::kResolutionInTitle) == "gameplay.resolution_in_title",
          "the settings.ini keys");
}

void TestLauncherSourcesAreNotDoubleEncoded() {
    const std::string marks[] = {"\xC3\x82\xC2", "\xC3\x83\xC2", "\xC3\xA2\xE2\x82"};
    for (const char* file : {"src/launcher/main.cpp", "src/launcher/launcher_pages.cpp", "src/launcher/launcher_pages.h",
                             "src/core/game_version.cpp", "src/core/install.cpp", "src/core/settings.cpp"}) {
        const std::string text = ReadSource(file);
        Check(!text.empty(), "the source can be read");
        for (const std::string& mark : marks) Check(text.find(mark) == std::string::npos, "no double-encoded UTF-8 in the sources");
    }
    const std::string main = ReadSource("src/launcher/main.cpp");
    Check(main.find(R"(\xC2\xB7  " + FormatBytes)") != std::string::npos, "the Ready to play detail separates with a middle dot");
}

} // namespace

int main() {
    TestWindowScaleAt100150And225();
    TestPagesAndIcons();
    TestIncompleteFolderIsNotASupportedInstallation();
    TestPagesDrawAt100150And225();
    TestAboutButtonsUseStonekeepsFolders();
    TestLabelsAndChoices();
    TestResetKeepsTheGameAndSaves();
    TestPagesOfferNoAudioCheatsOrExtraPages();
    TestGraphicsOffersTheRendererAndItsResolutions();
    TestGameplayPageFollowsTheAlienationOne();
    TestLauncherSourcesAreNotDoubleEncoded();
    if (g_failures == 0) std::printf("launcher tests passed\n");
    return g_failures == 0 ? 0 : 1;
}
