#include <algorithm>
#include <array>
#include <atomic>
#include <bitset>
#include <cctype>
#include <set>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#else
#include <pthread.h>
#include <time.h>
// The F10 menu's and the map's keys are Windows virtual keys on every system (present_sdl.c maps SDL's to them).
enum : unsigned { VK_RETURN = 0x0D, VK_ESCAPE = 0x1B, VK_LEFT = 0x25, VK_UP = 0x26, VK_RIGHT = 0x27, VK_DOWN = 0x28 };
#endif

#include "common/sk_display.h"
#include "common/sk_l10n.h"
#include "common/sk_options.h"
#include "core/game_config.h"
#include "core/game_text.h"
#include "core/game_version.h"
#include "core/german_text.h"
#include "core/ini.h"
#include "core/instance.h"
#include "core/log.h"
#include "core/log_c.h"
#include "core/paths.h"
#include "core/save_guard.h"
#include "core/storage_diagnostics.h"
#include "core/save_vfs.h"
#include "core/settings.h"
#include "core/text_language.h"
#include "core/ui_text.h"
#include "core/version.h"
#include "core/video_text.h"
#include "launcher/launcher_entry.h"
extern "C" {
#include "audio/sk_mixer.h"
#include "audio/sk_opl.h"
#include "audio/sk_speech.h"
#include "audio/sk_synth.h"
}
#include "compass_policy.h"
#include "crash_guard.h"
#include "dos32.h"
#include "fps_counter.h"
#include "menu_hd.h"
#include "menu_state.h"
#include "gfx_scene.h"
#include "sk_audio_diag.h"
#include "gfx_trace.h"
#include "gamepad.h"
#include "dialogue_skip.h"
#include "door_policy.h"
#include "door_unlock.h"
#include "hmi_host.h"
#include "damage_multiplier.h"
#include "enemy_health.h"
#include "exit_text.h"
#include "movie_clock.h"
#include "noclip.h"
#include "noclip_policy.h"
#include "infinite_health.h"
#include "inventory.h"
#include "inventory_hook.h"
#include "journal_state.h"
#include "item_picture.h"
#include "host_calls.h"
#include "midi_out.h"
#include "navigation.h"
#include "objective_policy.h"
#include "objectives.h"
#include "overlay_panel.h"
#include "present/present.h"
#include "present/present_scene.h"
#include "route.h"
#include "settings_menu.h"
#include "sk_audio.h"
#include "sk_levels.h"
#include "sos_host.h"
#include "sprite_code.h"
#include "waypoint.h"

extern "C" {
extern const uint32_t recomp_image_base;
extern const uint32_t recomp_image_size;
extern const uint32_t recomp_image_stack;
extern const uint32_t recomp_entry_va;
extern const uint8_t recomp_image[];
}

void SwitchMusic();

namespace {

namespace keys = sk::settings;

constexpr int kMaxWidth = 2048;
constexpr int kMaxHeight = 2048;

std::atomic<int> g_game_exit{-1};
bool g_headless_session = false;
sk::IniFile g_settings;
std::filesystem::path g_settings_path;
std::string g_game_dir;
sk::SaveRoots g_save_roots; // where the player's files of the running edition are kept (save_vfs.h)
std::string g_edition, g_original_build, g_layout_summary;
dos32_config g_config{};
uint32_t g_screen[kMaxWidth * kMaxHeight];
uint32_t g_pixels[kMaxWidth * kMaxHeight];
menu_hd::Pages g_menu_pages;
menu_picture g_game_menu;
dialogue_picture g_dialogue;
uint32_t g_caption_chars[256];
uint32_t g_video[SK_MOVIE_SRC_W * SK_MOVIE_SRC_H];
sk_frame_view_t g_view{0, 0, 320, 200, 4, 3};
int g_last_width = 0;
int g_last_height = 0;
bool g_logged_frames = false;
bool g_detailed_log = true;
int g_movie_inputs = 0;      // presses the game was given during the current movie, logged up to kMovieInputsLogged
int g_mouse_buttons = 0;
int g_logged_synthetic = 0;
int g_logged_underruns = 0;
double g_next_health_log = 0.0;
constexpr int kMovieInputsLogged = 8;

// Presentation state: the window thread's alone once present_run starts.
fps_counter_t g_fps{};
int64_t g_qpc_hz = 0;
int g_frame_counter = 0;
std::atomic<bool> g_video_subtitles{true};
std::atomic<bool> g_original_fm{true};
std::atomic<bool> g_modern_inventory{true};
std::atomic<bool> g_item_highlight{false};
std::atomic<int> g_highlight_key{0}; // index of sk_highlight_keys
bool g_fps_title = false, g_resolution_title = false;
int g_effective_width = 0, g_effective_height = 0;
double g_last_tick = 0.0;
sm_state_t g_menu{};
float g_pointer_x = 0.0f, g_pointer_y = 0.0f;
int g_pointer = 0;
sk_pad_config_t g_pad_config{};
sk_pad_state_t g_pad{};
unsigned g_pad_menu_buttons = 0;
unsigned g_pad_held_from_menu = 0; // buttons that closed the menu: not the game's until let go
unsigned g_gdi_menu_note_until = 0;
nav_snapshot_t g_nav_view; // the presenter thread's copy
wp_state_t g_waypoint;
wp_map_t g_map{};
bool g_map_allowed = false; // the last overlay frame was dungeon gameplay
double g_route_seconds = 0.0, g_route_worst = 0.0;
ob_lang_t g_ob_lang = OB_LANG_EN;
std::string g_edition_language = SK_L10N_ENGLISH;  // the release's own text
std::string g_text_language = SK_L10N_ENGLISH;     // the text this session shows
sk::VirtualFileTable g_text_files;                 // the files the game reads in another language
std::string g_composed_book;                       // its BOOKINT.ENC, when the text language composed one
ob_view_t g_ob_view{};    // the presenter thread's copy
ob_aim_t g_ob_aim{};      // where the current objective leads on this floor
const ob_goal_t& g_ob_goal = g_ob_aim.goal;
uint32_t g_ob_notice_seen = 0;
uint32_t g_ob_notice_from = 0;

#ifdef _WIN32
int64_t QpcNow() {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return now.QuadPart;
}

int64_t QpcFrequency() {
    LARGE_INTEGER hz;
    QueryPerformanceFrequency(&hz);
    return hz.QuadPart;
}

uint32_t TickMs() { return GetTickCount(); }
#else
int64_t QpcNow() {
    timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return static_cast<int64_t>(now.tv_sec) * 1000000000 + now.tv_nsec;
}

int64_t QpcFrequency() { return 1000000000; }

uint32_t TickMs() { return static_cast<uint32_t>(QpcNow() / 1000000); }
#endif

double NowSeconds() {
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double>(clock::now().time_since_epoch()).count();
}

std::string FormatResolution(int w, int h) { return std::to_string(w) + "x" + std::to_string(h); }

std::string Setting(const char* key, const std::string& fallback = {}) {
    const std::string text(key);
    const size_t dot = text.find('.');
    return g_settings.Get(text.substr(0, dot), text.substr(dot + 1), fallback);
}

int SettingInt(const char* key, int fallback) {
    const std::string text(key);
    const size_t dot = text.find('.');
    return g_settings.GetInt(text.substr(0, dot), text.substr(dot + 1), fallback);
}

bool SettingBool(const char* key, bool fallback) {
    const std::string text(key);
    const size_t dot = text.find('.');
    return g_settings.GetBool(text.substr(0, dot), text.substr(dot + 1), fallback);
}

void SetSetting(const char* key, const std::string& value) {
    const std::string text(key);
    const size_t dot = text.find('.');
    g_settings.Set(text.substr(0, dot), text.substr(dot + 1), value);
}

void SaveSettings() {
    std::string error;
    if (!g_settings.Save(g_settings_path, &error)) sk::ReportStorageFailure("settings were not saved", error);
}

// ---- the text language (core/text_language.h)

void* TextFileOpen(const char* path, uint64_t* size) { return g_text_files.Open(path, size); }

long TextFileRead(void* file, uint64_t offset, void* buf, uint32_t n) {
    return sk::VirtualFileTable::Read(static_cast<sk::VirtualFileTable::Handle*>(file), offset, buf, n);
}

void TextFileClose(void* file) { sk::VirtualFileTable::Close(static_cast<sk::VirtualFileTable::Handle*>(file)); }

int TextFileSize(const char* path, uint64_t* size) { return g_text_files.Size(path, size); }

int TextFileList(const char* dir, unsigned index, char name[16], uint64_t* size) {
    std::string listed;
    if (!g_text_files.List(dir, index, &listed, size) || listed.size() > 12) return 0;
    std::memcpy(name, listed.c_str(), listed.size() + 1);
    return 1;
}

const dos32_virtual_files kTextFiles = {TextFileOpen, TextFileRead, TextFileClose, TextFileSize, TextFileList};

const char* LanguageName(const std::string& code) {
    const sk_l10n_language_t* language = sk_l10n_language(code.c_str());
    return language ? language->name : code.c_str();
}

// The book script, book fonts and sprites of a language, composed from the release's own GROUP24 resources; the game finds
// them as loose PATCH files.
bool ComposeGameText(const std::filesystem::path& game_dir, const std::string& language,
                     std::map<std::string, std::string>* files, sk::GameTextResult* result, std::string* error) {
    sk::EmbeddedGameText text;
    std::map<std::string, std::string> installed;
    std::vector<std::string> names = {sk::kBookResource};
    for (const char* name : sk::kFontResources) names.push_back(name);
    for (const char* name : sk::kSpriteResources) names.push_back(name);
    const std::filesystem::path group = sk::ResolveNoCase(game_dir, "CD/DATA/GROUP24");
    if (!sk::LoadEmbeddedGameText(language, &text, error)) return false;
    for (const std::string& name : names)
        if (!sk::ReadGroupResource(group, name, &installed[name], nullptr, error)) return false;
    return sk::ComposeGameFiles(language, text, installed, files, result, error);
}

void AddPatchFiles(const std::filesystem::path& game_dir, std::map<std::string, std::string>* contents, sk::VirtualFileTable* files) {
    for (auto& [resource, bytes] : *contents) {
        sk::ComposedFile loose;
        loose.AddBytes(std::move(bytes));
        files->Add(sk::PathToUtf8(game_dir / "PATCH" / resource), std::move(loose));
    }
}

// The German release's own book text as the 1.2 code can draw it, in place of the files on disk, which stay as they are.
void ServeCorrectedGermanText(const std::filesystem::path& game_dir) {
    std::map<std::string, std::string> contents;
    sk::GermanTextResult result;
    std::string error;
    if (!sk::ReadCorrectedGermanText(game_dir, &contents, &result, &error)) {
        sk::Log().Warn("text: the German book text is not corrected (" + error + "); the installed files are used as they are");
        return;
    }
    sk::VirtualFileTable files;
    AddPatchFiles(game_dir, &contents, &files);
    g_text_files = std::move(files);
    dos32_virtual = &kTextFiles;
    sk::Log().Info("text: German book text corrected, " + std::to_string(result.records) + " records, " +
                   std::to_string(result.characters) + " characters, " + std::to_string(result.words) + " words");
}

// The text and caption font of the chosen language, given to the game in place of the release's own: the files on disk
// stay as they are, and the voices, the lip-sync and the videos remain the release's. Every piece is checked before
// anything is changed, so a failure leaves the release's own text.
bool ComposeTextFiles(const std::filesystem::path& game_dir, const std::string& language) {
    sk::EmbeddedText text;
    sk::VoicesFile voices;
    sk::VoicesTextResult result;
    sk::VirtualFileTable files;
    std::string font, installed_font, error;
    const std::filesystem::path voices_path = sk::ResolveNoCase(game_dir, "CD/DATA/VOICES");
    sk::ComposedFile composed;
    bool ok = sk::LoadEmbeddedText(language, &text, &error) && sk::ReadVoices(voices_path, &voices, &error) &&
              sk::ComposeVoices(voices_path, voices, text.pack, &composed, &result, &error) &&
              sk::ReadGroupResource(sk::ResolveNoCase(game_dir, "CD/DATA/GROUP24"), "CCFONT.SCX", &installed_font, nullptr, &error) &&
              sk::ApplyGlyphCells(installed_font, text.glyphs, &font, &error);
    if (ok) files.Add(sk::PathToUtf8(voices_path), std::move(composed));
    sk::GameTextResult game_result;
    std::map<std::string, std::string> game_files;
    if (ok && sk::HasEmbeddedGameText(language)) ok = ComposeGameText(game_dir, language, &game_files, &game_result, &error);
    const size_t game_file_count = game_files.size();
    const auto book = game_files.find(sk::kBookResource);
    std::string composed_book = book != game_files.end() ? book->second : std::string();
    sk::GermanTextResult german;
    if (ok && language == "de" && game_file_count) ok = sk::CorrectGermanFiles(&game_files, &german, &error);
    AddPatchFiles(game_dir, &game_files, &files);
    for (const char* relative : {"DATA/GROUP24", "CD/DATA/GROUP24"}) {
        const std::filesystem::path group = sk::ResolveNoCase(game_dir, relative);
        std::error_code ec;
        if (!ok || !std::filesystem::is_regular_file(group, ec)) continue;
        sk::ComposedFile with_font;
        ok = sk::ComposeFont(group, installed_font, font, &with_font, &error);
        if (ok) files.Add(sk::PathToUtf8(group), std::move(with_font));
    }
    if (!ok) {
        sk::Log().Error("text: the " + std::string(LanguageName(language)) + " text cannot be used (" + error + "); the release's own text stays");
        return false;
    }
    sk::Log().Info("text: " + std::string(LanguageName(language)) + ", " + std::to_string(result.replaced) + " of " +
                   std::to_string(voices.entries.size()) + " dialogue entries; original audio retained");
    if (game_file_count)
        sk::Log().Info("text: " + std::to_string(game_result.replaced) + " book records (" + std::to_string(game_result.kept) +
                       " keep the release's text), " + std::to_string(game_file_count) + " PATCH files");
    if (result.kept) sk::Log().Warn("text: " + std::to_string(result.kept) + " entries keep the release's own text");
    for (const std::string& name : result.unencodable) sk::Log().Warn("text: entry " + name + " holds a character its font lacks");
    g_text_files = std::move(files);
    g_composed_book = std::move(composed_book);
    dos32_virtual = &kTextFiles;
    g_save_roots.voices_index = "voiceshd." + language;
    return true;
}

// The farewell the executable writes goes to the console in its code page; its message boxes draw with the caption font of
// the text language.
size_t ConsoleText(const char* english, char* out, size_t capacity) {
    const std::string text = sk::GameMessage(g_text_language, english);
    if (text == english) return 0;
#ifdef _WIN32
    const int wide_size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.c_str(), -1, nullptr, 0);
    if (wide_size <= 0) return 0;
    std::wstring wide(static_cast<size_t>(wide_size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, wide.data(), wide_size);
    const UINT page = GetConsoleOutputCP() ? GetConsoleOutputCP() : GetOEMCP();
    const int bytes = WideCharToMultiByte(page, 0, wide.c_str(), -1, out, static_cast<int>(capacity), nullptr, nullptr);
    return bytes > 1 ? static_cast<size_t>(bytes - 1) : 0;
#else
    if (text.size() >= capacity) return 0;
    std::memcpy(out, text.c_str(), text.size() + 1);
    return text.size();
#endif
}

size_t DialogText(const char* english, char* out, size_t capacity) {
    bool found = false;
    const std::string text = sk::GameMessage(g_text_language, english, &found);
    if (!found) return 0;
    const size_t n = sk_l10n_from_utf8(g_text_language.c_str(), text.c_str(), out, capacity);
    return n == static_cast<size_t>(-1) ? 0 : n;
}

void SetUpTextLanguage(const sk::InstallCheck& check, const std::filesystem::path& game_dir) {
    g_edition_language = sk::EditionLanguage(check.version_id);
    const std::string chosen = Setting(keys::kLanguage);
    g_text_language = sk::ResolveLanguage(chosen, g_edition_language);
    if (!chosen.empty() && chosen != sk::kOriginalLanguage && !sk::HasEmbeddedText(chosen))
        sk::Log().Warn("text: " + chosen + " is not available; the release's own text is shown");
    if (g_text_language != g_edition_language && !ComposeTextFiles(game_dir, g_text_language)) g_text_language = g_edition_language;
    if (g_text_language == g_edition_language) {
        sk::Log().Info(std::string("text: ") + LanguageName(g_text_language) + ", the release's own");
        if (g_text_language == "de") ServeCorrectedGermanText(game_dir);
    }
    std::string book, error;
    std::vector<sk::BookRecord> records;
    if (sk::EmbeddedTranslation(g_text_language + ".book.txt", &book) && sk::ParseBookPack(book, &records, &error)) {
        if (g_text_language == "de") sk::CorrectGermanWords(&records);
        g_menu_pages = menu_hd::layouts(records);
    }
    if (g_menu_pages.empty()) sk::Log().Warn("video: no vector menu labels for " + g_text_language + " " + error);
    for (int i = 0; i < 256; ++i)
        g_caption_chars[i] = sk_l10n_decode(g_text_language.c_str(), static_cast<unsigned char>(i));
}

bool WriteBmp(const std::filesystem::path& path, const uint32_t* pixels, int width, int height) {
    int row = (width * 3 + 3) & ~3;
    int size = 54 + row * height;
    unsigned char header[54] = {'B', 'M'};
    *reinterpret_cast<uint32_t*>(&header[2]) = static_cast<uint32_t>(size);
    *reinterpret_cast<uint32_t*>(&header[10]) = 54;
    *reinterpret_cast<uint32_t*>(&header[14]) = 40;
    *reinterpret_cast<int32_t*>(&header[18]) = width;
    *reinterpret_cast<int32_t*>(&header[22]) = height;
    *reinterpret_cast<uint16_t*>(&header[26]) = 1;
    *reinterpret_cast<uint16_t*>(&header[28]) = 24;
    *reinterpret_cast<uint32_t*>(&header[34]) = static_cast<uint32_t>(row * height);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) return false;
    file.write(reinterpret_cast<const char*>(header), 54);
    std::vector<unsigned char> line(static_cast<size_t>(row));
    for (int y = height - 1; y >= 0; --y) {
        std::fill(line.begin(), line.end(), 0);
        for (int x = 0; x < width; ++x) {
            uint32_t c = pixels[y * width + x];
            line[x * 3 + 0] = static_cast<unsigned char>(c & 255);
            line[x * 3 + 1] = static_cast<unsigned char>((c >> 8) & 255);
            line[x * 3 + 2] = static_cast<unsigned char>((c >> 16) & 255);
        }
        file.write(reinterpret_cast<const char*>(line.data()), row);
    }
    return true;
}

std::filesystem::path g_capture_dir;
int g_capture_every = 1;
int g_capture_ticks = 0;
int g_capture_index = 0;
std::vector<uint32_t> g_capture_pixels(static_cast<size_t>(kMaxWidth) * kMaxHeight);

std::filesystem::path g_scene_dir;
int g_scene_every = 140;
int g_scene_count = 6;

const present_scene_input* SceneFor(int w, int h, dialogue_picture* dialogue = nullptr);
void LogSceneSummary();

// The Enhanced renderer's picture of the running game, on a WARP device with no window, next to the framebuffer it
// replaces: what the headless runs check the live recorder with.
void SaveSceneOnRetrace() {
    static present_scene_t* scene = nullptr;
    static bool failed = false;
    static int ticks = 0, saved = 0;
    if (g_scene_dir.empty() || failed) return;
    const present_scene_input* shown = SceneFor(GS_W, GS_H);
    if (!shown || saved >= g_scene_count || ++ticks < g_scene_every) return;
    ticks = 0;
    if (!scene) scene = present_scene_create_headless();
    if (!scene) {
        failed = true;
        sk::Log().Error(std::string("scene: ") + present_scene_error());
        return;
    }
    const present_scene_size& size = present_scene_sizes[g_present.render_size];
    present_scene_input input = *shown;
    input.width = size.width;
    input.height = size.height;
    std::vector<uint32_t> composed(static_cast<size_t>(size.width) * size.height), original(GS_PIXELS);
    if (!present_scene_render(scene, &input) || !present_scene_readback(scene, composed.data())) {
        failed = true;
        sk::Log().Error(std::string("scene: ") + present_scene_error());
        return;
    }
    for (int i = 0; i < GS_PIXELS; ++i) original[i] = input.palette[input.frame->presented[i]];
    char name[96];
    std::snprintf(name, sizeof name, "scene_%02d_original_320x200.bmp", saved);
    WriteBmp(g_scene_dir / name, original.data(), GS_W, GS_H);
    std::snprintf(name, sizeof name, "scene_%02d_enhanced_%dx%d.bmp", saved, size.width, size.height);
    WriteBmp(g_scene_dir / name, composed.data(), size.width, size.height);
    const gs_stats stats = gs_get_stats();
    sk::Log().Info("scene: saved " + std::string(name) + " from " + std::to_string(input.frame->count) + " sprites; " +
                   std::to_string(stats.blits) + " blits followed, " + std::to_string(stats.untracked_frames) + " of " +
                   std::to_string(stats.frames) + " frames untracked, " + std::to_string(stats.textures_decoded) +
                   " textures decoded, " + std::to_string(stats.textures_reused) + " reused");
    ++saved;
}

std::atomic<bool> g_scene_capture_requested{false};

// The Enhanced picture of the newest published frame, with the cursor as the GPU draws it, on a WARP device of its own at the
// size and filter the player has set: the same compositor the window uses.
bool SaveEnhancedCapture(const std::filesystem::path& path, const uint32_t* palette, const uint8_t* shown) {
    static present_scene_t* scene = nullptr;
    if (!scene) scene = present_scene_create_headless();
    if (!scene) return false;
    static gs_frame frame;
    static gs_overlay overlay;
    if (!gs_acquire(&frame, 0)) return false;
    const bool cursor = gs_overlay_acquire(&overlay) != 0;
    const present_scene_size& size = present_scene_sizes[g_present.render_size];
    present_scene_input input = {&frame, palette, size.width, size.height, g_present.filter == PRESENT_SHARP ? SCENE_QUALITY_SHARP : g_present.filter == PRESENT_BILINEAR ? SCENE_QUALITY_BILINEAR : SCENE_QUALITY_NEAREST, shown,
                                 cursor ? &overlay : nullptr, nullptr};
    std::vector<uint32_t> composed(static_cast<size_t>(size.width) * size.height);
    const bool ok = present_scene_render(scene, &input) && present_scene_readback(scene, composed.data());
    if (ok) WriteBmp(path, composed.data(), size.width, size.height);
    if (cursor) gs_overlay_release(&overlay);
    gs_release(&frame);
    return ok;
}

// Alt+F8: the next three retraces of the sprite blits, the guest memory they read and the screen as the game shows it, in a
// folder of their own inside the session's (logs/stonekeep_NNN/scene_capture_N), so a capture keeps its session and a
// later session never overwrites it; stonekeep_scene_evidence turns it into the Original and Enhanced pictures.
void ArmSceneCapture() {
    static uint8_t shown[GS_PIXELS];
    uint32_t palette[256];
    if (!dos32_frame_indexed(shown, GS_W, GS_H, palette)) {
        sk::Log().Info("capture: the screen is not a 320x200 picture, nothing captured");
        return;
    }
    const std::filesystem::path folder = sk::Log().NewCaptureDir();
    if (folder.empty()) {
        sk::Log().Warn("capture: the session's capture folder cannot be created");
        return;
    }
    std::vector<uint32_t> rgb(GS_PIXELS);
    std::vector<uint8_t> triples(256 * 3);
    for (int i = 0; i < 256; ++i) {
        triples[static_cast<size_t>(i) * 3] = static_cast<uint8_t>(palette[i] >> 16);
        triples[static_cast<size_t>(i) * 3 + 1] = static_cast<uint8_t>(palette[i] >> 8);
        triples[static_cast<size_t>(i) * 3 + 2] = static_cast<uint8_t>(palette[i]);
    }
    for (int i = 0; i < GS_PIXELS; ++i) rgb[static_cast<size_t>(i)] = palette[shown[i]];
    std::ofstream(folder / "palette.bin", std::ios::binary).write(reinterpret_cast<const char*>(triples.data()), static_cast<std::streamsize>(triples.size()));
    WriteBmp(folder / "original.bmp", rgb.data(), GS_W, GS_H);
    const std::string scene_file = (folder / "scene.bin").string();
    const bool scene_saved = gs_write_scene(scene_file.c_str(), shown) != 0;
    const bool enhanced_saved = scene_saved && SaveEnhancedCapture(folder / "enhanced.bmp", palette, shown);
    const std::string blits = (folder / "blits.bin").string(), memory = (folder / "memory.bin").string();
    gfx_capture_start(blits.c_str(), memory.c_str(), 1, 3);
    sk::Log().Info("capture: armed in " + folder.string() + " (blits.bin, memory.bin, palette.bin, original.bmp" +
                   (scene_saved ? ", scene.bin" : "") + (enhanced_saved ? ", enhanced.bmp" : "") + ")");
}

nav_source_t g_nav_source; // the guest thread's
std::mutex g_enemy_lock;
eh_view_t g_enemy_view; // read by the guest thread at a retrace, copied by the presenter
std::mutex g_highlight_lock;
ih_view_t g_highlight_view{}; // Item Highlight's floor items, the same way
ih_map_t g_highlight_map{};   // and the cells of the floor items the party has seen
ih_seen_t g_items_seen;       // the guest thread's
std::atomic<bool> g_highlight_read{false}; // the presenter wants them

