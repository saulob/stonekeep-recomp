// The one settings contract of the launcher, the game and its F10 menu: every key of settings.ini, its default and
// its choices, and the migration of the keys earlier builds wrote.
#pragma once

#include <string>
#include <vector>

#include "common/sk_options.h"
#include "core/ini.h"

namespace sk::settings {

using Choice = sk_choice_t;

// "section.name", as the launcher's settings store and the game read them.
inline constexpr char kDisplayMode[] = "display.mode";
inline constexpr char kWindowSize[] = "display.window_size";
inline constexpr char kMonitor[] = "display.monitor";
inline constexpr char kGraphicsCard[] = "display.graphics_card";
inline constexpr char kVSync[] = "display.vsync";
inline constexpr char kPresentation[] = "display.presentation";
inline constexpr char kWindowPlace[] = "display.window";
inline constexpr char kFilter[] = "graphics.filter";
inline constexpr char kIntegerScaling[] = "graphics.integer_scaling";
inline constexpr char kVivid[] = "graphics.vivid";
inline constexpr char kVideoEnhance[] = "graphics.video_enhance";
inline constexpr char kRenderer[] = "graphics.renderer";
inline constexpr char kRenderResolution[] = "graphics.render_resolution";
inline constexpr char kFpsLimit[] = "graphics.fps_limit";
inline constexpr char kMusicSoundFont[] = "music.soundfont";
inline constexpr char kOriginalFm[] = "music.original_fm";
inline constexpr char kFrameCounter[] = "gameplay.frame_counter";
inline constexpr char kFpsInTitle[] = "gameplay.fps_in_title";
inline constexpr char kResolutionInTitle[] = "gameplay.resolution_in_title";
inline constexpr char kSkipDialogue[] = "gameplay.skip_dialogue";
inline constexpr char kVideoSubtitles[] = "gameplay.video_subtitles";
inline constexpr char kLanguage[] = "gameplay.language";
inline constexpr char kInfiniteHealth[] = "gameplay.infinite_health";
inline constexpr char kInfiniteAllyHealth[] = "gameplay.infinite_ally_health";
inline constexpr char kUnlockAllDoors[] = "gameplay.unlock_all_doors";
inline constexpr char kUnarmedDamage[] = "gameplay.unarmed_damage";
inline constexpr char kDamageMultiplier[] = "gameplay.damage_multiplier";
inline constexpr char kNoClip[] = "gameplay.no_clip";
inline constexpr char kShowEnemyHealth[] = "gameplay.show_enemy_health";
inline constexpr char kModernInventory[] = "gameplay.modern_inventory";
inline constexpr char kItemHighlight[] = "gameplay.item_highlight";
inline constexpr char kCompass[] = "gameplay.compass";
inline constexpr char kMinimap[] = "gameplay.minimap";
inline constexpr char kRevealMap[] = "gameplay.reveal_map";
inline constexpr char kWaypoints[] = "gameplay.waypoints";
inline constexpr char kWaypointRoute[] = "gameplay.waypoint_route";
inline constexpr char kObjectiveText[] = "gameplay.objective_text";
inline constexpr char kController[] = "input.controller";
inline constexpr char kCursorSpeed[] = "input.cursor_speed";
inline constexpr char kHighlightKey[] = "input.highlight_key";
inline constexpr char kStickDeadzone[] = "input.stick_deadzone";
inline constexpr char kTriggerThreshold[] = "input.trigger_threshold";
inline constexpr char kDetailedLogging[] = "logging.detailed";
inline constexpr char kGameSource[] = "game.source";
inline constexpr char kGamePath[] = "game.path";
inline constexpr char kGameVersion[] = "game.version";
inline constexpr char kLastExit[] = "session.last_exit";

inline constexpr char kWindowed[] = "windowed";
inline constexpr char kBorderless[] = "borderless";
inline constexpr char kLetterbox[] = "letterbox";
inline constexpr char kStretch[] = "stretch";

static const auto& kDisplayModes = sk_display_modes;
static const auto& kPresentations = sk_presentations;
static const auto& kFilters = sk_filters;
static const auto& kRenderers = sk_renderers;
static const auto& kRenderResolutions = sk_render_resolutions;
static const auto& kFpsLimits = sk_fps_limits;
static const auto& kDamageMultipliers = sk_damage_multipliers;
static const auto& kHighlightKeys = sk_highlight_keys;

inline constexpr char kDefaultDamageMultiplier[] = "1";
inline constexpr char kDefaultHighlightKey[] = "alt";
inline constexpr int kDefaultMonitor = 1;
inline constexpr char kDefaultFilter[] = "nearest";
inline constexpr char kDefaultRenderer[] = "original";
inline constexpr char kDefaultRenderResolution[] = "800x600";
inline constexpr int kDefaultCursorSpeed = 100;
inline constexpr int kCursorSpeedMin = 25;
inline constexpr int kCursorSpeedMax = 300;
inline constexpr int kDefaultStickDeadzone = 24;
inline constexpr int kStickDeadzoneMin = 5;
inline constexpr int kStickDeadzoneMax = 60;
inline constexpr int kDefaultTriggerThreshold = 30;
inline constexpr int kTriggerThresholdMin = 5;
inline constexpr int kTriggerThresholdMax = 90;

// The index of `key` in `choices`, else of `fallback`, else 0.
template <size_t N>
int ChoiceIndex(const Choice (&choices)[N], const std::string& key, const char* fallback) {
    for (size_t i = 0; i < N; ++i)
        if (key == choices[i].key) return static_cast<int>(i);
    for (size_t i = 0; i < N; ++i)
        if (std::string(fallback) == choices[i].key) return static_cast<int>(i);
    return 0;
}

// The frames per second a Frame rate limit key asks for: 0 for none, -1 for the monitor's refresh rate.
int FpsLimitValue(const std::string& key);

// Earlier builds' keys (display.fullscreen, display.scale, display.output_size, display.fps_overlay, the [audio] and
// [sound] mute and volumes, input.mouse_sensitivity, the presenter's own display.controller and display.gdi) moved to this contract, the audio
// ones dropped so an old mute can never silence the game. Returns the lines to log; empty when nothing changed.
std::vector<std::string> Migrate(IniFile& ini);

// Every key back to its default, the imported releases, the selected one and the window place kept.
void ResetToDefaults(IniFile& ini);

} // namespace sk::settings
