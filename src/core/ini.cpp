#include "core/ini.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <system_error>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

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

IniRead IniFile::Read(const std::filesystem::path& path, std::string* error) {
    unreadable_.clear();
    std::error_code ec;
    const bool present = std::filesystem::exists(std::filesystem::symlink_status(path, ec));
    std::ifstream file(path, std::ios::binary);
    std::ostringstream text;
    if (file) text << file.rdbuf();
    if (!file || file.bad() || text.bad()) {
        if (error) *error = (present ? "cannot read " : "cannot open ") + PathToUtf8(path);
        if (present) {
            unreadable_ = path.lexically_normal();
            return IniRead::kUnreadable;
        }
        return IniRead::kMissing;
    }
    LoadText(text.str(), error);
    return IniRead::kLoaded;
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

std::string IniFile::ToText() const {
    std::string text = "; Stonekeep Recompiled settings\n";
    for (const auto& section : values_) {
        if (section.first.empty()) {
            for (const auto& entry : section.second) text += entry.first + " = " + entry.second + "\n";
            continue;
        }
        text += "\n[" + section.first + "]\n";
        for (const auto& entry : section.second) text += entry.first + " = " + entry.second + "\n";
    }
    return text;
}

size_t IniFile::Size() const {
    size_t count = 0;
    for (const auto& section : values_) count += section.second.size();
    return count;
}

namespace {

std::FILE* OpenForWrite(const std::filesystem::path& path) {
#ifdef _WIN32
    return _wfopen(path.c_str(), L"wb");
#else
    return std::fopen(path.c_str(), "wb");
#endif
}

int FlushToDisk(std::FILE* file) {
#ifdef _WIN32
    return _commit(_fileno(file));
#else
    return fsync(fileno(file));
#endif
}

std::error_code ReplaceFile(const std::filesystem::path& from, const std::filesystem::path& to) {
#ifdef _WIN32
    if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return {};
    return {int(GetLastError()), std::system_category()};
#else
    std::error_code ec;
    std::filesystem::rename(from, to, ec);
    return ec;
#endif
}

std::error_code SyncFolder(const std::filesystem::path& folder) {
#ifdef _WIN32
    (void)folder; // MOVEFILE_WRITE_THROUGH flushed the replacement
    return {};
#else
    const int fd = open(folder.c_str(), O_RDONLY);
    if (fd < 0) return {errno, std::generic_category()};
    const int failure = fsync(fd) == 0 ? 0 : errno;
    close(fd);
    return {failure == EINVAL ? 0 : failure, std::generic_category()}; // some file systems cannot flush a folder
#endif
}

}

bool IniFile::Save(const std::filesystem::path& path, std::string* error, const IniSaveOptions& options) const {
    const auto fail = [&](const std::string& what, const std::filesystem::path& where, const std::error_code& ec) {
        if (error) *error = "cannot " + what + " " + PathToUtf8(where) + (ec ? ": " + ec.message() : std::string());
        return false;
    };
    const auto injected = [&](const char* operation, const std::filesystem::path& where) {
        return options.fault ? options.fault(operation, where) : std::error_code();
    };
    if (!unreadable_.empty() && unreadable_ == path.lexically_normal()) {
        if (error) *error = PathToUtf8(path) + " exists but could not be read; it is left as it is, not replaced by defaults";
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    const std::string text = ToText();
    std::FILE* file = nullptr;
    if (!(ec = injected("create", temporary))) file = OpenForWrite(temporary);
    if (!file) return fail("write", temporary, ec ? ec : std::error_code(errno, std::generic_category()));
    bool written = !(ec = injected("write", temporary)) && std::fwrite(text.data(), 1, text.size(), file) == text.size();
    if (written && (ec = injected("flush", temporary))) written = false;
    written = written && std::fflush(file) == 0 && FlushToDisk(file) == 0;
    if (!written && !ec) ec = std::error_code(errno, std::generic_category());
    written = (std::fclose(file) == 0) && written;
    if (!written) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return fail("write", temporary, ec ? ec : std::make_error_code(std::errc::io_error));
    }
    for (int attempt = 0; attempt < std::max(options.attempts, 1); ++attempt) {
        if (attempt && options.pause_ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(options.pause_ms));
        if (!(ec = injected("replace", temporary))) ec = ReplaceFile(temporary, path);
        if (!ec) break;
    }
    if (ec) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return fail("replace", path, ec);
    }
    if ((ec = injected("sync", path.parent_path())) || (ec = SyncFolder(path.parent_path()))) return fail("flush the folder of", path, ec);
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