// dos32's flat guest memory (DOS32_MEM, 64 MB) below its host vectors; the first page is never the game's.
constexpr uint32_t kGuestFirst = 0x1000, kGuestEnd = 0x04000000u - 0x10000u;

const uint8_t* GuestBytes(void*, uint32_t va, uint32_t size) {
    if (va < kGuestFirst || size == 0 || static_cast<uint64_t>(va) + size > kGuestEnd) return nullptr;
    return dos32_mem(va);
}

void LogNavigationMap(const nav_snapshot_t& s) {
    int open = 0, visited = 0;
    for (int i = 0; i < s.width * s.height; ++i) {
        open += nav_cell_open(s.cells[i]);
        visited += (s.cells[i].flags & NAV_CELL_VISITED) && !(s.cells[i].flags & NAV_CELL_VOID);
    }
    sk::Log().Info("navigation: level " + std::to_string(s.level) + (s.rewritten ? " grid rewritten in place, " : " loaded, ") +
                   std::to_string(s.width) + "x" + std::to_string(s.height) + " cells, " + std::to_string(visited) + " of " +
                   std::to_string(open) + " open cells visited");
}

ob_source_t g_ob_source; // the guest thread's

int SavedFloorExists(void*, const char* name) {
    std::error_code error;
    return std::filesystem::is_regular_file(g_save_roots.session_dir / "savegame" / name, error) ? 1 : 0;
}

uint32_t ReadSavedFloor(void*, const char* name, uint8_t* out, uint32_t capacity) {
    std::ifstream file(g_save_roots.session_dir / "savegame" / name, std::ios::binary);
    file.read(reinterpret_cast<char*>(out), capacity);
    const auto count = static_cast<uint32_t>(file.gcount());
    return count == capacity && file.peek() != std::char_traits<char>::eof() ? 0 : count;
}

bool ReadMmsFromGroup(int group, const std::string& name, std::array<uint8_t, 7>& header) {
    char path[24];
    std::snprintf(path, sizeof path, "CD/DATA/GROUP%02d", group);
    std::ifstream file(sk::ResolveNoCase(g_save_roots.game, path), std::ios::binary | std::ios::ate);
    const std::streamoff end = file.tellg();
    if (end < 2) return false;
    file.seekg(0);
    uint8_t count_bytes[2];
    if (!file.read(reinterpret_cast<char*>(count_bytes), sizeof count_bytes)) return false;
    const uint32_t count = count_bytes[0] | (uint32_t{count_bytes[1]} << 8);
    const uint32_t data_start = 2 + count * 22;
    if (end < data_start) return false;
    uint8_t entry[22];
    uint32_t offset = 0, next = 0;
    std::vector<uint32_t> offsets;
    offsets.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        if (!file.read(reinterpret_cast<char*>(entry), sizeof entry)) return false;
        const uint32_t at = entry[14] | (uint32_t{entry[15]} << 8) | (uint32_t{entry[16]} << 16) | (uint32_t{entry[17]} << 24);
        if (at < data_start || at > end) return false;
        offsets.push_back(at);
        if (name.size() < 13 && entry[name.size()] == 0 && !std::memcmp(entry, name.data(), name.size())) offset = at;
    }
    if (!offset) return false;
    for (uint32_t at : offsets)
        if (at > offset && (!next || at < next)) next = at;
    if (static_cast<std::streamoff>(offset) + static_cast<std::streamoff>(header.size()) >
        (next ? static_cast<std::streamoff>(next) : end)) return false;
    file.seekg(offset);
    return static_cast<bool>(file.read(reinterpret_cast<char*>(header.data()), header.size()));
}

int ReadCreatureMms(void*, int level, const char* resource, uint8_t header[7]) {
    static std::unordered_map<std::string, std::array<uint8_t, 7>> headers;
    std::string name(resource);
    for (char& c : name)
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    const auto key = std::to_string(level) + '/' + name;
    auto found = headers.find(key);
    if (found == headers.end()) {
        std::array<uint8_t, 7> data{};
        bool read = ReadMmsFromGroup(level, name, data) || ReadMmsFromGroup(24, name, data);
        for (int group = 1; group < 24 && !read; ++group)
            if (group != level) read = ReadMmsFromGroup(group, name, data);
        if (!read) return 0;
        found = headers.emplace(key, data).first;
    }
    std::copy(found->second.begin(), found->second.end(), header);
    return 1;
}

std::string DescribeTest(const ob_test_t& t) {
    std::string text;
    switch (t.kind) {
    case OB_TEST_VISITED:
        return "floor " + std::to_string(t.value[0]) + (t.value[1] ? " or " + std::to_string(t.value[1]) : std::string()) + " reached";
    case OB_TEST_HAS_ANY:
    case OB_TEST_HAS_ALL: text = t.kind == OB_TEST_HAS_ANY ? "party holds any of type" : "party holds every type"; break;
    default: return "never";
    }
    for (int k = 0; k < OB_TYPES_PER_TEST && t.value[k]; ++k) text += " " + std::to_string(t.value[k]);
    return text;
}

void LogObjective(ob_why_t why) {
    static const char* const kWhy[] = {"start", "progress", "floor change", "load or new game"};
    static const char* const kEvidence[] = {"proven", "partial", "unknown"};
    const ob_tracker_t& t = g_ob_source.track;
    const ob_objective_t* o = ob_at(t.current);
    std::string line = "objectives: " + std::string(kWhy[why]) + " on level " + std::to_string(g_ob_source.level) + ", " +
                       std::to_string(std::bitset<64>(t.done).count()) + " done; ";
    if (!o) {
        sk::Log().Info(line + "no further objective known");
        return;
    }
    line += "current " + std::string(o->id) + " (\"" + ob_title(t.current, OB_LANG_EN) + "\", " + kEvidence[o->evidence] +
            "), done when " + DescribeTest(o->done[0]);
    if (o->done[1].kind != OB_TEST_NONE) line += " or " + DescribeTest(o->done[1]);
    if (t.recent_count && why != OB_WHY_START && why != OB_WHY_LOAD) line += "; last completed " + std::string(ob_at(t.recent[0])->id);
    sk::Log().Info(line);
}

uint16_t GuestWord(uint32_t va);

std::atomic<bool> g_lesson_notice{false};

// A lesson whose screen never came ends with the floor it started on.
void LessonOnRetrace() {
    static int level = -1;
    const int now = g_nav_source.snap.valid ? g_nav_source.snap.level : -1;
    if (now != level && now != INV_LESSON_LEVEL) sk_inventory_lesson_reset();
    level = now;
    if (sk_inventory_lesson_over()) {
        g_lesson_notice = true;
        sk::Log().Info("inventory: the first lesson is over, Modern Inventory is available");
    }
}

// The navigation snapshot and the objectives read the game's state here, between two of its frames. The Map & Objectives
// panel and the objectives work whatever the HUD settings are, so this always runs.
void NavigationOnRetrace() {
    static uint32_t logged_map = 0;
    sk_combat_poll();
    const nav_memory_t memory{GuestBytes, nullptr};
    if (nav_source_update(&g_nav_source, &memory)) {
        nav_publish(&g_nav_source.snap);
        g_nav_source.stats.publishes++;
        if (g_detailed_log && g_nav_source.snap.map_serial != logged_map && g_nav_source.snap.valid) {
            logged_map = g_nav_source.snap.map_serial;
            LogNavigationMap(g_nav_source.snap);
        }
    }
    {
        eh_view_t enemies{};
        if (sk_enemy_health_enabled()) eh_read(&memory, &g_nav_source.snap, &enemies);
        std::lock_guard<std::mutex> lock(g_enemy_lock);
        g_enemy_view = enemies;
    }
    {
        static bool seen_ready = false;
        if (!seen_ready) {
            ih_seen_reset(&g_items_seen);
            seen_ready = true;
        }
        ih_view_t items{};
        ih_map_t map{};
        items.hovered = -1;
        const nav_snapshot_t& nav = g_nav_source.snap;
        const bool wanted = g_highlight_read.load();
        if ((nav.valid || wanted) && !sk_inventory_screen_active(nullptr) && !sk_journal_screen_active(nullptr, nullptr)) {
            const bool cursor = GuestWord(SK_CURSOR_INSTALLED_VA) && GuestWord(SK_CURSOR_ENABLED_VA) && !GuestWord(SK_CURSOR_LOCKED_VA);
            ih_read(&memory, cursor ? GuestWord(SK_CURSOR_X_VA) : -1, cursor ? GuestWord(SK_CURSOR_Y_VA) : -1, &items);
            if (nav.valid) ih_seen_note(&g_items_seen, nav.level, &items);
            if (wanted && nav.valid) {
                ih_map_read(&memory, &g_items_seen, nav.level, &map);
                static int logged_markers = -1;
                if (map.count != logged_markers) {
                    logged_markers = map.count;
                    sk::Log().Info("highlight: " + std::to_string(map.count) + " item markers on the minimap");
                }
            }
            if (!wanted) items = ih_view_t{0, {}, -1};
        }
        std::lock_guard<std::mutex> lock(g_highlight_lock);
        g_highlight_view = items;
        g_highlight_map = map;
    }
    const ob_files_t files{SavedFloorExists, nullptr, ReadSavedFloor, ReadCreatureMms};
    ob_why_t why = OB_WHY_PLAY;
    const uint32_t live = g_ob_source.live_serial;
    const bool changed = ob_source_update(&g_ob_source, &g_nav_source.snap, &memory, &files, &why) != 0;
    LessonOnRetrace();
    if (!changed && live == g_ob_source.live_serial) return;
    ob_view_t view;
    ob_view_from(&g_ob_source, &view);
    ob_publish(&view);
    if (changed) LogObjective(why);
}

void LogDoor(const char* line) { sk::Log().Info(line); }

void LogCombat(const char* line) { sk::Log().Info(line); }

void LogNoClip(const char* line) { sk::Log().Info(line); }

void LogInventory(const char* line) { sk::Log().Info(line); }

void LogJournal(const char* line) { sk::Log().Info(line); }

std::string NoClipTotals() {
    const nc_stats_t n = nc_stats();
    return std::to_string(n.walls) + " step(s) through walls, " + std::to_string(n.solids) + " across solid cells, " +
           std::to_string(n.limits) + " refused by the floor's limits, " + std::to_string(n.recoveries) +
           " out of an invalid cell, " + std::to_string(n.stuck) + " refused inside one so far";
}

void LogCombatSummary() {
    const sk_combat_stats_t c = sk_combat_stats();
    if (!c.attacks && !c.hits && !c.protected_hits) return;
    sk::Log().Info("combat: " + std::to_string(c.attacks) + " attack(s) by Drake resolved, " + std::to_string(c.hits) + " hit, " +
                   std::to_string(c.no_damage) + " absorbed by armor, " + std::to_string(c.damage) + " damage dealt, " +
                   std::to_string(c.extra) + " extra from the multiplier (" + std::to_string(c.scaled) + " hit(s) scaled), " +
                   std::to_string(c.lethal) + " lethal, " + std::to_string(c.punches_benefited) + " punch(es) benefited from Unarmed Damage (" +
                   std::to_string(c.punch_minimum) + " raised to the minimum of 1), " + std::to_string(c.applied) + " creature(s) lost " +
                   std::to_string(c.applied_damage) + " HP to the game's tick, " + std::to_string(c.protected_hits) + " on creatures it leaves alone, " +
                   std::to_string(sk_infinite_health_blocked()) + " hit(s) on Drake absorbed by Infinite Health, " +
                   std::to_string(sk_infinite_ally_health_blocked()) + " on companions by Infinite Ally Health");
}

void LogDoorSummary() {
    const door_stats_t d = door_stats();
    if (!d.asked) return;
    const unsigned guarded = d.protected_[DOOR_PROTECTED_SCRIPT] + d.protected_[DOOR_PROTECTED_STATE];
    sk::Log().Info("gameplay: Unlock All Doors looked at " + std::to_string(d.asked) + " refusal(s): " +
                   std::to_string(d.unlocked) + " unlocked, " + std::to_string(guarded) + " protected by the level's script, " +
                   std::to_string(d.protected_[DOOR_PROTECTED_CONTEXT]) + " outside a door of the party's own cell");
}

void LogNavigationSummary() {
    if (!g_detailed_log || !g_nav_source.stats.updates) return;
    const nav_stats_t& n = g_nav_source.stats;
    const op_hud_stats_t hud = op_hud_stats();
    sk::Log().Info("navigation: " + std::to_string(n.updates) + " retraces read, " + std::to_string(n.scans) + " grid scans (" +
                   std::to_string(n.cell_changes) + " with changes), " + std::to_string(n.map_changes) + " levels loaded (" +
                   std::to_string(n.rewrites) + " grids rewritten in place), " +
                   std::to_string(n.publishes) + " snapshots published; not shown for " +
                   std::to_string(n.invalid[NAV_INVALID_SIZE]) + " retraces without a level, " +
                   std::to_string(n.invalid[NAV_INVALID_SETTLING]) + " settling, " +
                   std::to_string(n.invalid[NAV_INVALID_PLAYER] + n.invalid[NAV_INVALID_VOID]) + " off the maze, " +
                   std::to_string(n.invalid[NAV_INVALID_MEMORY]) + " outside memory");
    if (hud.frames)
        sk::Log().Info("navigation: HUD drawn " + std::to_string(hud.frames) + " times, " +
                       std::to_string(hud.seconds * 1e6 / hud.frames) + " us on average, " +
                       std::to_string(hud.cells / hud.frames) + " cells and " + std::to_string(hud.edges / hud.frames) +
                       " sides per frame, " + std::to_string(hud.route_segments) + " route segments in all");
    const ob_stats_t& o = g_ob_source.stats;
    sk::Log().Info("objectives: " + std::to_string(o.reads) + " reads of what the party holds, " + std::to_string(o.file_checks) +
                   " checks of the saved floors, " + std::to_string(o.changes) + " changes, " + std::to_string(o.loads) +
                   " loads or new games, " + std::to_string(o.locates) + " looks for the objective's items (" +
                   std::to_string(o.moves) + " found them elsewhere)");
    const wp_stats_t& w = g_waypoint.stats;
    if (!w.aimed && !w.searches) return;
    sk::Log().Info("waypoint: aimed " + std::to_string(w.aimed) + " times, cleared " + std::to_string(w.cleared) + " times");
    if (w.searches)
        sk::Log().Info("waypoint: " + std::to_string(w.searches) + " routes searched (" + std::to_string(w.found) + " found, " +
                       std::to_string(w.missing) + " without a route; " + std::to_string(w.why[WP_WHY_TARGET]) + " new target, " +
                       std::to_string(w.why[WP_WHY_MOVED]) + " party moved, " + std::to_string(w.why[WP_WHY_CELLS]) +
                       " cells or doors changed, " + std::to_string(w.why[WP_WHY_MAP]) + " floor or load, " +
                       std::to_string(w.why[WP_WHY_UNLOCK]) + " Unlock All Doors), " + std::to_string(g_route_seconds * 1e6 / w.searches) +
                       " us on average, " + std::to_string(g_route_worst * 1e6) + " us at most, " +
                       std::to_string(w.examined / w.searches) + " cells examined on average, " + std::to_string(w.examined_max) +
                       " at most");
}

// Runs on the guest thread at a retrace, so the framebuffer is never captured mid-frame.
void CaptureOnRetrace() {
    NavigationOnRetrace();
    gfx_cursor_tick();
    if (g_scene_capture_requested.exchange(false)) ArmSceneCapture();
    gfx_capture_tick();
    SaveSceneOnRetrace();
    if (g_capture_dir.empty() || ++g_capture_ticks < g_capture_every) return;
    g_capture_ticks = 0;
    int w = 0, h = 0;
    if (!dos32_frame(g_capture_pixels.data(), kMaxWidth, kMaxHeight, &w, &h)) return;
    char name[64];
    std::snprintf(name, sizeof name, "frame_%04d_%dx%d.bmp", g_capture_index++, w, h);
    WriteBmp(g_capture_dir / name, g_capture_pixels.data(), w, h);
}

std::filesystem::path FindGameDir(const std::string& from_args) {
    if (!from_args.empty()) return sk::PathFromUtf8(from_args);
    std::string from_settings = Setting(keys::kGamePath);
    if (!from_settings.empty()) return sk::PathFromUtf8(from_settings);
    if (const char* env = std::getenv("STONEKEEP_GAME")) return sk::PathFromUtf8(env);
    return sk::InstallDir();
}

struct ScriptEvent {
    double at = 0.0;
    bool is_mouse = false;
    int a = 0;
    int b = 0;
    int buttons = 0;
    bool released = false;
};

std::vector<ScriptEvent> ParseInputScript(const std::string& text) {
    std::vector<ScriptEvent> events;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find(',', pos);
        if (end == std::string::npos) end = text.size();
        std::string item = text.substr(pos, end - pos);
        pos = end + 1;
        size_t colon = item.find(':');
        if (colon == std::string::npos) continue;
        ScriptEvent e;
        e.at = std::atof(item.substr(0, colon).c_str());
        std::string what = item.substr(colon + 1);
        if (what.rfind("m", 0) == 0) {
            e.is_mouse = true;
            int x = 0, y = 0, buttons = 0;
            if (std::sscanf(what.c_str(), "m%d/%d/%d", &x, &y, &buttons) < 2) continue;
            e.a = x;
            e.b = y;
            e.buttons = buttons;
        } else {
            e.a = static_cast<int>(std::strtol(what.c_str(), nullptr, 16));
        }
        events.push_back(e);
    }
    std::sort(events.begin(), events.end(), [](const ScriptEvent& l, const ScriptEvent& r) { return l.at < r.at; });
    return events;
}

void DeliverScriptEvent(const ScriptEvent& e) {
    if (e.is_mouse) dos32_mouse(e.a, e.b, e.buttons);
    else dos32_key(e.a, e.released ? 0 : 1);
}

// ---- settings <-> the presenter, the menu and the pad


void LoadPresentSettings() {
    g_present.fullscreen = Setting(keys::kDisplayMode, keys::kWindowed) == keys::kBorderless;
    g_present.stretch = Setting(keys::kPresentation, keys::kLetterbox) == keys::kStretch;
    g_present.vsync = SettingBool(keys::kVSync, true);
    g_present.filter = keys::ChoiceIndex(keys::kFilters, Setting(keys::kFilter, keys::kDefaultFilter), keys::kDefaultFilter);
    g_present.integer = SettingBool(keys::kIntegerScaling, false);
    g_present.vivid = SettingBool(keys::kVivid, false);
    g_present.video_enhance = SettingBool(keys::kVideoEnhance, true);
    g_present.renderer = Setting(keys::kRenderer, keys::kDefaultRenderer) == "enhanced" ? 1 : 0;
    g_present.render_size = keys::ChoiceIndex(keys::kRenderResolutions, Setting(keys::kRenderResolution, keys::kDefaultRenderResolution),
                                              keys::kDefaultRenderResolution);
    g_present.monitor = SettingInt(keys::kMonitor, keys::kDefaultMonitor);
    int w = 0, h = 0;
    if (sk_parse_size(Setting(keys::kWindowSize, "auto").c_str(), &w, &h)) {
        g_present.window_w = w;
        g_present.window_h = h;
    }
    int x = 0, y = 0, pw = 0, ph = 0;
    if (std::sscanf(Setting(keys::kWindowPlace).c_str(), "%d,%d,%d,%d", &x, &y, &pw, &ph) == 4) {
        g_present.place_x = x;
        g_present.place_y = y;
        g_present.place_w = pw;
        g_present.place_h = ph;
    }
    std::snprintf(g_present.graphics_card, sizeof g_present.graphics_card, "%s", Setting(keys::kGraphicsCard).c_str());
    g_frame_counter = SettingBool(keys::kFrameCounter, false) ? 1 : 0;
    g_fps_title = SettingBool(keys::kFpsInTitle, false);
    g_resolution_title = SettingBool(keys::kResolutionInTitle, false);
    sk_skip_set_enabled(SettingBool(keys::kSkipDialogue, false) ? 1 : 0);
    g_video_subtitles = SettingBool(keys::kVideoSubtitles, true);
    g_original_fm = SettingBool(keys::kOriginalFm, true);
    cp_configure(SettingBool(keys::kCompass, false), SettingBool(keys::kMinimap, false), SettingBool(keys::kRevealMap, false));
    cp_configure_waypoints(SettingBool(keys::kWaypoints, false), SettingBool(keys::kWaypointRoute, false));
    cp_configure_objective_text(SettingBool(keys::kObjectiveText, false));
    sk_infinite_health_set(SettingBool(keys::kInfiniteHealth, false) ? 1 : 0);
    sk_infinite_ally_health_set(SettingBool(keys::kInfiniteAllyHealth, false) ? 1 : 0);
    door_unlock_set(SettingBool(keys::kUnlockAllDoors, false) ? 1 : 0);
    sk_unarmed_damage_set(SettingBool(keys::kUnarmedDamage, false) ? 1 : 0);
    nc_set(SettingBool(keys::kNoClip, false) ? 1 : 0);
    sk_damage_multiplier_set(sk_damage_multiplier_parse(Setting(keys::kDamageMultiplier, keys::kDefaultDamageMultiplier).c_str()));
    sk_enemy_health_set(SettingBool(keys::kShowEnemyHealth, false) ? 1 : 0);
    g_modern_inventory = SettingBool(keys::kModernInventory, true);
    g_item_highlight = SettingBool(keys::kItemHighlight, false);
    g_highlight_key = keys::ChoiceIndex(keys::kHighlightKeys, Setting(keys::kHighlightKey, keys::kDefaultHighlightKey), keys::kDefaultHighlightKey);

    sk_pad_config_defaults(&g_pad_config);
    g_pad_config.enabled = SettingBool(keys::kController, true) ? 1 : 0;
    g_pad_config.stick_deadzone =
        std::clamp(SettingInt(keys::kStickDeadzone, keys::kDefaultStickDeadzone), keys::kStickDeadzoneMin,
                   keys::kStickDeadzoneMax) / 100.0f;
    g_pad_config.trigger_threshold =
        std::clamp(SettingInt(keys::kTriggerThreshold, keys::kDefaultTriggerThreshold), keys::kTriggerThresholdMin,
                   keys::kTriggerThresholdMax) / 100.0f;
    g_pad_config.cursor_speed =
        std::clamp(SettingInt(keys::kCursorSpeed, keys::kDefaultCursorSpeed), keys::kCursorSpeedMin,
                   keys::kCursorSpeedMax) / 100.0f;
    for (int i = 0; i < SK_PAD_ACT_COUNT; ++i) {
        const std::string value = g_settings.Get("input", sk_pad_actions[i].key);
        const int control = sk_pad_control_from_key(value.c_str());
        if (control >= 0) g_pad_config.bind[i] = control;
    }
}

// Everything the game, its hotkeys and its F10 menu can change, back into settings.ini.
void StorePresentSettings() {
    SetSetting(keys::kDisplayMode, g_present.fullscreen ? keys::kBorderless : keys::kWindowed);
    SetSetting(keys::kPresentation, g_present.stretch ? keys::kStretch : keys::kLetterbox);
    SetSetting(keys::kVSync, g_present.vsync ? "1" : "0");
    SetSetting(keys::kFilter, keys::kFilters[g_present.filter].key);
    SetSetting(keys::kIntegerScaling, g_present.integer ? "1" : "0");
    SetSetting(keys::kVivid, g_present.vivid ? "1" : "0");
    SetSetting(keys::kVideoEnhance, g_present.video_enhance ? "1" : "0");
    SetSetting(keys::kRenderer, keys::kRenderers[g_present.renderer ? 1 : 0].key);
    SetSetting(keys::kRenderResolution, keys::kRenderResolutions[g_present.render_size].key);
    SetSetting(keys::kFrameCounter, g_frame_counter ? "1" : "0");
    SetSetting(keys::kFpsInTitle, g_fps_title ? "1" : "0");
    SetSetting(keys::kResolutionInTitle, g_resolution_title ? "1" : "0");
    SetSetting(keys::kSkipDialogue, sk_skip_enabled() ? "1" : "0");
    SetSetting(keys::kVideoSubtitles, g_video_subtitles ? "1" : "0");
    SetSetting(keys::kOriginalFm, g_original_fm ? "1" : "0");
    SetSetting(keys::kCompass, cp_compass_enabled() ? "1" : "0");
    SetSetting(keys::kMinimap, cp_minimap_enabled() ? "1" : "0");
    SetSetting(keys::kRevealMap, cp_reveal_map() ? "1" : "0");
    SetSetting(keys::kWaypoints, cp_waypoints_enabled() ? "1" : "0");
    SetSetting(keys::kWaypointRoute, cp_route_enabled() ? "1" : "0");
    SetSetting(keys::kObjectiveText, cp_objective_text_enabled() ? "1" : "0");
    SetSetting(keys::kInfiniteHealth, sk_infinite_health_enabled() ? "1" : "0");
    SetSetting(keys::kInfiniteAllyHealth, sk_infinite_ally_health_enabled() ? "1" : "0");
    SetSetting(keys::kUnlockAllDoors, door_unlock_enabled() ? "1" : "0");
    SetSetting(keys::kUnarmedDamage, sk_unarmed_damage_enabled() ? "1" : "0");
    SetSetting(keys::kNoClip, nc_enabled() ? "1" : "0");
    SetSetting(keys::kDamageMultiplier, std::to_string(sk_damage_multiplier()));
    SetSetting(keys::kShowEnemyHealth, sk_enemy_health_enabled() ? "1" : "0");
    SetSetting(keys::kModernInventory, g_modern_inventory ? "1" : "0");
    SetSetting(keys::kItemHighlight, g_item_highlight ? "1" : "0");
    SetSetting(keys::kController, g_pad_config.enabled ? "1" : "0");
    if (g_present.place_w > 0 && g_present.place_h > 0) {
        char place[64];
        std::snprintf(place, sizeof place, "%d,%d,%d,%d", g_present.place_x, g_present.place_y, g_present.place_w,
                      g_present.place_h);
        SetSetting(keys::kWindowPlace, place);
    }
    SaveSettings();
}

