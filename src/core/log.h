#pragma once

#include <cstdio>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace sk {

// One numbered log per session (stonekeep_007.log, launcher_012.log): created exclusively, so a session never overwrites
// another's. What belongs to a session carries its name: stonekeep_007.crash.txt, stonekeep_007.dmp,
// stonekeep_007\scene_capture_1, stonekeep_007.edition. A session that has anything besides its log is never pruned.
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

    bool is_open() const { return file_ != nullptr; }
    const std::filesystem::path& path() const { return path_; }
    // stonekeep_007: the log's name without the extension.
    std::string session() const { return session_; }

    // Alt+F8 and the crash report keep their files with the session: stonekeep_007\scene_capture_<n>, created exclusively
    // (the next free n), and stonekeep_007.crash.txt.
    std::filesystem::path NewCaptureDir();
    std::filesystem::path CrashReportPath() const;

    // Detailed logging off: a session that ended cleanly and has nothing besides its log removes the log.
    void SetDetailed(bool detailed) { detailed_ = detailed; }
    // Closes the log, and removes it when Detailed logging is off and the exit was clean.
    void Finish(bool clean_exit);
    // Keeps this session's log whatever Detailed logging says, and out of the pruning: a log that holds the diagnostics
    // of an edition the port does not know is what the player sends in a bug report (stonekeep_007.edition marks it).
    void Retain();
    // The same for a session in which a setting or a save could not be written (stonekeep_007.storage).
    void RetainStorage();

private:
    void Keep(const char* suffix);

    std::mutex mutex_;
    std::FILE* file_ = nullptr;
    std::filesystem::path path_;
    std::filesystem::path directory_;
    std::string session_;
    bool detailed_ = true;
};

Logger& Log();

// The numbers in use for `stem` in `directory`: stem_NNN.log, .crash.txt, .dmp, _K.dmp and the stem_NNN folder.
int HighestSession(const std::filesystem::path& directory, const std::string& stem);
// Removes the oldest sessions of `stem` beyond the newest `keep`, except the ones with a crash report, a dump or captures
// and the one named `current`. Returns the number of logs removed.
int PruneSessions(const std::filesystem::path& directory, const std::string& stem, int keep, const std::string& current);
// Whether session `name` (stonekeep_007) has anything besides its log.
bool SessionHasArtifacts(const std::filesystem::path& directory, const std::string& name);

constexpr int kSessionsKept = 50;

}
