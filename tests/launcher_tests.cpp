// The launcher's pages on real Dear ImGui and TRG without a window or renderer (Catherine Full Body's HeadlessPages),
// at 100, 150 and 225 percent, with a settings file in a private temporary folder.
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "core/game_version.h"
#include "core/ini.h"
#include "core/paths.h"
#include "core/settings.h"
#include "core/text_language.h"
#include "core/ui_text.h"
#include "core/version.h"
#include "launcher/folder_browser.h"
#include "launcher/header_art.h"
#include "launcher/install_chooser.h"
#include "launcher/save_game.h"
#include "launcher/launcher_pages.h"
#include "launcher/page_icons.h"
#include "launcher/save_editor_page.h"
#include "launcher/settings_store.h"
#include "launcher/window_scale.h"
#include "runtime/gamepad.h"
#include "trg/launcher.h"
#include "trg/layout.h"
#include "trg/platform.h"
#include "save_fixture.h"
#include "support/test_isolation.h"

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
    const sk::PageId expected[] = {sk::PageId::kPlay,     sk::PageId::kDisplay, sk::PageId::kGraphics,
                                   sk::PageId::kGameplay, sk::PageId::kCheats,  sk::PageId::kSaveEditor,
                                   sk::PageId::kControls, sk::PageId::kBugReport, sk::PageId::kAbout};
    Check(std::size(sk::kPageOrder) == std::size(expected),
          "Play, Display, Graphics, Gameplay, Cheats, Save Editor, Controls, Bug Report and About");
    const sk::PageIconAsset* editor_icon = sk::FindPageIcon(sk::PageId::kSaveEditor);
    Check(editor_icon && std::string(editor_icon->file) == "editor.svg", "the Save Editor page uses editor.svg, the other ports' icon");
    Check(ReadSource("assets/launcher/icons/SOURCES.md").find("`editor.svg` | Edit 4 | Software Mansion") != std::string::npos,
          "the Save Editor icon's attribution is kept with it");
    const sk::PageIconAsset* cheats_icon = sk::FindPageIcon(sk::PageId::kCheats);
    Check(cheats_icon && std::string(cheats_icon->file) == "cheats.svg", "the Cheats page uses cheats.svg, the other ports' icon");
    const sk::PageIconAsset* report_icon = sk::FindPageIcon(sk::PageId::kBugReport);
    Check(report_icon && std::string(report_icon->file) == "bug-report.svg", "the Bug Report page uses bug-report.svg");
    Check(ReadSource("assets/launcher/icons/bug-report.svg").find("<svg") != std::string::npos,
          "the Bug Report icon artwork is in the sources");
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
        config.branding.background = sk::LauncherHeader([this](int width, int height) { return HeaderArt(width, height); }, sk::kHeaderArtAspect);
        config.pages.push_back({"Play", "", [this](trg::Ui& ui) { sk::PlayRows(ui, play, PlayCalls()); }, nullptr, nullptr});
        config.pages.push_back({"Display", "", [this](trg::Ui& ui) { sk::DisplayRows(ui, display); }, nullptr, nullptr});
        config.pages.push_back({"Graphics", "", [](trg::Ui& ui) { sk::GraphicsRows(ui); }, nullptr, nullptr});
        config.pages.push_back({"Gameplay", "", [](trg::Ui& ui) {
            sk::GameplayRows(ui, {{{"en", "English"}, {"pt-BR", "Portugu\xC3\xAAs (Brasil)"}}, "en"});
        }, nullptr, nullptr});
        config.pages.push_back({"Cheats", "", [](trg::Ui& ui) { sk::CheatsRows(ui); }, nullptr, nullptr});
        const std::filesystem::path root = file.parent_path();
        save_editor = std::make_unique<sk::SaveEditorPage>(sk::SaveEditorPage::Places{
            [root](const std::string& id) { return root / "saves" / id; }, [root](const std::string& id) { return root / "prepared" / id; },
            root / "backups", [] { return std::string("gog-en"); }, [] { return false; }, nullptr, sk::save::HasRoomFor, nullptr});
        config.pages.push_back({"Save Editor", "", [this](trg::Ui& ui) { save_editor->Draw(ui); }, nullptr, nullptr});
        config.pages.push_back({"Controls", "", [this](trg::Ui& ui) { sk::ControlsRows(ui, controls); }, nullptr, nullptr});
        config.pages.push_back({"Bug Report", "", [this](trg::Ui& ui) {
            ++bug_report_draws;
            ui.Heading("1. Report the problem");
            ui.Help("No personal user data is intentionally included.");
        }, nullptr, nullptr});
        config.pages.push_back({"About", "", [this](trg::Ui& ui) { sk::AboutRows(ui, about, AboutCalls()); }, nullptr, nullptr});
        launcher_ = std::make_unique<trg::Launcher>(std::move(config));
    }
    ~HeadlessPages() {
        launcher_.reset();
        save_editor.reset();
        ImGui::DestroyContext(context_);
    }
    HeadlessPages(const HeadlessPages&) = delete;
    HeadlessPages& operator=(const HeadlessPages&) = delete;

    sk::PlayPageView play;
    sk::DisplayPageView display;
    sk::ControlsPageView controls;
    sk::AboutPageView about;
    std::map<std::string, int> calls;
    std::unique_ptr<sk::SaveEditorPage> save_editor;
    int bug_report_draws = 0;
    static constexpr ImTextureID kHeaderArtTexture = 7;
    bool header_art = true;
    int header_art_requests = 0, header_art_width = 0, header_art_height = 0;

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
    int FindPage(const std::string& name) const { return launcher_->FindPage(name); }
    sk::IniSettingsStore& settings() { return settings_; }
    float BodyTop() const {
        for (ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
            if (window->Active && std::strstr(window->Name, "##page_body")) return window->Pos.y;
        }
        return -1.0f;
    }
    // 1 when the page body holds its widest row, 0 when a row runs past it, -1 when no page body was drawn.
    int BodyFits() const {
        for (ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
            if (!window->Active || !std::strstr(window->Name, "##page_body")) continue;
            return window->ContentSize.x <= window->Size.x + 1.0f ? 1 : 0;
        }
        return -1;
    }

private:
    ImTextureID HeaderArt(int width, int height) {
        ++header_art_requests;
        header_art_width = width;
        header_art_height = height;
        return header_art ? kHeaderArtTexture : ImTextureID{};
    }
    sk::PlayPageActions PlayCalls() {
        return {[this](sk::InstallSource source) { ++calls[source == sk::InstallSource::kFile ? "file" : "folder"]; },
                [this] { ++calls["logs"]; },
                [this] { ++calls["report"]; }};
    }
    sk::AboutPageActions AboutCalls() {
        return {[this](const std::filesystem::path& folder) { ++calls["folder:" + folder.filename().string()]; },
                [this](const std::filesystem::path& file) { ++calls["file:" + file.filename().string()]; }, [this] { ++calls["reset"]; },
                [this](trg::update::UpdateUiAction action) { ++calls["update:" + std::to_string(int(action))]; }};
    }

    float scale_;
    sk::IniSettingsStore settings_;
    ImGuiContext* context_ = nullptr;
    trg::Fonts fonts_;
    std::unique_ptr<trg::Launcher> launcher_;
};

