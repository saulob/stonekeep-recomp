#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>

#include <algorithm>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "common/sk_gpu.h"
#include "common/sk_l10n.h"
#include "common/sk_monitors.h"
#include "core/discovery.h"
#include "core/edition_diagnostics.h"
#include "core/game_version.h"
#include "core/install.h"
#include "core/instance.h"
#include "core/log.h"
#include "core/paths.h"
#include "core/settings.h"
#include "core/text_language.h"
#include "core/ui_text.h"
#include "core/version.h"
#include "launcher/bug_report_facts.h"
#include "launcher/bug_report_page.h"
#include "launcher/launcher_entry.h"
#include "launcher/displays.h"
#include "launcher/folder_browser.h"
#include "launcher/header_art.h"
#include "launcher/install_chooser.h"
#include "launcher/launcher_pages.h"
#include "launcher/launcher_quit.h"
#include "launcher/page_icons.h"
#include "launcher/play_gate.h"
#include "launcher/save_editor_page.h"
#include "launcher/settings_store.h"
#include "update_config.h"
#include "trg/headers.h"
#include "trg/launcher.h"
#include "trg/layout.h"
#include "trg/platform.h"
#include "updater/update_platform.h"

#define SK_TRG_LAUNCHER_VERSION "1.1.0"

namespace {

namespace keys = sk::settings;

const ImVec4 kAccent(0.93f, 0.55f, 0.20f, 1.0f);
const ImVec4 kActionEdge(0.62f, 0.33f, 0.10f, 1.0f);
const ImVec4 kActionLink(0.98f, 0.78f, 0.55f, 1.0f);
constexpr double kPlayFeedbackSeconds = 0.4;
constexpr const char* kEditionReportAdvice =
    "The technical details of this selection were saved in the log. Open the Bug Report page to review and send them; nothing is sent automatically.";

using sk::PathFromUtf8;
using sk::PathToUtf8;

trg::Theme LauncherTheme() {
    trg::Theme theme = trg::Theme::Ember().WithAccent(kAccent).WithAction(kAccent, kActionEdge, kActionLink);
    return theme;
}

template <size_t N>
const char* ChoiceLabel(const sk_choice_t (&choices)[N], const std::string& key, const char* fallback) {
    return choices[sk::settings::ChoiceIndex(choices, key, fallback)].label;
}

std::string FormatBytes(long long bytes) {
    const char* units[] = {"B", "KB", "MB", "GB"};
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024.0 && unit < 3) {
        value /= 1024.0;
        ++unit;
    }
    char text[64];
    std::snprintf(text, sizeof text, "%.1f %s", value, units[unit]);
    return text;
}

// What the import adds beyond copying: the 1.2 script fixes, and files that come from the official patch or a disc image.
std::string ReadyNote(const sk::Candidate& candidate) {
    std::string note = sk::Tr("Ready to import");
    if (!candidate.check.scripts_derived.empty()) note += sk::Tr("; the 1.2 script fixes are made from its own files");
    if (candidate.check.patch_needed)
        note += sk::TrFormat("; the official 1.2 patch from %s is added", PathToUtf8(candidate.patch.filename()).c_str());
    if (candidate.check.cd_from_image) note += sk::TrFormat("; the CD is read from %s", PathToUtf8(candidate.disc.filename()).c_str());
    if (candidate.check.hd_from_cd) note += sk::Tr("; the hard-disk files are made from the CD, as its installer makes them");
    return note;
}

const char* TranslateForLauncher(const char* text) { return sk::IsNativeLanguageName(text) ? text : sk::Tr(text); }

bool GameRunning() { return sk::GameRunning(); }

enum class Outcome { kRunning, kPlay, kQuit };

class LauncherApp {
public:
    LauncherApp() : settings_(sk::SettingsPath()) {
        Recheck();
    }

    void Attach(SDL_Renderer* renderer, trg::Fonts fonts, float display_scale) {
        renderer_ = renderer;
        fonts_ = std::move(fonts);
        display_scale_ = display_scale;
        monitors_.resize(SK_MAX_MONITORS);
        monitors_.resize(static_cast<size_t>(std::max(0, sk_list_monitors(monitors_.data(), SK_MAX_MONITORS))));
        sk_gpu_t gpus[SK_GPU_MAX];
        const int count = sk_gpu_list(gpus, SK_GPU_MAX);
        for (int i = 0; i < count; ++i) {
            if (gpus[i].label[0]) graphics_cards_.push_back(gpus[i].label);
        }
        sk::Log().Info(std::to_string(monitors_.size()) + " monitor(s), " + std::to_string(graphics_cards_.size()) +
                       " graphics card(s)");
        sponsor_icon_ = Texture(sk::RenderSponsorHeart(64), 64);
        if (sk::LoadHeaderArt(header_art_image_))
            header_art_aspect_ = float(header_art_image_.width) / float(header_art_image_.height);
        else
            sk::Log().Warn("launcher header art unavailable");
        sk::SaveEditorPage::Places save_places{
            [](const std::string& id) { return sk::SavesDirFor(id); }, [](const std::string& id) { return sk::InstallDirFor(id); },
            sk::UserDataDir() / "backups" / "saves", [this] { return settings_.Get(keys::kGameVersion); }, [] { return GameRunning(); },
            [](const std::string& line) { sk::Log().Info(line); }, sk::save::HasRoomFor,
            [this](const char* title) { Browse(PickerUse::kSaves, title); }};
        save_editor_ = std::make_unique<sk::SaveEditorPage>(std::move(save_places));
        launcher_ = std::make_unique<trg::Launcher>(MakeConfig());
        bug_report_ = std::make_unique<sk::BugReportPage>(sk::BugReportPage::Places{
            sk::LogsDir(), sk::Log().path(), sk::UserDataDir(),
            {SelectedDir(), sk::CurrentLayout().root, sk::UserDataDir(), sk::LogsDir()},
            [](const std::string& line) { sk::Log().Info(line); }, [this] { return detailed_logging(); }});
        updater_ = std::make_unique<trg::update::UpdateController>(sk::MakeUpdateConfig(sk::ExecutableDir()));
        updater_->StartCheck();
    }

