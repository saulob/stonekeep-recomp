#include "core/log.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <system_error>

#include "core/paths.h"

namespace sk {
namespace {

std::string Timestamp() {
    auto now = std::chrono::system_clock::now();
    std::time_t time = std::chrono::system_clock::to_time_t(now);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &time);
#else
    localtime_r(&time, &local);
#endif
    std::ostringstream out;
    out << std::put_time(&local, "%Y-%m-%d %H:%M:%S");
    return out.str();
}

int NextIndex(const std::filesystem::path& directory, const std::string& stem) {
    int highest = 0;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(directory, ec)) {
        if (ec) break;
        std::string name = PathToUtf8(entry.path().filename());
        std::string prefix = stem + "_";
        if (name.rfind(prefix, 0) != 0 || name.size() < prefix.size() + 4) continue;
        if (name.compare(name.size() - 4, 4, ".log") != 0) continue;
        try {
            highest = std::max(highest, std::stoi(name.substr(prefix.size(), 3)));
        } catch (...) {
        }
    }
    return highest + 1;
}

}

Logger& Log() {
    static Logger logger;
    return logger;
}

Logger::~Logger() { Close(); }

bool Logger::Open(const std::string& stem, const std::filesystem::path& directory) {
    std::lock_guard<std::mutex> lock(mutex_);
    Close();
    std::string error;
    if (!EnsureDirectory(directory, &error)) return false;
    int index = NextIndex(directory, stem);
    for (int attempt = 0; attempt < 1000; ++attempt, ++index) {
        std::ostringstream name;
        name << stem << "_" << std::setw(3) << std::setfill('0') << index << ".log";
        std::filesystem::path candidate = directory / name.str();
        std::error_code ec;
        if (std::filesystem::exists(candidate, ec)) continue;
        file_.open(candidate, std::ios::out | std::ios::trunc);
        if (!file_) return false;
        path_ = candidate;
        return true;
    }
    return false;
}

void Logger::Close() {
    if (file_.is_open()) {
        file_.flush();
        file_.close();
    }
}

void Logger::Write(const char* level, const std::string& message) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!file_.is_open()) return;
    file_ << Timestamp() << " [" << level << "] " << message << '\n';
    file_.flush();
}

}