void TestPlayPageShowsImportOutcomes() {
    for (float scale : {1.0f, 1.5f, 2.25f}) {
        TempFolder folder;
        HeadlessPages pages(scale, folder.path() / "settings.ini");
        pages.play.notice_title = "Successfully imported Russian v1.05";
        pages.play.notice_text = "It was added to Game version and selected.";
        pages.GoTo(0);
        Check(pages.BodyFits() == 1, "an import notice keeps the Play page in view at 100, 150 and 225 percent");
        pages.play.failure_title = "The selection cannot be imported";
        pages.play.failure_text = "Selected: archive.zip\narchive.zip > setup: Executable found, but no supported release uses it.";
        pages.GoTo(0);
        Check(pages.BodyFits() == 1, "an import failure keeps the Play page in view at 100, 150 and 225 percent");
    }
    const std::string main = ReadSource("src/launcher/main.cpp");
    for (const char* text : {"Successfully imported %s", "Successfully reinstalled %s", "Your saves and settings were kept.",
                             "It was added to Game version and selected.", "Import cancelled", "Demos are not supported",
                             "The game files are incomplete", "Unknown Stonekeep version", "The selection cannot be imported",
                             "Selected: %s", "entry.path = sk::CandidateLocation(candidate);", "reinstalling_ = std::any_of"})
        Check(main.find(text) != std::string::npos, (std::string("the import outcome names ") + text).c_str());
    Check(main.find("\"Selected: \" + selected") != std::string::npos, "a refusal is logged in English whatever the interface language");
    Check(!sk::HasEmbeddedInterface("fr") && !sk::HasEmbeddedInterface("de"), "the interface has no French or German");
    Check(ReadSource("src/launcher/launcher_pages.cpp").find("Interface language") == std::string::npos,
          "there is no separate interface language selector");
    for (const char* language : {"en", "pt-BR"}) {
        sk::InterfaceText catalog;
        std::string error;
        Check(sk::LoadEmbeddedInterface(language, &catalog, &error), (std::string("the interface text loads: ") + language).c_str());
        const bool source = std::string(language) == "en";
        for (const char* text : {"Successfully imported %s", "Successfully reinstalled %s", "Supported file formats",
                                 "Import Game File or Folder...", "Demos are not supported", "Selected: %s",
                                 "Your saves and settings were kept.", "It was added to Game version and selected.",
                                 "Import cancelled", "The game files are incomplete", "Unknown Stonekeep version",
                                 "The selection cannot be imported"}) {
            const auto row = std::find_if(catalog.rows.begin(), catalog.rows.end(),
                                          [&](const sk::InterfaceRow& r) { return r.english == text; });
            const std::string label = std::string(language) + " translates " + text;
            if (row == catalog.rows.end()) {
                Check(false, label.c_str());
                continue;
            }
            sk::SetUiLanguage(language);
            const std::string shown = sk::Tr(std::string(text));
            Check(shown == row->text && (shown == text) == source, label.c_str());
            Check(sk::FormatConversions(shown) == sk::FormatConversions(text), (label + " with its arguments").c_str());
        }
    }
    sk::SetUiLanguage("en");
}

void TestUpdateRowFollowsTheState() {
    using trg::update::UpdateState;
    using Action = trg::update::UpdateUiAction;
    trg::update::UpdateSnapshot update;
    update.current_version = "0.1.0";
    const auto row = [&update](UpdateState state) {
        update.state = state;
        return sk::DescribeUpdate(update);
    };
    Check(row(UpdateState::kIdle).action == Action::kCheck, "a check can always be asked for before one ran");
    Check(row(UpdateState::kChecking).button == nullptr, "a running check has no button");
    Check(row(UpdateState::kNoUpdate).action == Action::kCheck, "an up to date program can be checked again");
    Check(row(UpdateState::kNoUpdate).status == "You have the latest version.", "up to date is said plainly");
    update.no_release = true;
    Check(row(UpdateState::kNoUpdate).status == "No release has been published yet.", "no public release is not an error");
    update.no_release = false;
    update.latest_version = "0.2.0";
    update.install_supported = true;
    Check(row(UpdateState::kAvailable).action == Action::kDownload, "an available update is downloaded only on request");
    Check(row(UpdateState::kAvailable).status.find("0.2.0") != std::string::npos, "the available version is shown");
    update.install_supported = false;
    update.install_unsupported_reason = "The update helper is only used on Windows.";
    Check(row(UpdateState::kAvailable).action == Action::kCheck, "an install that cannot be updated offers no download");
    update.progress = 0.42f;
    Check(row(UpdateState::kDownloading).action == Action::kCancel, "a download can be cancelled");
    Check(row(UpdateState::kDownloading).status.find("42%") != std::string::npos, "the progress is shown");
    Check(row(UpdateState::kVerifying).action == Action::kCancel, "verification can be cancelled");
    Check(row(UpdateState::kReadyToRestart).action == Action::kRestart, "a restart is asked for, never taken");
    update.error = "The update download failed.";
    update.retry_available = true;
    Check(row(UpdateState::kFailed).action == Action::kRetry && row(UpdateState::kFailed).button != nullptr,
          "a failure can be retried");
    update.retry_available = false;
    Check(row(UpdateState::kFailed).button == nullptr, "a failure without a retry has no button");
}

