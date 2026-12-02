#pragma once

#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>

namespace sk {

class Logger {
public:
    Logger() = default;
    ~Logger();

    bool Open(const std::string& stem, const std::filesystem::path& directory);
    void Close();
    void Write(const char* level, const std::string& message);
    void Info(const std::string& message) { Write("info", message); }
    void Warn(const std::string& message) { Write("warn", message); }
    void Error(const std::string& message) { Write("error", message); }

    bool is_open() const { return file_.is_open(); }
    const std::filesystem::path& path() const { return path_; }

private:
    std::mutex mutex_;
    std::ofstream file_;
    std::filesystem::path path_;
};

Logger& Log();

}
