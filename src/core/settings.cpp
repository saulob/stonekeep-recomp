#include "core/settings.h"

#include <cstdlib>

namespace sk::settings {
namespace {

void Split(const char* key, std::string* section, std::string* name) {
    const std::string text(key);
    const size_t dot = text.find('.');
    *section = text.substr(0, dot);
    *name = text.substr(dot + 1);
}

std::string Get(const IniFile& ini, const char* key) {
    std::string section, name;
    Split(key, &section, &name);
    return ini.Get(section, name);
}

void Set(IniFile& ini, const char* key, const std::string& value) {
    std::string section, name;
    Split(key, &section, &name);
    ini.Set(section, name, value);
}

bool Has(const IniFile& ini, const std::string& section, const std::string& name) { return ini.Has(section, name); }

// Moves an old key's value to a new key unless the new key is already set, then drops the old one.
bool Move(IniFile& ini, const char* section, const char* name, const char* to, std::string (*convert)(const std::string&),
          std::vector<std::string>& log) {
    if (!Has(ini, section, name)) return false;
    const std::string old = ini.Get(section, name);
    std::string to_section, to_name;
    Split(to, &to_section, &to_name);
    if (!Has(ini, to_section, to_name)) {
        const std::string value = convert ? convert(old) : old;
        if (!value.empty()) Set(ini, to, value);
        log.push_back(std::string(section) + "." + name + "=" + old + " -> " + to + "=" + value);
    }
    ini.Remove(section, name);
    return true;
}

std::string FullscreenToMode(const std::string& v) { return v == "1" || v == "true" ? kBorderless : kWindowed; }

std::string ScaleToFilter(const std::string& v) {
    if (v == "smooth") return "bilinear";
    if (v == "nearest" || v == "bilinear") return v;
    if (v == "sharp" || v == "crt" || v == "catmull") return "sharp";
    return kDefaultFilter;
}

std::string OutputSizeToWindowSize(const std::string& v) { return v == "native" || v.empty() ? "auto" : v; }

std::string FpsLimitKey(const std::string& v) {
    const int n = std::atoi(v.c_str());
    return n <= 0 ? "unlimited" : std::to_string(n);
}

} // namespace

int FpsLimitValue(const std::string& key) {
    if (key == "monitor") return -1;
    const int n = std::atoi(key.c_str());
    return n > 0 ? n : 0;
}

std::vector<std::string> Migrate(IniFile& ini) {
    std::vector<std::string> log;
    if (Has(ini, "display", "scale")) {
        const std::string scale = ini.Get("display", "scale");
        if (scale == "integer" && !Has(ini, "graphics", "integer_scaling")) {
            Set(ini, kIntegerScaling, "1");
            log.push_back("display.scale=integer -> graphics.integer_scaling=1");
        }
    }
    Move(ini, "display", "fullscreen", kDisplayMode, FullscreenToMode, log);
    Move(ini, "display", "scale", kFilter, ScaleToFilter, log);
    if (Has(ini, "graphics", "filter")) {
        const std::string old = ini.Get("graphics", "filter");
        if (old == "catmull" || old == "crt") {
            Set(ini, kFilter, "sharp");
            log.push_back("graphics.filter=" + old + " -> sharp: Catmull-Rom and CRT are gone, Sharp is the best scale");
        }
    }
    Move(ini, "display", "vivid", kVivid, nullptr, log);
    Move(ini, "display", "output_size", kWindowSize, OutputSizeToWindowSize, log);
    Move(ini, "display", "fps_overlay", kFrameCounter, nullptr, log);
    Move(ini, "display", "fps_limit", kFpsLimit, FpsLimitKey, log);
    Move(ini, "display", "controller", kController, nullptr, log);
    if (Has(ini, "graphics", "fps_limit")) {
        ini.Remove("graphics", "fps_limit");
        log.push_back("graphics.fps_limit dropped: the window presents at the monitor's refresh rate");
    }
    for (const char* key : {"gdi", "backend"}) {
        if (Has(ini, "display", key)) {
            ini.Remove("display", key);
            log.push_back(std::string("display.") + key + " dropped: the presenter falls back to GDI on its own");
        }
    }
    for (const char* key : {"mute", "master_volume", "music_volume", "sfx_volume", "voice_volume"}) {
        if (Has(ini, "audio", key)) {
            ini.Remove("audio", key);
            log.push_back(std::string("audio.") + key + " dropped: the game's own volume settings apply");
        }
    }
    if (Has(ini, "sound", "mute")) {
        ini.Remove("sound", "mute");
        log.push_back("sound.mute dropped: the game's own volume settings apply");
    }
    // The first controller layout (LT/RT mouse, X Space, View Esc, Menu Enter) written out whole by "Reset to
    // defaults": dropped, so the current defaults apply. Any other binding is the player's and stays.
    static const char* const kFirstLayout[][2] = {{"pad_left_click", "lt"}, {"pad_right_click", "rt"},
                                                  {"pad_skip", "x"},        {"pad_escape", "back"},
                                                  {"pad_enter", "start"}};
    bool first_layout = true;
    for (const auto& binding : kFirstLayout) first_layout = first_layout && ini.Get("input", binding[0]) == binding[1];
    if (first_layout) {
        for (const auto& binding : kFirstLayout) ini.Remove("input", binding[0]);
        log.push_back("input.pad_* first controller layout -> the current defaults");
    }
    if (Has(ini, "input", "mouse_sensitivity")) {
        ini.Remove("input", "mouse_sensitivity");
        log.push_back("input.mouse_sensitivity dropped: the Options menu's value in CONFIG and the saves applies");
    }
    if (Has(ini, "input", "mouse_mode")) {
        ini.Remove("input", "mouse_mode");
        log.push_back("input.mouse_mode dropped: the mouse is absolute");
    }
    return log;
}

void ResetToDefaults(IniFile& ini) {
    const std::string source = Get(ini, kGameSource), path = Get(ini, kGamePath), place = Get(ini, kWindowPlace);
    const std::string release = Get(ini, kGameVersion);
    ini.Clear();
    if (!release.empty()) Set(ini, kGameVersion, release);
    if (!source.empty()) Set(ini, kGameSource, source);
    if (!path.empty()) Set(ini, kGamePath, path);
    if (!place.empty()) Set(ini, kWindowPlace, place);
}

} // namespace sk::settings