sm_values_t MenuValues() {
    sm_values_t v{};
    v.fullscreen = g_present.fullscreen;
    v.stretch = g_present.stretch;
    v.vsync = g_present.vsync;
    v.filter = g_present.filter;
    v.integer = g_present.integer;
    v.vivid = g_present.vivid;
    v.video = g_present.video_enhance;
    v.renderer = g_present.renderer;
    v.render_resolution = g_present.render_size;
    v.fps_title = g_fps_title;
    v.resolution_title = g_resolution_title;
    v.frame_counter = g_frame_counter;
    v.skip_dialogue = sk_skip_enabled();
    v.video_subtitles = g_video_subtitles;
    v.original_fm = g_original_fm;
    v.compass = cp_compass_enabled();
    v.minimap = cp_minimap_enabled();
    v.reveal_map = cp_reveal_map();
    v.waypoints = cp_waypoints_enabled();
    v.waypoint_route = cp_route_enabled();
    v.objective_text = cp_objective_text_enabled();
    v.infinite_health = sk_infinite_health_enabled();
    v.infinite_ally_health = sk_infinite_ally_health_enabled();
    v.unlock_doors = door_unlock_enabled();
    v.show_enemy_health = sk_enemy_health_enabled();
    v.unarmed_damage = sk_unarmed_damage_enabled();
    v.no_clip = nc_enabled();
    v.modern_inventory = g_modern_inventory;
    v.item_highlight = g_item_highlight;
    v.damage_multiplier = keys::ChoiceIndex(keys::kDamageMultipliers, std::to_string(sk_damage_multiplier()), keys::kDefaultDamageMultiplier);
    return v;
}

// The program's own text (F10 menu, Map & Objectives, compass).
void RefreshUiLanguage() {
    sk::SetUiLanguage(sk::InterfaceLanguageFor(g_text_language));
    g_ob_lang = ob_language(sk::UiLanguage().c_str());
}

void ApplyMenuValues(const sm_values_t& v) {
    if (v.fullscreen != g_present.fullscreen) present_set_fullscreen(v.fullscreen);
    g_present.stretch = v.stretch;
    g_present.vsync = v.vsync;
    g_present.filter = v.filter;
    g_present.integer = v.integer;
    g_present.vivid = v.vivid;
    g_present.video_enhance = v.video;
    g_present.renderer = v.renderer;
    g_present.render_size = v.render_resolution;
    g_frame_counter = v.frame_counter;
    g_fps_title = v.fps_title != 0;
    g_resolution_title = v.resolution_title != 0;
    if ((v.skip_dialogue != 0) != (sk_skip_enabled() != 0)) {
        sk_skip_set_enabled(v.skip_dialogue);
        sk::Log().Info(std::string("gameplay: Skip Dialogue ") + (v.skip_dialogue ? "on" : "off"));
    }
    if ((v.video_subtitles != 0) != g_video_subtitles) {
        g_video_subtitles = v.video_subtitles != 0;
        sk::Log().Info(std::string("gameplay: Video Subtitles ") + (g_video_subtitles ? "on" : "off"));
    }
    if ((v.original_fm != 0) != g_original_fm) {
        g_original_fm = v.original_fm != 0;
        sk::Log().Info(std::string("music: Original FM (OPL3) ") + (g_original_fm ? "on" : "off") + " selected in F10");
        SwitchMusic();
    }
    if ((v.compass != 0) != (cp_compass_enabled() != 0) || (v.minimap != 0) != (cp_minimap_enabled() != 0) ||
        (v.reveal_map != 0) != (cp_reveal_map() != 0)) {
        cp_configure(v.compass, v.minimap, v.reveal_map);
        sk::Log().Info(std::string("gameplay: Compass ") + (v.compass ? "on" : "off") + ", Minimap " + (v.minimap ? "on" : "off") +
                       ", Reveal Full Map " + (v.reveal_map ? "on" : "off"));
    }
    if ((v.waypoints != 0) != (cp_waypoints_enabled() != 0) || (v.waypoint_route != 0) != (cp_route_enabled() != 0)) {
        cp_configure_waypoints(v.waypoints, v.waypoint_route);
        sk::Log().Info(std::string("gameplay: Waypoints ") + (v.waypoints ? "on" : "off") + ", Waypoint Route " +
                       (v.waypoint_route ? "on" : "off"));
    }
    if ((v.objective_text != 0) != (cp_objective_text_enabled() != 0)) {
        cp_configure_objective_text(v.objective_text);
        sk::Log().Info(std::string("gameplay: Objective Text ") + (v.objective_text ? "on" : "off"));
    }
    if ((v.infinite_health != 0) != (sk_infinite_health_enabled() != 0)) {
        sk_infinite_health_set(v.infinite_health);
        sk::Log().Info(std::string("gameplay: Infinite Health ") + (v.infinite_health ? "on" : "off") + ", " +
                       std::to_string(sk_infinite_health_blocked()) + " hit(s) absorbed so far");
    }
    if ((v.infinite_ally_health != 0) != (sk_infinite_ally_health_enabled() != 0)) {
        sk_infinite_ally_health_set(v.infinite_ally_health);
        sk::Log().Info(std::string("gameplay: Infinite Ally Health ") + (v.infinite_ally_health ? "on" : "off") + ", " +
                       std::to_string(sk_infinite_ally_health_blocked()) + " hit(s) absorbed so far");
    }
    if ((v.unlock_doors != 0) != (door_unlock_enabled() != 0)) {
        door_unlock_set(v.unlock_doors);
        const door_stats_t d = door_stats();
        sk::Log().Info(std::string("gameplay: Unlock All Doors ") + (v.unlock_doors ? "on" : "off") + ", " +
                       std::to_string(d.unlocked) + " door(s) unlocked so far");
    }
    if ((v.unarmed_damage != 0) != (sk_unarmed_damage_enabled() != 0)) {
        sk_unarmed_damage_set(v.unarmed_damage);
        sk::Log().Info(std::string("gameplay: Unarmed Damage ") + (v.unarmed_damage ? "on" : "off") + ", " +
                       std::to_string(sk_combat_stats().punches_benefited) + " punch(es) benefited so far");
    }
    if ((v.no_clip != 0) != (nc_enabled() != 0)) {
        nc_set(v.no_clip);
        sk_noclip_reset();
        sk::Log().Info(std::string("gameplay: No Clip ") + (v.no_clip ? "on" : "off") + ", " + NoClipTotals());
    }
    const int factor = sk_damage_multiplier_parse(keys::kDamageMultipliers[std::clamp(v.damage_multiplier, 0, SK_COUNT_OF(sk_damage_multipliers) - 1)].key);
    if (factor != sk_damage_multiplier()) {
        sk_damage_multiplier_set(factor);
        sk::Log().Info("gameplay: Damage Multiplier " + std::to_string(factor) + "x");
    }
    if ((v.show_enemy_health != 0) != (sk_enemy_health_enabled() != 0)) {
        sk_enemy_health_set(v.show_enemy_health);
        sk::Log().Info(std::string("gameplay: Show Enemy Health ") + (v.show_enemy_health ? "on" : "off"));
    }
    if ((v.modern_inventory != 0) != g_modern_inventory) {
        g_modern_inventory = v.modern_inventory != 0;
        sk::Log().Info(std::string("gameplay: Modern Inventory ") + (g_modern_inventory ? "on" : "off"));
    }
    if ((v.item_highlight != 0) != g_item_highlight) {
        g_item_highlight = v.item_highlight != 0;
        sk::Log().Info(std::string("gameplay: Item Highlight ") + (g_item_highlight ? "on" : "off"));
    }
    present_relayout();
    StorePresentSettings();
}

void MenuResult(int result, const sm_values_t& v) {
    if (result & SM_CHANGED) ApplyMenuValues(v);
    if (result & SM_CLOSED) sk::Log().Info("menu: closed");
}

// ---- the presenter's hooks

void GameStart() {
    sk::Log().Info("present: " + std::string(g_present.fullscreen ? "Borderless Fullscreen" : "Windowed") + ", window " +
                   (g_present.window_w > 0 ? FormatResolution(g_present.window_w, g_present.window_h) : "auto") +
                   ", monitor " + std::to_string(g_present.monitor) + ", filter " + keys::kFilters[g_present.filter].key +
                   (g_present.integer ? ", integer" : "") + (g_present.stretch ? ", stretch" : ", letterbox") +
                   ", movies " + (g_present.video_enhance ? "enhanced (8x8 deblock, smoothing, Catmull-Rom)" : "original"));
}

// The journal is a screen of the game's own, not the dungeon: its parts do not describe it, so the framebuffer is shown as
// it is, without the HUD, and the Enhanced renderer composes again when the dungeon is back. The log records the changes.
struct JournalWatch {
    static constexpr unsigned kBlackLimit = 180;
    bool open = false, lit = false, resumed = false, blank = false;
    unsigned frames = 0;

    bool resume_pending() const { return resumed; }
    void composed_again() { resumed = false; }

    static unsigned LitPixels(int width, int height) {
        unsigned lit = 0;
        for (int i = 0; i < width * height; ++i) lit += (g_pixels[i] & 0x00FFFFFFu) != 0;
        return lit;
    }

    void no_picture(bool journal, int mode) {
        if (!journal || blank) return;
        blank = true;
        sk::Log().Warn("video: the game left the journal's picture for video mode " + std::to_string(mode) +
                       ", which has none: the screen stays black until it returns");
    }

    void update(bool journal, int width, int height, int mode) {
        if (journal && !open) {
            open = true;
            lit = false;
            blank = false;
            frames = 0;
            sk::Log().Info("video: journal on screen: the Original framebuffer " + FormatResolution(width, height) + " (video mode " +
                           std::to_string(mode) + ") is shown, the Enhanced composition and the HUD wait");
        } else if (!journal && open) {
            open = false;
            resumed = g_present.renderer;
            sk::Log().Info("video: journal closed after " + std::to_string(frames) + " frames and " + std::to_string(sk_journal_flips()) +
                           " pictures from the game, back on the dungeon");
        }
        if (!open || lit) return;
        ++frames;
        const unsigned pixels = LitPixels(width, height);
        if (pixels) {
            lit = true;
            sk::Log().Info("video: journal picture visible after " + std::to_string(frames) + " frames and " +
                           std::to_string(sk_journal_flips()) + " pictures from the game: " + std::to_string(pixels) + " of " +
                           std::to_string(width * height) + " pixels are not black");
        } else if (frames == kBlackLimit) {
            lit = true;
            sk::Log().Warn("video: journal framebuffer still black after " + std::to_string(frames) + " frames and " +
                           std::to_string(sk_journal_flips()) + " pictures from the game (video mode " + std::to_string(mode) + ", " +
                           FormatResolution(width, height) + ")");
        }
    }
} g_journal_watch;

struct SceneStats {
    unsigned composed = 0, with_overlay = 0, no_parts = 0, stale = 0, other_mode = 0;
    unsigned long long overlay_pixels = 0, stale_pixels = 0;
} g_scene_stats;

// More of the screen than this changed since the parts were published and they are not the picture on screen.
constexpr int kMaxOverlayPixels = GS_PIXELS / 4;

int DifferingPixels(const uint8_t* a, const uint8_t* b) {
    if (std::memcmp(a, b, GS_PIXELS) == 0) return 0;
    int count = 0;
    for (int i = 0; i < GS_PIXELS; ++i) count += a[i] != b[i];
    return count;
}

// Detailed logging: the first frame that fell back to the game's own cursor, for each reason.
void LogCursorFallbacks() {
    static bool logged[3];
    const present_scene_stats gpu = present_scene_get_stats();
    const uint32_t counts[3] = {gpu.cursor_incomplete, gpu.cursor_residue, gpu.cursor_unrestorable};
    static const char* const kReasons[3] = {"no known cursor is whole on the screen", "the screen differs around the cursor",
                                            "the picture under the game's cursor could not be verified"};
    for (int i = 0; i < 3; ++i) {
        if (logged[i] || !counts[i]) continue;
        logged[i] = true;
        sk::Log().Info(std::string("video: cursor: the game's own cursor shown after ") +
                       std::to_string(g_scene_stats.composed) + " composed frames: " + kReasons[i]);
    }
}

// The dungeon picture as its parts, for the frame the game shows: the newest parts the screen still matches, with what the
// game drew on the screen since (the cursor) laid over them as it drew it; else nullptr and the framebuffer is presented.
const present_scene_input* SceneFor(int w, int h, dialogue_picture* dialogue) {
    static gs_frame frames[2];
    static bool held[2];
    static int newest = 0;
    static uint32_t serial = 0;
    static uint8_t shown[GS_PIXELS];
    static uint32_t palette[256];
    static present_scene_input input;
    static gs_overlay overlays[2];
    static bool overlay_held[2];
    static int overlay_slot = 0;
    if (g_present.gdi) return nullptr;
    if (w != GS_W || h != GS_H || !dos32_frame_indexed(shown, w, h, palette)) {
        ++g_scene_stats.other_mode;
        return nullptr;
    }
    const int slot = 1 - newest;
    if (held[slot]) gs_release(&frames[slot]);
    held[slot] = gs_acquire(&frames[slot], serial) != 0;
    if (held[slot]) {
        serial = frames[slot].serial;
        newest = slot;
    }
    int best = -1, best_diff = GS_PIXELS + 1;
    for (int i = 0; i < 2; ++i) {
        const int at = i == 0 ? newest : 1 - newest;
        if (!held[at]) continue;
        const int diff = DifferingPixels(frames[at].presented, shown);
        if (diff < best_diff) {
            best = at;
            best_diff = diff;
        }
    }
    const bool lost = best < 0 || best_diff > kMaxOverlayPixels;
    if (!g_present.renderer) {
        if (lost) return nullptr;
        input = {&frames[best], palette, 0, 0, SCENE_QUALITY_SHARP, shown, nullptr, nullptr};
        return &input;
    }
    if (lost) {
        ++(best < 0 ? g_scene_stats.no_parts : g_scene_stats.stale);
        if (best >= 0) {
            g_scene_stats.stale_pixels += static_cast<unsigned>(best_diff);
            if (g_detailed_log && g_scene_stats.stale <= 24)
                sk::Log().Info("video: stale frame " + std::to_string(g_scene_stats.stale) + ": " + std::to_string(best_diff) +
                               " of " + std::to_string(GS_PIXELS) + " pixels differ from the newest parts, after " +
                               std::to_string(g_scene_stats.composed) + " composed frames");
        }
        const unsigned fallbacks = g_scene_stats.no_parts + g_scene_stats.stale;
        if (fallbacks == 1 || (g_detailed_log && fallbacks % 1000 == 0))
            sk::Log().Info(std::string("video: enhanced renderer showed the game's framebuffer: ") +
                           (best < 0 ? "no complete parts for this frame" : "the screen is no longer the published frame") + " (" +
                           std::to_string(g_scene_stats.no_parts) + " without parts, " + std::to_string(g_scene_stats.stale) +
                           " stale, " + std::to_string(g_scene_stats.composed) + " composed)");
        return nullptr;
    }
    overlay_slot = 1 - overlay_slot;
    if (overlay_held[overlay_slot]) gs_overlay_release(&overlays[overlay_slot]);
    overlay_held[overlay_slot] = gs_overlay_acquire(&overlays[overlay_slot]) != 0;
    input = {&frames[best], palette, 0, 0, SCENE_QUALITY_NEAREST, shown, overlay_held[overlay_slot] ? &overlays[overlay_slot] : nullptr, nullptr};
    if (dialogue) dialogue->prepare(frames[best].caption, shown, palette, g_caption_chars);
    if (g_detailed_log) LogCursorFallbacks();
    g_effective_width = present_scene_sizes[g_present.render_size].width;
    g_effective_height = present_scene_sizes[g_present.render_size].height;
    if (g_journal_watch.resume_pending()) {
        g_journal_watch.composed_again();
        sk::Log().Info("video: enhanced renderer composing the dungeon again after the journal");
    }
    if (++g_scene_stats.composed == 1)
        sk::Log().Info(std::string("video: enhanced renderer composing the dungeon at ") +
                       keys::kRenderResolutions[g_present.render_size].key);
    if (best_diff) {
        ++g_scene_stats.with_overlay;
        g_scene_stats.overlay_pixels += static_cast<unsigned>(best_diff);
    }
    return &input;
}

void LogSceneSummary() {
    if (!g_present.renderer) return;
    const gs_stats stats = gs_get_stats();
    sk::Log().Info("video: enhanced renderer summary: " + std::to_string(g_scene_stats.composed) + " frames composed (" +
                   std::to_string(g_scene_stats.with_overlay) + " with a cursor or other change drawn over them, " +
                   std::to_string(g_scene_stats.composed ? g_scene_stats.overlay_pixels / g_scene_stats.composed : 0) +
                   " pixels on average), " + std::to_string(g_scene_stats.no_parts) + " without parts, " +
                   std::to_string(g_scene_stats.stale) + " stale (" +
                   std::to_string(g_scene_stats.stale ? g_scene_stats.stale_pixels / g_scene_stats.stale : 0) +
                   " pixels differ on average), " + std::to_string(g_scene_stats.other_mode) +
                   " in another video mode; " + std::to_string(stats.untracked_frames) + " of " + std::to_string(stats.frames) +
                   " published frames could not be followed (external " + std::to_string(stats.untracked_by[GS_UNTRACKED_EXTERNAL]) +
                   ", nested " + std::to_string(stats.untracked_by[GS_UNTRACKED_NESTED]) + ", limits " +
                   std::to_string(stats.untracked_by[GS_UNTRACKED_LIMITS]) + ", geometry " +
                   std::to_string(stats.untracked_by[GS_UNTRACKED_GEOMETRY]) + ", stores " +
                   std::to_string(stats.untracked_by[GS_UNTRACKED_STORE]) + ", source " +
                   std::to_string(stats.untracked_by[GS_UNTRACKED_SOURCE]) + "), " + std::to_string(present_scene_failures()) +
                   " GPU failures");
    const present_scene_stats gpu = present_scene_get_stats();
    sk::Log().Info("video: enhanced sprites: " + std::to_string(gpu.enhanced_draws) + " drawn from the cache, " +
                   std::to_string(gpu.direct_draws) + " drawn directly (" + std::to_string(gpu.bypass_unfiltered) +
                   " with nearest filtering, " + std::to_string(gpu.bypass_bilinear) + " with bilinear filtering, " + std::to_string(gpu.bypass_small) + " too little enlarged, " +
                   std::to_string(gpu.bypass_large) + " too large, " + std::to_string(gpu.bypass_view) + " without a view, " +
                   std::to_string(gpu.deferred) + " waiting for a later frame), " + std::to_string(gpu.hits) + " cache hits, " +
                   std::to_string(gpu.built) + " built (" + std::to_string(gpu.rebuilt) + " of them copies evicted earlier), " + std::to_string(gpu.evicted) + " evicted (" + std::to_string(gpu.evicted_for_bytes) + " for the memory limit, " + std::to_string(gpu.evicted_for_slots) + " for the slot limit), " + std::to_string(gpu.bypass_fade) + " drawn plainly during fades, peak " +
                   std::to_string(gpu.vram_peak / (1024 * 1024)) + " MiB of video memory");
    sk::Log().Info("video: cursor: " + std::to_string(stats.flip_removed) + " presented pictures had the game's cursor removed whole, " +
                   std::to_string(stats.flip_kept) + " could not be restored; " + std::to_string(stats.cursor_updates) +
                   " redraws followed; " + std::to_string(gpu.overlay_draws) + " renders drew the cursor apart (" +
                   std::to_string(gpu.cursor_shifted) + " moved between the game's pixels); the game's own cursor was kept for " +
                   std::to_string(gpu.cursor_incomplete) + " renders with an incomplete match, " + std::to_string(gpu.cursor_residue) +
                   " with leftover pixels (" + std::to_string(gpu.cursor_residue_pixels) + " pixels) and " +
                   std::to_string(gpu.cursor_unrestorable) + " over an unrestorable picture");
}

uint16_t GuestWord(uint32_t va) { return *reinterpret_cast<volatile uint16_t*>(dos32_mem(va)); }

struct SaveMenu {
    sk::PreviewPtr frozen;
    const present_scene_input* before_menu = nullptr;
    std::map<int, sk::PreviewPtr> visible;
    int first = -1;
    bool open = false, rendered = false, tried_preview = false;

    void clear_rows() {
        for (auto& row : g_game_menu.rows) row = {};
        first = -1;
        visible.clear();
    }

    void capture() {
        if (frozen || g_present.gdi || (!rendered && !before_menu)) return;
        auto* scene = present_window_scene();
        if (!scene) {
            sk::Log().Warn("saves: no GPU scene for the HD preview");
            return;
        }
        int w, h;
        present_scene_target_size(scene, &w, &h);
        if ((!rendered || w <= 0 || h <= 0) && !present_scene_render_preview(scene, before_menu, g_present.render_size)) {
            sk::Log().Warn("saves: could not render the HD preview");
            return;
        }
        present_scene_target_size(scene, &w, &h);
        if (w <= 0 || h <= 0) return;
        auto image = std::make_shared<sk::SavePreview>();
        image->width = static_cast<uint32_t>(w);
        image->height = static_cast<uint32_t>(h);
        image->pixels.resize(static_cast<size_t>(w) * h);
        if (present_scene_readback(scene, image->pixels.data())) frozen = image;
        else sk::Log().Warn("saves: could not capture the Enhanced scene");
    }

    void update(bool menu, int page, const sk_menu_rows& rows) {
        const bool enhanced = g_present.renderer && !g_present.gdi;
        if (menu && !open) rendered = present_get_effective().scene_w > 0;
        open = menu;
        const int saved = sk_menu_take_saved_slot();
        if (saved >= 0) {
            clear_rows();
            capture();
            if (frozen && !sk::WriteSavePreview(g_save_roots.saves_dir, saved, *frozen))
                sk::Log().Warn("saves: could not store the Enhanced preview for slot " + std::to_string(saved));
        }
        if (!menu) {
            rendered = false;
            tried_preview = false;
            frozen.reset();
        }
        if (!menu || !enhanced || !menu_hd::has_slots(page)) {
            if (first != -1) clear_rows();
            return;
        }
        if (rows.first < 0) return;
        if (rows.first != first) {
            first = rows.first;
            g_game_menu.first_slot = first;
            for (auto it = visible.begin(); it != visible.end();) {
                if (it->first < first || it->first >= first + 3) it = visible.erase(it);
                else ++it;
            }
            for (int i = first; i < first + 3; ++i)
                if (!visible.count(i)) visible[i] = sk::ReadSavePreview(g_save_roots.saves_dir, i);
        }
        if (page == 10 && rows.editing && !tried_preview) {
            tried_preview = true;
            capture();
        }
        for (int i = 0; i < 3; ++i) {
            auto& row = g_game_menu.rows[i];
            row.name = rows.names[i];
            const bool editing = page == 10 && rows.editing && rows.selected == i;
            row.caret = editing ? rows.caret : -1;
            row.preview = editing ? frozen : visible.at(first + i);
        }
    }
};

void PrepareGameMenu(int page) {
    static gs_overlay overlay;
    static uint8_t indices[GS_PIXELS];
    uint32_t palette[GS_LUT];
    g_game_menu.page = menu_hd::page_for(g_menu_pages, page);
    if (!g_game_menu.page) return;
    g_game_menu.pixels = g_pixels;
    g_game_menu.values[0] = GuestWord(SK_MUSIC_VOLUME_VA);
    g_game_menu.values[1] = GuestWord(SK_SFX_VOLUME_VA);
    g_game_menu.values[2] = GuestWord(SK_MOUSE_SENSITIVITY_VA);
    g_game_menu.values[3] = GuestWord(menu_hd::brightness_address);
    const auto previous = g_game_menu.cursor;
    g_game_menu.cursor.w = 0;
    if (!dos32_frame_indexed(indices, GS_W, GS_H, palette)) return;
    auto locate = [&](const gs_cmd& cmd, int hot_x, int hot_y) {
        if (!menu_hd::locate(g_game_menu.cursor, cmd, palette, g_pixels)) return false;
        double x, y;
        if (!present_visual_pointer(&x, &y)) x = y = -1;
        g_game_menu.cursor.align(hot_x - cmd.x, hot_y - cmd.y, x, y);
        return true;
    };
    const bool live = gs_overlay_acquire(&overlay) != 0;
    if (live) {
        const bool found = locate(overlay.cmds[0], overlay.hot_x, overlay.hot_y);
        gs_overlay_release(&overlay);
        if (found) return;
    }
    static gs_frame flip;
    if (gs_acquire(&flip, 0)) {
        if (flip.flip == GS_FLIP_REMOVED && flip.composited_cmd.texture)
            locate(flip.composited_cmd, flip.composited.x, flip.composited.y);
        gs_release(&flip);
    }
    if (!g_game_menu.cursor.w && previous.matches(palette, g_pixels)) g_game_menu.cursor = previous;
}

