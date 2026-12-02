#include "core/ini.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <system_error>

#include "core/paths.h"

namespace sk {
namespace {

std::string Trim(std::string text) {
    auto is_space = [](unsigned char c) { return std::isspace(c) != 0; };
    text.erase(text.begin(), std::find_if_not(text.begin(), text.end(), is_space));
    text.erase(std::find_if_not(text.rbegin(), text.rend(), is_space).base(), text.end());
    return text;
}

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

}

bool IniFile::Load(const std::filesystem::path& path, std::string* error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        if (error) *error = "cannot open " + PathToUtf8(path);
        return false;
    }
    std::ostringstream text;
    text << file.rdbuf();
    return LoadText(text.str(), error);
}

bool IniFile::LoadText(const std::string& text, std::string* error) {
    (void)error;
    values_.clear();
    std::istringstream file(text);
    std::string line;
    std::string section;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string trimmed = Trim(line);
        if (trimmed.empty() || trimmed[0] == ';' || trimmed[0] == '#') continue;
        if (trimmed.front() == '[' && trimmed.back() == ']') {
            section = Lower(Trim(trimmed.substr(1, trimmed.size() - 2)));
            continue;
        }
        size_t equals = trimmed.find('=');
        if (equals == std::string::npos) continue;
        std::string key = Lower(Trim(trimmed.substr(0, equals)));
        std::string value = Trim(trimmed.substr(equals + 1));
        if (!key.empty()) values_[section][key] = value;
    }
    return true;
}

bool IniFile::Save(const std::filesystem::path& path, std::string* error) const {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    if (!file) {
        if (error) *error = "cannot write " + PathToUtf8(temporary);
        return false;
    }
    file << "; Stonekeep Recompiled settings\n";
    for (const auto& section : values_) {
        if (section.first.empty()) {
            for (const auto& entry : section.second) file << entry.first << " = " << entry.second << "\n";
            continue;
        }
        file << "\n[" << section.first << "]\n";
        for (const auto& entry : section.second) file << entry.first << " = " << entry.second << "\n";
    }
    file.close();
    if (!file) {
        if (error) *error = "failed while writing " + PathToUtf8(temporary);
        std::filesystem::remove(temporary, ec);
        return false;
    }
    std::filesystem::rename(temporary, path, ec);
    if (ec) {
        std::filesystem::remove(path, ec);
        ec.clear();
        std::filesystem::rename(temporary, path, ec);
    }
    if (ec) {
        if (error) *error = ec.message();
        std::filesystem::remove(temporary, ec);
        return false;
    }
    return true;
}

std::string IniFile::Get(const std::string& section, const std::string& key, const std::string& fallback) const {
    auto s = values_.find(Lower(section));
    if (s == values_.end()) return fallback;
    auto k = s->second.find(Lower(key));
    return k == s->second.end() || k->second.empty() ? fallback : k->second;
}

bool IniFile::Has(const std::string& section, const std::string& key) const {
    auto s = values_.find(Lower(section));
    return s != values_.end() && s->second.count(Lower(key)) != 0;
}

int IniFile::GetInt(const std::string& section, const std::string& key, int fallback) const {
    std::string value = Get(section, key);
    if (value.empty()) return fallback;
    try {
        size_t used = 0;
        int result = std::stoi(value, &used);
        return used == value.size() ? result : fallback;
    } catch (...) {
        return fallback;
    }
}

bool IniFile::GetBool(const std::string& section, const std::string& key, bool fallback) const {
    std::string value = Lower(Get(section, key));
    if (value.empty()) return fallback;
    if (value == "1" || value == "true" || value == "yes" || value == "on") return true;
    if (value == "0" || value == "false" || value == "no" || value == "off") return false;
    return fallback;
}

void IniFile::Set(const std::string& section, const std::string& key, const std::string& value) {
    values_[Lower(section)][Lower(key)] = value;
}

void IniFile::SetInt(const std::string& section, const std::string& key, int value) {
    Set(section, key, std::to_string(value));
}

void IniFile::SetBool(const std::string& section, const std::string& key, bool value) {
    Set(section, key, value ? "1" : "0");
}

void IniFile::Remove(const std::string& section, const std::string& key) {
    auto s = values_.find(Lower(section));
    if (s != values_.end()) s->second.erase(Lower(key));
}

void IniFile::Clear() { values_.clear(); }

std::vector<std::string> IniFile::Sections() const {
    std::vector<std::string> out;
    for (const auto& entry : values_) if (!entry.first.empty()) out.push_back(entry.first);
    return out;
}

}
