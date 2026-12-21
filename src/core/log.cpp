#include "core/log.h"
#include "core/log_c.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <ctime>
#include <iomanip>
#include <map>
#include <sstream>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

#include "core/paths.h"

namespace sk {
namespace fs = std::filesystem;
namespace {

char g_direct_path[4200];
std::atomic<int> g_crash_marked{0};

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

// The session number a name carries: stem_NNN followed by nothing, ".log", ".crash.txt", ".dmp" or "_K.dmp"; 0 otherwise.
int SessionNumber(const std::string& name, const std::string& stem) {
    const std::string prefix = stem + "_";
    if (name.rfind(prefix, 0) != 0) return 0;
    size_t digits = 0;
    while (prefix.size() + digits < name.size() && std::isdigit(static_cast<unsigned char>(name[prefix.size() + digits]))) ++digits;
    if (digits < 3 || digits > 9) return 0;
    const std::string rest = name.substr(prefix.size() + digits);
    if (!rest.empty() && rest != ".log" && rest != ".crash.txt" && rest != ".dmp") {
        if (rest.size() < 6 || rest[0] != '_' || rest.compare(rest.size() - 4, 4, ".dmp") != 0) return 0;
        for (size_t i = 1; i + 4 < rest.size(); ++i)
            if (!std::isdigit(static_cast<unsigned char>(rest[i]))) return 0;
    }
    return std::stoi(name.substr(prefix.size(), digits));
}

std::string SessionName(const std::string& stem, int number) {
    std::ostringstream name;
    name << stem << "_" << std::setw(3) << std::setfill('0') << number;
    return name.str();
}

std::FILE* OpenExclusive(const fs::path& path) {
#ifdef _WIN32
    return _wfopen(path.c_str(), L"wxb");
#else
    return std::fopen(path.c_str(), "wxb");
#endif
}

std::FILE* OpenAppend(const fs::path& path) {
#ifdef _WIN32
    return _wfopen(path.c_str(), L"ab");
#else
    return std::fopen(path.c_str(), "ab");
#endif
}

}

int HighestSession(const fs::path& directory, const std::string& stem) {
    int highest = 0;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(directory, ec)) {
        if (ec) break;
        highest = std::max(highest, SessionNumber(PathToUtf8(entry.path().filename()), stem));
    }
    return highest;
}

bool SessionHasArtifacts(const fs::path& directory, const std::string& name) {
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(directory, ec)) {
        if (ec) break;
        const std::string file = PathToUtf8(entry.path().filename());
        if (file == name + ".log" || file.rfind(name, 0) != 0) continue;
        const std::string rest = file.substr(name.size());
        if (rest.empty() || rest == ".crash.txt" || rest == ".dmp" || rest == ".edition" || rest == ".storage" || (rest[0] == '_' && rest.size() > 4 && rest.compare(rest.size() - 4, 4, ".dmp") == 0))
            return true;
    }
    return false;
}

int PruneSessions(const fs::path& directory, const std::string& stem, int keep, const std::string& current) {
    std::map<int, std::string> sessions;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(directory, ec)) {
        if (ec) break;
        const std::string file = PathToUtf8(entry.path().filename());
        const int number = SessionNumber(file, stem);
        if (number) sessions[number] = SessionName(stem, number);
    }
    int removed = 0;
    int excess = static_cast<int>(sessions.size()) - std::max(keep, 1);
    for (const auto& session : sessions) {
        if (excess <= 0) break;
        if (session.second == current || SessionHasArtifacts(directory, session.second)) continue;
        const fs::path log = directory / (session.second + ".log");
        if (!IsSafeRemovalTarget(log, directory)) continue;
        if (fs::remove(log, ec) && !ec) ++removed;
        --excess;
    }
    return removed;
}

Logger& Log() {
    static Logger logger;
    return logger;
}

Logger::~Logger() { Close(); }