int GameFrame(present_frame* frame) {
    int w = 0, h = 0;
    sk_menu_rows rows{};
    const bool menu_open = sk_game_menu_open();
    if (menu_open) {
        if (!menu_hd::read_frame(dos32_frame, g_screen, kMaxWidth, kMaxHeight, &w, &h, rows)) return 0;
    } else if (!dos32_frame(g_screen, kMaxWidth, kMaxHeight, &w, &h)) {
        g_journal_watch.no_picture(sk_journal_screen_active(nullptr, nullptr) != 0, dos32_video_mode());
        return 0;
    }
    const sk_frame_view_t view = sk_frame_view(w, h, dos32_video_mode());
    for (int y = 0; y < view.h; ++y)
        std::memcpy(g_pixels + static_cast<size_t>(y) * view.w, g_screen + static_cast<size_t>(view.y + y) * w + view.x,
                    static_cast<size_t>(view.w) * 4);
    g_view = view;
    g_effective_width = view.w;
    g_effective_height = view.h;
    if (!g_logged_frames) {
        g_logged_frames = true;
#ifdef _WIN32
        sk::Log().Info(std::string("video: presenter backend ") + (g_present.gdi ? "GDI" : "Direct3D 11"));
#else
        sk::Log().Info(std::string("video: presenter backend ") + (g_present.gdi ? "SDL renderer" : "SDL GPU"));
#endif
    }
    if (w != g_last_width || h != g_last_height) {
        g_movie_inputs = 0;
        g_last_width = w;
        g_last_height = h;
        sk::Log().Info("video: framebuffer " + FormatResolution(w, h) + ", picture " + FormatResolution(view.w, view.h) +
                       " at " + std::to_string(view.x) + "," + std::to_string(view.y));
    }
    frame->px = g_pixels;
    frame->w = view.w;
    frame->h = view.h;
    frame->bpp = 32;
    frame->pitch = view.w * 4;
    frame->pal = nullptr;
    frame->aspect_w = view.aspect_w;
    frame->aspect_h = view.aspect_h;
    frame->video_px = nullptr;
    g_game_menu.page = nullptr;
    static SaveMenu saves;
    static int visible_page = 0;
    const bool menu = w == GS_W && h == GS_H && menu_open;
    visible_page = menu ? menu_hd::visible_page(g_menu_pages, GuestWord(menu_hd::page_address), visible_page, g_pixels) : 0;
    saves.update(menu, visible_page, rows);
    if (g_present.renderer && !g_present.gdi && visible_page) PrepareGameMenu(visible_page);
    // SceneFor owns these frame references until its next call. Keep them intact throughout the menu.
    g_dialogue.caption = nullptr;
    const bool journal = sk_journal_screen_active(nullptr, nullptr) != 0;
    g_journal_watch.update(journal, view.w, view.h, dos32_video_mode());
    if (!menu) saves.before_menu = journal ? nullptr : SceneFor(w, h, &g_dialogue);
    frame->scene = !menu && g_present.renderer ? saves.before_menu : nullptr;
    if (view.w == 576 && view.h == SK_MOVIE_SRC_H && dos32_video_mode() == SK_MOVIE_MODE) {
        sk_movie_unwiden(g_pixels, view.w, g_video);
        frame->video_px = g_video;
        frame->video_w = SK_MOVIE_SRC_W;
        frame->video_h = SK_MOVIE_SRC_H;
    }
    return 1;
}

bool InMovie() { return dos32_video_mode() == SK_MOVIE_MODE; }

// A movie ends on any key or click: what reached the game while one played is logged, a few per movie.
void LogMovieInput(const std::string& what) {
    if (!g_detailed_log || !InMovie() || g_movie_inputs >= kMovieInputsLogged) return;
    ++g_movie_inputs;
    sk::Log().Info("movie: input " + what);
}

bool SkipBlocked() { return g_menu.open || sk_game_menu_open() || sk_journal_screen_active(nullptr, nullptr); }

std::atomic<bool> g_movie_skip_requested{false};
std::atomic<int> g_movie_skip_source{SK_SKIP_NONE};
sk_skip_movie_t g_movie_skip{};
unsigned g_movies_skipped = 0;

// Space or A for Skip Dialogue: true when the event is the skip's, so the game must not see it.
bool SkipButton(sk_skip_button_t& button, bool down, sk_skip_source_t source) {
    const bool press = down && !button.held;
    const sk_skip_target_t target =
        press ? sk_skip_target(sk_skip_enabled(), SkipBlocked() ? 1 : 0, InMovie() ? 1 : 0, sk_skip_dialogue_eligible())
              : SK_SKIP_FOR_NOTHING;
    const bool owned = sk_skip_press(&button, down ? 1 : 0, target, source) != 0;
    if (press && owned) {
        if (target == SK_SKIP_FOR_MOVIE) {
            g_movie_skip_source.store(static_cast<int>(source));
            g_movie_skip_requested.store(true);
        } else {
            sk_speech_wake();
        }
    }
    return owned;
}

// The movie ends on Esc, as when the player presses it: one pulse per press, whatever the source.
void MovieSkipTick() {
    const bool requested = g_movie_skip_requested.exchange(false);
    switch (sk_skip_movie_step(&g_movie_skip, requested ? 1 : 0, InMovie() ? 1 : 0, sk_skip_now_ns())) {
    case SK_SKIP_MOVIE_KEY_DOWN:
        ++g_movies_skipped;
        present_key(SK_SC_ESCAPE, 1);
        if (g_detailed_log)
            sk::Log().Info(std::string("movie: skipped by ") +
                           (g_movie_skip_source.load() == SK_SKIP_CONTROLLER ? "A" : "Space") + ", " +
                           std::to_string(g_movies_skipped) + " so far");
        break;
    case SK_SKIP_MOVIE_KEY_UP: present_key(SK_SC_ESCAPE, 0); break;
    default: break;
    }
}

sk_skip_button_t g_skip_key{}, g_skip_pad{};

void HighlightKey(int scancode, int down);
void NoteKeyboard();
bool InventoryGameKey(int scancode, int down);

void GameKey(int scancode, int down) {
    if (down) {
        char text[32];
        std::snprintf(text, sizeof text, "key 0x%X", static_cast<unsigned>(scancode));
        LogMovieInput(text);
    }
    if (down) NoteKeyboard();
    if (InventoryGameKey(scancode, down)) return;
    HighlightKey(scancode, down);
    if (scancode == SK_SC_SPACE && SkipButton(g_skip_key, down != 0, SK_SKIP_KEYBOARD)) return;
    dos32_key(scancode, down);
    // The speech loop sleeps between its ticks; a key it reads (Space, Enter) must not wait for the mixer.
    sk_speech_wake();
}

void GameMouse(int x, int y, int buttons) {
    if (buttons & ~g_mouse_buttons) NoteKeyboard();
    if (buttons & ~g_mouse_buttons) LogMovieInput("mouse button " + std::to_string(buttons & ~g_mouse_buttons));
    g_mouse_buttons = buttons;
    dos32_mouse(x + g_view.x, y + g_view.y, buttons);
}

// Dropped synthetic keys and audio underruns, at most every few seconds.
void LogHealth() {
    const double now = NowSeconds();
    if (now < g_next_health_log) return;
    g_next_health_log = now + 5.0;
    const int synthetic = present_synthetic_keys();
    if (synthetic != g_logged_synthetic) {
        sk::Log().Info("input: " + std::to_string(synthetic - g_logged_synthetic) +
                       " key message(s) without a keyboard key dropped (controller navigation keys)");
        g_logged_synthetic = synthetic;
    }
    const int underruns = audio_underruns();
    if (underruns != g_logged_underruns) {
        sk::Log().Warn("audio: " + std::to_string(underruns - g_logged_underruns) + " output underrun(s)");
        g_logged_underruns = underruns;
    }
}

// ---- Modern Inventory and Item Highlight. The panel lives on the presenter's thread; the original inventory screen keeps
// running on the game thread and makes every change itself (inventory_hook.h).

std::unordered_map<std::string, std::string> g_item_names; // lowercase OBJTYPE code -> the book's item text, UTF-8
bool g_item_names_loaded = false;