    Outcome Frame() {
        const auto text = sk::ResolveLanguage(settings_.Get(keys::kLanguage), edition_language_);
        sk::SetUiLanguage(sk::InterfaceLanguageFor(text));
        PollInstall();
        if (updater_) updater_->Poll();
        if (restart_for_update_) return Outcome::kQuit;
        if (play_.starting() && ImGui::GetTime() - play_started_ >= kPlayFeedbackSeconds) return Outcome::kPlay;
        ImGuiIO& io = ImGui::GetIO();
        if (play_.starting()) {
            io.ClearInputKeys();
            io.ClearInputMouse();
        }
        ImGui::BeginDisabled(play_.starting());
        const int page_before = launcher_->page();
        const trg::Result result = launcher_->Frame();
        if (launcher_->page() != page_before) system_summary_ready_ = false;
        ImGui::EndDisabled();
        if (updater_ && result == trg::Result::kNone && !play_.starting())
            HandleUpdate(trg::update::DrawUpdateBanner(updater_->snapshot(), launcher_->config().theme, fonts_));
        if (play_.starting()) DrawStartingMessage();
        if (const std::optional<size_t> picked = chooser_.Draw(fonts_.regular, fonts_.size, LauncherTheme())) {
            if (*picked < offered_.size()) StartImport(offered_[*picked]);
        }
        if (!chooser_.active()) offered_.clear();
        if (const auto picked = folder_browser_.Draw(fonts_.regular, fonts_.size, LauncherTheme())) SourceChosen(*picked);
        switch (result) {
        case trg::Result::kPlay: RequestPlay(); break;
        case trg::Result::kQuit:
            if (!play_.starting() && sk::LauncherQuitAllowed(ImGui::IsKeyPressed(ImGuiKey_Escape, false))) {
                if (save_editor_ && save_editor_->dirty()) {
                    launcher_->SetStatus(save_editor_->DirtyReason(), 6.0);
                    launcher_->GoToPage(PageIndex(sk::PageId::kSaveEditor));
                    break;
                }
                return Outcome::kQuit;
            }
            break;
        case trg::Result::kNone: break;
        }
        return Outcome::kRunning;
    }

    void Close() {
        if (task_.running()) {
            task_.Cancel();
            task_.Finish();
        }
        if (updater_) {
            updater_->Cancel();
            // A network call in flight is not joined on the window's thread.
            if (updater_->Busy()) static_cast<void>(updater_.release());
            updater_.reset();
        }
        launcher_.reset();
        save_editor_.reset();
        for (auto& icon : page_icons_) DestroyTexture(icon.second);
        DestroyTexture(sponsor_icon_);
        DestroyTexture(header_art_);
        page_icons_.clear();
    }

    bool detailed_logging() const { return settings_.GetBool(keys::kDetailedLogging, true); }

    // Closing the launcher keeps what was changed since the last save, as the Save button would have.
    void SaveUnsavedSettings() {
        if (!settings_.dirty()) return;
        sk::Log().Info("settings: the launcher closed with unsaved changes, saving them");
        settings_.SaveIfDirty();
    }
    std::filesystem::path game_dir() const { return SelectedDir(); }

private:
    ImTextureID Texture(const std::vector<uint8_t>& rgba, int pixels) { return Texture(rgba, pixels, pixels); }