void TestPagesDrawAt100150And225() {
    for (float scale : {1.0f, 1.5f, 2.25f}) {
        TempFolder folder;
        {
            std::ofstream file(folder.path() / "settings.ini");
            file << "[display]\nfullscreen = 1\nscale = smooth\n[audio]\nmute = 1\nmaster_volume = 0\n";
        }
        fixture::WriteSlot(folder.path() / "saves" / "gog-en" / "savegame" / "game00", "A long save name before the gate",
                           fixture::GameInfo({7, 8, 13, 14}));
        HeadlessPages pages(scale, folder.path() / "settings.ini");
        pages.play.ready = true;
        pages.play.title = "Ready to play";
        pages.play.crash_lines = {"The last session ended unexpectedly", "The game exited with code 3."};
        pages.controls.controllers = {"Xbox Controller"};
        pages.display.graphics_cards = {"Test GPU", "Test GPU (2)"};
        pages.about = sk::StonekeepAboutView(true, sk::InstallDir(), "GOG.com English", "1.2", "English", "English", "SDL  ImGui  TRG");
        trg::update::UpdateSnapshot update;
        update.state = trg::update::UpdateState::kAvailable;
        update.current_version = "0.1.0";
        update.latest_version = "0.2.0";
        update.release_url = "https://github.com/saulob/stonekeep-recomp/releases/tag/v0.2.0";
        update.install_supported = true;
        pages.about.update = update;
        for (int page = 0; page < int(std::size(sk::kPageOrder)); ++page) {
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

void TestHeaderArtIsEmbeddedAndPrepared() {
    sk::HeaderArtImage art;
    Check(sk::LoadHeaderArt(art) && art.width == 3840 && art.height == 432 && art.rgba.size() == size_t(3840) * 432 * 4,
          "the compiled-in header art decodes as 3840x432 RGBA");
    if (art.width == 3840 && art.height == 432) {
        const auto alpha = [&art](int x, int y) { return art.rgba[(size_t(y) * 3840 + size_t(x)) * 4 + 3]; };
        const int fade_x = int(sk::kHeaderArtFadeStart * 3840.0f);
        bool clear = true, rising = true;
        for (int y = 0; y < 432; ++y)
            for (int x = 0; x <= fade_x; ++x) clear = clear && alpha(x, y) == 0;
        for (int x = 1; x < 3840; ++x) rising = rising && alpha(x, 200) >= alpha(x - 1, 200);
        Check(clear && rising, "the art is transparent up to the fade and then rises");
        Check(alpha(int(0.59f * 3840), 200) > 40 && alpha(int(0.59f * 3840), 200) < 215 && alpha(int(0.72f * 3840), 200) == 255,
              "the fade ends in opaque art");
        Check(alpha(3500, 0) == 255 && alpha(3500, 431) == 255 && alpha(3839, 200) == 255, "the portal side has no other fade");
    }
    const std::filesystem::path source(STONEKEEP_SOURCE_DIR);
    Check(std::filesystem::exists(source / "assets" / "launcher" / "header-art.png"), "the header art is in assets/launcher");
    Check(!std::filesystem::exists(source / "assets" / "launcher" / "Portal Azul no Corredor de Pedra.png"),
          "the painting is not kept beside the header art");
    const std::string script = ReadSource("tools/make-header-art.ps1");
    Check(script.find("assets\\launcher\\header-art.png") != std::string::npos &&
              script.find("[double]$FadeStart = 0.48,") != std::string::npos && sk::kHeaderArtFadeStart == 0.48f,
          "the script that makes the art matches the fade the launcher assumes");
    const std::string cmake = ReadSource("CMakeLists.txt");
    Check(cmake.find("assets/launcher/header-art.png") != std::string::npos &&
              cmake.find("-DSYMBOL=kHeaderArtFiles") != std::string::npos && cmake.find("src/launcher/header_art.cpp") != std::string::npos,
          "the art is compiled into the launcher by embed_files.cmake");
}

void TestHeaderArtFitsEveryWindow() {
    struct Case {
        float width, height, scale;
    };
    bool single_quad_overflows = false;
    for (const Case& window : {Case{980, 640, 1.0f}, Case{1280, 720, 1.0f}, Case{1689, 840, 1.5f}, Case{1920, 1080, 1.5f},
                               Case{2560, 1440, 1.0f}, Case{2880, 1620, 2.25f}, Case{3840, 2160, 3.0f}, Case{900, 560, 1.0f},
                               Case{1350, 840, 1.5f}, Case{2025, 1260, 2.25f}}) {
        const float header = trg::layout::HeaderHeight(window.height, window.scale);
        const sk::HeaderArtRect art = sk::PlaceHeaderArt(0.0f, window.width, header, sk::kHeaderArtAspect);
        const float art_w = art.max_x - art.min_x, art_h = art.max_y - art.min_y;
        Check(art.max_x == window.width && art.min_y == 0.0f && art.max_y >= header && art_h - header < 1.0f,
              "the art is flush with the header's top and right and as tall as the header");
        Check(std::abs(art_w / art_h - sk::kHeaderArtAspect) < 0.01f && art_w == std::floor(art_w) && art_h == std::floor(art_h),
              "the art keeps its aspect in whole pixels");
        const float title = std::clamp(header * 0.34f, 30.0f * window.scale, 44.0f * window.scale);
        Check(art.min_x + art_w * sk::kHeaderArtFadeStart > 24.0f * window.scale + title * 9.5f,
              "the art stays transparent behind the title");

        float next = art.min_x;
        const std::vector<sk::HeaderArtStrip> strips = sk::SplitHeaderArt(art);
        Check(strips.size() > 1 && strips.size() == size_t(std::ceil(art_w / float(sk::kHeaderArtStripWidth))), "the art is split in strips");
        for (const sk::HeaderArtStrip& strip : strips) {
            Check(strip.min_x == next && strip.max_x > strip.min_x && strip.max_u <= 1.0f, "strips follow one another");
            Check(strip.max_x - strip.min_x <= float(sk::kHeaderArtStripWidth) && strip.max_x <= window.width, "no strip is too wide");
            next = strip.max_x;
            const int64_t area = int64_t((strip.max_x - strip.min_x) * 2.0f) * int64_t(art_h * 2.0f);
            Check(int64_t(art_w) * area <= INT32_MAX && int64_t(art_h) * area <= INT32_MAX, "a strip fits the software renderer's blit");
        }
        Check(next == art.max_x, "the strips end at the window's right edge");
        const int64_t whole = int64_t(art_w * 2.0f) * int64_t(art_h * 2.0f);
        single_quad_overflows = single_quad_overflows || int64_t(art_w) * whole > INT32_MAX;
    }
    Check(single_quad_overflows, "the strips are what keeps the largest windows drawable");
}

void TestHeaderArtFallbackAndScaling() {
    sk::HeaderArtImage broken;
    const uint8_t corrupt[] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0};
    Check(!sk::DecodeHeaderArt(corrupt, sizeof corrupt, broken) && broken.rgba.empty() && broken.width == 0, "a corrupt PNG leaves no image");
    Check(!sk::DecodeHeaderArt(nullptr, 0, broken), "no bytes leave no image");
    Check(sk::ScaleArtRgba(broken.rgba.data(), broken.width, broken.height, 1200, 135).empty(), "no image gives no texture");

    std::vector<uint8_t> flat(16 * 8 * 4, 200);
    Check(!sk::ScaleArtRgba(flat.data(), 16, 8, 8, 4).empty() && sk::ScaleArtRgba(flat.data(), 16, 8, 0, 4).empty(), "bad sizes give no texture");
    const std::vector<uint8_t> half = sk::ScaleArtRgba(flat.data(), 16, 8, 8, 4);
    bool same = half.size() == size_t(8) * 4 * 4;
    for (size_t i = 0; same && i < half.size(); ++i) same = half[i] == 200;
    Check(same, "a flat image stays flat");

    std::vector<uint8_t> edge(4 * 1 * 4, 0);
    for (size_t x = 2; x < 4; ++x) {
        edge[x * 4] = 255;
        edge[x * 4 + 3] = 255;
    }
    const std::vector<uint8_t> merged = sk::ScaleArtRgba(edge.data(), 4, 1, 2, 1);
    Check(merged.size() == 8 && merged[3] == 0 && merged[4] == 255 && merged[7] == 255, "transparent texels add no colour to the faded edge");
}

int HeaderArtQuads(ImTextureID texture, ImVec2& min, ImVec2& max) {
    int quads = 0;
    min = ImVec2(FLT_MAX, FLT_MAX);
    max = ImVec2(-FLT_MAX, -FLT_MAX);
    for (const ImDrawList* list : ImGui::GetDrawData()->CmdLists) {
        for (const ImDrawCmd& command : list->CmdBuffer) {
            if (command.GetTexID() != texture) continue;
            quads += int(command.ElemCount / 6);
            for (unsigned i = command.IdxOffset; i < command.IdxOffset + command.ElemCount; ++i) {
                const ImVec2 at = list->VtxBuffer[list->IdxBuffer[i] + command.VtxOffset].pos;
                min = ImVec2(std::min(min.x, at.x), std::min(min.y, at.y));
                max = ImVec2(std::max(max.x, at.x), std::max(max.y, at.y));
            }
        }
    }
    return quads;
}

void TestHeaderArtIsBehindEveryPageAndKeepsTheLayout() {
    for (float scale : {1.0f, 1.5f, 2.25f}) {
        TempFolder folder;
        HeadlessPages pages(scale, folder.path() / "settings.ini");
        pages.about = sk::StonekeepAboutView(true, sk::InstallDir(), "GOG.com English", "1.2", "English", "English", "SDL  ImGui  TRG");
        pages.play.ready = true;
        pages.play.title = "Ready to play";
        pages.header_art = false;
        std::vector<float> body_top;
        for (int page = 0; page < int(std::size(sk::kPageOrder)); ++page) {
            pages.GoTo(page);
            body_top.push_back(pages.BodyTop());
        }
        pages.header_art = true;
        int requests = pages.header_art_requests;
        for (int page = 0; page < int(std::size(sk::kPageOrder)); ++page) {
            pages.GoTo(page);
            ImVec2 min, max;
            Check(HeaderArtQuads(HeadlessPages::kHeaderArtTexture, min, max) > 1, "the header art is drawn in strips on every page");
            Check(min.y == 0.0f && max.x == ImGui::GetIO().DisplaySize.x, "the art is flush with the window's top and right");
            Check(std::abs((max.x - min.x) / (max.y - min.y) - sk::kHeaderArtAspect) < 0.02f, "the art keeps its aspect");
            Check(max.y >= 88.0f * scale - 1.5f && max.y <= 140.0f * scale + 1.5f, "the art is as tall as the original header");
            Check(pages.BodyTop() == body_top[size_t(page)], "the art does not move the page body");
            Check(pages.BodyFits() == 1, "the page body holds its rows with the art");
        }
        Check(pages.header_art_requests > requests && pages.header_art_width > 0 && pages.header_art_height > 0, "the painter asks for the art");
        Check(std::abs(float(pages.header_art_width) / float(pages.header_art_height) - sk::kHeaderArtAspect) < 0.02f,
              "the art is asked for at its aspect");
        pages.header_art = false;
        pages.GoTo(0);
        ImVec2 min, max;
        Check(HeaderArtQuads(HeadlessPages::kHeaderArtTexture, min, max) == 0 && pages.BodyFits() == 1,
              "without the art the header is only its gradient");
    }
}

void TestHeaderArtIsPaintedByTheLauncherHeader() {
    const std::string launcher = ReadSource("src/launcher/main.cpp");
    Check(launcher.find("c.branding.background = sk::LauncherHeader(") != std::string::npos &&
              launcher.find("HeaderArtTexture(width, height)") != std::string::npos,
          "the header art is the branding background");
    const size_t texture_at = launcher.find("ImTextureID HeaderArtTexture(int width, int height) {");
    const size_t rebuild = launcher.find("if (width != header_art_width_ || height != header_art_height_) {", texture_at);
    Check(texture_at != std::string::npos && rebuild != std::string::npos, "the art texture is rebuilt only when its size changes");
    Check(launcher.find("DestroyTexture(header_art_);", rebuild) < launcher.find("return header_art_;", rebuild),
          "the old texture is destroyed before the new one is made");
    Check(launcher.find("DestroyTexture(header_art_);") != launcher.rfind("DestroyTexture(header_art_);"), "the art texture is destroyed on close");
    Check(launcher.find("sk::ScaleArtRgba(header_art_image_.rgba.data()") != std::string::npos, "the art is scaled to the pixels it is shown at");
    const std::string painter = ReadSource("src/launcher/header_art.cpp");
    const size_t strip_loop = painter.find("for (const HeaderArtStrip& strip : SplitHeaderArt(rect))");
    Check(strip_loop != std::string::npos && painter.find("AddImage(") > strip_loop && painter.find("AddImage(") == painter.rfind("AddImage("),
          "the art is drawn in strips and never as one quad");
    Check(painter.find("PlaceHeaderArt(c.min.y, c.max.x, c.max.y, art_aspect)") != std::string::npos &&
              painter.find("DisplayFramebufferScale") != std::string::npos,
          "the art is placed in the header's rectangle at the framebuffer's scale");
    for (const char* file : {"src/launcher/launcher_pages.cpp", "src/launcher/launcher_pages.h"}) {
        const std::string pages = ReadSource(file);
        Check(pages.find("anner") == std::string::npos && pages.find("HeaderArt") == std::string::npos, "the pages carry no banner card");
    }
}

void TestAboutButtonsUseStonekeepsFolders() {
    const sk::AboutPageView view = sk::StonekeepAboutView(true, sk::InstallDirFor("gog-ptbr"), "GOG.com Brazilian Portuguese", "1.2",
                                                          "Brazilian Portuguese", "English", "libraries");
    Check(view.game_folder == sk::InstallDirFor("gog-ptbr"), "Open game folder opens the selected release");
    Check(view.user_folder == sk::UserDataDir(), "Open saves and settings folder opens the user folder");
    Check(view.logs_folder == sk::LogsDir() && view.settings_file == sk::SettingsPath(),
          "Open logs folder and Show settings file point at what the game and the launcher use");
    Check(view.settings_file.parent_path() == view.user_folder, "the settings file is in the user folder the shortcut opens");
    Check(sk::StonekeepAboutView(false, sk::InstallDir(), "", "", "", "", "").game_folder.empty(), "no game folder row before an import");
    bool port = false, game = false, edition = false, platform = false;
    int languages = 0;
    for (const auto& fact : view.facts) {
        port |= fact.first == "Port version";
        game |= fact.first == "Game version" && fact.second == "1.2";
        edition |= fact.first == "Game edition" && fact.second == "GOG.com Brazilian Portuguese";
        languages += (fact.first == "Text language" && fact.second == "Brazilian Portuguese") +
                     (fact.first == "Voice language" && fact.second == "English");
        platform |= fact.first == "Platform" && fact.second == STONEKEEP_PLATFORM_NAME;
    }
    Check(languages == 2, "About names the text and voice languages");
    Check(port && game && edition && platform, "About names the port version, the game version and edition, the platform");
}

// An imported edition (set by tools/edition_matrix.py): what the launcher, a bug report and the Save Editor read from it.
void TestImportedEdition() {
    const char* folder = std::getenv("STONEKEEP_GAME");
    const char* id = std::getenv("STONEKEEP_VOICES_EDITION");
    if (!folder || !*folder || !id || !*id) return;
    const sk::InstallCheck check = sk::ValidateInstalled(folder);
    const sk::GameVersion* version = sk::FindVersion(check.version_id);
    Check(check.ok && version && version->id == id, "the imported folder is accepted as its own edition");
    if (!check.ok || !version) return;
    Check(version->supported && version->code_sha256 == sk::save::kProvenExeSha256,
          "the Save Editor writes this edition's saves");
    Check(check.code_sha256 == sk::save::kProvenExeSha256, "it runs the executable the cheats and hooks are proven on");
    Check(version->executables.front().sha256 == check.exe_sha256 || check.exe_sha256 == sk::save::kProvenExeSha256,
          "the edition is identified by its own executable or by the official 1.2 one");
    Check(!check.edition.empty() && !check.version_number.empty() && !check.version_name.empty() &&
              !check.text_language.empty() && !check.voice_language.empty(),
          "a bug report can name the edition, the version and both languages");
    const sk::AboutPageView view = sk::StonekeepAboutView(true, folder, version->name, check.version_number,
                                                          check.text_language, check.voice_language, "");
    bool named = false;
    for (const auto& fact : view.facts) named |= fact.first == "Game edition" && fact.second == version->name;
    Check(named && view.game_folder == std::filesystem::path(folder), "About names the edition and opens its folder");
    std::printf("launcher: imported edition %s checked\n", id);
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

void TestPagesOfferNoAudioTrophiesOrOnline() {
    const std::string main = ReadSource("src/launcher/main.cpp");
    const std::string pages = ReadSource("src/launcher/launcher_pages.cpp") + main;
    for (const char* gone : {"\"audio.", "\"Mute\"", "volume\"", "Volume\"", "\"Audio\"", "Trophies", "Online"})
        Check(pages.find(gone) == std::string::npos, "no Audio, Trophies or Online");
    for (const char* kept : {"SponsorCard", "kSponsorUrl", "Show settings file", "Reset all settings", "Detailed logging",
                             "Open logs folder", "Open saves and settings folder", "Open game folder"})
        Check(pages.find(kept) != std::string::npos, "About and the footer keep the reference ports' rows");
    Check(main.find("result.name = \"Bug Report\";") != std::string::npos, "the launcher registers the Bug Report page");
    Check(main.find("launcher_->GoToPage(launcher_->FindPage(\"Bug Report\"))") != std::string::npos,
          "the Play page's report row opens Bug Report by name");
    Check(ReadSource("src/launcher/launcher_pages.cpp").find("ui.ButtonRow(\"Bug Report\"") != std::string::npos,
          "the Play page offers Bug Report");
    Check(std::string(sk::kSponsorUrl) == "https://github.com/sponsors/saulob", "the Sponsor link");
    Check(std::string(sk::kFooterNote) == "Play applies the changes. Save keeps them without starting.", "the footer note");
    for (const char* hotkey : {"\"F6\"", "\"F10\"", "\"F11 or Alt+Enter\"", "\"F12\"", "\"F9\"", "\"Alt+F4\""})
        Check(pages.find(hotkey) != std::string::npos, "Controls documents every hotkey the game has");
    Check(pages.find("\"F3\"") == std::string::npos, "F3 is the game's");
}

void TestBugReportPageIsReachedByItsName() {
    TempFolder folder;
    HeadlessPages pages(1.0f, folder.path() / "settings.ini");
    Check(pages.FindPage("Bug Report") == 7, "Bug Report sits between Controls and About");
    Check(pages.FindPage("Save Editor") == 5, "the Save Editor sits between Cheats and Controls");
    pages.GoTo(pages.FindPage("Bug Report"));
    Check(pages.bug_report_draws > 0, "navigation reaches the Bug Report page");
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

// Original FM (OPL3) is On in a new settings file and when the key is missing; a choice the player saved is kept, and the
// launcher, the F10 menu and the game read and write the same key with the same default.
void TestOriginalFmIsOnByDefault() {
    const std::string key = sk::settings::kOriginalFm;
    Check(key == "music.original_fm", "Original FM's settings.ini key");
    const std::string section = key.substr(0, key.find('.')), name = key.substr(key.find('.') + 1);
    struct Case {
        const char* text;
        bool expected;
        const char* what;
    } cases[] = {{"", true, "a new settings file plays Original FM"},
                 {"[music]\nsoundfont = custom.sf2\n", true, "a settings file without the key plays Original FM"},
                 {"[music]\noriginal_fm = 0\n", false, "a saved Off stays Off"},
                 {"[music]\noriginal_fm = 1\n", true, "a saved On stays On"}};
    for (const Case& c : cases) {
        sk::IniFile ini;
        Check(ini.LoadText(c.text), "the settings text loads");
        Check(ini.GetBool(section, name, true) == c.expected, c.what);
    }
    sk::IniFile saved;
    saved.SetBool(section, name, false);
    Check(saved.Has(section, name) && !saved.GetBool(section, name, true), "turning it off in the launcher is stored");
    const std::string pages = ReadSource("src/launcher/launcher_pages.cpp");
    const size_t gameplay = pages.find("void GameplayRows");
    const std::string gameplay_rows = pages.substr(gameplay, pages.find("void CheatsRows") - gameplay);
    Check(gameplay_rows.find("ui.Toggle(\"Original FM (OPL3)\", kOriginalFmHelp, keys::kOriginalFm, true, \"Off\", \"On\")") !=
              std::string::npos,
          "the launcher row is Off or On, On by default, Off on the left");
    Check(gameplay_rows.find("\"Original FM (OPL3)\"") > gameplay_rows.find("\"Video Subtitles\""), "it follows Video Subtitles");
    Check(pages.find("kOriginalFmHelp[] = \"Classic Sound Blaster FM music synthesis.\"") != std::string::npos, "its help text");
    const std::string runtime = ReadSource("src/runtime/main.cpp");
    Check(runtime.find("g_original_fm = SettingBool(keys::kOriginalFm, true);") != std::string::npos, "the game reads it with the same default");
    Check(runtime.find("SetSetting(keys::kOriginalFm, g_original_fm ? \"1\" : \"0\");") != std::string::npos, "F10 stores the choice");
    Check(runtime.find("std::atomic<bool> g_original_fm{true};") != std::string::npos, "the game starts from On");
}

// Modern Inventory is On and Item Highlight Off in a new settings file; the launcher, the F10 menu and the game share the keys
// and defaults, a saved choice is kept, and the highlight key is a launcher choice of its own with Alt by default.
void TestModernInventoryAndItemHighlightSettings() {
    Check(std::string(sk::settings::kModernInventory) == "gameplay.modern_inventory" &&
              std::string(sk::settings::kItemHighlight) == "gameplay.item_highlight" &&
              std::string(sk::settings::kHighlightKey) == "input.highlight_key",
          "the settings.ini keys");
    struct Case {
        const char* text;
        bool modern, highlight;
        const char* what;
    } cases[] = {{"", true, false, "a new settings file: Modern Inventory On, Item Highlight Off"},
                 {"[gameplay]\nshow_enemy_health = 1\n", true, false, "a file from before keeps the defaults"},
                 {"[gameplay]\nmodern_inventory = 0\nitem_highlight = 1\n", false, true, "saved choices stay"}};
    for (const Case& c : cases) {
        sk::IniFile ini;
        Check(ini.LoadText(c.text), "the settings text loads");
        Check(ini.GetBool("gameplay", "modern_inventory", true) == c.modern && ini.GetBool("gameplay", "item_highlight", false) == c.highlight,
              c.what);
    }
    Check(sk::settings::ChoiceIndex(sk::settings::kHighlightKeys, "", sk::settings::kDefaultHighlightKey) == 0 &&
              std::string(sk_highlight_keys[0].key) == "alt",
          "Alt is the default highlight key");
    Check(sk::settings::ChoiceIndex(sk::settings::kHighlightKeys, "none", sk::settings::kDefaultHighlightKey) ==
              SK_COUNT_OF(sk_highlight_keys) - 1,
          "the highlight key can be unbound");
    const std::string pages = ReadSource("src/launcher/launcher_pages.cpp");
    const size_t gameplay = pages.find("void GameplayRows");
    const std::string gameplay_rows = pages.substr(gameplay, pages.find("void CheatsRows") - gameplay);
    Check(gameplay_rows.find("ui.Toggle(\"Modern Inventory\", kModernInventoryHelp, keys::kModernInventory, true, \"Off\", \"On\")") !=
              std::string::npos,
          "the launcher's Modern Inventory row: Off or On, On by default");
    Check(gameplay_rows.find("ui.Toggle(\"Item Highlight\", kItemHighlightHelp, keys::kItemHighlight, false, \"Off\", \"On\")") !=
              std::string::npos,
          "the launcher's Item Highlight row: Off or On, Off by default");
    Check(pages.find("keys::kHighlightKey, keys::kDefaultHighlightKey") != std::string::npos, "the Controls page chooses the highlight key");
    const std::string runtime = ReadSource("src/runtime/main.cpp");
    Check(runtime.find("g_modern_inventory = SettingBool(keys::kModernInventory, true);") != std::string::npos &&
              runtime.find("g_item_highlight = SettingBool(keys::kItemHighlight, false);") != std::string::npos,
          "the game reads them with the same defaults");
    Check(runtime.find("SetSetting(keys::kModernInventory, g_modern_inventory ? \"1\" : \"0\");") != std::string::npos &&
              runtime.find("SetSetting(keys::kItemHighlight, g_item_highlight ? \"1\" : \"0\");") != std::string::npos,
          "F10 stores the choices");
    Check(std::string(sk_pad_actions[SK_PAD_ACT_HIGHLIGHT].key) == "pad_highlight" && sk_pad_actions[SK_PAD_ACT_HIGHLIGHT].mouse_button == 0 &&
              sk_pad_actions[SK_PAD_ACT_HIGHLIGHT].scancode == 0 && sk_pad_actions[SK_PAD_ACT_HIGHLIGHT].default_control == SK_PAD_NONE,
          "the controller's highlight button is unbound by default and never reaches the game");
}

// UTF-8 read as Windows-1252 and written out again turns a middle dot into "A-circumflex, middle dot": the launcher showed it
// in the Ready to play card. No source may hold such a sequence.
void TestGameplayPageFollowsTheAlienationOne() {
    const std::string pages = ReadSource("src/launcher/launcher_pages.cpp");
    const size_t gameplay = pages.find("void GameplayRows");
    const size_t graphics = pages.find("void GraphicsRows");
    Check(gameplay != std::string::npos && graphics != std::string::npos, "both pages exist");
    const std::string graphics_rows = pages.substr(graphics, gameplay - graphics);
    const std::string gameplay_rows = pages.substr(gameplay, pages.find("void CheatsRows") - gameplay);
    Check(graphics_rows.find("Frame rate") == std::string::npos, "Graphics no longer holds the frame rate");
    size_t at = 0;
    const size_t language = gameplay_rows.find("ui.Combo(\"Language\", kLanguageHelp, keys::kLanguage");
    Check(language != std::string::npos && language < gameplay_rows.find("ui.Toggle("), "Language is Gameplay's first row");
    Check(language > gameplay_rows.find("ui.Help(kGameplayF10Help)"), "the in-game menu hint stays above the rows");
    Check(pages.find("kLanguageHelp[] = \"Select the language used for game text and subtitles.\"") != std::string::npos,
          "Language's help text");
    Check(std::string(sk::settings::kLanguage) == "gameplay.language", "Language's settings.ini key");
    Check(gameplay_rows.find("\"Frame rate\"") == std::string::npos && gameplay_rows.find("kFpsLimit") == std::string::npos,
          "there is no frame rate choice: the window follows the monitor");
    for (const char* row : {"\"Frame rate in title\"", "\"Render resolution in title\"", "\"Frame counter\"", "\"Skip Dialogue\"", "\"Video Subtitles\"",
                            "\"Enable Compass\"", "\"Enable Minimap\"", "\"Reveal Full Map\"", "\"Enable Waypoints\"",
                            "\"Show Waypoint Route\"", "\"Show Objective Text\"", "\"Show Enemy Health\""}) {
        const size_t found = gameplay_rows.find(row, at);
        Check(found != std::string::npos, "Gameplay holds the row, in the Alienation order");
        if (found != std::string::npos) at = found;
    }
    Check(gameplay_rows.find("\"Hidden\", \"Shown\"") != std::string::npos, "the frame counter is Hidden or Shown");
    Check(gameplay_rows.find("keys::kSkipDialogue, false, \"Off\", \"On\"") != std::string::npos, "Skip Dialogue is Off or On, Off by default");
    Check(pages.find("\"Press A or Space to advance dialogue pages or skip videos.\"") != std::string::npos,
          "Skip Dialogue says it also skips videos");
    Check(gameplay_rows.find("keys::kVideoSubtitles, true, \"Off\", \"On\"") != std::string::npos, "Video Subtitles is Off or On, On by default");
    Check(std::string(sk::settings::kVideoSubtitles) == "gameplay.video_subtitles", "Video Subtitles' settings.ini key");
    Check(pages.find("\"Shows subtitles in the chosen language over the movies, where people speak.\"") != std::string::npos,
          "Video Subtitles' help text");
    Check(gameplay_rows.find("Infinite Health") == std::string::npos && gameplay_rows.find("Infinite Ally Health") == std::string::npos &&
              gameplay_rows.find("Unlock All Doors") == std::string::npos &&
              gameplay_rows.find("Damage Multiplier") == std::string::npos && gameplay_rows.find("Unarmed Damage") == std::string::npos,
          "the cheats are not repeated in Gameplay");
    Check(gameplay_rows.find("keys::kShowEnemyHealth, false, \"Off\", \"On\"") != std::string::npos,
          "Show Enemy Health is in Gameplay, Off by default");
    Check(std::string(sk::settings::kShowEnemyHealth) == "gameplay.show_enemy_health", "Show Enemy Health's settings.ini key");
    const std::string cheats_rows = pages.substr(pages.find("void CheatsRows"), pages.find("void ControlsRows") - pages.find("void CheatsRows"));
    const size_t health_row = cheats_rows.find("ui.Toggle(\"Infinite Health\"");
    const size_t allies_row = cheats_rows.find("ui.Toggle(\"Infinite Ally Health\"");
    const size_t doors_row = cheats_rows.find("ui.Toggle(\"Unlock All Doors\"");
    const size_t unarmed_row = cheats_rows.find("ui.Toggle(\"Unarmed Damage\"");
    const size_t multiplier_row = cheats_rows.find("ui.Combo(\"Damage Multiplier\"");
    const size_t no_clip_row = cheats_rows.find("ui.Toggle(\"No Clip\"");
    Check(health_row != std::string::npos && allies_row > health_row && doors_row > allies_row && unarmed_row > doors_row &&
              multiplier_row > unarmed_row && no_clip_row > multiplier_row,
          "Cheats holds Infinite Health, Infinite Ally Health, Unlock All Doors, Unarmed Damage, Damage Multiplier and No Clip, in that order");
    Check(cheats_rows.find("keys::kInfiniteAllyHealth, false, \"Off\", \"On\"") != std::string::npos,
          "Infinite Ally Health is Off or On, Off by default");
    Check(pages.find("\"Prevents the companions in your party from losing health or dying from damage.\"") != std::string::npos,
          "Infinite Ally Health says what it does");
    Check(std::string(sk::settings::kInfiniteAllyHealth) == "gameplay.infinite_ally_health",
          "Infinite Ally Health's settings.ini key is its own, not Infinite Health's");
    Check(std::string(sk::settings::kInfiniteAllyHealth) != std::string(sk::settings::kInfiniteHealth), "the two cheats keep separate keys");
    Check(cheats_rows.find("keys::kNoClip, false, \"Off\", \"On\"") != std::string::npos, "No Clip is Off or On, Off by default");
    Check(pages.find("\"Walk through walls, closed doors and solid obstacles.\"") != std::string::npos, "No Clip says what it does");
    Check(std::string(sk::settings::kNoClip) == "gameplay.no_clip", "No Clip's settings.ini key");
    Check(gameplay_rows.find("No Clip") == std::string::npos, "No Clip is not repeated in Gameplay");
    Check(cheats_rows.find("keys::kUnarmedDamage, false, \"Off\", \"On\"") != std::string::npos, "Unarmed Damage is Off or On, Off by default");
    Check(pages.find("\"Makes unarmed attacks deal damage even against armored enemies. Works with Damage Multiplier.\"") != std::string::npos,
          "Unarmed Damage says what it does");
    Check(std::string(sk::settings::kUnarmedDamage) == "gameplay.unarmed_damage", "Unarmed Damage's settings.ini key");
    Check(cheats_rows.find("keys::kInfiniteHealth, false, \"Off\", \"On\"") != std::string::npos &&
              cheats_rows.find("keys::kUnlockAllDoors, false, \"Off\", \"On\"") != std::string::npos &&
              cheats_rows.find("keys::kDamageMultiplier, keys::kDefaultDamageMultiplier") != std::string::npos,
          "the cheats default to Off, Off and 1x");
    Check(std::string(sk::settings::kDefaultDamageMultiplier) == "1", "the default multiplier is 1x");
    const char* multipliers[] = {"1", "2", "4", "6", "10", "100"};
    const char* multiplier_labels[] = {"1x", "2x", "4x", "6x", "10x", "100x"};
    Check(SK_COUNT_OF(sk_damage_multipliers) == 6, "six multipliers");
    for (int i = 0; i < 6; ++i)
        Check(std::string(sk_damage_multipliers[i].key) == multipliers[i] && std::string(sk_damage_multipliers[i].label) == multiplier_labels[i],
              "the multiplier choices are 1x, 2x, 4x, 6x, 10x and 100x");
    Check(pages.find("\"Prevents the player from losing health or dying from damage.\"") != std::string::npos,
          "Infinite Health says what it does");
    Check(std::string(sk::settings::kInfiniteHealth) == "gameplay.infinite_health", "Infinite Health keeps its settings.ini key");
    Check(std::string(sk::settings::kUnlockAllDoors) == "gameplay.unlock_all_doors", "Unlock All Doors keeps its settings.ini key");
    Check(pages.find("\"Allows locked doors to be opened without keys while preserving essential story events.\"") !=
              std::string::npos,
          "Unlock All Doors says what it does");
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

// The window that lists several valid installations, on real Dear ImGui without a window.
class HeadlessChooser {
public:
    explicit HeadlessChooser(float scale = 1.0f) {
        context_ = ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_HasGamepad;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
        io.DisplaySize = ImVec2(1280.0f * scale, 720.0f * scale);
        ImGui::GetStyle().FontScaleDpi = scale;
        font_ = io.Fonts->AddFontDefault();
    }
    ~HeadlessChooser() { ImGui::DestroyContext(context_); }
    HeadlessChooser(const HeadlessChooser&) = delete;
    HeadlessChooser& operator=(const HeadlessChooser&) = delete;

    std::optional<size_t> Frame() {
        ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        const std::optional<size_t> picked = chooser.Draw(font_, 13.0f, trg::Theme::Ember());
        if (const auto path = browser.Draw(font_, 13.0f, trg::Theme::Ember())) selected = path;
        ImGui::Render();
        return picked;
    }
    // The choice made while the key goes down and up, if any.
    std::optional<size_t> Press(ImGuiKey key) {
        std::optional<size_t> picked;
        ImGui::GetIO().AddKeyEvent(key, true);
        for (int i = 0; i < 2; ++i) picked = picked ? picked : Frame();
        ImGui::GetIO().AddKeyEvent(key, false);
        for (int i = 0; i < 3; ++i) picked = picked ? picked : Frame();
        return picked;
    }

    sk::InstallChooser chooser;
    sk::FolderBrowser browser;
    std::optional<std::filesystem::path> selected;

private:
    ImGuiContext* context_ = nullptr;
    ImFont* font_ = nullptr;
};

void TestGameFilePicker() {
    isolation::IsolatedTempDir temp("stonekeep-file-picker", STONEKEEP_SOURCE_DIR);
    Check(temp.ok(), "the picker fixture is outside the source tree");
    if (!temp.ok()) return;
    const auto& root = temp.path();
    std::filesystem::create_directory(root / "Zeta");
    const auto iso = sk::PathFromUtf8("\xD0\x98\xD0\xB3\xD1\x80\xD0\xB0.IsO");
    std::ofstream(root / iso) << "fixture";
    for (const auto* name : {"b.BIN", "b.cue", "c.ZiP", ".hidden.iso", "notes.txt", "SK.EXE"})
        std::ofstream(root / name) << "fixture";
    const auto files = sk::ListFolders(root, false, true);
    Check(files.readable && files.entries.size() == 6 && files.entries[0].directory && files.entries[0].name == "Zeta" &&
              !files.entries[1].directory && files.entries[1].name == "b.BIN" && files.entries[2].name == "b.cue" &&
              files.entries[3].name == "c.ZiP" && files.entries[4].name == "SK.EXE" && sk::PathFromUtf8(files.entries[5].name) == iso,
          "the file picker lists folders first, then only visible game files and installers in any letter case");
    Check(sk::ListFolders(root, false).entries.size() == 1, "folder and save imports cannot pick images");
    for (const auto* pattern : {"*.iso", "*.bin", "*.cue", "*.zip", "*.exe"})
        Check(sk::GameFilePatterns().find(pattern) != std::string::npos, "the native picker offers every supported extension");
#ifndef _WIN32
    Check(sk::GameFilePatterns().find("*.IsO") != std::string::npos, "case-sensitive desktop pickers include mixed-case extensions");
#endif
    for (float scale : {1.0f, 1.5f, 2.25f}) {
        for (const bool gamepad : {false, true}) {
            HeadlessChooser window(scale);
            window.browser.Open(root, "Import Game File", true);
            for (int i = 0; i < 5; ++i) window.Frame();
            Check(window.browser.active() && !window.selected, "opening the picker never imports a file");
            window.Press(gamepad ? ImGuiKey_GamepadDpadDown : ImGuiKey_DownArrow);
            if (gamepad) window.Press(ImGuiKey_GamepadDpadDown);
            window.Press(gamepad ? ImGuiKey_GamepadFaceDown : ImGuiKey_Enter);
            Check(!window.browser.active() && window.selected == root / (gamepad ? "b.cue" : "b.BIN"),
                  "the keyboard and controller select the focused game file");
            window.selected.reset();
            window.browser.Open(root, "Import Game File", true);
            for (int i = 0; i < 5; ++i) window.Frame();
            window.Press(gamepad ? ImGuiKey_GamepadFaceRight : ImGuiKey_Escape);
            Check(!window.browser.active() && !window.selected, "B and Escape cancel the picker without a choice");
        }
    }
    Check(temp.Cleanup(), "the picker fixture was removed safely");
}

std::vector<sk::ChooserEntry> ChooserEntries() {
    std::vector<sk::ChooserEntry> entries(3);
    entries[0] = {"Unidentified Stonekeep installation", "", "", "E:/Stonekeep/Preinstalled", "The CD data was not found.", false};
    entries[1] = {"GOG.com French v1.2", "Text French, voices English", "Original v1.2, runs as v1.2", "E:/Stonekeep/French", "Ready to import", true};
    entries[2] = {"GOG.com German v1.2", "Text German, voices German", "Original v1.2, runs as v1.2", "E:/Stonekeep/German", "Ready to import", true};
    return entries;
}

void TestChooserNeverPicksByItself() {
    HeadlessChooser window;
    Check(!window.chooser.active(), "the chooser is closed until opened");
    window.chooser.Open(ChooserEntries(), "E:/Stonekeep");
    bool picked = false;
    for (int i = 0; i < 10; ++i) picked = picked || window.Frame().has_value();
    Check(window.chooser.active() && !picked, "the chooser waits for the player and imports nothing");
}

void TestChooserKeyboardChoosesAReadyInstallation() {
    HeadlessChooser window;
    window.chooser.Open(ChooserEntries(), "E:/Stonekeep");
    for (int i = 0; i < 5; ++i) window.Frame();
    const std::optional<size_t> picked = window.Press(ImGuiKey_Enter);
    Check(picked && *picked == 1, "Enter imports the first ready installation, never the incomplete one above it");
    Check(!window.chooser.active(), "the chooser closes once an installation is chosen");
}

void TestChooserEscapeCancelsWithoutAChoice() {
    HeadlessChooser window;
    window.chooser.Open(ChooserEntries(), "E:/Stonekeep");
    for (int i = 0; i < 5; ++i) window.Frame();
    const std::optional<size_t> picked = window.Press(ImGuiKey_Escape);
    Check(!picked && !window.chooser.active(), "Escape closes the chooser and imports nothing");
}

void TestChooserWithNothingReadyCannotImport() {
    HeadlessChooser window;
    std::vector<sk::ChooserEntry> entries = ChooserEntries();
    entries.erase(entries.begin() + 1, entries.end());
    window.chooser.Open(entries, "E:/Stonekeep");
    for (int i = 0; i < 5; ++i) window.Frame();
    const std::optional<size_t> picked = window.Press(ImGuiKey_Enter);
    Check(!picked && window.chooser.active(), "an incomplete installation cannot be chosen");
}

void TestPlayPageIsShortAndListsTheSupportedVersions() {
    const std::string pages = ReadSource("src/launcher/launcher_pages.cpp");
    Check(pages.find("Import your original Stonekeep installation, CD image, ZIP archive or GOG.com installer.") != std::string::npos &&
              pages.find("Reinstalling preserves your") != std::string::npos,
          "the Play page says what to do in one short text");
    Check(pages.find("Import Game File or Folder...") != std::string::npos, "the import button has its final label");
    Check(pages.find("ui.Info(\"Supported file formats\"") != std::string::npos &&
              pages.find("\"ISO, BIN, CUE, ZIP, GOG.com installer (EXE) or the game folder\"") != std::string::npos,
          "the Play page lists every supported file format");
    Check(pages.find("view.notice_title") != std::string::npos && pages.find("ui.theme().good_dot") != std::string::npos,
          "an import's outcome shows at the top of the Play page, where its failures show");
    Check(pages.find("Import Game File") != std::string::npos && pages.find("Import Game Folder") != std::string::npos,
          "Play offers both a game file and a folder");
    for (const char* name : {"GOG - English", "GOG - French", "GOG - German", "GOG - Brazilian Portuguese", "Original CD-ROM - English",
                             "\"Russian\""})
        Check(pages.find(name) != std::string::npos, (std::string("the supported versions list names ") + name).c_str());
    for (const char* gone : {"five levels", "fingerprint", "SK_P12.ZIP", "BIN/CUE", "game/prepared/<edition>", "AppData", "migrat"})
        Check(pages.find(gone) == std::string::npos, (std::string("the Play page no longer carries ") + gone).c_str());
    Check(pages.find("Press F10 in-game to open the settings menu.") != std::string::npos, "the Gameplay page tells where the in-game menu is");
    Check(pages.find("ui.Info(\"Settings menu\", \"F10\")") != std::string::npos, "the Controls page lists F10");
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
    Check(main.find(R"(%s  \xC2\xB7  %s imported)") != std::string::npos, "the Ready to play detail separates with a middle dot");
}

} // namespace

int main() {
    TestWindowScaleAt100150And225();
    TestPagesAndIcons();
    TestIncompleteFolderIsNotASupportedInstallation();
    TestUpdateRowFollowsTheState();
    TestPagesDrawAt100150And225();
    TestPlayPageShowsImportOutcomes();
    TestHeaderArtIsEmbeddedAndPrepared();
    TestHeaderArtFitsEveryWindow();
    TestHeaderArtFallbackAndScaling();
    TestHeaderArtIsBehindEveryPageAndKeepsTheLayout();
    TestHeaderArtIsPaintedByTheLauncherHeader();
    TestAboutButtonsUseStonekeepsFolders();
    TestImportedEdition();
    TestLabelsAndChoices();
    TestResetKeepsTheGameAndSaves();
    TestPagesOfferNoAudioTrophiesOrOnline();
    TestBugReportPageIsReachedByItsName();
    TestGraphicsOffersTheRendererAndItsResolutions();
    TestGameplayPageFollowsTheAlienationOne();
    TestOriginalFmIsOnByDefault();
    TestModernInventoryAndItemHighlightSettings();
    TestGameFilePicker();
    TestChooserNeverPicksByItself();
    TestChooserKeyboardChoosesAReadyInstallation();
    TestChooserEscapeCancelsWithoutAChoice();
    TestChooserWithNothingReadyCannotImport();
    TestPlayPageIsShortAndListsTheSupportedVersions();
    TestLauncherSourcesAreNotDoubleEncoded();
    if (g_failures == 0) std::printf("launcher tests passed\n");
    return g_failures == 0 ? 0 : 1;
}
