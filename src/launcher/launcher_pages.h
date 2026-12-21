// The launcher's pages as rows that need nothing but the settings and what the window found (Trespasser's pages,
// kept apart from the window as Catherine Full Body's launcher_pages, so the headless tests draw the same rows).
#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "common/sk_display.h"
#include "common/sk_monitors.h"
#include "trg/launcher.h"
#include "updater/update_ui.h"

namespace sk {

inline constexpr char kPortRepository[] = "github.com/saulob/stonekeep-recomp";
inline constexpr char kAuthorUrl[] = "https://github.com/saulob";
inline constexpr char kSponsorUrl[] = "https://github.com/sponsors/saulob";
inline constexpr char kSponsorLabel[] = "Sponsor on GitHub";
inline constexpr char kFooterNote[] = "Play applies the changes. Save keeps them without starting.";
inline constexpr char kFooterHints[] = "Enter  Play     Alt+F4  Quit     Ctrl+S  Save";

struct PlayPageView {
    bool ready = false;
    bool running = false;               // the game is open already
    std::string title, detail;
    std::string source;                 // the file or folder the last import read
    std::string failure_title, failure_text;
    bool failure_reportable = false;
    std::string notice_title, notice_text;  // the last import's outcome when it changed nothing wrong: imported, reinstalled, cancelled
    std::vector<std::string> crash_lines;  // the previous session's exit, title first
    trg::Task* install = nullptr;
    std::vector<std::string> releases;     // every imported release; a choice when more than one
    int selected_release = -1;
    std::function<void(int)> choose_release;
};

enum class InstallSource { kFile, kFolder };

struct PlayPageActions {
    std::function<void(InstallSource source)> import;
    std::function<void()> open_logs;
    std::function<void()> report;
};

void PlayRows(trg::Ui& ui, const PlayPageView& view, const PlayPageActions& actions);

struct DisplayPageView {
    std::vector<sk_monitor_t> monitors;
    std::vector<std::string> graphics_cards;  // the usable adapters' labels
};

void DisplayRows(trg::Ui& ui, const DisplayPageView& view);
void GraphicsRows(trg::Ui& ui);
struct GameplayPageView {
    std::vector<trg::Option> languages;  // Original, then each embedded language: sk_l10n code and native name
    std::string language;                // the choice until another is made: Original
};

void GameplayRows(trg::Ui& ui, const GameplayPageView& view);
void CheatsRows(trg::Ui& ui);

struct ControlsPageView {
    std::vector<std::string> controllers;
};

void ControlsRows(trg::Ui& ui, const ControlsPageView& view);

// The About page's shortcuts open the folders the game and the launcher use, resolved once (core/paths.h).
struct AboutPageView {
    std::string description;
    std::filesystem::path game_folder;    // the selected edition's prepared files; empty: not installed
    std::filesystem::path user_folder;    // saves, the game's CONFIG and the settings file
    std::filesystem::path logs_folder;
    std::filesystem::path settings_file;
    std::vector<std::pair<std::string, std::string>> facts;
    std::string libraries;
    std::optional<trg::update::UpdateSnapshot> update;
};

// What the Updates row says and which action its button asks for.
struct UpdateRow {
    std::string status;
    const char* button = nullptr;
    trg::update::UpdateUiAction action = trg::update::UpdateUiAction::kNone;
};
UpdateRow DescribeUpdate(const trg::update::UpdateSnapshot& update);

struct AboutPageActions {
    std::function<void(const std::filesystem::path&)> open_folder;
    std::function<void(const std::filesystem::path&)> show_file;
    std::function<void()> reset_settings;
    std::function<void(trg::update::UpdateUiAction)> update;
};

void AboutRows(trg::Ui& ui, const AboutPageView& view, const AboutPageActions& actions);
// The About page of this installation: the prepared game, the user folder, the logs folder and the settings file.
AboutPageView StonekeepAboutView(bool installed, const std::filesystem::path& game_dir, const std::string& edition,
                                 const std::string& game_version, const std::string& text_language,
                                 const std::string& voice_language, const std::string& libraries);

std::string WindowSizeLabel(const sk_window_size_t& size);
bool WindowSizeFits(const sk_window_size_t& size, const sk_monitor_t& monitor);
std::string MonitorLabel(int monitor, const std::vector<sk_monitor_t>& monitors);
// "None connected..." or the connected controllers' names, in order.
std::string ControllersText(const std::vector<std::string>& names);
// The Graphics card setting: the saved label when it is still there, else the first usable card.
std::string GraphicsCardToShow(const std::vector<std::string>& cards, const std::string& saved);

} // namespace sk