    ImTextureID Texture(const std::vector<uint8_t>& rgba, int width, int height) {
        if (rgba.empty() || !renderer_) return ImTextureID{};
        SDL_Texture* texture = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, width, height);
        if (!texture) return ImTextureID{};
        if (!SDL_UpdateTexture(texture, nullptr, rgba.data(), width * 4)) {
            SDL_DestroyTexture(texture);
            return ImTextureID{};
        }
        SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
        return static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(texture));
    }

    static void DestroyTexture(ImTextureID& id) {
        if (id != ImTextureID{}) SDL_DestroyTexture(reinterpret_cast<SDL_Texture*>(static_cast<uintptr_t>(id)));
        id = ImTextureID{};
    }

    ImTextureID PageIconTexture(sk::PageId page, int pixels) {
        const auto [icon, is_new] = page_icons_.try_emplace({page, pixels});
        if (is_new) {
            icon->second = Texture(sk::RenderPageIcon(page, pixels), pixels);
            if (icon->second == ImTextureID{})
                sk::Log().Warn("sidebar icon unavailable: page " + std::to_string(static_cast<int>(page)));
        }
        return icon->second;
    }

    ImTextureID HeaderArtTexture(int width, int height) {
        if (width != header_art_width_ || height != header_art_height_) {
            header_art_width_ = width;
            header_art_height_ = height;
            DestroyTexture(header_art_);
            header_art_ = Texture(sk::ScaleArtRgba(header_art_image_.rgba.data(), header_art_image_.width,
                                                   header_art_image_.height, width, height),
                                  width, height);
        }
        return header_art_;
    }

    trg::LauncherConfig MakeConfig() {
        trg::LauncherConfig c;
        c.settings = &settings_;
        c.save_on_play = false;
        c.theme = LauncherTheme();
        c.hints = sk::kFooterHints;
        c.fonts = fonts_;
        c.branding.title = "STONEKEEP";
        c.branding.fade_into_page = false;
        c.branding.subtitle_color = kAccent;
        c.branding.subtitle_segments = {
            {"RECOMPILED   \xC2\xB7   ", ""},
            {"v" STONEKEEP_VERSION "   \xC2\xB7   ", ""},
            {"BY SAULOB", sk::kAuthorUrl},
        };
        c.branding.background = sk::LauncherHeader([this](int width, int height) { return HeaderArtTexture(width, height); },
                                                   header_art_aspect_);
        c.sponsor = {sk::kSponsorLabel, sk::kSponsorUrl, sponsor_icon_};
        c.note = sk::kFooterNote;
        for (const sk::PageId page : sk::kPageOrder) {
            c.pages.push_back(MakePage(page));
            c.pages.back().icon = [this, page](int pixels) { return PageIconTexture(page, pixels); };
        }
        c.can_play = [this] {
            if (task_.running()) return trg::PlayCheck{false, sk::Tr("Wait for the search or the import to finish."), 0};
            if (!installed_.ok) return trg::PlayCheck{false, sk::Tr("Import the original game first: see the Play page."), 0};
            if (GameRunning()) return trg::PlayCheck{false, sk::Tr("The game is running already."), 0};
            if (save_editor_ && save_editor_->dirty())
                return trg::PlayCheck{false, save_editor_->DirtyReason(), PageIndex(sk::PageId::kSaveEditor)};
            return trg::PlayCheck{};
        };
        c.on_file_drop = [this](const std::string& path) { if (!path.empty()) StartSearch(path); };
        return c;
    }

    static int PageIndex(sk::PageId page) {
        const auto found = std::find(std::begin(sk::kPageOrder), std::end(sk::kPageOrder), page);
        return static_cast<int>(found - std::begin(sk::kPageOrder));
    }

    trg::Page MakePage(sk::PageId page) {
        trg::Page result;
        switch (page) {
        case sk::PageId::kPlay:
            result.name = "Play";
            result.blurb = "Import your original Stonekeep installation and start the game.";
            result.draw = [this](trg::Ui& ui) { PagePlay(ui); };
            result.needs_attention = [this] { return !installed_.ok; };
            break;
        case sk::PageId::kDisplay:
            result.name = "Display";
            result.blurb = "Window, monitor, graphics card and presentation.";
            result.draw = [this](trg::Ui& ui) { sk::DisplayRows(ui, {monitors_, graphics_cards_}); };
            break;
        case sk::PageId::kGraphics:
            result.name = "Graphics";
            result.blurb = "Filters, integer scaling, color and frame rate.";
            result.draw = [](trg::Ui& ui) { sk::GraphicsRows(ui); };
            break;
        case sk::PageId::kGameplay:
            result.name = "Gameplay";
            result.blurb = "What the game shows over the picture.";
            result.draw = [this](trg::Ui& ui) { sk::GameplayRows(ui, {languages_, sk::kOriginalLanguage}); };
            break;
        case sk::PageId::kCheats:
            result.name = "Cheats";
            result.blurb = "Optional advantages. Everything is Off by default.";
            result.draw = [](trg::Ui& ui) { sk::CheatsRows(ui); };
            break;
        case sk::PageId::kSaveEditor:
            result.name = "Save Editor";
            result.blurb = "Attributes, skills and HP of Drake and the companions in your saves.";
            result.draw = [this](trg::Ui& ui) {
                if (save_editor_) save_editor_->Draw(ui);
            };
            result.needs_attention = [this] { return save_editor_ && save_editor_->dirty(); };
            break;
        case sk::PageId::kControls:
            result.name = "Controls";
            result.blurb = "Keyboard, mouse and gamepad.";
            result.draw = [this](trg::Ui& ui) { sk::ControlsRows(ui, {Controllers()}); };
            break;
        case sk::PageId::kBugReport:
            result.name = "Bug Report";
            result.blurb = "Report a problem and send it with one game log.";
            result.draw = [this](trg::Ui& ui) { PageBugReport(ui); };
            result.needs_attention = [this] { return settings_.GetInt(keys::kLastExit, 0) != 0; };
            break;
        case sk::PageId::kAbout:
            result.name = "About";
            result.blurb = "This port, and where your files and settings live.";
            result.draw = [this](trg::Ui& ui) { PageAbout(ui); };
            break;
        }
        return result;
    }

    void PagePlay(trg::Ui& ui) {
        sk::PlayPageView view;
        view.ready = installed_.ok;
        view.running = GameRunning();
        view.title = installed_.ok ? sk::TrFormat("Ready to play \xC2\xB7 %s", sk::Tr(installed_.version_name).c_str())
                                   : sk::Tr("Game files needed");
        view.detail = installed_.ok ? sk::TrFormat("%s  \xC2\xB7  %s imported", Languages().c_str(), FormatBytes(ImportBytes()).c_str())
                                    : (installed_.error.empty() ? sk::Tr("Import the game from your Stonekeep installation.")
                                                                : sk::TrMessage(installed_.error));
        view.source = settings_.Get(keys::kGameSource);
        view.failure_title = failure_title_;
        view.failure_text = failure_text_;
        view.failure_reportable = failure_reportable_;
        view.notice_title = notice_title_;
        view.notice_text = notice_text_;
        const int last_exit = settings_.GetInt(keys::kLastExit, 0);
        if (last_exit != 0) {
            view.crash_lines = {sk::Tr("The last session ended unexpectedly"), sk::TrFormat("The game exited with code %d.", last_exit)};
        }
        view.install = &task_;
        for (const Installed& release : releases_) view.releases.push_back(sk::Tr(release.check.version_name));
        view.selected_release = selected_;
        view.choose_release = [this](int index) { SelectRelease(index); };
        sk::PlayRows(ui, view, {[this](sk::InstallSource source) { BrowseAndImport(source); }, [] { OpenLogs(); },
                                [this] { launcher_->GoToPage(launcher_->FindPage("Bug Report")); }});
    }

    void PageAbout(trg::Ui& ui) {
        char libraries[96];
        std::snprintf(libraries, sizeof libraries, "SDL %d.%d.%d  \xC2\xB7  Dear ImGui %s  \xC2\xB7  TRG Launcher %s",
                      SDL_VERSIONNUM_MAJOR(SDL_GetVersion()), SDL_VERSIONNUM_MINOR(SDL_GetVersion()),
                      SDL_VERSIONNUM_MICRO(SDL_GetVersion()), IMGUI_VERSION, SK_TRG_LAUNCHER_VERSION);
        sk::AboutPageView view = sk::StonekeepAboutView(installed_.ok, SelectedDir(), Edition(), installed_.version_number,
                                                              installed_.text_language, installed_.voice_language, libraries);
        sk::AboutPageActions actions;
        actions.open_folder = [](const std::filesystem::path& folder) {
            std::error_code error;
            std::filesystem::create_directories(folder, error);
            trg::OpenInFileManager(PathToUtf8(folder));
        };
        actions.show_file = [this](const std::filesystem::path& file) {
            std::error_code error;
            if (launcher_->Save())
                trg::OpenInFileManager(PathToUtf8(std::filesystem::exists(file, error) ? file : file.parent_path()));
        };
        actions.reset_settings = [this] {
            settings_.ResetToDefaults();
            launcher_->SetStatus(sk::Tr("Settings reset to defaults. Save or press Play to keep them."), 6.0);
            sk::Log().Info("settings reset to defaults (pending)");
        };
        actions.update = [this](trg::update::UpdateUiAction action) { HandleUpdate(action); };
        if (updater_) view.update = updater_->snapshot();
        sk::AboutRows(ui, view, actions);
    }

    void HandleUpdate(trg::update::UpdateUiAction action) {
        using Action = trg::update::UpdateUiAction;
        switch (action) {
        case Action::kCheck: updater_->StartCheck(true); break;
        case Action::kDownload: updater_->StartDownload(); break;
        case Action::kCancel: updater_->Cancel(); break;
        case Action::kRetry:
            if (!updater_->RetryNeedsInstall())
                updater_->Retry();
            else if (ReadyToRestartForUpdate())
                restart_for_update_ = updater_->Retry();
            break;
        case Action::kRestart:
            if (ReadyToRestartForUpdate()) restart_for_update_ = updater_->BeginInstall();
            break;
        case Action::kNone: break;
        }
    }

    // The launcher closes to be replaced: nothing may be half done.
    bool ReadyToRestartForUpdate() {
        if (task_.running()) {
            launcher_->SetStatus(sk::Tr("Wait for the search or the import to finish."), 5.0);
            return false;
        }
        if (GameRunning()) {
            launcher_->SetStatus(sk::Tr("The game is running already."), 5.0);
            return false;
        }
        if (save_editor_ && save_editor_->dirty()) {
            launcher_->SetStatus(save_editor_->DirtyReason(), 6.0);
            launcher_->GoToPage(PageIndex(sk::PageId::kSaveEditor));
            return false;
        }
        return Save();
    }

    void PageBugReport(trg::Ui& ui) {
        if (!system_summary_ready_) {
            system_summary_ = sk::GatherSystemSummary(sk::GraphicsCardToShow(graphics_cards_, settings_.Get(keys::kGraphicsCard)),
                                                      settings_.GetInt(keys::kMonitor, keys::kDefaultMonitor), monitors_, display_scale_);
            system_summary_ready_ = true;
        }
        if (bug_report_) bug_report_->Draw(ui, CurrentReportFacts());
    }

    sk::ReportFacts CurrentReportFacts() const {
        sk::ReportFacts facts;
        const auto onoff = [this](const char* key, bool def) { return std::string(settings_.GetBool(key, def) ? "On" : "Off"); };
        const bool known = installed_.ok;
        facts.project = "Stonekeep Recompiled";
        facts.launcher_version = STONEKEEP_VERSION;
        facts.build = "built " __DATE__ " " __TIME__;
        facts.game_build = known ? installed_.version_name : "Not installed";
        facts.game_version = known ? installed_.version_number : "";
        facts.game_edition = known ? installed_.edition : "";
        facts.original_language = known ? installed_.text_language : "";
        facts.text_language = sk::LanguageLabel(sk::ResolveLanguage(settings_.Get(keys::kLanguage), edition_language_));
        facts.voice_language = known ? installed_.voice_language : "";
        facts.exe_sha256 = known ? installed_.exe_sha256 : "";

        const sk::SystemSummary& system = system_summary_;
        facts.operating_system = sk::OperatingSystemText();
        facts.cpu = system.cpu;
        facts.ram = system.ram;
        facts.gpu = system.gpu;
        facts.gpu_driver = system.gpu_driver;
        facts.resolution = system.resolution;
        facts.dpi = system.dpi;
        facts.renderer = ChoiceLabel(sk::settings::kRenderers, settings_.Get(keys::kRenderer), keys::kDefaultRenderer);
        facts.render_resolution =
            ChoiceLabel(sk::settings::kRenderResolutions, settings_.Get(keys::kRenderResolution), keys::kDefaultRenderResolution);
        facts.filter = ChoiceLabel(sk::settings::kFilters, settings_.Get(keys::kFilter), keys::kDefaultFilter);
        facts.audio = "The game's own CONFIG volumes; music FluidSynth (GeneralUser GS); speech SDL3_mixer; output SDL3";
        facts.gameplay = "Frame rate in title: " + onoff(keys::kFpsInTitle, false) +
                         "; Render resolution in title: " + onoff(keys::kResolutionInTitle, false) +
                         "; Frame counter: " + onoff(keys::kFrameCounter, false) +
                         "; Show Enemy Health: " + onoff(keys::kShowEnemyHealth, false);
        facts.navigation = "Compass: " + onoff(keys::kCompass, false) + "; Minimap: " + onoff(keys::kMinimap, false) +
                           "; Reveal Full Map: " + onoff(keys::kRevealMap, false) + "; Waypoints: " + onoff(keys::kWaypoints, false) +
                           "; Waypoint Route: " + onoff(keys::kWaypointRoute, false) +
                           "; Objective Text: " + onoff(keys::kObjectiveText, false);
        std::string cheats;
        const auto add_cheat = [&cheats](const char* name) { cheats += (cheats.empty() ? "" : ", ") + std::string(name); };
        if (settings_.GetBool(keys::kInfiniteHealth, false)) add_cheat("Infinite Health");
        if (settings_.GetBool(keys::kInfiniteAllyHealth, false)) add_cheat("Infinite Ally Health");
        if (settings_.GetBool(keys::kUnlockAllDoors, false)) add_cheat("Unlock All Doors");
        if (settings_.GetBool(keys::kUnarmedDamage, false)) add_cheat("Unarmed Damage");
        if (settings_.GetBool(keys::kNoClip, false)) add_cheat("No Clip");
        const std::string damage = settings_.Get(keys::kDamageMultiplier, keys::kDefaultDamageMultiplier);
        if (damage != "1") add_cheat(("Damage Multiplier " + damage + "x").c_str());
        facts.cheats = cheats.empty() ? "None" : cheats;
        facts.video_subtitles = onoff(keys::kVideoSubtitles, true);
        facts.skip_dialogue = onoff(keys::kSkipDialogue, false);
        const std::string controllers = sk::ControllersText(Controllers());
        facts.controller = "Controller: " + onoff(keys::kController, true) + "; connected: " + controllers;
        return facts;
    }

    // "GOG.com English": the edition and the language, without the release number About shows on its own.
    std::string Edition() const {
        const sk::GameVersion* version = sk::FindVersion(installed_.version_id);
        return version ? version->name : installed_.edition;
    }

    // The text in the language chosen in Gameplay; the voices always the release's own.
    std::string Languages() const {
        const sk_l10n_language_t* text =
            sk_l10n_language(sk::ResolveLanguage(settings_.Get(keys::kLanguage), edition_language_).c_str());
        return sk::TrFormat("Text %s, voices %s", sk::Tr(text ? std::string(text->name) : installed_.text_language).c_str(),
                            sk::Tr(installed_.voice_language).c_str());
    }

    static void OpenLogs() {
        std::error_code ec;
        std::filesystem::create_directories(sk::LogsDir(), ec);
        trg::OpenInFileManager(PathToUtf8(sk::LogsDir()));
    }

    std::vector<std::string> Controllers() const {
        std::vector<std::string> names;
        int count = 0;
        SDL_JoystickID* ids = SDL_GetGamepads(&count);
        for (int i = 0; ids && i < count; ++i) {
            const char* name = SDL_GetGamepadNameForID(ids[i]);
            names.push_back(name ? name : "");
        }
        SDL_free(ids);
        return names;
    }

    void DrawStartingMessage() {
        const char* text = sk::Tr("Settings saved. Starting game...");
        ImGui::PushFont(fonts_.semibold, fonts_.size * 1.5f);
        const float size = ImGui::GetFontSize();
        const ImVec2 text_size = ImGui::CalcTextSize(text);
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        const ImVec2 pos(viewport->Pos.x + (viewport->Size.x - text_size.x) * 0.5f,
                         viewport->Pos.y + (viewport->Size.y - text_size.y) * 0.5f);
        ImGui::GetForegroundDrawList()->AddText(ImGui::GetFont(), size, pos, ImGui::GetColorU32(kAccent), text);
        ImGui::PopFont();
    }

    // PLAY saves the settings once here, then starts the transition. A failed save keeps the launcher open.
    void RequestPlay() {
        if (play_.starting()) return;
        Recheck();
        switch (play_.Request(task_.running(), installed_.ok && !GameRunning(), [this] { return Save(); })) {
        case sk::PlayRequest::kStarting:
            play_started_ = ImGui::GetTime();
            launcher_->SetStatus("", 0.0);
            sk::Log().Info("settings saved to " + PathToUtf8(settings_.path()) + ", starting the game");
            break;
        case sk::PlayRequest::kFilesNotReady:
            launcher_->SetStatus(sk::Tr(GameRunning() ? "The game is running already." : "Import the game files first."), 6.0);
            break;
        case sk::PlayRequest::kBusy: launcher_->SetStatus(sk::Tr("Wait for the import to finish."), 6.0); break;
        case sk::PlayRequest::kSaveFailed: sk::Log().Error("could not save the settings"); break;
        }
    }

    bool Save() {
        // The prepared folder is found from the layout and the version: no absolute path that a moved folder would break.
        settings_.Set(keys::kGamePath, "");
        settings_.Set(keys::kGameVersion, installed_.ok ? installed_.version_id : "");
        return launcher_->Save();
    }

    std::filesystem::path SelectedDir() const {
        return selected_ >= 0 ? releases_[static_cast<size_t>(selected_)].dir : sk::InstallDir();
    }

    // Every supported release imported side by side, each in its own folder; the setting's one is selected.
    void Recheck() {
        releases_.clear();
        for (const sk::GameVersion& version : sk::KnownVersions()) {
            if (!version.supported) continue;
            const std::filesystem::path dir = sk::InstallDirFor(version.id);
            std::error_code ec;
            if (!std::filesystem::is_directory(dir, ec)) continue;
            sk::InstallCheck check = sk::ValidateInstalled(dir);
            if (check.ok && check.version_id == version.id) releases_.push_back({dir, check});
        }
        const std::string wanted = settings_.Get(keys::kGameVersion);
        selected_ = releases_.empty() ? -1 : 0;
        for (size_t i = 0; i < releases_.size(); ++i)
            if (releases_[i].check.version_id == wanted) selected_ = static_cast<int>(i);
        installed_ = selected_ >= 0 ? releases_[static_cast<size_t>(selected_)].check : sk::ValidateInstalled(sk::InstallDir());
        RefreshLanguages();
    }

    void RefreshLanguages() {
        edition_language_ = sk::EditionLanguage(installed_.version_id);
        languages_.clear();
        for (const std::string& choice : sk::LanguageChoices()) languages_.push_back({choice, sk::LanguageLabel(choice)});
        const std::string saved = settings_.Get(keys::kLanguage);
        const bool known = std::any_of(languages_.begin(), languages_.end(), [&](const trg::Option& o) { return o.value == saved; });
        if (!saved.empty() && !known) settings_.Set(keys::kLanguage, sk::kOriginalLanguage);
    }

    void SelectRelease(int index) {
        if (index < 0 || index >= static_cast<int>(releases_.size()) || task_.running()) return;
        settings_.Set(keys::kGameVersion, releases_[static_cast<size_t>(index)].check.version_id);
        Recheck();
        sk::Log().Info("release selected: " + installed_.version_name);
    }

    enum class PickerUse { kFile, kFolder, kSaves };

    void BrowseAndImport(sk::InstallSource source) {
        if (source == sk::InstallSource::kFile)
            Browse(PickerUse::kFile, "Select your Stonekeep game file");
        else
            Browse(PickerUse::kFolder, installed_.ok ? "Select the Stonekeep installation to reinstall from"
                                                     : "Select your Stonekeep installation folder");
    }

    void SourceChosen(const std::filesystem::path& picked) {
        if (picker_use_ == PickerUse::kSaves) {
            if (save_editor_) save_editor_->ImportFrom(picked);
        } else {
            StartSearch(PathToUtf8(picked));
        }
    }

    void Browse(PickerUse use, const char* title) {
        if (task_.running() || play_.starting() || chooser_.active() || folder_browser_.active()) return;
        picker_use_ = use;
        const bool file = use == PickerUse::kFile;
#ifdef _WIN32
        constexpr bool is_windows = true;
#else
        constexpr bool is_windows = false;
#endif
        const bool native = sk::NativePickerAvailable();
        if (sk::UseBuiltInFileChooser(is_windows, sk::InGamescope(), native, sk::FileChooserPreference())) {
            folder_browser_.Open(sk::CurrentLayout().root, title, file);
            return;
        }
        if (!native) {
            sk::Log().Warn("no file picker: neither zenity nor kdialog is on the PATH");
            launcher_->SetStatus(sk::Tr("No file picker was found. Install zenity or kdialog, or set STONEKEEP_FILE_CHOOSER=builtin."), 10.0);
            return;
        }
        const std::string picked = file ? trg::BrowseForFile(sk::Tr(title), {{sk::Tr("Stonekeep game files"), sk::GameFilePatterns()}})
                                        : trg::BrowseForFolder(sk::Tr(title));
        if (!picked.empty()) SourceChosen(sk::PathFromUtf8(picked));
    }

    void Refuse(const std::string& title, const std::string& text, const std::string& selected = {}) {
        failure_reportable_ = false;
        failure_title_ = title;
        failure_text_ = selected.empty() ? text : sk::TrFormat("Selected: %s", selected.c_str()) + "\n" + text;
        notice_title_.clear();
        notice_text_.clear();
        sk::Log().Warn(title + ": " + (selected.empty() ? "" : "Selected: " + selected + " | ") + text);
    }

    void Notice(const std::string& title, const std::string& text) {
        notice_title_ = title;
        notice_text_ = text;
        failure_title_.clear();
        failure_text_.clear();
    }

    // The heading of a refused search: what kind of problem the selection has.
    static const char* RefusalTitle(const sk::DiscoveryResult& result) {
        if (!result.error.empty() || result.candidates.empty()) return "The selection cannot be imported";
        const auto all = [&](std::initializer_list<sk::CandidateState> states) {
            return std::all_of(result.candidates.begin(), result.candidates.end(), [&](const sk::Candidate& c) {
                return std::find(states.begin(), states.end(), c.state) != states.end();
            });
        };
        if (all({sk::CandidateState::kDemo})) return "Demos are not supported";
        if (all({sk::CandidateState::kIncomplete, sk::CandidateState::kPatchMissing})) return "The game files are incomplete";
        if (all({sk::CandidateState::kIncompatible, sk::CandidateState::kUnsupported})) return "Unknown Stonekeep version";
        return "No installation can be imported";
    }

    void StartSearch(const std::string& source) {
        if (task_.running() || play_.starting() || chooser_.active() || folder_browser_.active()) return;
        failure_title_.clear();
        failure_text_.clear();
        notice_title_.clear();
        notice_text_.clear();
        auto found = std::make_shared<sk::DiscoveryResult>();
        found_ = found;
        phase_ = Phase::kSearch;
        search_source_ = source;
        const bool started = task_.Start(sk::Tr("Searching for Stonekeep installations..."), [source, found](trg::Task& task) -> std::string {
            sk::DiscoveryOptions options;
            options.diagnostics = true;
            options.cancel = [&task] { return task.cancelled(); };
            options.progress = [&task](const sk::DiscoveryProgress& progress) {
                task.Progress(progress.done, progress.total);
                if (progress.total > 0) {
                    task.SetLabel(sk::Tr("Reading game files..."));
                    return;
                }
                task.SetLabel(sk::TrFormat("Searching: %d folders, in %s", static_cast<int>(progress.folders),
                                           PathToUtf8(progress.current.filename()).c_str()));
            };
            *found = sk::DiscoverInstallations(PathFromUtf8(source), options);
            return {};
        });
        if (started) sk::Log().Info("searching for installations in " + source + " (up to " + std::to_string(sk::kDiscoveryDepth) + " levels)");
        else phase_ = Phase::kNone;
    }

    bool LogEditionDiagnostics(const sk::DiscoveryResult& result) {
        const std::vector<std::string> block = sk::EditionDiagnosticsBlock(result, edition_attempts_ + 1, STONEKEEP_VERSION);
        if (block.empty()) return false;
        ++edition_attempts_;
        for (const std::string& line : block) sk::Log().Info(line);
        sk::Log().Retain();
        return true;
    }

    void FinishSearch() {
        const sk::DiscoveryResult& result = *found_;
        sk::Log().Info("search: " + std::to_string(result.folders) + " folders, " + std::to_string(result.candidates.size()) +
                       " candidate(s)");
        for (const sk::Candidate& candidate : result.candidates)
            sk::Log().Info("  " + std::string(sk::StateLabel(candidate.state)) + ": " + PathToUtf8(candidate.root) + " (" +
                           sk::CandidateTitle(candidate) + (candidate.reason.empty() ? "" : "; " + candidate.reason) + ")");
        const bool diagnosed = LogEditionDiagnostics(result);
        const std::vector<const sk::Candidate*> ready = sk::ReadyCandidates(result);
        if (ready.size() == 1) {
            StartImport(*ready.front());
            return;
        }
        if (ready.empty()) {
            std::string text = sk::DescribeNoInstallation(result);
            if (diagnosed) text += "\n" + std::string(kEditionReportAdvice);
            Refuse(RefusalTitle(result), text, search_source_);
            if (diagnosed) {
                failure_reportable_ = true;
                if (bug_report_) bug_report_->ShowRefusal();
            }
            return;
        }
        offered_.clear();
        std::vector<sk::ChooserEntry> entries;
        for (const sk::Candidate& candidate : result.candidates) {
            if (candidate.state == sk::CandidateState::kDemo) continue;
            sk::ChooserEntry entry;
            entry.title = sk::TrMessage(sk::CandidateTitle(candidate));
            if (candidate.check.ok) {
                entry.languages = sk::TrFormat("Text %s, voices %s", sk::Tr(candidate.check.text_language).c_str(),
                                               sk::Tr(candidate.check.voice_language).c_str());
                entry.details = sk::TrFormat("Original v%s, runs as v%s", candidate.check.version_number.c_str(),
                                             candidate.check.prepared_version.c_str());
            }
            entry.path = sk::CandidateLocation(candidate);
            entry.state = candidate.state == sk::CandidateState::kReady ? ReadyNote(candidate) : sk::TrMessage(candidate.reason);
            entry.ready = candidate.state == sk::CandidateState::kReady;
            entries.push_back(std::move(entry));
            offered_.push_back(candidate);
        }
        chooser_.Open(std::move(entries), search_source_);
    }

    void StartImport(const sk::Candidate& candidate) {
        if (task_.running() || play_.starting()) return;
        failure_title_.clear();
        failure_text_.clear();
        const sk::InstallCheck& check = candidate.check;
        reinstalling_ = std::any_of(releases_.begin(), releases_.end(),
                                    [&](const Installed& release) { return release.check.version_id == check.version_id; });
        if (candidate.state != sk::CandidateState::kReady || !check.ok) {
            Refuse("The source cannot be imported", candidate.reason.empty() ? "It is not a supported Stonekeep installation" : candidate.reason);
            return;
        }
        const auto media = candidate.media;
        const std::string source = PathToUtf8(media ? media->original : candidate.root);
        const std::filesystem::path destination = sk::InstallDirFor(check.version_id);
        importing_ = check.version_id;
        phase_ = Phase::kImport;
        const std::filesystem::path root = candidate.root;
        const std::filesystem::path cd_root = candidate.cd_root;
        const std::filesystem::path disc = candidate.disc;
        const std::filesystem::path patch = candidate.patch;
        const bool cd_only = candidate.cd_only;
        const bool started = task_.Start(sk::Tr("Reading game files..."), [root, cd_root, disc, patch, cd_only, media, destination](trg::Task& task) -> std::string {
            sk::ImportOptions options;
            options.media = media;
            options.source = root;
            options.cd_root = cd_root;
            options.disc = disc;
            options.patch = patch;
            options.cd_only = cd_only;
            options.destination = destination;
            options.game_running = [] { return sk::GameRunning(); };
            sk::ImportResult result = sk::ImportGame(
                options,
                [&task](long long done, long long total, const std::string& current) {
                    task.Progress(done, total);
                    task.SetLabel(sk::TrFormat("Copying %s", current.c_str()));
                },
                [&task]() { return task.cancelled(); });
            if (result.cancelled) return "cancelled";
            if (!result.ok) return result.error;
            return {};
        });
        if (started)
            sk::Log().Info("importing " + check.version_name + " (" + check.version_id + ", SK SHA-256 " + check.exe_sha256 +
                           ") from " + source + " into " + PathToUtf8(destination));
        else phase_ = Phase::kNone;
    }

    // Runs every frame so a finished import is picked up whichever page is open.
    void PollInstall() {
        std::string error;
        const trg::Task::State state = task_.Finish(&error);
        if (state == trg::Task::State::kIdle) return;
        const Phase phase = phase_;
        phase_ = Phase::kNone;
        if (phase == Phase::kSearch) {
            if (state == trg::Task::State::kDone && found_) FinishSearch();
            else if (state == trg::Task::State::kCancelled) {
                Notice(sk::Tr("Import cancelled"), sk::Tr("Search cancelled. Nothing was changed."));
                launcher_->SetStatus(sk::Tr("Search cancelled. Nothing was changed."), 6.0);
            } else {
                Refuse("The search failed", error.empty() ? "The source could not be searched" : error, search_source_);
            }
            found_.reset();
            return;
        }
        switch (state) {
        case trg::Task::State::kDone:
            settings_.Set(keys::kGameSource, search_source_);
            settings_.Set(keys::kGameVersion, importing_);
            Recheck();
            sk::Log().Info(std::string("game imported: ") + (installed_.ok ? installed_.version_name : installed_.error));
            launcher_->SetStatus(sk::Tr(installed_.ok ? "Game imported. Ready to play." : "The import failed its check."), 8.0);
            if (!installed_.ok) {
                Refuse("The import failed its check", installed_.error);
            } else if (reinstalling_) {
                Notice(sk::TrFormat("Successfully reinstalled %s", sk::Tr(installed_.version_name).c_str()),
                       sk::Tr("Your saves and settings were kept."));
            } else {
                Notice(sk::TrFormat("Successfully imported %s", sk::Tr(installed_.version_name).c_str()),
                       sk::Tr("It was added to Game version and selected."));
            }
            break;
        case trg::Task::State::kFailed:
            Recheck();
            Refuse("Import failed", error, search_source_);
            sk::Log().Error("import failed: " + error);
            launcher_->SetStatus(sk::TrFormat("Import failed: %s", sk::TrMessage(error).c_str()), 8.0);
            break;
        case trg::Task::State::kCancelled:
            Recheck();
            Notice(sk::Tr("Import cancelled"), sk::Tr("Import cancelled. Nothing was changed."));
            launcher_->SetStatus(sk::Tr("Import cancelled. Nothing was changed."), 6.0);
            break;
        default: break;
        }
    }

    long long ImportBytes() const {
        sk::IniFile manifest;
        if (!manifest.Load(SelectedDir() / "install.ini")) return 0;
        try {
            return std::stoll(manifest.Get("install", "bytes", "0"));
        } catch (...) {
            return 0;
        }
    }

    struct Installed {
        std::filesystem::path dir;
        sk::InstallCheck check;
    };

    sk::IniSettingsStore settings_;
    trg::Task task_;
    sk::InstallCheck installed_;
    std::vector<Installed> releases_;
    int selected_ = -1;
    std::vector<trg::Option> languages_;
    std::string edition_language_ = SK_L10N_ENGLISH;
    enum class Phase { kNone, kSearch, kImport };
    Phase phase_ = Phase::kNone;
    std::shared_ptr<sk::DiscoveryResult> found_;
    std::vector<sk::Candidate> offered_;
    std::string search_source_;
    sk::InstallChooser chooser_;
    sk::FolderBrowser folder_browser_;
    PickerUse picker_use_ = PickerUse::kFolder;
    std::string importing_;
    std::string failure_title_, failure_text_;
    bool failure_reportable_ = false;
    int edition_attempts_ = 0;
    std::string notice_title_, notice_text_;
    bool reinstalling_ = false;
    SDL_Renderer* renderer_ = nullptr;
    trg::Fonts fonts_;
    ImTextureID sponsor_icon_{};
    sk::HeaderArtImage header_art_image_;
    ImTextureID header_art_{};
    int header_art_width_ = 0;
    int header_art_height_ = 0;
    float header_art_aspect_ = sk::kHeaderArtAspect;
    std::map<std::pair<sk::PageId, int>, ImTextureID> page_icons_;
    std::vector<sk_monitor_t> monitors_;
    std::vector<std::string> graphics_cards_;
    std::unique_ptr<trg::Launcher> launcher_;
    std::unique_ptr<sk::BugReportPage> bug_report_;
    std::unique_ptr<sk::SaveEditorPage> save_editor_;
    sk::SystemSummary system_summary_;
    bool system_summary_ready_ = false;
    float display_scale_ = 1.0f;
    std::unique_ptr<trg::update::UpdateController> updater_;
    bool restart_for_update_ = false;
    sk::PlayGate play_;
    double play_started_ = 0.0;
};

} // namespace

