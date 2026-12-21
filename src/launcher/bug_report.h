// The Bug Report page's work without a window: the logs it offers, the report it builds and what goes with it.
//
// A report is built into an IncidentPackage, whether or not the player previews it. The preview and the request both read
// that package's fields, so what the player can read is what goes out.
#pragma once

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "log_scrubber.h"

namespace sk {

inline constexpr size_t kMostGameLogs = 5;
inline constexpr size_t kFewestDescriptionCharacters = 10;
inline constexpr size_t kMostDescriptionCharacters = 500;
inline constexpr size_t kMostLogBytes = 64 * 1024;
inline constexpr size_t kMostDumpBytes = 8 * 1024 * 1024;
inline constexpr size_t kFewestDumpBytes = 32;
inline constexpr size_t kDumpChunkBytes = 64 * 1024;
inline constexpr int kDumpPairingSeconds = 120;
inline constexpr int kDumpUploadAttempts = 3;
inline constexpr size_t kMostCrashBytes = 6000;
inline constexpr size_t kMostEditionBytes = 40 * 1024;
inline constexpr size_t kMostStorageBytes = 8 * 1024;
inline constexpr size_t kEditionScanBytes = 4 * 1024 * 1024;
inline constexpr char kTicketPrefix[] = "SK-";

enum class LogActivity { kLauncher, kGameStarted, kGameplay };
enum class LogRole { kNone, kCurrentLauncher, kCurrentGameplay, kLastGameplay, kOtherGameplay, kOtherLauncher };
enum class DumpProblem { kNone, kMissing, kNotThisLog, kNotAFile, kEmpty, kTooLarge, kNotADump };

struct CrashDump {
    std::filesystem::path path;
    std::string name;
    uintmax_t bytes = 0;
};

struct GameLog {
    std::filesystem::path path;
    std::string name;
    std::time_t written = 0;
    uintmax_t bytes = 0;
    LogActivity activity = LogActivity::kLauncher;
    LogRole role = LogRole::kNone;
    std::optional<CrashDump> crash = std::nullopt;
    DumpProblem crash_problem = DumpProblem::kMissing;
    bool crash_text = false;
    // The session could not write a setting or a save (stonekeep_NNN.storage, made when it said so in the log).
    bool storage_failure = false;
    // The newest unknown-edition diagnostics block in the log (its attempt number, 0 for none) and whether the log shows
    // a game imported after it.
    int edition_attempt = 0;
    bool edition_resolved = false;

    bool HasEditionDiagnostics() const { return edition_attempt > 0; }
    // A log that holds the launcher only: no game was started in it.
    bool LauncherOnly() const { return activity == LogActivity::kLauncher; }
    bool Crashed() const { return crash.has_value() || crash_text; }
    bool CanAttachCrash() const { return crash.has_value() && crash_problem == DumpProblem::kNone; }
};

// The logs in `folder`: `running_log` (this launcher's own session) first, then newest first. Left out: other files and
// sessions that closed in the launcher without starting the game.
std::vector<GameLog> FindGameLogs(const std::filesystem::path& folder, const std::filesystem::path& running_log,
                                  size_t most = kMostGameLogs, const std::filesystem::path& wanted = {});

std::string DumpNameOf(std::string_view log_name);

// The unknown-edition diagnostics a launcher session wrote (core/edition_diagnostics.h), read from the log's own text.
struct EditionAttempt {
    int attempt = 0;
    std::string block;             // the begin line to the end line, as logged, without the log's timestamps
    std::string exe_sha256;        // the one executable every described candidate shares; empty when they differ or none
    std::string state;             // the first described candidate's state
    int candidates = 0;
    int earlier_attempts = 0;      // blocks of this log that this one replaces
    bool resolved = false;         // a game was imported after it
};
// The newest complete block of `text`; attempt 0 when there is none.
EditionAttempt FindEditionAttempt(std::string_view text);
// The block of the log file's first kEditionScanBytes.
EditionAttempt ReadEditionAttempt(const std::filesystem::path& log);
DumpProblem CheckCrashDump(const GameLog& log, const std::filesystem::path& dump);
bool DefaultAttachCrashReport(const GameLog& log);

size_t DefaultGameLog(const std::vector<GameLog>& logs);
size_t ChooseGameLog(const std::vector<GameLog>& logs, const std::filesystem::path& wanted);
const char* LogRoleText(LogRole role);
const char* EditionLogText(const GameLog& log);
const char* StorageLogText(const GameLog& log);
// The "storage:", "settings:" and "saves:" lines of a log's text, at most kMostStorageBytes of them, oldest first, with the
// last ones kept when there are more. Empty when there are none.
std::string StorageLines(std::string_view text);
const char* PreviewButtonText(bool preview_open);
std::string LogDateText(std::time_t written, bool portuguese);
std::string LogSizeText(uintmax_t bytes);
bool PortugueseUi();

size_t BytesOfCharacters(std::string_view text, size_t most);
size_t CountCharacters(std::string_view text);

enum class DraftProblem { kNone, kDescriptionTooShort, kNoLog };
DraftProblem CheckDraft(std::string_view description, bool has_log);

// The fields of the installed game, this PC and the launcher's settings that go with every report.
struct ReportFacts {
    std::string project;
    std::string launcher_version;
    std::string build;
    std::string game_build;
    std::string game_version;
    std::string game_edition;
    std::string original_language;
    std::string text_language;
    std::string voice_language;
    std::string exe_sha256;
    std::string operating_system;
    std::string cpu;
    std::string gpu;
    std::string gpu_driver;
    std::string ram;
    std::string resolution;
    std::string dpi;
    std::string renderer;
    std::string render_resolution;
    std::string filter;
    std::string audio;
    std::string gameplay;
    std::string cheats;
    std::string navigation;
    std::string video_subtitles;
    std::string skip_dialogue;
    std::string controller;
};

std::string OperatingSystemText();
std::string FormatLinuxOperatingSystem(std::string_view distribution, std::string_view dmi_vendor,
                                       std::string_view dmi_product);

struct IncidentField {
    std::string_view key;
    std::string_view label;  // English; the preview translates it
    std::string value;
};

struct IncidentPackage {
    std::vector<IncidentField> fields;
    std::optional<CrashDump> crash_dump;
    bool crash_dump_requested = false;
    const std::string& Value(std::string_view key) const;
};

std::string LastBytes(std::string_view text, size_t most);

// The facts of the report, as they are for the selected attempt: a refused edition replaces what the installed game says.
ReportFacts FactsForAttempt(const ReportFacts& facts, const EditionAttempt& attempt);

// Scrubs the log's text and bounds it. nullopt when the log cannot be read or holds nothing. With `attach_crash_dump` the
// log's own dump goes along when it can; the dump is read from the file again when it is sent, never kept in memory.
std::optional<IncidentPackage> BuildIncidentPackage(std::string_view description, const GameLog& log, const ReportFacts& facts,
                                                    const PrivateFacts& private_facts, bool attach_crash_dump = false);

std::string IncidentPreviewText(const IncidentPackage& package);
std::string IncidentRequestJson(const IncidentPackage& package, std::string_view client_id = {});

// Builds one binary dump frame: "DI", version 1, chunk type 1, followed by payload bytes.
std::vector<uint8_t> BuildDumpFrame(const uint8_t* payload, size_t size);

}  // namespace sk
