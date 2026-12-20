#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <system_error>
#include <vector>

namespace sk {

enum class IniRead { kLoaded, kMissing, kUnreadable };

struct IniSaveOptions {
    int attempts = 10; // of the replacing step, which another program's open handle may refuse for a moment
    int pause_ms = 15;
    // For tests: an error here stands for the operation's own ("create", "write", "flush", "replace" or "sync").
    std::function<std::error_code(const char* operation, const std::filesystem::path& path)> fault;
};

class IniFile {
public:
    // kMissing: nothing is there. kUnreadable: something is there and could not be read; Save then refuses to replace it.
    IniRead Read(const std::filesystem::path& path, std::string* error = nullptr);
    bool Load(const std::filesystem::path& path, std::string* error = nullptr) { return Read(path, error) == IniRead::kLoaded; }
    bool LoadText(const std::string& text, std::string* error = nullptr);
    // Writes beside `path`, flushes, and replaces it in one step: the file is the earlier one or the new one, never part
    // of either, and never removed when the replacement fails.
    bool Save(const std::filesystem::path& path, std::string* error = nullptr, const IniSaveOptions& options = {}) const;
    std::string ToText() const;
    size_t Size() const;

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
    std::filesystem::path unreadable_;
};

}