bool Logger::Open(const std::string& stem, const fs::path& directory) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (file_) {
        std::fclose(file_);
        file_ = nullptr;
    }
    std::string error;
    if (!EnsureDirectory(directory, &error)) return false;
    int number = HighestSession(directory, stem) + 1;
    for (int attempt = 0; attempt < 1000; ++attempt, ++number) {
        const std::string name = SessionName(stem, number);
        const fs::path candidate = directory / (name + ".log");
        std::FILE* created = OpenExclusive(candidate);
        if (!created) continue;
        std::fclose(created);
        // Appending, so a second writer on the same file (stderr, the crash report) never lands on top of a line.
        file_ = OpenAppend(candidate);
        if (!file_) return false;
        path_ = candidate;
        directory_ = directory;
        session_ = name;
        std::snprintf(g_direct_path, sizeof g_direct_path, "%s", PathToUtf8(candidate).c_str());
        g_crash_marked = 0;
        return true;
    }
    return false;
}

void Logger::Close() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (file_) {
        std::fflush(file_);
        std::fclose(file_);
        file_ = nullptr;
    }
}

void Logger::Finish(bool clean_exit) {
    const bool discard = !detailed_ && clean_exit && !g_crash_marked && !path_.empty() && !SessionHasArtifacts(directory_, session_);
    std::error_code ec;
    bool captures = false;
    if (!session_.empty()) captures = fs::is_directory(directory_ / session_, ec);
    Close();
    if (discard && !captures && IsSafeRemovalTarget(path_, directory_)) fs::remove(path_, ec);
}

void Logger::Keep(const char* suffix) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (session_.empty()) return;
    if (std::FILE* marker = OpenExclusive(directory_ / (session_ + suffix))) std::fclose(marker);
}

void Logger::Retain() { Keep(".edition"); }

void Logger::RetainStorage() { Keep(".storage"); }

void Logger::Write(const char* level, const std::string& message) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!file_) return;
    const std::string line = Timestamp() + " [" + level + "] " + message + "\n";
    std::fwrite(line.data(), 1, line.size(), file_);
    std::fflush(file_);
}

fs::path Logger::NewCaptureDir() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (session_.empty()) return {};
    const fs::path folder = directory_ / session_;
    std::error_code ec;
    fs::create_directories(folder, ec);
    int highest = 0;
    for (const auto& entry : fs::directory_iterator(folder, ec)) {
        const std::string name = PathToUtf8(entry.path().filename());
        if (name.rfind("scene_capture_", 0) == 0) highest = std::max(highest, std::atoi(name.c_str() + 14));
    }
    for (int n = highest + 1; n < highest + 1000; ++n) {
        const fs::path capture = folder / ("scene_capture_" + std::to_string(n));
        if (fs::create_directory(capture, ec)) return capture;
    }
    return {};
}

fs::path Logger::CrashReportPath() const {
    return session_.empty() ? fs::path() : directory_ / (session_ + ".crash.txt");
}

}

extern "C" {

int sk_log_write_direct(const char* text) {
    if (!text || !sk::g_direct_path[0]) return 0;
    const size_t size = std::strlen(text);
#ifdef _WIN32
    HANDLE file = CreateFileA(sk::g_direct_path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return 0;
    DWORD written = 0;
    const int ok = WriteFile(file, text, static_cast<DWORD>(size), &written, nullptr) && written == size && FlushFileBuffers(file);
    CloseHandle(file);
    return ok;
#else
    const int fd = open(sk::g_direct_path, O_WRONLY | O_APPEND | O_CREAT, 0644);
    if (fd < 0) return 0;
    const ssize_t written = write(fd, text, size);
    close(fd);
    return written == static_cast<ssize_t>(size);
#endif
}

const char* sk_log_session_path(void) { return sk::g_direct_path; }

void sk_log_mark_crash(void) { sk::g_crash_marked = 1; }

int sk_log_crash_marked(void) { return sk::g_crash_marked; }

void sk_log_flush(void) {
    std::fflush(nullptr);
}

}