namespace sk {

bool UndoingInterruptedUpdate() {
    std::string error;
    if (trg::update::StartInterruptedInstallRecovery(ExecutableDir(), error)) {
        Log().Info("updater: an interrupted update is being undone; the program restarts after it");
        return true;
    }
    if (!error.empty()) Log().Warn("updater: " + error);
    return false;
}

LauncherResult RunLauncher() {
    LauncherResult result;
    SDL_SetAppMetadata(STONEKEEP_PROJECT_NAME, STONEKEEP_VERSION, "stonekeep-recompiled");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        sk::Log().Error(std::string("SDL_Init: ") + SDL_GetError());
        result.failed = true;
        return result;
    }

    const std::vector<sk::Display> displays = sk::ListDisplays();
    const sk::Display* target = displays.empty() ? nullptr : &displays.front();
    int window_width = 1280;
    int window_height = 720;
    if (target) sk::ScaledWindowSize(1280, 720, *target, window_width, window_height);
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, "Stonekeep Recompiled");
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER,
                          target ? SDL_WINDOWPOS_CENTERED_DISPLAY(target->id) : SDL_WINDOWPOS_CENTERED);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER,
                          target ? SDL_WINDOWPOS_CENTERED_DISPLAY(target->id) : SDL_WINDOWPOS_CENTERED);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, window_width);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, window_height);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIDDEN_BOOLEAN, true);
    SDL_Window* window = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    if (!window) {
        sk::Log().Error(std::string("SDL_CreateWindow: ") + SDL_GetError());
        SDL_Quit();
        result.failed = true;
        return result;
    }
    const float display_scale = target ? target->scale : 1.0f;
    SDL_SetWindowMinimumSize(window, sk::ScaledMinimum(900, display_scale, window_width),
                             sk::ScaledMinimum(560, display_scale, window_height));
    sk::Log().Info("window " + std::to_string(window_width) + "x" + std::to_string(window_height) + " at " +
                   std::to_string(display_scale) + "x display scale");
    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    if (!renderer) {
        sk::Log().Error(std::string("SDL_CreateRenderer: ") + SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        result.failed = true;
        return result;
    }
    SDL_SetRenderVSync(renderer, 1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);

    trg::SetTranslator(&TranslateForLauncher);
    LauncherApp app;
    app.Attach(renderer, trg::LoadSystemFonts(trg::layout::kTextBody), display_scale);

    Outcome outcome = Outcome::kRunning;
    bool shown = false;
    while (outcome == Outcome::kRunning) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT) outcome = Outcome::kQuit;
            if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(window))
                outcome = Outcome::kQuit;
            if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_F11 && !event.key.repeat)
                SDL_SetWindowFullscreen(window, (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) == 0);
        }
        if (outcome != Outcome::kRunning) break;

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        const float scale = SDL_GetWindowDisplayScale(window);
        ImGui::GetStyle().FontScaleDpi = scale > 0.0f ? scale : 1.0f;
        ImGui::NewFrame();
        outcome = app.Frame();
        ImGui::Render();
        SDL_SetRenderScale(renderer, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
        const ImVec4 bg = LauncherTheme().bg;
        SDL_SetRenderDrawColorFloat(renderer, bg.x, bg.y, bg.z, 1.0f);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
        if (!shown) {
            SDL_ShowWindow(window);
            shown = true;
        }
    }
    result.play = outcome == Outcome::kPlay;
    if (outcome == Outcome::kQuit) app.SaveUnsavedSettings();
    result.detailed_logging = app.detailed_logging();
    result.game_dir = app.game_dir();

    app.Close();
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return result;
}

} // namespace sk