std::string BookItemText(const std::vector<std::string>& pieces) {
    std::string text;
    for (const std::string& piece : pieces) text += piece;
    std::string out;
    int depth = 0;
    for (char c : text) {
        if (c == '[') ++depth;
        else if (c == ']' && depth > 0) --depth;
        else if (!depth) out += c;
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    return out;
}

// A resource as the game finds it: a loose file in PATCH first, else group 24 of the CD or the install.
bool ReadGameResource(const std::string& name, std::string* bytes, std::string* error) {
    std::error_code ec;
    const std::filesystem::path patch = sk::ResolveNoCase(g_save_roots.game, "PATCH/" + name);
    if (std::filesystem::is_regular_file(patch, ec)) {
        std::ifstream file(patch, std::ios::binary);
        bytes->assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        if (!bytes->empty()) return true;
    }
    for (const char* relative : {"CD/DATA/GROUP24", "DATA/GROUP24"}) {
        const std::filesystem::path group = sk::ResolveNoCase(g_save_roots.game, relative);
        if (std::filesystem::is_regular_file(group, ec) && sk::ReadGroupResource(group, name, bytes, nullptr, error)) return true;
    }
    return false;
}

bool ReadBook(std::string* bytes, std::string* error) {
    if (!g_composed_book.empty()) {
        *bytes = g_composed_book;
        return true;
    }
    return ReadGameResource(sk::kBookResource, bytes, error);
}

// Each type's picture as the game's own inventory draws it, from the player's install; read when first shown.
std::array<op_picture_t, INV_TYPES> g_item_pictures{};
std::array<std::vector<uint16_t>, INV_TYPES> g_item_texels;
std::array<bool, INV_TYPES> g_item_picture_tried{};
uint32_t g_inventory_palette[256];
bool g_inventory_palette_ok = false;

void LoadItemPicture(const inv_thing_t& t) {
    if (t.type < 0 || t.type >= INV_TYPES || g_item_picture_tried[static_cast<size_t>(t.type)]) return;
    g_item_picture_tried[static_cast<size_t>(t.type)] = true;
    std::string name(t.code), bytes, error;
    if (name.empty() || t.picture < 0) return;
    for (char& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    name += ".POJ";
    std::vector<uint16_t>& texels = g_item_texels[static_cast<size_t>(t.type)];
    texels.assign(static_cast<size_t>(SK_PICTURE_MAX_SIDE) * SK_PICTURE_MAX_SIDE, 0);
    int w = 0, h = 0;
    if (!ReadGameResource(name, &bytes, &error) ||
        !sk_poj_picture(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), t.picture, &w, &h, texels.data(), texels.size())) {
        texels.clear();
        if (g_detailed_log) sk::Log().Info("inventory: no picture for " + name + " frame " + std::to_string(t.picture));
        return;
    }
    texels.resize(static_cast<size_t>(w) * h);
    texels.shrink_to_fit();
    g_item_pictures[static_cast<size_t>(t.type)] = op_picture_t{w, h, texels.data()};
}

void LoadInventoryPictures(const inv_snapshot_t& s) {
    if (!s.valid) return;
    for (int i = 0; i < s.count; ++i) LoadItemPicture(s.entry[i].thing);
    if (s.hand.item >= 0) LoadItemPicture(s.hand);
    for (int m = 0; m < INV_MEMBERS; ++m)
        for (int k = 0; s.member[m].present && k < INV_SLOTS; ++k)
            if (s.member[m].slot[k].item >= 0) LoadItemPicture(s.member[m].slot[k]);
    static uint8_t indices[GS_PIXELS];
    g_inventory_palette_ok = dos32_frame_indexed(indices, GS_W, GS_H, g_inventory_palette) != 0;
}

// The item names the game's own book gives (item_<code> { "A dwarf sword." }), in the text language it shows.
void LoadItemNames() {
    if (g_item_names_loaded) return;
    g_item_names_loaded = true;
    std::string bytes, error;
    std::vector<sk::BookRecord> raw, text;
    if (!ReadBook(&bytes, &error) || !sk::ParseBookScript(sk::BookCipher(bytes), &raw, &error)) {
        sk::Log().Warn("inventory: no item names (" + (error.empty() ? std::string("no book text") : error) + "); codes are shown");
        return;
    }
    const bool utf8 = sk::HasBookEncoding(g_text_language) && sk::BookToUtf8(g_text_language, raw, &text, &error);
    for (const sk::BookRecord& r : utf8 ? text : raw) {
        if (r.label.size() <= 5 || r.label.compare(0, 5, "item_") != 0) continue;
        std::string name = BookItemText(r.pieces);
        if (!utf8 && std::any_of(name.begin(), name.end(), [](char c) { return static_cast<unsigned char>(c) >= 0x80; })) continue;
        std::string code = r.label.substr(5);
        for (char& c : code) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (!name.empty()) g_item_names[code] = name;
    }
    sk::Log().Info("inventory: " + std::to_string(g_item_names.size()) + " item names from the book (" + g_text_language + ")");
}

const char* ItemName(void*, int, const char* code) {
    std::string key(code ? code : "");
    for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const auto found = g_item_names.find(key);
    return found != g_item_names.end() ? found->second.c_str() : code;
}

inv_ui_t g_inv_ui{};
inv_snapshot_t g_inv_snap{};
int g_inv_order[INV_MAX];
int g_inv_shown = 0;
uint32_t g_inv_visit = 0, g_inv_hidden_visit = 0;
sk_input_device_t g_input_device{}; // whose keys or buttons the prompts name
int g_pad_family = SK_PAD_FAMILY_XBOX;
bool g_pad_sending = false; // the controller's keys and mouse buttons on their way to the game
inv_switch_t g_inv_switch{};
inv_notice_t g_inv_notice{};
inv_offer_t g_inv_offers[INV_OFFERS_MAX];
std::string g_inv_status;
uint32_t g_inv_status_until = 0;
std::atomic<int> g_highlight_keys{0}; // bits of the highlight key's sides held
std::atomic<bool> g_highlight_pad{false};

bool InventoryEngaged() { return g_inv_ui.open != 0; }

bool InventoryLayout(inv_layout_t* l) {
    const present_effective e = present_get_effective();
    return e.area_w > 0 && e.area_h > 0 &&
           inv_layout(static_cast<float>(e.area_x), static_cast<float>(e.area_y), static_cast<float>(e.area_w),
                      static_cast<float>(e.area_h), static_cast<float>(present_dpi()) / 96.0f, l);
}

void InventoryStatus(const char* english) {
    g_inv_status = sk::Tr(english);
    g_inv_status_until = TickMs() + 2500;
}

// The panel is up while the original screen is, Modern Inventory is on, and the player has not asked for the classic screen;
// never over the campaign's own lesson on the inventory or a message of the game.
void InventoryUpdate() {
    uint32_t visit = 0;
    const bool active = sk_inventory_screen_active(&visit) != 0;
    inv_layout_t layout;
    const bool want = active && g_modern_inventory && !g_present.gdi && visit != g_inv_hidden_visit && !sk_inventory_lesson_screen() &&
                      !sk_message_up() && InventoryLayout(&layout);
    if (want && !g_inv_ui.open) {
        LoadItemNames();
        present_release_input();
        inv_ui_open(&g_inv_ui);
        g_inv_visit = visit;
        g_inv_status.clear();
        sk::Log().Info("inventory: Modern Inventory open");
    } else if (!want && g_inv_ui.open) {
        inv_ui_close(&g_inv_ui);
        sk::Log().Info(active ? "inventory: classic screen" : "inventory: closed");
    }
    sk_inventory_engage(want ? 1 : 0);
    if (!g_inv_ui.open) return;
    if (!sk_inventory_acquire(&g_inv_snap)) g_inv_snap.valid = 0;
    inv_filter_t filter{};
    inv_ui_filter(&g_inv_ui, &filter);
    g_inv_shown = g_inv_snap.valid ? inv_view_build(&g_inv_snap, &filter, ItemName, nullptr, g_inv_order, INV_MAX) : 0;
    inv_ui_clamp(&g_inv_ui, g_inv_shown);
    inv_ui_sync(&g_inv_ui, &g_inv_snap);
    const int entry = g_inv_shown > 0 && g_inv_ui.slot < 0 ? g_inv_order[std::clamp(g_inv_ui.cursor, 0, g_inv_shown - 1)] : -1;
    g_inv_ui.holding = g_inv_snap.valid && inv_hand_holding(&g_inv_snap);
    inv_ui_actions(&g_inv_ui, inv_offers(&g_inv_snap, entry, g_inv_ui.member, g_inv_ui.slot, g_inv_offers), entry >= 0);
    static const char* const kResults[] = {nullptr, nullptr, "The game refused that.",
                                           "A spell is ready: cast it or put it away first.",
                                           "The item went to the backpack.", "The exchange could not be finished."};
    const int result = sk_inventory_result();
    if (result > 0 && result < static_cast<int>(sizeof kResults / sizeof kResults[0]) && kResults[result]) InventoryStatus(kResults[result]);
}

// Why a thing cannot go into the slot, as the game's own hand and worn rules decide.
const char* SlotRefusal(const inv_snapshot_t& s, int member, int slot, const inv_thing_t& t) {
    if (s.spell_ready) return "A spell is ready: cast it or put it away first.";
    if (!s.doll) return "The character view is not available now.";
    if (slot < INV_SLOT_WORN0 && inv_can_hold(&s, member, &t) && inv_needs_both_hands(&s, member, slot, &t)) return "Two-handed: free the other hand first.";
    return "That item does not go there.";
}

int SlotFor(const inv_thing_t& t, int slot) { return slot >= INV_SLOT_WORN0 && inv_wear_slot(t.cls) >= 0 ? inv_wear_slot(t.cls) : slot; }

bool InventoryOffer(const inv_snapshot_t& s, int index, inv_queue_t* q, const char** refused) {
    if (index < 0 || index >= g_inv_ui.offers) return false;
    if (s.spell_ready) *refused = "A spell is ready: cast it or put it away first.";
    else if (!s.doll) *refused = "The character view is not available now.";
    const inv_offer_t& o = g_inv_offers[index];
    if (o.kind == INV_OP_EQUIP && inv_hand_holding(&s)) {
        if (s.selected != o.member) *refused = "Show that character first: put the item away and pick their name.";
        return inv_queue_equip_held(q, &s, o.member, o.slot) != 0;
    }
    if (inv_hand_holding(&s)) *refused = "Put the item in hand away first.";
    const int entry = g_inv_shown > 0 ? g_inv_order[std::clamp(g_inv_ui.cursor, 0, g_inv_shown - 1)] : -1;
    switch (o.kind) {
    case INV_OP_EQUIP: return inv_queue_equip(q, &s, entry, o.member, o.slot) != 0;
    case INV_OP_USE: return inv_queue_use(q, &s, entry, o.member) != 0;
    case INV_OP_UNEQUIP: return inv_queue_unequip(q, &s, o.member, o.slot) != 0;
    case INV_OP_GIVE: return inv_queue_give(q, &s, o.member, o.slot, o.to_member) != 0;
    default: return false;
    }
}

void InventoryCommand(const inv_command_t& c) {
    const inv_snapshot_t& s = g_inv_snap;
    inv_queue_t q{};
    if (c.cmd == INV_CMD_NONE) return;
    if (sk_inventory_busy() && c.cmd != INV_CMD_CLOSE) {
        InventoryStatus("Wait: the last move is still being made.");
        return;
    }
    bool ok = false;
    const char* refused = "The game does not allow that now.";
    switch (c.cmd) {
    case INV_CMD_PRIMARY:
        ok = inv_hand_holding(&s) ? inv_queue_store(&q, &s, c.entry) : inv_queue_take(&q, &s, c.entry);
        if (!ok && !inv_hand_holding(&s) && c.entry < 0) refused = "Select an item first.";
        break;
    case INV_CMD_STORE_END:
        ok = inv_queue_store(&q, &s, -1);
        if (!ok) refused = "Nothing is in hand.";
        break;
    case INV_CMD_DROP: ok = inv_queue_drop(&q, &s, inv_hand_holding(&s) ? -1 : c.entry); break;
    case INV_CMD_MOVE:
        ok = inv_queue_move(&q, &s, c.entry, c.target);
        if (!ok && inv_hand_holding(&s)) refused = "Put the item in hand away first.";
        break;
    case INV_CMD_CLOSE: ok = inv_queue_close(&q) != 0; break;
    case INV_CMD_OFFER: ok = InventoryOffer(s, c.entry, &q, &refused); break;
    case INV_CMD_EQUIP_TO:
    case INV_CMD_EQUIP_HELD: {
        const bool held = c.cmd == INV_CMD_EQUIP_HELD;
        const int member = c.target / INV_SLOTS;
        if (c.target < 0 || member >= INV_MEMBERS || !s.valid || (!held && (c.entry < 0 || c.entry >= s.count))) break;
        const inv_thing_t& t = held ? s.hand : s.entry[c.entry].thing;
        const int slot = SlotFor(t, c.target % INV_SLOTS);
        if (held && s.selected != member) refused = "Show that character first: put the item away and pick their name.";
        else refused = !held && inv_hand_holding(&s) ? "Put the item in hand away first." : SlotRefusal(s, member, slot, t);
        ok = held ? inv_queue_equip_held(&q, &s, member, slot) != 0 : inv_queue_equip(&q, &s, c.entry, member, slot) != 0;
        break;
    }
    default: return;
    }
    if (!ok) {
        InventoryStatus(refused);
        if (g_detailed_log) sk::Log().Info("inventory: command " + std::to_string(c.cmd) + " refused");
        return;
    }
    g_inv_status.clear();
    sk_inventory_submit(&q);
}

void InventoryResult(int result, const inv_command_t& c) {
    if (result & INV_UI_HIDE) {
        if (sk_inventory_busy()) {
            InventoryStatus("Wait: the last move is still being made.");
            return;
        }
        g_inv_hidden_visit = g_inv_visit;
        InventoryUpdate();
        return;
    }
    if (result & INV_UI_COMMAND) InventoryCommand(c);
    if (result & (INV_UI_CHANGED | INV_UI_COMMAND)) InventoryUpdate();
}

void InventoryKey(unsigned vk, int down, int repeat) {
    inv_command_t c{};
    if ((vk & 0xFFu) == 'C' && !inv_switch_key(&g_inv_switch, down, repeat) && !g_inv_ui.searching) return;
    InventoryResult(inv_ui_key(&g_inv_ui, g_inv_shown, g_inv_order, vk, down, repeat, &c), c);
}

// C on the classic screen the player asked for goes back to the modern one; the classic screen has no use for the key.
bool InventoryGameKey(int scancode, int down) {
    constexpr int kScanC = 0x2E;
    uint32_t visit = 0;
    if (scancode != kScanC) return false;
    const bool classic = sk_inventory_screen_active(&visit) && visit == g_inv_hidden_visit && g_modern_inventory && !sk_inventory_lesson_screen() &&
                         !sk_message_up();
    const bool press = inv_switch_key(&g_inv_switch, down, 0) != 0;
    if (!classic) return false;
    if (press) g_inv_hidden_visit = 0;
    return true;
}

void InventoryPointer(int event, float x, float y) {
    static const struct {
        int present, inventory;
    } kEvents[] = {{PRESENT_POINTER_MOVE, INV_POINTER_MOVE},         {PRESENT_POINTER_LEFT, INV_POINTER_PRESS},
                   {PRESENT_POINTER_LEFT_UP, INV_POINTER_RELEASE},   {PRESENT_POINTER_WHEEL_UP, INV_POINTER_WHEEL_UP},
                   {PRESENT_POINTER_WHEEL_DOWN, INV_POINTER_WHEEL_DOWN}};
    for (const auto& e : kEvents) {
        if (e.present != event) continue;
        inv_command_t c{};
        InventoryResult(inv_ui_pointer(&g_inv_ui, op_inventory_hits(), g_inv_shown, g_inv_order, e.inventory, x, y, &c), c);
        return;
    }
}

// The pad on the panel: the d-pad or the left stick move (repeating while held), the rest acts once per press.
void PadInventory(const present_pad& pad, double seconds) {
    static double held_for = 0.0;
    unsigned held = pad.buttons;
    if (pad.ly < -0.6f) held |= PRESENT_PAD_UP;
    if (pad.ly > 0.6f) held |= PRESENT_PAD_DOWN;
    if (pad.lx < -0.6f) held |= PRESENT_PAD_LEFT;
    if (pad.lx > 0.6f) held |= PRESENT_PAD_RIGHT;
    unsigned pressed = held & ~g_pad_menu_buttons;
    g_pad_menu_buttons = held;
    const unsigned moves = held & (PRESENT_PAD_UP | PRESENT_PAD_DOWN | PRESENT_PAD_LEFT | PRESENT_PAD_RIGHT);
    if (!moves || (pressed & moves)) {
        held_for = 0.0;
    } else if ((held_for += seconds) >= 0.4) {
        held_for -= 0.09;
        pressed |= moves;
    }
    if (!pressed) return;
    inv_command_t c{};
    InventoryResult(inv_ui_pad(&g_inv_ui, g_inv_shown, g_inv_order, pressed, &c), c);
}

const char* const kCategoryNames[INV_CAT_COUNT] = {"All", "Weapons", "Armor", "Consumables", "Keys", "Magic", "Misc."};
const char* const kSortNames[INV_SORT_COUNT] = {"Sort: Category", "Sort: Name", "Sort: Original"};
const char* const kSlotNames[INV_SLOTS] = {"Hand 1", "Hand 2", "Head", "Neck", "Torso", "Legs"};

struct InventoryTexts {
    std::string members[INV_MEMBERS];
    std::string offers[INV_OFFERS_MAX];
    std::string classic;
};

std::string MemberName(int member) { return std::string(sk::Tr("Character")) + " " + std::to_string(member + 1); }

void BuildParty(op_inventory_t& v, InventoryTexts& texts) {
    const inv_snapshot_t& s = g_inv_snap;
    for (int k = 0; k < INV_SLOTS; ++k) v.slot_names[k] = sk::Tr(kSlotNames[k]);
    for (int m = 0; m < INV_MEMBERS; ++m) {
        if (!s.valid || !s.member[m].present) continue;
        texts.members[m] = MemberName(m);
        v.members[m] = texts.members[m].c_str();
        for (int k = 0; k < INV_SLOTS; ++k) {
            const inv_thing_t& t = s.member[m].slot[k];
            if (t.item >= 0) v.equipped[m][k] = ItemName(nullptr, t.type, t.code);
        }
    }
    v.offers = g_inv_ui.offers;
    for (int i = 0; i < v.offers; ++i) {
        const inv_offer_t& o = g_inv_offers[i];
        std::string& text = texts.offers[i];
        switch (o.kind) {
        case INV_OP_EQUIP:
            text = o.slot == INV_SLOT_HAND0   ? sk::Tr("Hold in hand 1")
                   : o.slot == INV_SLOT_HAND1 ? sk::Tr("Hold in hand 2")
                                              : sk::Tr("Wear");
            break;
        case INV_OP_USE: text = sk::Tr("Use"); break;
        case INV_OP_UNEQUIP: text = sk::Tr("Put in the backpack"); break;
        case INV_OP_GIVE: text = std::string(sk::Tr("Give to")) + " " + MemberName(o.to_member); break;
        default: break;
        }
        if (!g_input_device.pad) text = std::to_string(i + 1) + "  " + text;
        v.offer[i] = text.c_str();
    }
    v.can_offer = s.valid && s.consistent && s.doll && !s.spell_ready && !sk_inventory_busy() &&
                  (inv_hand_free(&s) || (g_inv_ui.slot < 0 && inv_hand_holding(&s)));
}

// A button's text with its key while the keyboard is in use; the footer names the controller's buttons.
std::string WithKey(const char* english, const char* key) {
    std::string text = sk::Tr(english);
    if (!g_input_device.pad && key) text += std::string(" (") + key + ")";
    return text;
}

void BuildPrompts(op_inventory_t& v) {
    inv_prompt_t list[INV_PROMPTS_MAX];
    v.prompts = inv_prompts(&g_inv_ui, g_input_device.pad, list);
    const auto name = [](int control) { return control == INV_PAD_DPAD ? "D-pad" : sk_pad_button_name(g_pad_family, control); };
    for (int i = 0; i < v.prompts; ++i) {
        const inv_prompt_t& p = list[i];
        std::string key = sk::Tr(p.key ? p.key : name(p.control));
        if (!p.key && p.control2) key += std::string("/") + sk::Tr(name(p.control2));
        std::snprintf(v.prompt[i].key, sizeof v.prompt[i].key, "%s", key.c_str());
        v.prompt[i].action = sk::Tr(p.action);
    }
}

bool BuildInventory(op_inventory_t& v, std::vector<const char*>& names, std::string& search, std::string& hand,
                    InventoryTexts& texts) {
    if (!g_inv_ui.open || !InventoryLayout(&v.layout)) return false;
    g_inv_ui.columns = v.layout.columns;
    g_inv_ui.rows = v.layout.rows;
    inv_ui_clamp(&g_inv_ui, g_inv_shown);
    const inv_snapshot_t& s = g_inv_snap;
    names.assign(static_cast<size_t>(std::max(s.valid ? s.count : 0, 1)), nullptr);
    for (int i = 0; s.valid && i < s.count; ++i) names[static_cast<size_t>(i)] = ItemName(nullptr, s.entry[i].thing.type, s.entry[i].thing.code);
    v.snap = &s;
    v.ui = &g_inv_ui;
    v.order = g_inv_order;
    v.shown = g_inv_shown;
    v.names = names.data();
    v.title = sk::Tr("Inventory");
    for (int i = 0; i < INV_CAT_COUNT; ++i) v.tabs[i] = sk::Tr(kCategoryNames[i]);
    search = g_inv_ui.searching ? std::string(g_inv_ui.search) + "_" :
             g_inv_ui.search[0] ? std::string(g_inv_ui.search) : WithKey("Search", "F");
    v.search = search.c_str();
    v.sort = sk::Tr(kSortNames[std::clamp(g_inv_ui.sort, 0, INV_SORT_COUNT - 1)]);
    texts.classic = WithKey("Classic screen", "C");
    v.classic = texts.classic.c_str();
    const bool holding = inv_hand_holding(&s) != 0, empty_hand = inv_hand_free(&s) != 0;
    const int selected = g_inv_shown > 0 ? g_inv_order[std::clamp(g_inv_ui.cursor, 0, g_inv_shown - 1)] : -1;
    const bool usable = s.valid && s.consistent && !sk_inventory_busy();
    v.primary = sk::Tr(holding ? "Put here" : "Take");
    v.store_end = sk::Tr("Put at the end");
    v.drop = sk::Tr("Drop");
    v.can_primary = usable && (holding || (empty_hand && selected >= 0));
    v.can_store_end = usable && holding;
    v.can_drop = usable && (holding || (empty_hand && selected >= 0));
    hand = std::string(sk::Tr("Cursor item:")) + "\n" + (holding ? ItemName(nullptr, s.hand.type, s.hand.code) : sk::Tr("none"));
    v.hand = hand.c_str();
    v.empty = sk::Tr(s.valid ? "No item matches." : "Reading the inventory...");
    BuildPrompts(v);
    BuildParty(v, texts);
    LoadInventoryPictures(s);
    v.pictures = g_item_pictures.data();
    v.palette = g_inventory_palette_ok ? g_inventory_palette : nullptr;
    v.chosen = sk::Tr("(selected)");
    v.status = g_inv_status.empty() || static_cast<int>(g_inv_status_until - TickMs()) <= 0 ? nullptr : g_inv_status.c_str();
    const int member = g_inv_ui.member, slot = g_inv_ui.slot;
    if (s.valid && member >= 0 && member < INV_MEMBERS && slot >= 0 && slot < INV_SLOTS && s.member[member].slot[slot].item >= 0) {
        const inv_thing_t& t = s.member[member].slot[slot];
        std::snprintf(v.detail_title, sizeof v.detail_title, "%s", ItemName(nullptr, t.type, t.code));
        std::snprintf(v.detail, sizeof v.detail, "%s %s, %s\n%s %s", sk::Tr("Equipped:"), MemberName(member).c_str(), sk::Tr(kSlotNames[slot]),
                      sk::Tr("Category:"), sk::Tr(kCategoryNames[std::clamp(t.category, 0, INV_CAT_COUNT - 1)]));
    } else if (selected >= 0) {
        const inv_entry_t& e = s.entry[selected];
        std::snprintf(v.detail_title, sizeof v.detail_title, "%s", names[static_cast<size_t>(selected)]);
        std::string detail = std::string(sk::Tr("Category:")) + " " + sk::Tr(kCategoryNames[std::clamp(e.thing.category, 0, INV_CAT_COUNT - 1)]);
        if (e.count > 1) detail += "\n" + std::string(sk::Tr("Quantity:")) + " " + std::to_string(e.count);
        const int slot_bits = e.thing.cls & (INV_CLASS_WORN | INV_CLASS_WEAPON | INV_CLASS_MISSILE);
        std::string equipped;
        for (int m = 0; slot_bits && m < INV_MEMBERS; ++m) {
            if (!s.member[m].present) continue;
            for (int k = 0; k < INV_SLOTS; ++k) {
                const inv_thing_t& t = s.member[m].slot[k];
                if (t.item < 0 || !(t.cls & slot_bits)) continue;
                char line[160];
                std::snprintf(line, sizeof line, "\n%s %d: %s", sk::Tr("Character"), m + 1, ItemName(nullptr, t.type, t.code));
                equipped += line;
            }
        }
        if (!equipped.empty()) detail += "\n\n" + std::string(sk::Tr("Equipped now:")) + equipped;
        std::snprintf(v.detail, sizeof v.detail, "%s", detail.c_str());
    }
    return true;
}

// Item Highlight while the option is on or its key or button is held.
bool HighlightWanted() { return g_item_highlight || g_highlight_keys.load() != 0 || g_highlight_pad.load(); }

void HighlightKey(int scancode, int down) {
    static const int kScancodes[][2] = {{0x38, 0xE038}, {0x1D, 0xE01D}, {0x2A, 0x36}};
    const int choice = g_highlight_key;
    if (choice < 0 || choice >= 3) return;
    for (int side = 0; side < 2; ++side)
        if (scancode == kScancodes[choice][side]) {
            if (down) g_highlight_keys.fetch_or(1 << side);
            else g_highlight_keys.fetch_and(~(1 << side));
        }
}

// The outline comes from the newest recorded frame: which sprite drew each pixel, in either renderer.
void HighlightHud(op_hud_t& hud) {
    static ih_map_t map;
    static gs_frame frame;
    static io_scene_t scene;
    static io_outline_t outline;
    static bool have_scene = false;
    static unsigned unmatched_logged = 0;
    static int last_unmatched = 0;
    {
        std::lock_guard<std::mutex> lock(g_highlight_lock);
        hud.items = g_highlight_view;
        map = g_highlight_map;
    }
    hud.highlight = 1;
    hud.map_items = &map;
    if (!hud.items.count) return;
    LoadItemNames();
    if (gs_acquire(&frame, have_scene ? scene.serial : 0)) {
        io_scene_from(&frame, &scene);
        gs_release(&frame);
        have_scene = true;
    }
    if (!have_scene) return;
    io_outline(&scene, &hud.items, &outline);
    hud.outline = &outline;
    if (g_detailed_log && outline.unmatched != last_unmatched && unmatched_logged < 16) {
        ++unmatched_logged;
        sk::Log().Info("highlight: " + std::to_string(outline.unmatched) + " of " + std::to_string(hud.items.count) +
                       " floor items have no sprite in the recorded frame; no outline is drawn for them");
    }
    last_unmatched = outline.unmatched;
    if (hud.items.hovered >= 0) {
        const ih_item_t& it = hud.items.item[hud.items.hovered];
        std::snprintf(hud.item_name, sizeof hud.item_name, "%s", ItemName(nullptr, it.type, it.code));
    }
}

// ---- the Map & Objectives panel: opened over dungeon gameplay whatever the HUD settings are; while open, keys, clicks and
// buttons are its

void CloseMap(const char* why) {
    if (!g_map.open) return;
    wp_map_close(&g_map);
    sk::Log().Info(std::string("map: closed") + (why ? std::string(" (") + why + ")" : std::string()));
}

bool OpenMap(const char* via) {
    if (g_map.open || g_menu.open || InventoryEngaged() || g_present.gdi || !g_map_allowed || !g_nav_view.valid) return false;
    present_release_input();
    wp_map_open(&g_map, &g_nav_view);
    sk::Log().Info(std::string("map: open (") + via + "), level " + std::to_string(g_nav_view.level) + ", party at " +
                   std::to_string(g_nav_view.x) + "," + std::to_string(g_nav_view.y));
    return true;
}

int MapAvailable() { return !g_present.gdi; }

std::string Cell(int x, int y) { return std::to_string(x) + "," + std::to_string(y); }

void MapResult(int result) {
    if (result == WP_MAP_CLOSED) sk::Log().Info("map: closed");
}

// The pad on the open map: the d-pad or the left stick move the cursor (repeating while held), the rest acts once per press.
void PadMap(const present_pad& pad, double seconds) {
    static double held_for = 0.0;
    unsigned held = pad.buttons;
    if (pad.ly < -0.6f) held |= PRESENT_PAD_UP;
    if (pad.ly > 0.6f) held |= PRESENT_PAD_DOWN;
    if (pad.lx < -0.6f) held |= PRESENT_PAD_LEFT;
    if (pad.lx > 0.6f) held |= PRESENT_PAD_RIGHT;
    unsigned pressed = held & ~g_pad_menu_buttons;
    g_pad_menu_buttons = held;
    const unsigned moves = held & (PRESENT_PAD_UP | PRESENT_PAD_DOWN | PRESENT_PAD_LEFT | PRESENT_PAD_RIGHT);
    if (!moves || (pressed & moves)) {
        held_for = 0.0;
    } else if ((held_for += seconds) >= 0.4) {
        held_for -= 0.09;
        pressed |= moves;
    }
    MapResult(wp_map_pad(&g_map, &g_nav_view, pressed));
}

// View opens the map unless it is bound to one of the remappable actions.
bool PadBackFree() {
    for (int i = 0; i < SK_PAD_ACT_COUNT; ++i)
        if (g_pad_config.bind[i] == SK_PAD_BACK) return false;
    return true;
}

// The pad drives the open menu: the d-pad or the left stick move, A changes, B closes.
void PadMenu(const present_pad& pad) {
    unsigned held = pad.buttons;
    if (pad.ly < -0.6f) held |= PRESENT_PAD_UP;
    if (pad.ly > 0.6f) held |= PRESENT_PAD_DOWN;
    if (pad.lx < -0.6f) held |= PRESENT_PAD_LEFT;
    if (pad.lx > 0.6f) held |= PRESENT_PAD_RIGHT;
    const unsigned pressed = held & ~g_pad_menu_buttons;
    g_pad_menu_buttons = held;
    static const struct {
        unsigned bit, vk;
    } kMap[] = {{PRESENT_PAD_UP, VK_UP},     {PRESENT_PAD_DOWN, VK_DOWN}, {PRESENT_PAD_LEFT, VK_LEFT},
                {PRESENT_PAD_RIGHT, VK_RIGHT}, {PRESENT_PAD_A, VK_RETURN}, {PRESENT_PAD_B, VK_ESCAPE}};
    for (const auto& m : kMap) {
        if (!(pressed & m.bit)) continue;
        sm_values_t v = MenuValues();
        const int result = sm_key(&g_menu, &v, m.vk, 1, 0);
        sm_key(&g_menu, &v, m.vk, 0, 0);
        MenuResult(result, v);
    }
}

void GameAction(int action);

// View + Menu together open or close the F10 menu; both stay away from the game until let go.
bool PadMenuChord(bool live, const present_pad& pad) {
    static unsigned previous = 0;
    const unsigned held = live ? pad.buttons : 0;
    const bool chord = sk_pad_menu_chord(previous, held) != 0;
    previous = held;
    if (!chord) return false;
    present_release_input();
    if (g_map.open) CloseMap(nullptr);
    GameAction(PRESENT_ACTION_MENU);
    g_pad_held_from_menu = held;
    g_pad_menu_buttons = held;
    return true;
}

// The last device used, for the prompts; a controller unplugged leaves the keyboard's.
void NoteController(bool live, const present_pad& pad) {
    if (!live) {
        if (g_input_device.pad) sk_input_keyboard(&g_input_device);
        g_input_device.buttons = 0;
        return;
    }
    const int family = g_pad_family;
    g_pad_family = pad.family;
    const sk_pad_input_t in{pad.lx, pad.ly, pad.rx, pad.ry, pad.lt, pad.rt, pad.buttons, 0};
    const bool changed = g_pad_config.enabled && sk_input_pad(&g_input_device, &in, &g_pad_config);
    if (changed || (g_input_device.pad && family != g_pad_family))
        sk::Log().Info(std::string("input: prompts for the controller (") + sk_pad_family_name(g_pad_family) + ")");
}

struct PadSending {
    PadSending() { g_pad_sending = true; }
    ~PadSending() { g_pad_sending = false; }
};

void NoteKeyboard() {
    if (!g_pad_sending && sk_input_keyboard(&g_input_device)) sk::Log().Info("input: prompts for the keyboard and mouse");
}

void PadTick(double seconds) {
    present_pad pad;
    const bool live = present_pad_read(&pad) != 0;
    NoteController(live, pad);
    if (PadMenuChord(live, pad)) return;
    const PadSending sending;
    if (g_menu.open || g_map.open || InventoryEngaged()) {
        sk_pad_output_t out;
        sk_pad_update(&g_pad, &g_pad_config, nullptr, 0.0, g_view.w, &out); // the game's pad keys let go
        for (int i = 0; i < out.key_count; ++i) present_key(out.key[i].scancode, out.key[i].down);
        present_pad_buttons(0);
        g_highlight_pad = false;
        if (live && g_menu.open) PadMenu(pad);
        else if (live && g_pad_config.enabled && g_map.open) PadMap(pad, seconds);
        else if (live && g_pad_config.enabled) PadInventory(pad, seconds);
        g_pad_held_from_menu = live ? pad.buttons : 0;
        SkipButton(g_skip_pad, false, SK_SKIP_CONTROLLER);
        return;
    }
    const unsigned previous = g_pad_menu_buttons;
    g_pad_held_from_menu &= live ? pad.buttons : 0;
    g_pad_menu_buttons = live ? pad.buttons : 0;
    unsigned buttons = live ? pad.buttons & ~g_pad_held_from_menu : 0;
    if ((buttons & ~previous & PRESENT_PAD_BACK) && g_pad_config.enabled && MapAvailable() && PadBackFree() && OpenMap("View")) {
        g_pad_held_from_menu = pad.buttons;
        return;
    }
    if (SkipButton(g_skip_pad, (buttons & PRESENT_PAD_A) != 0, SK_SKIP_CONTROLLER)) buttons &= ~PRESENT_PAD_A;
    sk_pad_input_t in{pad.lx, pad.ly, pad.rx, pad.ry, pad.lt, pad.rt, buttons, sk_game_menu_open() || sk_journal_screen_active(nullptr, nullptr)};
    sk_pad_output_t out;
    sk_pad_update(&g_pad, &g_pad_config, live ? &in : nullptr, seconds, g_view.w, &out);
    g_highlight_pad = ((g_pad.actions >> SK_PAD_ACT_HIGHLIGHT) & 1) != 0;
    for (int i = 0; i < out.key_count; ++i) present_key(out.key[i].scancode, out.key[i].down);
    if (out.dx != 0.0 || out.dy != 0.0) present_pad_pointer(out.dx, out.dy);
    present_pad_buttons(out.mouse_buttons);
}

// The Options menu's Music, Sound FX and Mouse Sensitivity, which the game reads from CONFIG at start and never writes: a
// change the player made is written there once it has settled, and at exit.
double g_options_due = 0.0;

void WriteGameOptions() {
    g_options_due = 0.0;
    sk::GameOptions options;
    options.music = sk_option_clamp(GuestWord(SK_MUSIC_VOLUME_VA));
    options.sfx = sk_option_clamp(GuestWord(SK_SFX_VOLUME_VA));
    options.mouse = sk_option_clamp(GuestWord(SK_MOUSE_SENSITIVITY_VA));
    std::string error;
    if (sk::UpdateGameConfigFile(g_save_roots.config_dir / "CONFIG", g_save_roots.game / "CONFIG", options, &error))
        sk::Log().Info("config: music_vol=" + std::to_string(options.music) + " sfx_vol=" + std::to_string(options.sfx) +
                       " mouse_sen=" + std::to_string(options.mouse));
    else
        sk::Log().Warn("config: " + error);
}

// Mouse Sensitivity as the Options menu shows it: the pointer's speed in percent of the neutral setting.
int PointerPercent() { return sk_mouse_percent(GuestWord(SK_MOUSE_SENSITIVITY_VA)); }

int GamePointer(sk_game_pointer_t* g) {
    if (dos32_video_mode() != 0x13 || !GuestWord(SK_CURSOR_INSTALLED_VA) || !GuestWord(SK_CURSOR_ENABLED_VA) ||
        GuestWord(SK_CURSOR_LOCKED_VA))
        return 0;
    if (GuestWord(SK_CURSOR_SCALE_SET_VA) && GuestWord(SK_CURSOR_SCALE_VA) != SK_CURSOR_SCALE_HALVED) return 0;
    g->x = GuestWord(SK_CURSOR_X_VA) - g_view.x;
    g->y = GuestWord(SK_CURSOR_Y_VA) - g_view.y;
    g->min_x = GuestWord(SK_CURSOR_MIN_X_VA) - g_view.x;
    g->max_x = GuestWord(SK_CURSOR_MAX_X_VA) - g_view.x;
    g->min_y = GuestWord(SK_CURSOR_MIN_Y_VA) - g_view.y;
    g->max_y = GuestWord(SK_CURSOR_MAX_Y_VA) - g_view.y;
    return 1;
}

void LogMouseSensitivity() {
    static int logged = -1;
    const int setting = sk_option_clamp(GuestWord(SK_MOUSE_SENSITIVITY_VA));
    if (setting == logged || !g_detailed_log) return;
    sk::Log().Info("input: Mouse Sensitivity " + std::to_string(logged) + " -> " + std::to_string(setting) + ": the pointer's moves at " +
                   std::to_string(sk_mouse_percent(setting)) + "% (the controller's cursor speed is separate)");
    logged = setting;
}

void PersistGameOptions() {
    const double now = NowSeconds();
    if (sk_options_take_changed()) g_options_due = now + 0.5;
    if (g_options_due > 0.0 && now >= g_options_due) WriteGameOptions();
}

void GameTick(double seconds) {
    MovieSkipTick();
    sk_sos_audio_tick();
    PersistGameOptions();
    LogMouseSensitivity();
    PadTick(seconds);
    LogHealth();
    fps_counter_idle(&g_fps, QpcNow());
    // Presentation follows the monitor (60 Hz when Windows does not say): the game's 70 Hz clock is its own either way.
    int limit = present_refresh_rate();
    if (limit <= 0) limit = 60;
    double now = NowSeconds();
    if (g_last_tick > 0.0) {
        double wait = g_last_tick + 1.0 / limit - now;
        if (wait > 0.0 && wait < 0.2) std::this_thread::sleep_for(std::chrono::duration<double>(wait));
    }
    g_last_tick = NowSeconds();
}

void LogEffectiveVideo() {
    static present_effective last = {-1, -1, -1, -1, -1, -1, -1};
    const present_effective now = present_get_effective();
    if (now.scene_w == last.scene_w && now.scene_h == last.scene_h && now.filter == last.filter && now.area_w == last.area_w &&
        now.area_h == last.area_h)
        return;
    last = now;
    const std::string picture = now.scene_w ? "Enhanced scene target " + std::to_string(now.scene_w) + "x" + std::to_string(now.scene_h)
                                             : "Original framebuffer";
    sk::Log().Info("video: effective: " + picture + ", filter " + keys::kFilters[now.filter].key + ", picture area " +
                   std::to_string(now.area_w) + "x" + std::to_string(now.area_h) + " (selected renderer " +
                   (g_present.renderer ? "enhanced " + std::string(keys::kRenderResolutions[g_present.render_size].key) : "original") + ")");
}

std::atomic<uint64_t> g_frames_presented{0};

uint64_t FramesPresented() { return g_frames_presented.load(std::memory_order_relaxed); }

void GamePresented() {
    g_frames_presented.fetch_add(1, std::memory_order_relaxed);
    fps_counter_present(&g_fps, QpcNow());
    LogEffectiveVideo();
}

void GameChanged() { StorePresentSettings(); }

void GameAction(int action) {
    if (action == PRESENT_ACTION_FRAME_COUNTER) {
        g_frame_counter = !g_frame_counter;
        sk::Log().Info(std::string("input: frame counter ") + (g_frame_counter ? "on" : "off"));
        StorePresentSettings();
    } else if (action == PRESENT_ACTION_SCENE_CAPTURE) {
        static uint32_t last_request = 0;
        const uint32_t now = TickMs();
        if (last_request && now - last_request < 1500) return;
        last_request = now;
        g_scene_capture_requested = true;
        sk::Log().Info("capture: requested");
    } else if (action == PRESENT_ACTION_MAP) {
        if (g_map.open) CloseMap(nullptr);
        else if (!OpenMap("F1") && g_detailed_log) sk::Log().Info("map: not available here");
    } else if (action == PRESENT_ACTION_MENU) {
        if (g_present.gdi) {
            g_gdi_menu_note_until = TickMs() + 4000;
            sk::Log().Info("menu: unavailable with GDI");
            return;
        }
        if (g_menu.open) sm_close(&g_menu);
        else sm_open(&g_menu);
        sk::Log().Info(std::string("menu: ") + (g_menu.open ? "open" : "closed"));
    }
}

// The title bar: the resolution the picture is drawn at and the frames the window presents. With GDI, which draws no overlay,
// the frame counter goes there too.
const char* GameNote() {
    static char note[96];
    if (const char* message = sk_message_text()) return message;
    if (g_present.gdi && static_cast<int>(g_gdi_menu_note_until - TickMs()) > 0)
#ifdef _WIN32
        return "the F10 menu needs Direct3D 11";
#else
        return "the F10 menu needs SDL GPU (Vulkan)";
#endif
    size_t used = 0;
    note[0] = 0;
    if (g_resolution_title && g_effective_width > 0)
        used += static_cast<size_t>(std::snprintf(note, sizeof note, "%dx%d", g_effective_width, g_effective_height));
    if ((g_fps_title || (g_present.gdi && g_frame_counter)) && g_fps.fps > 0.0) {
        char fps[32];
        fps_counter_text(g_fps.fps, fps, sizeof fps);
        std::snprintf(note + used, sizeof note - used, "%s%s", used ? " | " : "", fps);
    }
    return note[0] ? note : nullptr;
}

const char* ItemHelp(int item) {
    switch (item) {
    case SM_DISPLAY_MODE: return "Borderless Fullscreen fills the monitor.";
    case SM_PRESENTATION: return "Letterbox keeps the original shape. Stretch fills the window.";
    case SM_VSYNC: return "On prevents tearing.";
    case SM_RENDERER: return "Enhanced composes the dungeon from its sprites on the GPU.";
    case SM_RENDER_RESOLUTION: return "The size Enhanced composes at, 4:3.";
    case SM_FILTER: return "How the original pixels are scaled. The hotkey steps to the next filter.";
    case SM_INTEGER: return "Whole multiples of the original pixels, with black borders.";
    case SM_VIVID: return "More saturated colors.";
    case SM_VIDEO: return "Movies: block edges softened, one smooth scale.";
    case SM_FPS_TITLE: return "The presented frame rate in the window title.";
    case SM_RESOLUTION_TITLE: return "The resolution the picture is drawn at, in the window title.";
    case SM_FRAME_COUNTER: return "The presented frame rate in the corner.";
    case SM_SKIP_DIALOGUE: return "Press A or Space to advance dialogue pages or skip videos.";
    case SM_VIDEO_SUBTITLES: return "Shows subtitles in the chosen language over the movies, where people speak.";
    case SM_ORIGINAL_FM: return "Classic Sound Blaster FM music synthesis.";
    case SM_MODERN_INVENTORY: return "The backpack as a grid with categories, search and drag and drop. C shows the original screen.";
    case SM_ITEM_HIGHLIGHT: return "Outlines the items on the floor in view, marks the ones seen on the minimap and names the one under the cursor. Display only.";
    case SM_COMPASS: return "A compass at the top of the game picture that turns with the party.";
    case SM_MINIMAP: return "A minimap of the explored dungeon in the bottom left corner, turning with the party.";
    case SM_REVEAL_MAP: return "Reveals unexplored areas on the minimap without changing your save or in-game exploration progress.";
    case SM_WAYPOINTS: return "The current objective's marker on the compass and minimap, with its distance in steps.";
    case SM_WAYPOINT_ROUTE: return "The way to the objective on the minimap and the next step under the compass. Needs Enable Waypoints.";
    case SM_OBJECTIVE_TEXT: return "The current objective under the compass. F1 or View shows the Map & Objectives panel anytime.";
    case SM_SHOW_ENEMY_HEALTH: return "Shows the health of the enemies in reach as a bar. Display only: the game is not changed.";
    case SM_INFINITE_HEALTH: return "Prevents the player from losing health or dying from damage.";
    case SM_INFINITE_ALLY_HEALTH: return "Prevents the companions in your party from losing health or dying from damage.";
    case SM_UNLOCK_DOORS: return "Allows locked doors to be opened without keys while preserving essential story events.";
    case SM_UNARMED_DAMAGE: return "Makes unarmed attacks deal damage even against armored enemies. Works with Damage Multiplier.";
    case SM_DAMAGE_MULTIPLIER: return "Multiplies the damage Drake deals to enemies after armor. Zero damage stays zero. 1x is the original game.";
    default: return nullptr;
    }
}

// The share of the HUD left while the game's cursor (its 50 x 50 canvas around the hotspot) is over a box: the cursor stays
// in sight, and the HUD never takes a click.
float CursorFade(const present_effective& e, float x0, float y0, float x1, float y1) {
    double fx, fy;
    if (!present_visual_pointer(&fx, &fy)) return 1.0f;
    constexpr double kHotspot = static_cast<int>(GS_CURSOR_HOTSPOT), kSize = static_cast<int>(GS_CURSOR_SIZE);
    const double sx = static_cast<double>(e.area_w) / static_cast<int>(GS_W);
    const double sy = static_cast<double>(e.area_h) / static_cast<int>(GS_H);
    const double left = e.area_x + (fx - kHotspot) * sx, top = e.area_y + (fy - kHotspot) * sy;
    const double right = left + kSize * sx, bottom = top + kSize * sy;
    return right < x0 || left > x1 || bottom < y0 || top > y1 ? 1.0f : 0.3f;
}

std::string RouteNote(const route_t& r) {
    std::string note;
    if (r.count > 1 && (r.step[1] & ROUTE_STEP_PASSAGE)) note += std::string(", ") + ob_text(OB_TEXT_ACTION_PUSH, g_ob_lang);
    if (r.doors) note += std::string(", ") + ob_text(OB_TEXT_DOOR, g_ob_lang);
    if (r.unproven) note += std::string(", ") + ob_text(OB_TEXT_LOCKED, g_ob_lang);
    if (r.unexplored) note += std::string(", ") + ob_text(OB_TEXT_UNEXPLORED, g_ob_lang);
    return note;
}

std::string ActionText(const ob_goal_t& g) {
    ob_text_t text = OB_TEXT_ACTION_TAKE;
    switch (g.action) {
    case GT_ACTION_USE_KEY: text = OB_TEXT_ACTION_KEY; break;
    case GT_ACTION_TAKE_ITEM:
        text = g.how == OB_HOW_CONTAINER ? OB_TEXT_ACTION_TAKE_CHEST :
               g.how == OB_HOW_FLOOR ? OB_TEXT_ACTION_TAKE_PRIMROSE : OB_TEXT_ACTION_TAKE;
        break;
    case GT_ACTION_STRIKE: text = g.item ? OB_TEXT_ACTION_STRIKE_ITEM : OB_TEXT_ACTION_STRIKE; break;
    case GT_ACTION_WARP: text = g.item ? OB_TEXT_ACTION_WARP_ITEM : OB_TEXT_ACTION_WARP; break;
    case GT_ACTION_DROP_PRIMROSE: text = OB_TEXT_ACTION_DROP_PRIMROSE; break;
    case GT_ACTION_DEFEAT_ICE_QUEEN: text = OB_TEXT_ACTION_DEFEAT_ICE_QUEEN; break;
    case GT_ACTION_JUMP_PIT: text = OB_TEXT_ACTION_JUMP_PIT; break;
    case GT_ACTION_FALL_PLATE: text = OB_TEXT_ACTION_FALL_PLATE; break;
    case GT_ACTION_CLIMB_LADDER: text = OB_TEXT_ACTION_CLIMB_LADDER; break;
    case GT_ACTION_RISE_WITH_ORB: text = OB_TEXT_ACTION_RISE_WITH_ORB; break;
    case GT_ACTION_TAKE_PALACE_KEY: text = OB_TEXT_ACTION_TAKE_PALACE_KEY; break;
    case GT_ACTION_TAKE_DAISY_CHAIN: text = OB_TEXT_ACTION_TAKE_DAISY_CHAIN; break;
    case GT_ACTION_TRADE_FOR_CLOVER: text = OB_TEXT_ACTION_TRADE_FOR_CLOVER; break;
    case GT_ACTION_FIND_FIREBOLT: text = OB_TEXT_ACTION_FIND_FIREBOLT; break;
    case GT_ACTION_READ_FIREBOLT: text = OB_TEXT_ACTION_READ_FIREBOLT; break;
    case GT_ACTION_INSCRIBE_FIREBOLT: text = OB_TEXT_ACTION_INSCRIBE_FIREBOLT; break;
    case GT_ACTION_CHARGE_RUNECASTER: text = OB_TEXT_ACTION_CHARGE_RUNECASTER; break;
    case GT_ACTION_TAKE_CLOVER: text = OB_TEXT_ACTION_TAKE_CLOVER; break;
    case GT_ACTION_WOLF_BUTTON: text = OB_TEXT_ACTION_WOLF_BUTTON; break;
    case GT_ACTION_EXTINGUISH_EAGLE_FIRE: text = OB_TEXT_ACTION_EXTINGUISH_EAGLE_FIRE; break;
    case GT_ACTION_TAKE_WOLF_KEY: text = OB_TEXT_ACTION_TAKE_WOLF_KEY; break;
    case GT_ACTION_TAKE_EAGLE_KEY: text = OB_TEXT_ACTION_TAKE_EAGLE_KEY; break;
    case GT_ACTION_PALACE_BUTTON: text = OB_TEXT_ACTION_PALACE_BUTTON; break;
    case GT_ACTION_PLACE_ORB: text = OB_TEXT_ACTION_PLACE_ORB; break;
    case GT_ACTION_TAKE_BACK_ORB: text = OB_TEXT_ACTION_TAKE_BACK_ORB; break;
    case GT_ACTION_FIND_ORB: text = OB_TEXT_ACTION_FIND_ORB; break;
    case GT_ACTION_WAIT_PORTCULLIS: text = OB_TEXT_ACTION_WAIT_PORTCULLIS; break;
    case GT_ACTION_CROSS_PORTCULLIS: text = OB_TEXT_ACTION_CROSS_PORTCULLIS; break;
    case GT_ACTION_TAKE_PALACE_SYMBOL: text = OB_TEXT_ACTION_TAKE_PALACE_SYMBOL; break;
    case GT_ACTION_PLACE_PALACE_SYMBOL: text = OB_TEXT_ACTION_PLACE_PALACE_SYMBOL; break;
    case GT_ACTION_SHRINK_MARIF: text = OB_TEXT_ACTION_SHRINK_MARIF; break;
    case GT_ACTION_GET_MIRROR_SHARD: text = OB_TEXT_ACTION_GET_MIRROR_SHARD; break;
    case GT_ACTION_OPEN_TOWER: text = g.item ? OB_TEXT_ACTION_USE_MIRROR_SHARD : OB_TEXT_ACTION_OPEN_TOWER; break;
    case GT_ACTION_TOWER_STAIRS: text = OB_TEXT_ACTION_TOWER_STAIRS; break;
    case GT_ACTION_GATEKEEPER_NO: text = OB_TEXT_ACTION_GATEKEEPER_NO; break;
    case GT_ACTION_GATEKEEPER_YES: text = OB_TEXT_ACTION_GATEKEEPER_YES; break;
    case GT_ACTION_GATEKEEPER_TALK: text = OB_TEXT_ACTION_GATEKEEPER_TALK; break;
    case GT_ACTION_LEARN_SHRINK: text = OB_TEXT_ACTION_LEARN_SHRINK; break;
    case GT_ACTION_ARM_CAGE: text = OB_TEXT_ACTION_ARM_CAGE; break;
    case GT_ACTION_CAPTURE_SHADOWKING: text = OB_TEXT_ACTION_CAPTURE_SHADOWKING; break;
    case GT_ACTION_TAKE_RED_EYE: text = OB_TEXT_ACTION_TAKE_RED_EYE; break;
    case GT_ACTION_INSTALL_CYLINDER: text = OB_TEXT_ACTION_INSTALL_CYLINDER; break;
    case GT_ACTION_DRAIN_SEWERS: text = OB_TEXT_ACTION_DRAIN_SEWERS; break;
    case GT_ACTION_PLACE_SEWER_STATUE: text = OB_TEXT_ACTION_PLACE_SEWER_STATUE; break;
    case GT_ACTION_TAKE_THROGGI_KEY: text = OB_TEXT_ACTION_TAKE_THROGGI_KEY; break;
    case GT_ACTION_USE_THROGGI_KEY: text = OB_TEXT_ACTION_USE_THROGGI_KEY; break;
    case GT_ACTION_OPEN_DOMBUR_GATE: text = OB_TEXT_ACTION_OPEN_DOMBUR_GATE; break;
    case GT_ACTION_RESCUE_DOMBUR: text = OB_TEXT_ACTION_RESCUE_DOMBUR; break;
    case GT_ACTION_FACE_SHADOWKING: text = OB_TEXT_ACTION_FACE_SHADOWKING; break;
    case GT_ACTION_WAIT_CAGE_RESET: text = OB_TEXT_ACTION_WAIT_CAGE_RESET; break;
    case GT_ACTION_ASK_FARLI_BARRIER: text = OB_TEXT_ACTION_ASK_FARLI_BARRIER; break;
    case GT_ACTION_TALK_TO_SMITH: text = OB_TEXT_ACTION_TALK_TO_SMITH; break;
    case GT_ACTION_RECOVER_STORED_ITEM: text = OB_TEXT_ACTION_RECOVER_STORED_ITEM; break;
    case GT_ACTION_INSCRIBE_SHRINK: text = OB_TEXT_ACTION_INSCRIBE_SHRINK; break;
    case GT_ACTION_RECRUIT_FARLI: text = OB_TEXT_ACTION_RECRUIT_FARLI; break;
    case GT_ACTION_FARLI_DOOR: text = OB_TEXT_ACTION_FARLI_DOOR; break;
    case GT_ACTION_ASK_CHISEL: text = OB_TEXT_ACTION_ASK_CHISEL; break;
    case GT_ACTION_CHISEL_FLINT: text = OB_TEXT_ACTION_CHISEL_FLINT; break;
    case GT_ACTION_TAKE_CHISEL: text = OB_TEXT_ACTION_TAKE_CHISEL; break;
    case GT_ACTION_TAKE_FLINT: text = OB_TEXT_ACTION_TAKE_FLINT; break;
    case GT_ACTION_TRADE_FLINT: text = OB_TEXT_ACTION_TRADE_FLINT; break;
    case GT_ACTION_GET_KEY_HALF: text = OB_TEXT_ACTION_GET_KEY_HALF; break;
    case GT_ACTION_OFFER_KEY_HALF: text = OB_TEXT_ACTION_OFFER_KEY_HALF; break;
    case GT_ACTION_GET_REPAIRED_KEY: text = OB_TEXT_ACTION_GET_REPAIRED_KEY; break;
    case GT_ACTION_RELEASE_KITCHEN_ANTS: text = OB_TEXT_ACTION_RELEASE_KITCHEN_ANTS; break;
    case GT_ACTION_TAKE_BRONZE_KEY: text = OB_TEXT_ACTION_TAKE_BRONZE_KEY; break;
    case GT_ACTION_TAKE_KHULL_ORBS: text = OB_TEXT_ACTION_TAKE_KHULL_ORBS; break;
    case GT_ACTION_RECOVER_CAGE_SYMBOLS: text = OB_TEXT_ACTION_RECOVER_CAGE_SYMBOLS; break;
    default: break;
    }
    std::string message = ob_text(text, g_ob_lang);
    const auto orb = message.find("%s");
    if (orb != std::string::npos) message.replace(orb, 2, ob_orb_name(g.item, g_ob_lang));
    return message;
}

void LogRoute(double seconds) {
    static const char* const kKind[] = {"none", "its place", "stairway", "unknown", "a proven action"};
    static const char* const kHow[] = {"", ", where it lies", ", where the level creates it", ", its container",
                                       ", where its carrier starts"};
    const ob_objective_t* o = ob_at(g_ob_view.current);
    if (!g_detailed_log || !o) return;
    std::string line = "objectives: " + std::string(o->id) + " on level " + std::to_string(g_nav_view.level) + " leads to " +
                       kKind[g_ob_goal.kind];
    if (g_ob_goal.kind == OB_GOAL_HERE) line += std::string(g_ob_goal.live ? " (item table" : " (objective table") + kHow[g_ob_goal.how] + ")";
    if (g_ob_goal.kind == OB_GOAL_STAIRS) line += " towards level " + std::to_string(g_ob_goal.via);
    if (g_ob_goal.kind == OB_GOAL_ACTION) line += std::string(" (") + ActionText(g_ob_goal) + ")";
    if (g_ob_goal.reason != OB_REASON_NONE) line += std::string(": ") + ob_reason_text(g_ob_goal.reason);
    if (g_ob_goal.goals.count)
        line += " at " + Cell(g_ob_goal.marker_x, g_ob_goal.marker_y) + " (" + std::to_string(g_ob_goal.goals.count) +
                " cells to stand on)";
    const route_t& r = g_waypoint.route;
    if (wp_status(&g_waypoint, &g_nav_view) == WP_STATUS_ROUTE)
        line += "; " + std::string(r.unproven ? "conditional" : "confirmed") + " route of " + std::to_string(r.steps) + " steps to " +
                Cell(r.x[r.count - 1], r.y[r.count - 1]) + " (tier " + std::to_string(r.tier) + ", " + std::to_string(r.doors) +
                " doors, " + std::to_string(r.unproven) + " never seen open, " + std::to_string(r.locked) + " maybe locked, " +
                std::to_string(r.unlocked) + " opened by Unlock All Doors, " + std::to_string(r.passages) + " pushed walls, " +
                std::to_string(r.unexplored) + " unexplored, " + std::to_string(r.examined) + " cells examined, " +
                std::to_string(seconds * 1e6) + " us)";
    else if (g_ob_goal.goals.count) {
        char why[256];
        gt_diagnose(&g_ob_aim.work, &g_nav_view, &g_ob_goal.goals, why, sizeof why);
        line += "; no route: blocked from " + Cell(g_nav_view.x, g_nav_view.y) + " (" + why + ")";
    }
    sk::Log().Info(line);
}

// The route is searched again only when wp_update finds something it depends on changed, never while nothing shows it.
void UpdateObjective(bool wanted) {
    ob_acquire(&g_ob_view);
    if (!g_nav_view.valid) return;
    wp_set_unlock_doors(&g_waypoint, door_unlock_enabled());
    const bool changed = ob_aim(&g_ob_aim, &g_ob_view, &g_nav_view, &g_waypoint) != 0;
    if (!wanted && !changed) return;
    const int64_t start = QpcNow();
    wp_why_t why = WP_WHY_TARGET;
    const int events = wp_update(&g_waypoint, &g_nav_view, &why);
    const double seconds = static_cast<double>(QpcNow() - start) / static_cast<double>(g_qpc_hz);
    if (events & WP_EVENT_SEARCHED) {
        g_route_seconds += seconds;
        g_route_worst = std::max(g_route_worst, seconds);
    }
    if ((events & WP_EVENT_SEARCHED) && why == WP_WHY_UNLOCK && g_detailed_log)
        sk::Log().Info(std::string("waypoint: route searched again, Unlock All Doors ") + (door_unlock_enabled() ? "on" : "off"));
    if (changed || ((events & WP_EVENT_SEARCHED) && why == WP_WHY_UNLOCK)) LogRoute(seconds);
}

// The goal's marker: the object, or the stairway, the route reached; else the first.
void MarkerCell(int* x, int* y) {
    *x = g_waypoint.target.x;
    *y = g_waypoint.target.y;
    const route_t& r = g_waypoint.route;
    if (wp_status(&g_waypoint, &g_nav_view) != WP_STATUS_ROUTE || r.count <= 0) return;
    const int goal = r.goal;
    if (g_ob_goal.kind == OB_GOAL_STAIRS && goal >= 0 && goal < g_ob_goal.goals.count) {
        nav_neighbour(g_ob_goal.goals.x[goal], g_ob_goal.goals.y[goal], g_ob_goal.goals.facing[goal], x, y);
    } else if ((g_ob_goal.kind == OB_GOAL_HERE || g_ob_goal.kind == OB_GOAL_ACTION) &&
               g_ob_goal.action != GT_ACTION_RISE_WITH_ORB && g_ob_goal.action != GT_ACTION_ARM_CAGE &&
               g_ob_goal.action != GT_ACTION_CAPTURE_SHADOWKING && g_ob_goal.action != GT_ACTION_TAKE_RED_EYE &&
               g_ob_goal.action != GT_ACTION_INSTALL_CYLINDER && g_ob_goal.action != GT_ACTION_DRAIN_SEWERS &&
               g_ob_goal.action != GT_ACTION_OPEN_DOMBUR_GATE &&
               g_ob_goal.action != GT_ACTION_USE_THROGGI_KEY &&
               goal >= 0 && goal < g_ob_goal.goals.count &&
               g_ob_goal.goals.facing[goal] >= 0) {
        nav_neighbour(g_ob_goal.goals.x[goal], g_ob_goal.goals.y[goal], g_ob_goal.goals.facing[goal], x, y);
    }
}

std::string Distance() {
    char steps[48];
    if (wp_status(&g_waypoint, &g_nav_view) != WP_STATUS_ROUTE) return ob_text(OB_TEXT_NO_ROUTE, g_ob_lang);
    if (wp_arrived(&g_waypoint, &g_nav_view)) return ob_text(OB_TEXT_HERE, g_ob_lang);
    ob_format_steps(g_waypoint.route.steps, g_ob_lang, steps, sizeof steps);
    return steps;
}

// "Objective completed", then "Objective updated", each for a while after the objectives announce it.
void ObjectiveNotice(op_hud_t& hud) {
    constexpr uint32_t kShow = 2600;
    if (g_ob_view.notice_serial != g_ob_notice_seen) {
        g_ob_notice_seen = g_ob_view.notice_serial;
        g_ob_notice_from = TickMs();
    }
    if (!g_ob_view.notice_serial || !g_ob_notice_from) return;
    const uint32_t since = TickMs() - g_ob_notice_from;
    const int index = static_cast<int>(since / kShow);
    if (index > 1 || g_ob_view.notice[index] == OB_NOTICE_NONE) return;
    const int left = static_cast<int>(kShow - since % kShow);
    std::snprintf(hud.notice, sizeof hud.notice, "%s",
                  ob_text(g_ob_view.notice[index] == OB_NOTICE_COMPLETED ? OB_TEXT_COMPLETED : OB_TEXT_UPDATED, g_ob_lang));
    hud.notice_alpha = left < 400 ? static_cast<float>(left) / 400.0f : 1.0f;
}

// Once the first lesson is over: the modern inventory is on from here. It waits for the objectives' own notices.
void InventoryNotice(op_hud_t& hud, bool visible) {
    if (g_lesson_notice.exchange(false) && g_modern_inventory && !g_present.gdi) inv_notice_offer(&g_inv_notice);
    const bool dismiss = g_menu.open || sk_inventory_screen_active(nullptr);
    const int left = inv_notice_step(&g_inv_notice, TickMs(), g_modern_inventory && !g_present.gdi, visible && !hud.notice[0], dismiss);
    static bool shown = false;
    if (left <= 0) {
        shown = false;
        return;
    }
    if (!shown) {
        shown = true;
        sk::Log().Info("inventory: Modern Inventory is on, its notice is shown");
    }
    std::snprintf(hud.notice, sizeof hud.notice, "%s", sk::Tr("Modern Inventory enabled"));
    hud.notice_alpha = left < 400 ? static_cast<float>(left) / 400.0f : 1.0f;
}

void WaypointHud(op_hud_t& hud) {
    const bool waypoints = cp_waypoints_enabled() != 0, text = cp_objective_text_enabled() != 0;
    if (waypoints) {
        op_hud_set_waypoint(&hud, &g_waypoint, &g_nav_view, cp_route_enabled(), ob_text(OB_TEXT_NO_ROUTE, g_ob_lang),
                            ob_text(OB_TEXT_HERE, g_ob_lang), ob_text(OB_TEXT_STEP, g_ob_lang), ob_text(OB_TEXT_STEPS, g_ob_lang));
        if (hud.waypoint) MarkerCell(&hud.target_x, &hud.target_y);
        if (hud.waypoint) hud.target_relative = cp_relative(cp_bearing_cells(g_nav_view.x, g_nav_view.y, hud.target_x, hud.target_y),
                                                            g_nav_view.heading);
    }
    if (text && g_ob_view.ready) {
        const char* title = g_ob_view.current >= 0 ? ob_title(g_ob_view.current, g_ob_lang) :
                            ob_text(g_ob_view.altar.victory ? OB_TEXT_CAMPAIGN_COMPLETE : OB_TEXT_NONE, g_ob_lang);
        std::string line = title;
        if (g_ob_goal.kind == OB_GOAL_ACTION) line += std::string("  \xC2\xB7  ") + ActionText(g_ob_goal);
        if (!hud.waypoint && g_ob_view.current >= 0 && wp_active(&g_waypoint, &g_nav_view)) line += "  \xC2\xB7  " + Distance();
        else if (!hud.waypoint && g_ob_view.current >= 0 && (g_ob_goal.kind == OB_GOAL_UNKNOWN || g_ob_goal.kind == OB_GOAL_NONE)) {
            char help[96];
            ob_goal_help(g_ob_goal.reason, g_ob_lang, 1, help, sizeof help);
            line += std::string("  \xC2\xB7  ") + help;
        }
        std::snprintf(hud.objective, sizeof hud.objective, "%s", line.c_str());
    }
    if (waypoints || text) ObjectiveNotice(hud);
}

// The hostile creatures in reach, as the game thread read them at the last retrace.
void EnemiesHud(op_hud_t& hud) {
    std::lock_guard<std::mutex> lock(g_enemy_lock);
    hud.enemy_count = g_enemy_view.count;
    std::copy(g_enemy_view.enemy, g_enemy_view.enemy + g_enemy_view.count, hud.enemy);
}

// The subtitles of the movies, in the game text language, over the picture: the cue is the one of the frame the player has
// presented (movie_clock.h). The French and Portuguese releases' own executables draw their TXT files; the 1.2 executable
// every release runs here reads none, so the program draws the embedded pack for every release.
std::mutex g_movie_lock;
std::string g_movie_file;
uint32_t g_movie_open_generation;
sk::VideoSubtitles g_subtitles;
std::string g_subtitles_language;
sk::VideoSubtitleTrack g_subtitle_track;
std::string g_subtitle_audio;
uint32_t g_subtitle_generation;
uint32_t g_subtitle_serial;
unsigned g_subtitle_skip_base;
bool g_subtitle_frame_logged;
bool g_subtitle_text_logged;
bool g_subtitle_overlay_logged;
unsigned g_subtitle_cues_drawn;
uint32_t g_subtitle_last_frame;
std::string g_subtitle_movie;
std::string g_subtitle_last_text;
std::string g_subtitle_drawn_text;

void NoteMovieOpen(const char* path) {
    const size_t n = path ? std::strlen(path) : 0;
    if (n < 4 || path[n - 4] != '.' || std::toupper(static_cast<unsigned char>(path[n - 3])) != 'M' ||
        std::toupper(static_cast<unsigned char>(path[n - 2])) != 'V' || std::toupper(static_cast<unsigned char>(path[n - 1])) != 'E')
        return;
    if (sk_movie_clock().running) return;
    std::lock_guard<std::mutex> lock(g_movie_lock);
    g_movie_file = path;
    ++g_movie_open_generation;
}

std::string MovieBaseName(const std::string& path) { return std::filesystem::path(path).filename().string(); }

// The game opens the MVE before it starts the player (the open belongs to the playback that begins next, not to the run
// that just ended), so the session starts here and the clock only supplies the frame.
void EndSubtitleSession(const char* why) {
    if (!g_subtitle_track.open()) return;
    const std::string& movie = g_subtitle_movie;
    const bool skipped = g_movies_skipped > g_subtitle_skip_base;
    if (g_subtitle_cues_drawn) {
        sk::Log().Info("video subtitles: " + movie + " ended at frame " + std::to_string(g_subtitle_last_frame) + " (" +
                       (skipped ? "skipped" : why) + "), " + std::to_string(g_subtitle_cues_drawn) + " cue(s) drawn");
    } else {
        sk::Log().Info("video subtitles: " + movie + " ended at frame " + std::to_string(g_subtitle_last_frame) + " (" +
                       (skipped ? "skipped" : why) + "), no subtitle was drawn");
    }
    g_subtitle_track.Close();
    g_subtitle_generation = 0;
    g_subtitle_last_text.clear();
    g_subtitle_drawn_text.clear();
}

bool BuildSubtitle(op_subtitle_t& out) {
    const sk_movie_clock_t clock = sk_movie_clock();
    uint32_t generation = 0;
    std::string file;
    {
        std::lock_guard<std::mutex> lock(g_movie_lock);
        generation = g_movie_open_generation;
        file = g_movie_file;
    }
    const std::string& language = g_text_language;
    const present_effective e = present_get_effective();
    if (!g_video_subtitles) {
        EndSubtitleSession("Video Subtitles Off");
        return false;
    }
    if (!clock.running) {
        EndSubtitleSession("finished");
        return false;
    }
    if (file.empty() || e.area_w <= 0 || e.area_h <= 0) {
        EndSubtitleSession("no movie picture presented");
        return false;
    }
    if (g_subtitles_language != language) {
        std::string error;
        g_subtitles_language = language;
        g_subtitle_track.Close();
        g_subtitle_generation = 0;
        if (!sk::LoadEmbeddedVideo(language, &g_subtitles, &error)) {
            g_subtitles.clear();
            sk::Log().Warn("video subtitles: " + error);
        } else {
            size_t cues = 0;
            for (const auto& [movie, list] : g_subtitles) {
                (void)movie;
                cues += list.size();
            }
            sk::Log().Info("video subtitles: " + language + " pack, " + std::to_string(g_subtitles.size()) + " movie(s), " +
                           std::to_string(cues) + " cue(s)");
        }
    }
    if (g_subtitle_generation != generation) {
        EndSubtitleSession("finished");
        g_subtitle_generation = generation;
        g_subtitle_serial = clock.serial;
        g_subtitle_skip_base = g_movies_skipped;
        g_subtitle_frame_logged = false;
        g_subtitle_text_logged = false;
        g_subtitle_overlay_logged = false;
        g_subtitle_cues_drawn = 0;
        g_subtitle_last_frame = 0;
        g_subtitle_movie = MovieBaseName(file);
        g_subtitle_last_text.clear();
        g_subtitle_drawn_text.clear();
        const bool found = g_subtitle_track.Open(g_video_subtitles, g_subtitles, file, g_subtitle_audio);
        if (!found) {
            g_subtitle_track.Close();
            sk::Log().Info("video subtitles: " + g_subtitle_movie + " has no cues in " + language +
                           "; it plays without subtitles");
            return false;
        }
        sk::Log().Info("video subtitles: " + g_subtitle_movie + " identified as " + sk::VideoMovieName(file) + ", " +
                       std::to_string(g_subtitle_track.cues()->size()) + " cue(s), " + language +
                       ", session started");
    }
    if (!g_subtitle_track.cues()) return false;
    if (g_subtitle_serial != clock.serial) {
        g_subtitle_serial = clock.serial;
        g_subtitle_last_text.clear();
        g_subtitle_drawn_text.clear();
    }
    g_subtitle_last_frame = clock.frame;
    if (!g_subtitle_frame_logged && clock.frame > 0) {
        g_subtitle_frame_logged = true;
        sk::Log().Info("video subtitles: " + g_subtitle_movie + " first frame presented: " +
                       std::to_string(clock.frame) + " (first cue at frame " +
                       std::to_string(g_subtitle_track.cues()->front().frame) + ")");
    }
    const std::string& text = g_subtitle_track.Frame(clock.serial, clock.frame);
    if (text != g_subtitle_last_text) {
        g_subtitle_last_text = text;
        if (!text.empty() && !g_subtitle_text_logged) {
            g_subtitle_text_logged = true;
            const std::string first = text.substr(0, text.find('\n'));
            sk::Log().Info("video subtitles: " + MovieBaseName(file) + " first subtitle delivered at frame " +
                           std::to_string(clock.frame) + ": \"" + first + "\"");
        }
    }
    if (text.empty()) {
        g_subtitle_drawn_text.clear();
        return false;
    }
    std::snprintf(out.text, sizeof out.text, "%s", text.c_str());
    out.picture_x = static_cast<float>(e.area_x);
    out.picture_y = static_cast<float>(e.area_y);
    out.picture_w = static_cast<float>(e.area_w);
    out.picture_h = static_cast<float>(e.area_h);
    return true;
}

bool BuildHud(op_hud_t& hud) {
    g_map_allowed = false;
    nav_acquire(&g_nav_view);
    const present_effective e = present_get_effective();
    cp_scene_t scene{};
    scene.dungeon = !InMovie() && g_view.w == GS_W && g_view.h == GS_H;
    scene.game_menu = sk_game_menu_open();
    scene.modal_screen = sk_journal_screen_active(nullptr, nullptr);
    scene.settings_menu = g_menu.open;
    scene.dialogue = sk_skip_dialogue_eligible();
    scene.navigation = g_nav_view.valid;
    UpdateObjective(g_map.open || cp_waypoints_enabled() || cp_objective_text_enabled());
    hud = op_hud_t{};
    hud.compass = cp_compass_allowed(&scene);
    hud.minimap = cp_minimap_allowed(&scene);
    g_map_allowed = cp_hud_allowed(&scene) && e.area_w > 0 && e.area_h > 0;
    if (!g_map_allowed) CloseMap("not over dungeon gameplay");
    if (g_map_allowed) WaypointHud(hud);
    InventoryNotice(hud, g_map_allowed && !g_map.open);
    if (g_map_allowed && sk_enemy_health_enabled() && !g_map.open && !g_menu.open) EnemiesHud(hud);
    const bool highlight = g_map_allowed && !g_map.open && !g_menu.open && !InventoryEngaged() && HighlightWanted();
    g_highlight_read = highlight;
    if (highlight) HighlightHud(hud);
    if ((!hud.compass && !hud.minimap && !hud.waypoint && !hud.notice[0] && !hud.objective[0] && !hud.enemy_count && !hud.highlight) ||
        e.area_w <= 0 || e.area_h <= 0)
        return false;
    hud.reveal = cp_reveal_map();
    hud.heading = g_nav_view.heading;
    hud.nav = &g_nav_view;
    hud.picture_x = static_cast<float>(e.area_x);
    hud.picture_y = static_cast<float>(e.area_y);
    hud.picture_w = static_cast<float>(e.area_w);
    hud.picture_h = static_cast<float>(e.area_h);
    float x0, y0, x1, y1, cx, cy, r;
    hud.compass_alpha = op_hud_compass_box(&hud, &x0, &y0, &x1, &y1) ? CursorFade(e, x0, y0, x1, y1) : 1.0f;
    hud.minimap_alpha = op_hud_minimap_circle(&hud, &cx, &cy, &r) ? CursorFade(e, cx - r, cy - r, cx + r, cy + r) : 1.0f;
    hud.waypoint_alpha = op_hud_waypoint_box(&hud, &x0, &y0, &x1, &y1) ? CursorFade(e, x0, y0, x1, y1) : 1.0f;
    return true;
}

bool MapLayout(wp_map_layout_t* l) {
    const present_effective e = present_get_effective();
    return e.area_w > 0 && e.area_h > 0 &&
           wp_map_layout(static_cast<float>(e.area_x), static_cast<float>(e.area_y), static_cast<float>(e.area_w),
                         static_cast<float>(e.area_h), l);
}

std::string Names(const int* list, int count) {
    std::string text;
    for (int i = 0; i < count; ++i) text += (i ? ", " : "") + std::string(ob_title(list[i], g_ob_lang));
    return text;
}

bool BuildMap(op_map_t& m) {
    const present_effective e = present_get_effective();
    if (!op_map_build(&m, &g_map, &g_waypoint, &g_nav_view, cp_reveal_map(), static_cast<float>(e.area_x),
                      static_cast<float>(e.area_y), static_cast<float>(e.area_w), static_cast<float>(e.area_h)))
        return false;
    MarkerCell(&m.target_x, &m.target_y);
    std::snprintf(m.title, sizeof m.title, "%s", ob_text(OB_TEXT_PANEL_TITLE, g_ob_lang));
    m.help = ob_text(OB_TEXT_HELP, g_ob_lang);
    const int current = g_ob_view.ready ? g_ob_view.current : -1;
    if (current < 0) {
        std::snprintf(m.objective, sizeof m.objective, "%s",
                      ob_text(g_ob_view.altar.victory ? OB_TEXT_CAMPAIGN_COMPLETE : OB_TEXT_NONE, g_ob_lang));
    } else {
        std::snprintf(m.objective, sizeof m.objective, "%s: %s", ob_text(OB_TEXT_OBJECTIVE, g_ob_lang), ob_title(current, g_ob_lang));
        std::snprintf(m.instruction, sizeof m.instruction, "%s", ob_instruction(current, g_ob_lang));
        std::string note;
        const bool route = wp_status(&g_waypoint, &g_nav_view) == WP_STATUS_ROUTE;
        if (g_ob_goal.kind == OB_GOAL_STAIRS) note = std::string(ob_text(OB_TEXT_STAIRS, g_ob_lang)) + ": ";
        if (g_ob_goal.kind == OB_GOAL_ACTION) note = std::string(ob_text(OB_TEXT_ACTION_THEN, g_ob_lang)) + ": " + ActionText(g_ob_goal) + ". ";
        if (g_ob_goal.kind == OB_GOAL_UNKNOWN || g_ob_goal.kind == OB_GOAL_NONE) {
            char help[192];
            ob_goal_help(g_ob_goal.reason, g_ob_lang, 0, help, sizeof help);
            note = help;
        } else if (route) note += Distance() + RouteNote(g_waypoint.route);
        else note += std::string(ob_text(OB_TEXT_NO_ROUTE, g_ob_lang)) + ". " + ob_text(OB_TEXT_EXPLORE, g_ob_lang);
        std::snprintf(m.note, sizeof m.note, "%s", note.c_str());
    }
    if (g_ob_view.recent_count)
        std::snprintf(m.done, sizeof m.done, "%s: %s", ob_text(OB_TEXT_DONE_LIST, g_ob_lang),
                      Names(g_ob_view.recent, std::min(g_ob_view.recent_count, 3)).c_str());
    if (g_ob_view.pending_count)
        std::snprintf(m.pending, sizeof m.pending, "%s: %s", ob_text(OB_TEXT_PENDING_LIST, g_ob_lang),
                      Names(g_ob_view.pending, g_ob_view.pending_count).c_str());
    return true;
}

void GameOverlay(void* device, void* context, void* target, int width, int height) {
    sm_row_t rows[SM_ROWS_MAX];
    char counter[32];
    op_frame_t f{};
    op_hud_t hud{};
    op_map_t map{};
    op_subtitle_t subtitle{};
    op_inventory_t inventory{};
    std::vector<const char*> inventory_names;
    std::string inventory_search, inventory_hand;
    InventoryTexts inventory_texts;
    InventoryUpdate();
    if (g_dialogue.caption && g_present.renderer && !g_present.gdi) {
        g_dialogue.area = present_get_effective();
        if (g_dialogue.area.scene_w > 0) f.dialogue = &g_dialogue;
    }
    if (g_game_menu.page && g_present.renderer && !g_present.gdi) {
        g_game_menu.area = present_get_effective();
        f.game_menu = &g_game_menu;
    }
    if (BuildHud(hud)) f.hud = &hud;
    if (BuildSubtitle(subtitle)) f.subtitle = &subtitle;
    if (BuildMap(map)) f.map = &map;
    if (BuildInventory(inventory, inventory_names, inventory_search, inventory_hand, inventory_texts)) f.inventory = &inventory;
    f.view_w = static_cast<float>(width);
    f.view_h = static_cast<float>(height);
    f.dpi_scale = static_cast<float>(present_dpi()) / 96.0f;
    if (g_frame_counter) {
        fps_counter_text(g_fps.fps, counter, sizeof counter);
        f.counter = counter;
    }
    if (g_menu.open) {
        const sm_values_t v = MenuValues();
        f.menu = 1;
        f.title = "Stonekeep Recompiled";
        f.row_count = sm_rows(&g_menu, &v, rows, SM_ROWS_MAX);
        f.rows = rows;
        f.help = sm_help();
        const char* item_help = ItemHelp(g_menu.cursor);
        f.context_help = item_help ? sk::Tr(item_help) : nullptr;
        f.help_lines = OP_HELP_LINES;
        f.pointer = g_pointer;
        f.pointer_x = g_pointer_x;
        f.pointer_y = g_pointer_y;
    }
    const unsigned subtitle_draws = op_subtitle_draws();
#ifdef _WIN32
    op_draw(static_cast<ID3D11Device*>(device), static_cast<ID3D11DeviceContext*>(context),
            static_cast<ID3D11RenderTargetView*>(target), width, height, &f);
#else
    op_draw(static_cast<SDL_GPUDevice*>(device), static_cast<SDL_GPUCommandBuffer*>(context),
            static_cast<SDL_GPUTexture*>(target), present_gpu_format(), width, height, &f);
#endif
    if (f.subtitle && op_subtitle_draws() != subtitle_draws && f.subtitle->text != g_subtitle_drawn_text) {
        g_subtitle_drawn_text = f.subtitle->text;
        ++g_subtitle_cues_drawn;
        if (!g_subtitle_overlay_logged) {
            g_subtitle_overlay_logged = true;
            const std::string first = g_subtitle_drawn_text.substr(0, g_subtitle_drawn_text.find('\n'));
            sk::Log().Info("video subtitles: " + g_subtitle_movie + " first subtitle drawn by the overlay at frame " +
                           std::to_string(g_subtitle_last_frame) + ": \"" + first + "\"");
        }
    }
}

void GameOverlayRelease() { op_release(); }

int GameOverlayOpen() { return g_menu.open || g_map.open || InventoryEngaged(); }

void GameOverlayKey(unsigned vk, int down, int repeat) {
    if (down) NoteKeyboard();
    if (!down && (vk & 0xFFu) == 'C' && !InventoryEngaged()) inv_switch_key(&g_inv_switch, 0, 0);
    if (g_map.open) {
        MapResult(wp_map_key(&g_map, &g_nav_view, vk, down, repeat));
        return;
    }
    if (!g_menu.open && InventoryEngaged()) {
        InventoryKey(vk, down, repeat);
        return;
    }
    sm_values_t v = MenuValues();
    MenuResult(sm_key(&g_menu, &v, vk, down, repeat), v);
}

void GameOverlayPointer(int event, int x, int y) {
    g_pointer = 1;
    g_pointer_x = static_cast<float>(x);
    g_pointer_y = static_cast<float>(y);
    if (event != PRESENT_POINTER_MOVE) NoteKeyboard();
    else if (InventoryEngaged() && !g_pad_sending && sk_input_mouse_move(&g_input_device, x, y, TickMs()))
        sk::Log().Info("input: prompts for the keyboard and mouse");
    if (g_map.open) {
        wp_map_layout_t l;
        if (MapLayout(&l)) MapResult(wp_map_pointer(&g_map, &g_nav_view, &l, event, g_pointer_x, g_pointer_y));
        return;
    }
    if (!g_menu.open && InventoryEngaged()) {
        InventoryPointer(event, g_pointer_x, g_pointer_y);
        return;
    }
    if (event != PRESENT_POINTER_LEFT) return;
    const dml_hits_t* hits = op_hits();
    if (!hits->valid) return;
    sm_values_t v = MenuValues();
    if (hits->has_close && dml_contains(&hits->close, g_pointer_x, g_pointer_y)) {
        sm_close(&g_menu);
        MenuResult(SM_CLOSED, v);
        return;
    }
    const int index = dml_hit_find(hits, g_pointer_x, g_pointer_y);
    if (index >= 0) MenuResult(sm_click(&g_menu, &v, hits->hit[index].item), v);
}

void RunGame() {
    int result = dos32_run(&g_config);
    g_game_exit.store(result);
    sk::Log().Info("runtime: dos32_run returned " + std::to_string(result));
    present_close();
}

// The lifted code recurses as deeply as the guest does: 256 MB of stack, reserved as Windows reserves it.
constexpr size_t kGameStack = 256ull * 1024 * 1024;

#ifdef _WIN32
DWORD WINAPI GameThread(LPVOID) {
    RunGame();
    return 0;
}

bool StartGameThread() {
    HANDLE thread = CreateThread(nullptr, kGameStack, GameThread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!thread) return false;
    CloseHandle(thread);
    return true;
}
#else
void* GameThread(void*) {
    RunGame();
    return nullptr;
}

bool StartGameThread() {
    pthread_attr_t attr;
    pthread_t thread;
    if (pthread_attr_init(&attr) != 0) return false;
    const bool ok = pthread_attr_setstacksize(&attr, kGameStack) == 0 && pthread_create(&thread, &attr, GameThread, nullptr) == 0;
    pthread_attr_destroy(&attr);
    if (ok) pthread_detach(thread);
    return ok;
}
#endif

FILE* g_midi_log = nullptr;

void RecordMidi(const uint8_t* message, int length, void*) {
    if (!g_midi_log) return;
    for (int i = 0; i < length; ++i) std::fprintf(g_midi_log, "%02X", message[i]);
    std::fputc(10, g_midi_log);
    std::fflush(g_midi_log);
}

// The game's own CONFIG volumes apply; the host mixes every group at full level.
void ApplyAudioLevels() {
    sk_audio_settings audio = sk_audio_default_settings();
    sk_audio_configure(&audio);
    sk_midi_set_volume(sk_audio_gain(SK_GROUP_MUSIC));
}

#ifdef _WIN32
// Windows' own UTF-16 command line: main's argv is in the ANSI code page.
std::vector<std::string> CommandLineArguments(int, char**) {
    int count = 0;
    LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &count);
    std::vector<std::string> out;
    if (!wide) return out;
    for (int i = 0; i < count; ++i) {
        int size = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0, nullptr, nullptr);
        std::string value(size > 1 ? static_cast<size_t>(size - 1) : 0, '\0');
        if (size > 1) WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, value.data(), size, nullptr, nullptr);
        out.push_back(std::move(value));
    }
    LocalFree(wide);
    return out;
}
#else
std::vector<std::string> CommandLineArguments(int argc, char** argv) { return std::vector<std::string>(argv, argv + argc); }
#endif

