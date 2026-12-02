#include "launcher/settings_store.h"

#include "core/log.h"
#include "core/paths.h"
#include "core/settings.h"

namespace sk {

IniSettingsStore::IniSettingsStore(std::filesystem::path path) : path_(std::move(path)) {
    ini_.Load(path_);
    true_value = "1";
    false_value = "0";
    migrated_ = settings::Migrate(ini_);
    for (const std::string& line : migrated_) Log().Info("settings: migrated " + line);
}

void IniSettingsStore::SplitKey(std::string_view key, std::string* section, std::string* name) {
    size_t dot = key.find('.');
    if (dot == std::string_view::npos) {
        *section = "launcher";
        *name = std::string(key);
    } else {
        *section = std::string(key.substr(0, dot));
        *name = std::string(key.substr(dot + 1));
    }
}

std::string IniSettingsStore::Get(std::string_view key, std::string_view def) const {
    std::string section, name;
    SplitKey(key, &section, &name);
    return ini_.Get(section, name, std::string(def));
}

void IniSettingsStore::Set(std::string_view key, std::string value) {
    std::string section, name;
    SplitKey(key, &section, &name);
    ini_.Set(section, name, std::move(value));
}

bool IniSettingsStore::Save() {
    std::string error;
    bool ok = ini_.Save(path_, &error);
    if (!ok) Log().Error("settings: " + error);
    return ok;
}

void IniSettingsStore::ResetToDefaults() { settings::ResetToDefaults(ini_); }

}
