#pragma once

#include <filesystem>
#include <map>
#include <vector>
#include <string>

namespace sk {

class IniFile {
public:
    bool Load(const std::filesystem::path& path, std::string* error = nullptr);
    bool LoadText(const std::string& text, std::string* error = nullptr);
    bool Save(const std::filesystem::path& path, std::string* error = nullptr) const;

    std::string Get(const std::string& section, const std::string& key, const std::string& fallback = {}) const;
    bool Has(const std::string& section, const std::string& key) const;
    int GetInt(const std::string& section, const std::string& key, int fallback) const;
    bool GetBool(const std::string& section, const std::string& key, bool fallback) const;
    void Set(const std::string& section, const std::string& key, const std::string& value);
    void SetInt(const std::string& section, const std::string& key, int value);
    void SetBool(const std::string& section, const std::string& key, bool value);
    void Remove(const std::string& section, const std::string& key);
    void Clear();
    std::vector<std::string> Sections() const;

private:
    std::map<std::string, std::map<std::string, std::string>> values_;
};

}