std::string Hex8(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, "%08X", value);
    return text;
}

// Without Detailed logging, a session that ended cleanly and left nothing else behind (no capture, no crash report) leaves
// no log.
void MarkSessionOpen(bool open) {
    // g_settings is saved whole on later changes; it must carry the marker too or that save drops it.
    if (open) g_settings.SetInt("session", "last_exit", -1);
    else g_settings.Remove("session", "last_exit");
    std::string error;
    if (!sk::MarkSessionOpen(g_settings_path, open, &error)) sk::ReportStorageFailure("session marker", error);
}

void FinishLog(int exit_code) {
    if (exit_code == 0 && !g_headless_session) MarkSessionOpen(false);
    sk::Log().Finish(exit_code == 0);
}

void SettleSaves() {
    for (const sk::GameVersion& version : sk::KnownVersions()) {
        std::string error;
        const int slots = sk::RecoverSaves(sk::SavesDirFor(version.id), &error);
        if (slots) sk::Log().Warn("saves: settled " + std::to_string(slots) + " slot(s) of " + version.id + " that a session left during a save");
        if (!error.empty()) sk::ReportStorageFailure("saves of " + version.id + " could not be settled", error);
    }
}

// Guest thread only, as MapSavePath.
sk::SlotSave g_slot_save;
std::string g_slot_failure; // the first file operation that failed during the save

