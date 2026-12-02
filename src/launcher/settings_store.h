#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "core/ini.h"
#include "trg/settings.h"

namespace sk {

class IniSettingsStore final : public trg::SettingsStore {
public:
    explicit IniSettingsStore(std::filesystem::path path);

    std::string Get(std::string_view key, std::string_view def = {}) const override;
    void Set(std::string_view key, std::string value) override;
    bool Save() override;
    void ResetToDefaults() override;

    IniFile& ini() { return ini_; }
    const IniFile& ini() const { return ini_; }
    const std::filesystem::path& path() const { return path_; }
    // What the earlier builds' keys became when the file was read.
    const std::vector<std::string>& migrated() const { return migrated_; }

    static void SplitKey(std::string_view key, std::string* section, std::string* name);

private:
    std::filesystem::path path_;
    IniFile ini_;
    std::vector<std::string> migrated_;
};

}