void NoteFileError(const char* operation, const char* name, int error) {
    if (g_slot_save.slot < 0 || !g_slot_failure.empty()) return;
    g_slot_failure = std::string(operation) + " " + name + ": " + std::generic_category().message(error);
}

int BeginSlot(int slot) {
    std::string error;
    g_slot_failure.clear();
    sk::Log().Info("saves: slot " + std::to_string(slot) + " is being saved");
    if (sk::BeginSlotSave(g_save_roots.saves_dir, slot, dos32_file_errors(), &g_slot_save, &error)) return 1;
    sk::ReportStorageFailure("saves: slot " + std::to_string(slot) + " was not written, its earlier save would not be safe", error);
    return 0;
}

int FinishSlot(int slot, int written) {
    std::string error;
    const bool saved = sk::FinishSlotSave(g_save_roots.saves_dir, slot, &g_slot_save, written != 0, dos32_file_errors(), &error);
    const std::string where = "saves: slot " + std::to_string(slot);
    if (!saved)
        sk::ReportStorageFailure(where + " was not saved, the earlier save is kept (the game reported " + (written ? "success" : "a failure") + ", " +
                                     std::to_string(g_slot_save.failures) + " failed file operations" + (g_slot_failure.empty() ? "" : ", first: " + g_slot_failure) + ")", error);
    else if (!error.empty()) sk::Log().Warn(where + ": " + error);
    else sk::Log().Info(where + " saved to " + sk::PathToUtf8(g_save_roots.saves_dir));
    return saved;
}

// Where each slot is first read from in a session, once: the player's saves, or (a slot the player never wrote) the game folder.
void NoteSlotRead(const std::string& relative, bool from_saves) {
    static std::set<std::string> seen;
    std::string lower = relative;
    for (char& c : lower) c = c == '/' ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    constexpr char kPrefix[] = "savegame\\game";
    constexpr char kSuffix[] = "\\gameinfo.sav";
    if (lower.size() != sizeof(kPrefix) - 1 + 2 + sizeof(kSuffix) - 1 || lower.compare(0, sizeof(kPrefix) - 1, kPrefix) != 0 ||
        lower.compare(lower.size() - (sizeof(kSuffix) - 1), sizeof(kSuffix) - 1, kSuffix) != 0)
        return;
    const std::string slot = lower.substr(sizeof(kPrefix) - 1, 2);
    if (seen.insert(slot).second)
        sk::Log().Info("saves: slot " + slot + " is read from " + (from_saves ? sk::PathToUtf8(g_save_roots.saves_dir) : "the game folder (no save of the player's)"));
}

// What dos32 uses for the game's paths: the player's files are kept outside the game folder (save_vfs.h).
extern "C" const char* MapSavePath(const char* path, dos32_path_op op, char* buf, size_t size) {
    static sk::RedirectLog redirect_log;
    static std::atomic<int> unclassified{0};
    if (op == DOS32_PATH_READ) NoteMovieOpen(path);
    const sk::DosPath mapped = sk::MapDosPath(g_save_roots, g_slot_save.slot, path, static_cast<sk::PathOp>(op), buf, size, &redirect_log);
    if (op == DOS32_PATH_READ) NoteSlotRead(sk::RelativeToGame(g_save_roots.game, path), mapped.redirected);
    if (!mapped.redirected && op != DOS32_PATH_READ && op != DOS32_PATH_FIND && op != DOS32_PATH_RENAME_FROM && unclassified.load() < 16) {
        const std::string relative = sk::RelativeToGame(g_save_roots.game, path);
        if (!relative.empty() && ++unclassified <= 16) sk::Log().Warn("files: the game writes " + relative + " in its own folder");
    }
    return mapped.path;
}

// For the crash report: the effective paths, the settings that matter, the guest's registers and routine and the last combat.
size_t CrashContext(char* out, size_t size) {
    char guest[1024];
    dos32_describe_context(guest, sizeof guest);
    char combat[256];
    sk_combat_describe_last(combat, sizeof combat);
    const int n = std::snprintf(out, size,
                                "%s\nSettings: %s\nGuest: %s\nCombat: %s\n", g_layout_summary.c_str(),
                                sk::PathToUtf8(g_settings_path).c_str(), guest, combat);
    return n > 0 ? std::min(static_cast<size_t>(n), size - 1) : 0;
}

const char* CrashOriginal() { return g_original_build.empty() ? nullptr : g_original_build.c_str(); }

} // namespace

std::filesystem::path FindSoundFont() {
    if (const char* env = std::getenv("STONEKEEP_SOUNDFONT"))
        if (*env) return sk::PathFromUtf8(env);
    const std::string chosen = Setting(keys::kMusicSoundFont);
    if (!chosen.empty()) return sk::PathFromUtf8(chosen);
    return sk::ExecutableDir() / "soundfonts" / "GeneralUser-GS.sf2";
}

// The song's MIDI goes to FluidSynth in the mixer. Only when that cannot start, and with the cause in the log, does
// Windows' own MIDI device play it.
void StartGeneralMidi(bool headless) {
    const std::filesystem::path soundfont = FindSoundFont();
    std::error_code ec;
    if (!std::filesystem::is_regular_file(soundfont, ec))
        sk::Log().Error("music: the SoundFont " + sk::PathToUtf8(soundfont) + " is missing");
    else if (sk_synth_start(sk::PathToUtf8(soundfont).c_str()))
        return sk::Log().Info(std::string("music: ") + sk_synth_description());
    else
        sk::Log().Error(std::string("music: the synthesizer could not start: ") + sk_synth_error());
    if (!headless && sk_midi_open_device()) sk::Log().Warn("music: playing on the system MIDI device instead");
    else sk::Log().Warn("music: no synthesizer, the songs are silent");
}

namespace {

bool g_music_headless = false;
bool g_general_midi_started = false;
std::string g_fm_unavailable;

bool ReadWholeFile(const std::filesystem::path& path, std::string* bytes) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    bytes->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !in.bad();
}

// The FM instrument banks of the player's own installation, found as the game opens them: a loose PATCH file first, then
// the GROUP24 resource. They are read, never copied or changed.
bool LoadFmBanks(const std::filesystem::path& game_dir) {
    std::string banks[2], sources[2];
    const char* names[2] = {"MELODIC.BNK", "DRUM.BNK"};
    for (int i = 0; i < 2; ++i) {
        std::error_code ec;
        const std::filesystem::path loose = sk::ResolveNoCase(game_dir, std::string("PATCH/") + names[i]);
        if (std::filesystem::is_regular_file(loose, ec) && ReadWholeFile(loose, &banks[i])) {
            sources[i] = "PATCH";
            continue;
        }
        std::string error = std::string(names[i]) + " is not in the installation";
        for (const char* relative : {"CD/DATA/GROUP24", "DATA/GROUP24"}) {
            const std::filesystem::path group = sk::ResolveNoCase(game_dir, relative);
            if (!std::filesystem::is_regular_file(group, ec)) continue;
            if (sk::ReadGroupResource(group, names[i], &banks[i], nullptr, &error)) {
                sources[i] = relative;
                break;
            }
        }
        if (sources[i].empty()) {
            g_fm_unavailable = error;
            return false;
        }
    }
    if (!sk_opl_load_banks(reinterpret_cast<const uint8_t*>(banks[0].data()), banks[0].size(),
                           reinterpret_cast<const uint8_t*>(banks[1].data()), banks[1].size())) {
        g_fm_unavailable = sk_opl_error();
        return false;
    }
    sk::Log().Info("music: FM banks valid: MELODIC.BNK (" + std::to_string(banks[0].size()) + " bytes, " + sources[0] +
                   ") and DRUM.BNK (" + std::to_string(banks[1].size()) + " bytes, " + sources[1] + ")");
    return true;
}

void EnsureGeneralMidi() {
    if (g_general_midi_started) return;
    g_general_midi_started = true;
    StartGeneralMidi(g_music_headless);
}

// Original FM falls back to FluidSynth with the reason in the log; the OPL3 is never reported while it does not play.
bool StartFm() {
    if (!sk_opl_banks_loaded()) {
        sk::Log().Warn("music: selected Original FM (OPL3), effective FluidSynth (General MIDI): " + g_fm_unavailable);
        return false;
    }
    if (!sk_opl_start()) {
        sk::Log().Error(std::string("music: selected Original FM (OPL3), effective FluidSynth (General MIDI): the OPL3 could "
                                    "not start: ") + sk_opl_error());
        return false;
    }
    sk_midi_use_opl(1);
    sk::Log().Info(std::string("music: selected Original FM (OPL3), effective Original FM (OPL3): ") + sk_opl_description());
    return true;
}

} // namespace

void StartMusic(bool headless, const std::filesystem::path& game_dir) {
    g_music_headless = headless;
    if (!LoadFmBanks(game_dir)) sk::Log().Warn("music: Original FM (OPL3) is unavailable: " + g_fm_unavailable);
    if (g_original_fm && StartFm()) return;
    if (!g_original_fm) sk::Log().Info("music: selected FluidSynth (General MIDI), Original FM (OPL3) off");
    EnsureGeneralMidi();
}

// Live from F10: the song keeps its place, the old synthesizer releases its notes and the new one picks up the channels.
void SwitchMusic() {
    if (g_original_fm && sk_midi_using_opl()) return;
    if (g_original_fm) {
        if (StartFm()) return;
        EnsureGeneralMidi();
        return;
    }
    EnsureGeneralMidi();
    sk_midi_use_opl(0);
    sk_opl_release();
    sk::Log().Info("music: selected FluidSynth (General MIDI), effective FluidSynth (General MIDI)");
}

// Character speeches are played whole by SDL3_mixer from the VOICES resource; without it the game's own stream is heard.
void StartSpeech(const std::filesystem::path& game_dir) {
    if (!sk_speech_start()) return sk::Log().Error(std::string("speech: SDL3_mixer could not start, the game's own stream is used: ") + sk_speech_error());
    for (const char* candidate : {"CD/DATA/VOICES", "DATA/VOICES", "CD/VOICES"}) {
        const std::filesystem::path voices = sk::ResolveNoCase(game_dir, candidate);
        std::error_code ec;
        if (std::filesystem::is_regular_file(voices, ec) && sk_speech_open_voices(sk::PathToUtf8(voices).c_str()))
            return sk::Log().Info("speech: SDL3_mixer " + std::string(sk_speech_version()) + " plays the speeches of " + sk::PathToUtf8(voices));
    }
    sk::Log().Warn("speech: no VOICES file found, the game's own stream is used");
}

void StartAudioDiagnostics(std::string folder, bool headless) {
    if (folder.empty())
        if (const char* env = std::getenv("STONEKEEP_AUDIO_DIAG")) folder = env;
    if (folder.empty()) return;
    std::error_code ec;
    std::filesystem::create_directories(sk::PathFromUtf8(folder), ec);
    if (!sk_audio_diag_open(folder.c_str())) return sk::Log().Error("audio diagnostics: cannot write to " + folder);
    if (!headless && !audio_capture_wav((folder + "/mix.wav").c_str()))
        sk::Log().Error("audio diagnostics: the final mix could not be captured");
    sk::Log().Info("audio diagnostics: sample structures, PCM blocks and the final mix are written to " + folder);
}

extern "C" void WriteAudioLog(const char* line, int perf) {
    if (perf && !g_detailed_log) return;
    sk::Log().Info(line);
}

extern "C" void sk_runtime_log(const char* message) {
    if (message) sk::Log().Info(message);
}

int main(int argc, char** argv) {
    std::vector<std::string> arguments = CommandLineArguments(argc, argv);
    std::string game_arg;
    std::string settings_arg;
    bool headless = false;
    bool skip_launcher = false;
    bool log_interrupts = false;
    bool force_gdi = false;
    double seconds = 0.0;
    std::string frames_dir, scene_dir, audio_diag_dir;
    std::string input_script;
    std::string midi_log_path;
    std::string audio_wav_path;
    std::string gfx_trace_path, gfx_memory_path;
    unsigned gfx_tick = 0, gfx_ticks = 30;
    int capture_interval_ms = 250;

    for (size_t i = 1; i < arguments.size(); ++i) {
        std::string arg = arguments[i];
        auto next = [&](std::string* out) -> bool {
            if (i + 1 >= arguments.size()) return false;
            *out = arguments[++i];
            return true;
        };
        if (arg == "--game") {
            next(&game_arg);
        } else if (arg == "--settings") {
            next(&settings_arg);
        } else if (arg == "--headless") {
            headless = true;
        } else if (arg == "--skip-launcher") {
            skip_launcher = true;
        } else if (arg == "--log") {
            log_interrupts = true;
        } else if (arg == "--gdi") {
            force_gdi = true;
        } else if (arg == "--seconds") {
            std::string value;
            if (next(&value)) seconds = std::atof(value.c_str());
        } else if (arg == "--midi-log") {
            next(&midi_log_path);
        } else if (arg == "--audio-wav") {
            next(&audio_wav_path);
        } else if (arg == "--input-script") {
            next(&input_script);
        } else if (arg == "--frames-dir") {
            next(&frames_dir);
        } else if (arg == "--audio-diag") {
            next(&audio_diag_dir);
        } else if (arg == "--scene-dir") {
            next(&scene_dir);
        } else if (arg == "--scene-count") {
            std::string value;
            if (next(&value)) g_scene_count = std::max(1, std::atoi(value.c_str()));
        } else if (arg == "--gfx-trace") {
            next(&gfx_trace_path);
        } else if (arg == "--gfx-memory") {
            next(&gfx_memory_path);
        } else if (arg == "--gfx-tick") {
            std::string value;
            if (next(&value)) gfx_tick = static_cast<unsigned>(std::atoi(value.c_str()));
        } else if (arg == "--gfx-ticks") {
            std::string value;
            if (next(&value)) gfx_ticks = static_cast<unsigned>(std::max(1, std::atoi(value.c_str())));
        } else if (arg == "--capture-interval-ms") {
            std::string value;
            if (next(&value)) capture_interval_ms = std::max(1, std::atoi(value.c_str()));
        }
    }

    g_headless_session = headless;
    // The program has no console of its own; a command-line run writes into the one that started it.
#ifdef _WIN32
    if (headless || !game_arg.empty()) AttachConsole(ATTACH_PARENT_PROCESS);
#endif
    if (!scene_dir.empty()) {
        g_scene_dir = sk::PathFromUtf8(scene_dir);
        sk::EnsureDirectory(g_scene_dir);
    }
    g_settings_path = settings_arg.empty() ? sk::SettingsPath() : sk::PathFromUtf8(settings_arg);
    const sk::SettingsLoad settings_load = sk::LoadSettingsFile(g_settings, g_settings_path);

    sk::Log().Open("stonekeep", sk::LogsDir());
    sk::Log().SetDetailed(SettingBool(keys::kDetailedLogging, true));
    sk::PruneSessions(sk::LogsDir(), "stonekeep", sk::kSessionsKept, sk::Log().session());
    if (sk::Log().is_open()) {
        // The game's and the port's own messages (stderr) land in the session log, behind everything else it records.
#ifdef _WIN32
        _wfreopen(sk::Log().path().c_str(), L"ab", stderr);
#else
        std::freopen(sk::Log().path().c_str(), "ab", stderr);
#endif
        std::setvbuf(stderr, nullptr, _IONBF, 0);
    }
    {
        static const SkCrashHooks hooks = {STONEKEEP_VERSION, "built " __DATE__ " " __TIME__, CrashOriginal, CrashContext};
        sk_crash_guard_install(&hooks);
        dos32_on_fault = sk_crash_guard_on_fault;
    }
    sk::Log().Info(std::string("Stonekeep Recompiled ") + STONEKEEP_VERSION + ", built " __DATE__ " " __TIME__);
    sk::Log().Info("session: " + sk::Log().session() + (headless ? ", headless" : ""));
    sk::Log().Info(sk::SettingsLoadLine(g_settings_path, settings_load));
    if (settings_load.state == sk::IniRead::kUnreadable) sk::ReportStorageFailure("settings", settings_load.error);
    const std::vector<std::string> migrated = keys::Migrate(g_settings);
    for (const std::string& line : migrated) sk::Log().Info("settings: migrated " + line);
    if (!migrated.empty() && !headless) SaveSettings();
    sk::Log().Info("dos32 image base 0x" + Hex8(recomp_image_base) + ", entry 0x" + Hex8(recomp_entry_va));
    if (!headless && game_arg.empty()) sk::LogStorage();
    // Before the launcher and the game, so neither runs from a half-replaced installation.
    if (!headless && sk::UndoingInterruptedUpdate()) {
        FinishLog(0);
        return 0;
    }
    if (!headless && !sk::GameRunning()) SettleSaves();

    if (!headless && !skip_launcher && game_arg.empty()) {
        const sk::LauncherResult chosen = sk::RunLauncher();
        if (chosen.failed || !chosen.play) {
            sk::Log().Info(chosen.failed ? "launcher failed" : "launcher closed");
            FinishLog(chosen.failed ? 1 : 0);
            return chosen.failed ? 1 : 0;
        }
        sk::Log().Info("launcher: starting the game");
        game_arg = sk::PathToUtf8(chosen.game_dir);
        const sk::SettingsLoad reloaded = sk::LoadSettingsFile(g_settings, g_settings_path);
        sk::Log().Info("launcher: " + sk::SettingsLoadLine(g_settings_path, reloaded));
        if (reloaded.state == sk::IniRead::kUnreadable) sk::ReportStorageFailure("settings", reloaded.error);
        sk::Log().SetDetailed(chosen.detailed_logging);
    }
    std::string lock_error;
    const sk::InstanceLock lock = headless ? sk::InstanceLock::kAcquired : sk::AcquireGameLock(&lock_error);
    if (lock == sk::InstanceLock::kAlreadyRunning) {
        sk::Log().Error("another Stonekeep session is already running; the saves and session files are not shared between two");
        FinishLog(1);
        return 4;
    }
    if (lock == sk::InstanceLock::kUnavailable) sk::Log().Warn("session lock unavailable: " + lock_error);

    std::filesystem::path game_dir = FindGameDir(game_arg);
    if (!std::filesystem::is_directory(game_dir)) {
        sk::Log().Error("game folder not found: " + sk::PathToUtf8(game_dir));
        std::fprintf(stderr, "stonekeep: game folder not found: %s\n", sk::PathToUtf8(game_dir).c_str());
        return 2;
    }
    g_game_dir = sk::PathToUtf8(game_dir);
    sk::InstallCheck check = sk::ValidateInstalled(game_dir);
    if (!check.ok) {
        sk::Log().Error("installation validation failed: " + check.error);
        for (const std::string& missing : check.missing) sk::Log().Error("missing: " + missing);
        std::fprintf(stderr, "stonekeep: unsupported or incomplete game folder: %s\n%s\n", g_game_dir.c_str(),
                     check.error.c_str());
        return 2;
    }
    sk::Log().Info("game: " + check.version_name + " (" + check.version_id + "), edition " + check.edition +
                   ", text " + check.text_language + ", voices " + check.voice_language + ", executable " + check.exe);
    sk::Log().Info("game: SK.EXE SHA-256 " + check.exe_sha256 + ", code SHA-256 " + check.code_sha256);
    g_edition = sk::EditionFolder(check.version_id);
    g_subtitle_audio = sk::VideoAudioVariant(check.voice_language);
    g_original_build = check.version_name + " (" + check.version_id + "), SK.EXE SHA-256 " + check.exe_sha256;
    g_save_roots = {game_dir, sk::GameConfigDirFor(check.version_id), sk::SavesDirFor(check.version_id), sk::SessionDirFor(check.version_id), {}};
    {
        const sk::Layout& layout = sk::CurrentLayout();
        g_layout_summary = std::string("Paths: ") + (layout.mode == sk::LayoutMode::kDevelopment ? "development" : layout.mode == sk::LayoutMode::kUserData ? "user data" : "portable") +
                           " layout, root " + sk::PathToUtf8(layout.root) + "\n  game " + sk::PathToUtf8(game_dir) + "\n  game config " +
                           sk::PathToUtf8(g_save_roots.config_dir) + "\n  saves " + sk::PathToUtf8(g_save_roots.saves_dir) +
                           "\n  session files " + sk::PathToUtf8(g_save_roots.session_dir) + "\n  user " + sk::PathToUtf8(layout.user_dir) +
                           "\n  logs " + sk::PathToUtf8(layout.logs_dir);
        sk::Log().Info(g_layout_summary);
    }
    sk::LogStorage(g_edition);
    dos32_map_path = MapSavePath;
    dos32_on_file_error = NoteFileError;
    sk_menu_set_slot_guard(BeginSlot, FinishSlot);
    SetUpTextLanguage(check, game_dir);
    sk_exit_text_set_translators(ConsoleText, DialogText);
    sm_set_translate([](const char* english) { return sk::Tr(english); });
    op_set_translate([](const char* english) { return sk::Tr(english); });
    RefreshUiLanguage();
    if (!headless) MarkSessionOpen(true);

    g_config = {};
    g_config.root = g_game_dir.c_str();
    std::string cd_root = sk::PathToUtf8(sk::ResolveNoCase(game_dir, "CD"));
    g_config.cdroot = cd_root.c_str();
    g_config.cwd = "\\";
    // As the release's batch file starts the 1.2 executable (PATCH\SK_V12.EXE for every release but GOG.com English). The
    // code names its first-run marker after it (SK_V12.DAT), so it stays the same whichever executable identified the release.
    std::string progname = "C:\\" + check.run_as;
    std::replace(progname.begin(), progname.end(), '/', '\\');
    g_config.progname = progname.c_str();
    g_config.args = "";
    std::vector<uint8_t> patched_image(recomp_image, recomp_image + recomp_image_size);
    if (sk_sprite_patch_image(patched_image.data(), recomp_image_base, recomp_image_size) != 0) {
        sk::Log().Error("runtime: sprite templates do not match the expected SK.EXE image");
        return 3;
    }
    sk_host_calls_install(recomp_image_base + recomp_image_size, 0x10000000u);
    sk_hmi_register_host_calls();
    sk_sos_register_host_calls();
    g_config.image = patched_image.data();
    g_config.image_base = recomp_image_base;
    g_config.image_size = recomp_image_size;
    g_config.entry = recomp_entry_va;
    g_config.stack = recomp_image_stack;
    g_config.log = log_interrupts ? 1 : 0;

    nav_source_reset(&g_nav_source);
    ob_source_reset(&g_ob_source);
    LoadPresentSettings();
    g_detailed_log = SettingBool(keys::kDetailedLogging, true);
    if (!g_scene_dir.empty()) g_present.renderer = 1;
    g_present.gdi = force_gdi ? 1 : 0;
    gfx_scene_enable(!g_present.gdi && (!headless || g_present.renderer));
    g_qpc_hz = QpcFrequency();
    fps_counter_init(&g_fps, g_qpc_hz, QpcNow());
    present_title.name = "Stonekeep Recompiled";
    present_title.frame = GameFrame;
    present_title.key = GameKey;
    present_title.mouse = GameMouse;
    present_title.tick = GameTick;
    present_title.action = GameAction;
    present_title.changed = GameChanged;
    present_title.presented = GamePresented;
    present_title.note = GameNote;
    present_title.overlay = GameOverlay;
    present_title.overlay_release = GameOverlayRelease;
    present_title.overlay_open = GameOverlayOpen;
    present_title.overlay_key = GameOverlayKey;
    present_title.overlay_pointer = GameOverlayPointer;
    present_title.map_available = MapAvailable;
    present_title.pointer_percent = PointerPercent;
    present_title.game_pointer = GamePointer;
    wp_reset(&g_waypoint);
    ob_aim_reset(&g_ob_aim);
    sk::Log().Info(std::string("input: controller ") + (g_pad_config.enabled ? "on" : "off"));
    sk::Log().Info(std::string("gameplay: Infinite Health ") + (sk_infinite_health_enabled() ? "on" : "off") +
                   ", Infinite Ally Health " + (sk_infinite_ally_health_enabled() ? "on" : "off") + ", Unarmed Damage " +
                   (sk_unarmed_damage_enabled() ? "on" : "off") + ", Damage Multiplier " +
                   std::to_string(sk_damage_multiplier()) + "x, Show Enemy Health " + (sk_enemy_health_enabled() ? "on" : "off"));
    sk::Log().Info(std::string("gameplay: Unlock All Doors ") + (door_unlock_enabled() ? "on" : "off") + ", " +
                   std::to_string(door_lock_code_count()) + " lock scripts proven");
    sk::Log().Info(std::string("gameplay: No Clip ") + (nc_enabled() ? "on" : "off"));
    sk::Log().Info(std::string("gameplay: Modern Inventory ") + (g_modern_inventory ? "on" : "off") + ", Item Highlight " +
                   (g_item_highlight ? "on" : "off") + ", highlight key " + keys::kHighlightKeys[g_highlight_key].key);
    sk_inventory_set_log(LogInventory);
    sk_journal_set_log(LogJournal);
    sk_message_set_log(LogInventory);
    sk_noclip_reset();
    sk_noclip_set_log(LogNoClip, g_detailed_log ? 1 : 0);
    if (g_detailed_log) sk_door_set_log(LogDoor);
    if (g_detailed_log) sk_combat_set_log(LogCombat);
    sk::Log().Info(std::string("gameplay: Skip Dialogue ") + (sk_skip_enabled() ? "on" : "off") + ", Video Subtitles " +
                   (g_video_subtitles ? "on" : "off"));
    sk::Log().Info(std::string("gameplay: Compass ") + (cp_compass_enabled() ? "on" : "off") + ", Minimap " +
                   (cp_minimap_enabled() ? "on" : "off") + ", Reveal Full Map " + (cp_reveal_map() ? "on" : "off") +
                   ", Waypoints " + (cp_waypoints_enabled() ? "on" : "off") + ", Waypoint Route " + (cp_route_enabled() ? "on" : "off") +
                   ", Objective Text " + (cp_objective_text_enabled() ? "on" : "off") + "; objectives in " +
                   sk::UiLanguage());
    sk_sos_set_frame_count(FramesPresented);

    if (!midi_log_path.empty()) {
        g_midi_log = std::fopen(midi_log_path.c_str(), "wb");
        sk_midi_set_recorder(RecordMidi, nullptr);
    }
    audio_set_logger(WriteAudioLog);
    int audio_live = sk_audio_start(headless ? 1 : 0, audio_wav_path.empty() ? nullptr : audio_wav_path.c_str());
    sk::Log().Info(std::string("audio: float mixer at ") + std::to_string(audio_rate()) + " Hz, " +
                   (audio_live ? "SDL3 output" : headless ? "headless (SDL3 dummy output)" : "no output device"));
    StartMusic(headless, game_dir);
    StartSpeech(game_dir);
    StartAudioDiagnostics(audio_diag_dir, headless);
    ApplyAudioLevels();

    dos32_on_retrace = CaptureOnRetrace;
    if (!StartGameThread()) {
        sk::Log().Error("cannot start the game thread");
        return 3;
    }

    if (headless) {
        std::filesystem::path frame_path;
        if (!frames_dir.empty()) {
            frame_path = sk::PathFromUtf8(frames_dir);
            sk::EnsureDirectory(frame_path);
        }
        double start = NowSeconds();
        if (!frame_path.empty()) {
            g_capture_dir = frame_path;
            g_capture_every = std::max(1, capture_interval_ms * 70 / 1000);
        }
        if (gfx_tick > 0 && (!gfx_trace_path.empty() || !gfx_memory_path.empty()))
            gfx_capture_start(gfx_trace_path.empty() ? nullptr : gfx_trace_path.c_str(),
                              gfx_memory_path.empty() ? nullptr : gfx_memory_path.c_str(), gfx_tick, gfx_ticks);
        dos32_on_retrace = CaptureOnRetrace;
        std::vector<ScriptEvent> pending = ParseInputScript(input_script);
        std::vector<ScriptEvent> releases;
        size_t next_event = 0;
        while (g_game_exit.load() < 0) {
            double elapsed = NowSeconds() - start;
            while (next_event < pending.size() && pending[next_event].at <= elapsed) {
                ScriptEvent e = pending[next_event++];
                DeliverScriptEvent(e);
                if (!e.is_mouse) {
                    e.at += 0.15;
                    e.released = true;
                    releases.push_back(e);
                }
            }
            for (size_t i = 0; i < releases.size();) {
                if (releases[i].at <= elapsed) {
                    DeliverScriptEvent(releases[i]);
                    releases.erase(releases.begin() + static_cast<long>(i));
                } else {
                    ++i;
                }
            }
            if (gfx_capture_done()) {
                dos32_quit = 1;
                break;
            }
            if (seconds > 0.0 && NowSeconds() - start >= seconds) {
                dos32_quit = 1;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(capture_interval_ms));
        }
        for (int i = 0; i < 100 && g_game_exit.load() < 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        sk_sos_shutdown();
        sk_midi_close();
        LogSceneSummary();
        LogNavigationSummary();
        LogCombatSummary();
        sk_audio_shutdown();
        if (g_midi_log) std::fclose(g_midi_log);
        sk::Log().Info("headless: exit " + std::to_string(g_game_exit.load()));
        return g_game_exit.load() < 0 ? 0 : g_game_exit.load();
    }

    GameStart();
    present_run();
    EndSubtitleSession("the game closed");
    LogSceneSummary();
    LogNavigationSummary();
    sk::Log().Info("present: window closed");
    if (sk_options_take_changed() || g_options_due > 0.0) WriteGameOptions();
    if (g_movies_skipped) sk::Log().Info("movie: " + std::to_string(g_movies_skipped) + " skipped with A or Space");
    if (sk_infinite_health_blocked())
        sk::Log().Info("gameplay: Infinite Health absorbed " + std::to_string(sk_infinite_health_blocked()) + " hit(s)");
    if (sk_infinite_ally_health_blocked())
        sk::Log().Info("gameplay: Infinite Ally Health absorbed " + std::to_string(sk_infinite_ally_health_blocked()) + " hit(s)");
    LogDoorSummary();
    LogCombatSummary();
    if (nc_enabled()) sk::Log().Info("gameplay: No Clip " + NoClipTotals());
    dos32_quit = 1;
    for (int i = 0; i < 250 && g_game_exit.load() < 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    sk_sos_shutdown();
    sk_midi_close();
    sk_audio_shutdown();
    const int exit_code = g_game_exit.load() <= 0 ? 0 : g_game_exit.load();
    sk::Log().Info("runtime: exit " + std::to_string(exit_code));
    FinishLog(exit_code);
    return exit_code;
}
