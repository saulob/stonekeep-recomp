#include "bug_report.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <set>
#include <system_error>

#include "core/edition_diagnostics.h"
#include "core/paths.h"
#include "core/ui_text.h"
#include "json_lite.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace sk {
namespace fs = std::filesystem;
namespace {

constexpr std::string_view kLogPrefix = "stonekeep_";
constexpr std::string_view kLogSuffix = ".log";
constexpr std::string_view kDumpSuffix = ".dmp";
constexpr std::string_view kCrashSuffix = ".crash.txt";
constexpr char kMinidumpSignature[] = {'M', 'D', 'M', 'P'};
constexpr uint8_t kDumpFrameHeader[] = {0x44, 0x49, 1, 1};
constexpr size_t kFewestLogDigits = 3, kMostLogDigits = 10;
constexpr size_t kLogsLookedAt = 200;
constexpr size_t kSessionHeadBytes = 128 * 1024;
constexpr size_t kLogTailBytes = 256 * 1024;

constexpr std::string_view kGameStartMark = "launcher: starting the game";
constexpr std::string_view kGameplayMark = "game: ";
constexpr std::string_view kLauncherClosedMarks[] = {"launcher closed", "launcher failed"};

constexpr std::string_view kStorageMarks[] = {"storage:", "settings:", "saves:", "launcher: settings:"};

constexpr char kDescriptionKey[] = "description";
constexpr char kLogTextKey[] = "log_text";

struct FieldName {
    std::string_view key;
    std::string_view label;
};
constexpr FieldName kFieldNames[] = {
    {kDescriptionKey, "Description"},
    {"project", "Project"},
    {"launcher_version", "Port version"},
    {"build", "Build"},
    {"game_build", "Game build"},
    {"game_version", "Game version"},
    {"game_edition", "Game edition"},
    {"original_language", "Original language"},
    {"text_language", "Text language"},
    {"voice_language", "Voice language"},
    {"exe_sha256", "SK.EXE SHA-256"},
    {"operating_system", "Operating system"},
    {"cpu", "CPU"},
    {"gpu", "GPU"},
    {"gpu_driver", "Graphics driver"},
    {"ram", "RAM"},
    {"resolution", "Display resolution"},
    {"dpi", "Display scale"},
    {"renderer", "Renderer"},
    {"render_resolution", "Render resolution"},
    {"filter", "Filter"},
    {"audio", "Audio"},
    {"gameplay", "Gameplay"},
    {"cheats", "Cheats"},
    {"navigation", "Navigation"},
    {"video_subtitles", "Video subtitles"},
    {"skip_dialogue", "Skip dialogue"},
    {"controller", "Controller"},
    {"session", "Session"},
    {"crash", "Crash information"},
    {"log_file", "Selected log"},
    {"log_clipped", "Log shortened to its end"},
    {kLogTextKey, "Log after privacy filtering"},
};

constexpr const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

bool IsGameLogName(std::string_view name) {
    if (!name.starts_with(kLogPrefix) || !name.ends_with(kLogSuffix)) return false;
    name.remove_prefix(kLogPrefix.size());
    name.remove_suffix(kLogSuffix.size());
    return name.size() >= kFewestLogDigits && name.size() <= kMostLogDigits &&
           std::all_of(name.begin(), name.end(), [](char c) { return c >= '0' && c <= '9'; });
}

bool StartsLikeMinidump(const fs::path& file) {
    char head[sizeof(kMinidumpSignature)] = {};
    std::ifstream in(file, std::ios::binary);
    in.read(head, sizeof(head));
    return size_t(in.gcount()) == sizeof(head) && std::equal(std::begin(head), std::end(head), std::begin(kMinidumpSignature));
}

std::string ReadPart(const fs::path& file, uintmax_t offset, size_t size) {
    std::ifstream in(file, std::ios::binary);
    std::string text(size, '\0');
    in.seekg(std::streamoff(offset));
    in.read(text.data(), std::streamsize(size));
    text.resize(size_t(std::max<std::streamsize>(in.gcount(), 0)));
    return text;
}

struct Session {
    LogActivity activity = LogActivity::kLauncher;
    bool closed_in_launcher = false;
};

Session ReadSession(const fs::path& file) {
    const std::string head = ReadPart(file, 0, kSessionHeadBytes);
    const auto holds = [&](std::string_view mark) { return head.find(mark) != std::string::npos; };
    if (holds(kGameplayMark)) return {LogActivity::kGameplay, false};
    if (holds(kGameStartMark)) return {LogActivity::kGameStarted, false};
    const bool closed = std::any_of(std::begin(kLauncherClosedMarks), std::end(kLauncherClosedMarks), holds);
    return {LogActivity::kLauncher, closed};
}

std::time_t SystemTimeOf(fs::file_time_type written) {
    const auto system = std::chrono::system_clock::now() +
                        std::chrono::duration_cast<std::chrono::system_clock::duration>(written - fs::file_time_type::clock::now());
    return std::chrono::system_clock::to_time_t(system);
}

struct LogCandidate {
    fs::path path;
    std::string name;
    fs::file_time_type written;
    uintmax_t bytes = 0;
    bool running = false;
};

bool IsRunningLog(const fs::path& file, const fs::path& running_log) {
    std::error_code ec;
    return !running_log.empty() && (file == running_log || fs::equivalent(file, running_log, ec));
}

std::vector<LogCandidate> LogCandidates(const fs::path& folder, const fs::path& running_log) {
    std::vector<LogCandidate> found;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code entry;
        const std::string name = PathToUtf8(it->path().filename());
        if (!IsGameLogName(name) || !it->is_regular_file(entry) || it->is_symlink(entry)) continue;
        const bool running = IsRunningLog(it->path(), running_log);
        const uintmax_t bytes = running ? fs::file_size(it->path(), entry) : it->file_size(entry);
        const fs::file_time_type written = running ? fs::last_write_time(it->path(), entry) : it->last_write_time(entry);
        if (entry || (bytes == 0 && !running)) continue;
        found.push_back({it->path(), name, written, bytes, running});
    }
    std::sort(found.begin(), found.end(), [](const LogCandidate& a, const LogCandidate& b) {
        if (a.running != b.running) return a.running;
        return a.written != b.written ? a.written > b.written : a.name > b.name;
    });
    return found;
}

void MarkLastGameplay(std::vector<GameLog>& logs) {
    const auto played = [](const GameLog& log) { return log.activity == LogActivity::kGameplay; };
    const auto last = std::find_if(logs.begin(), logs.end(), played);
    if (last != logs.end() && last->role == LogRole::kNone) last->role = LogRole::kLastGameplay;
    for (GameLog& log : logs) {
        if (log.role != LogRole::kNone) continue;
        if (log.activity == LogActivity::kGameplay) log.role = LogRole::kOtherGameplay;
        else if (log.activity == LogActivity::kLauncher) log.role = LogRole::kOtherLauncher;
    }
}

void NoteCrash(GameLog& log) {
    const std::string stem = log.name.substr(0, log.name.size() - kLogSuffix.size());
    std::error_code ec;
    const fs::path text = log.path.parent_path() / (stem + std::string(kCrashSuffix));
    log.crash_text = fs::is_regular_file(text, ec) && !ec;
    log.storage_failure = fs::is_regular_file(log.path.parent_path() / (stem + ".storage"), ec) && !ec;
    const std::string name = DumpNameOf(log.name);
    if (name.empty()) return;
    const fs::path path = log.path.parent_path() / name;
    const DumpProblem problem = CheckCrashDump(log, path);
    if (problem != DumpProblem::kNone && problem != DumpProblem::kTooLarge && problem != DumpProblem::kNotADump) return;
    log.crash = CrashDump{path, name, fs::file_size(path, ec)};
    log.crash_problem = problem;
}

std::string TrimmedDescription(std::string_view text) {
    constexpr std::string_view kSpace = " \t\r\n";
    const size_t first = text.find_first_not_of(kSpace);
    if (first == std::string_view::npos) return {};
    return std::string(text.substr(first, text.find_last_not_of(kSpace) - first + 1));
}

// The crash report of the session, when it wrote one: its own .crash.txt, else the block at the end of its log.
std::string CrashSummary(const GameLog& log, const PrivateFacts& facts) {
    if (!log.Crashed()) return {};
    const std::string stem = log.name.substr(0, log.name.size() - kLogSuffix.size());
    std::string text = ReadPart(log.path.parent_path() / (stem + std::string(kCrashSuffix)), 0, kMostCrashBytes * 2);
    if (text.empty()) {
        std::error_code ec;
        const uintmax_t size = fs::file_size(log.path, ec);
        if (ec) return {};
        const uintmax_t offset = size > kLogTailBytes ? size - kLogTailBytes : 0;
        const std::string tail = ReadPart(log.path, offset, size_t(size - offset));
        const size_t at = tail.find("CRASH REPORT");
        if (at == std::string::npos) return {};
        text = tail.substr(at < 200 ? 0 : at - 200);
    }
    text = ScrubText(text, facts);
    text.resize(std::min(text.size(), BytesOfCharacters(text, kMostCrashBytes)));
    return text;
}

#ifdef _WIN32
std::string WindowsVersionText() {
    using GetVersion = LONG(WINAPI*)(OSVERSIONINFOW*);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto get_version = ntdll ? reinterpret_cast<GetVersion>(reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion"))) : nullptr;
    OSVERSIONINFOW version{};
    version.dwOSVersionInfoSize = sizeof(version);
    if (!get_version || get_version(&version) != 0) return "Windows";
    constexpr DWORD kFirstWindows11Build = 22000;
    const char* name = version.dwMajorVersion == 10 ? (version.dwBuildNumber >= kFirstWindows11Build ? "Windows 11" : "Windows 10")
                                                    : "Windows";
    return std::string(name) + " (build " + std::to_string(version.dwBuildNumber) + ")";
}
#else
std::string LinuxDistributionText() {
    std::ifstream in("/etc/os-release");
    constexpr std::string_view kKey = "PRETTY_NAME=";
    for (std::string line; std::getline(in, line);) {
        if (!line.starts_with(kKey)) continue;
        std::string value = line.substr(kKey.size());
        std::erase(value, '"');
        return value;
    }
    return {};
}
#endif


// "2026-12-20 10:11:12 [info] message" without the part the log adds.
std::string_view StripLogPrefix(std::string_view line) {
    if (line.size() > 22 && line[4] == '-' && line[7] == '-' && line[10] == ' ' && line[13] == ':' && line[16] == ':' &&
        line[19] == ' ' && line[20] == '[') {
        const size_t close = line.find(']', 20);
        if (close != std::string_view::npos) {
            size_t at = close + 1;
            if (at < line.size() && line[at] == ' ') ++at;
            return line.substr(at);
        }
    }
    return line;
}

std::string_view TrimLeft(std::string_view text) {
    const size_t first = text.find_first_not_of(' ');
    return first == std::string_view::npos ? std::string_view() : text.substr(first);
}

int AttemptNumber(std::string_view begin_line) {
    const size_t at = begin_line.find("attempt ");
    if (at == std::string_view::npos) return 1;
    int number = 0;
    for (size_t i = at + 8; i < begin_line.size() && begin_line[i] >= '0' && begin_line[i] <= '9' && number < 100000; ++i)
        number = number * 10 + (begin_line[i] - '0');
    return number > 0 ? number : 1;
}

bool IsSha256Text(std::string_view text) {
    return text.size() == 64 && std::all_of(text.begin(), text.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

constexpr size_t kMostBlockBytes = 256 * 1024;
constexpr std::string_view kBlockOmitted = "[edition diagnostics: shown in full at the top of this log text]";

// `text` without the diagnostics blocks, each replaced by one line saying where they went.
std::string WithoutEditionBlocks(std::string_view text) {
    std::string out;
    bool inside = false;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view line = text.substr(start, end - start);
        const std::string_view message = StripLogPrefix(line);
        if (message.starts_with(kEditionDiagnosticsBegin)) {
            out += kBlockOmitted;
            out += '\n';
            inside = true;
        } else if (message.starts_with(kEditionDiagnosticsEnd)) {
            if (!inside) {
                out.assign(kBlockOmitted);
                out += '\n';
            }
            inside = false;
        } else if (!inside) {
            out.append(line);
            if (end < text.size()) out += '\n';
        }
        if (end == text.size()) break;
        start = end + 1;
    }
    return out;
}

// At most `most` bytes of whole lines, the end line kept.
std::string ClipBlock(const std::string& block, size_t most) {
    if (block.size() <= most) return block;
    const size_t last_line = block.rfind('\n');
    const std::string end_line = last_line == std::string::npos ? std::string() : block.substr(last_line);
    const size_t room = most > end_line.size() + 80 ? most - end_line.size() - 80 : 0;
    size_t cut = block.rfind('\n', room);
    if (cut == std::string::npos) cut = 0;
    return block.substr(0, cut) + "\n[edition diagnostics shortened to fit the report: later lines omitted]" + end_line;
}

}  // namespace

std::vector<GameLog> FindGameLogs(const fs::path& folder, const fs::path& running_log, size_t most, const fs::path& wanted) {
    std::vector<GameLog> logs;
    std::vector<LogCandidate> candidates = LogCandidates(folder, running_log);
    if (candidates.size() > kLogsLookedAt) candidates.resize(kLogsLookedAt);
    for (const LogCandidate& candidate : candidates) {
        const bool asked = !wanted.empty() && candidate.path.lexically_normal() == wanted.lexically_normal();
        if (logs.size() >= most && !asked) continue;
        const Session session = ReadSession(candidate.path);
        EditionAttempt attempt;
        if (session.closed_in_launcher && !candidate.running && !asked) {
            attempt = ReadEditionAttempt(candidate.path);
            std::error_code marker;
            const std::string stem = candidate.name.substr(0, candidate.name.size() - kLogSuffix.size());
            const bool storage = fs::is_regular_file(candidate.path.parent_path() / (stem + ".storage"), marker);
            if (attempt.attempt == 0 && !storage) continue;
        }
        LogRole role = LogRole::kNone;
        if (candidate.running) {
            role = session.activity == LogActivity::kGameplay ? LogRole::kCurrentGameplay : LogRole::kCurrentLauncher;
        }
        GameLog log{candidate.path, candidate.name, SystemTimeOf(candidate.written), candidate.bytes, session.activity, role,
                    std::nullopt, DumpProblem::kMissing};
        NoteCrash(log);
        if (attempt.attempt == 0) attempt = ReadEditionAttempt(candidate.path);
        log.edition_attempt = attempt.attempt;
        log.edition_resolved = attempt.resolved;
        logs.push_back(std::move(log));
    }
    MarkLastGameplay(logs);
    return logs;
}

std::string DumpNameOf(std::string_view log_name) {
    if (!IsGameLogName(log_name)) return {};
    return std::string(log_name.substr(0, log_name.size() - kLogSuffix.size())) + std::string(kDumpSuffix);
}

DumpProblem CheckCrashDump(const GameLog& log, const fs::path& dump) {
    const std::string expected = DumpNameOf(log.name);
    if (expected.empty() || PathToUtf8(dump.filename()) != expected) return DumpProblem::kNotThisLog;
    if (dump.lexically_normal().parent_path() != log.path.lexically_normal().parent_path()) return DumpProblem::kNotThisLog;
    std::error_code ec;
    const fs::file_status status = fs::symlink_status(dump, ec);
    if (ec || !fs::exists(status)) return DumpProblem::kMissing;
    if (!fs::is_regular_file(status)) return DumpProblem::kNotAFile;
    const fs::file_time_type written = fs::last_write_time(dump, ec);
    if (ec) return DumpProblem::kMissing;
    if (std::abs(std::difftime(SystemTimeOf(written), log.written)) > kDumpPairingSeconds) return DumpProblem::kNotThisLog;
    const uintmax_t size = fs::file_size(dump, ec);
    if (ec || size == 0) return DumpProblem::kEmpty;
    if (size > kMostDumpBytes) return DumpProblem::kTooLarge;
    if (size < kFewestDumpBytes || !StartsLikeMinidump(dump)) return DumpProblem::kNotADump;
    return DumpProblem::kNone;
}

bool DefaultAttachCrashReport(const GameLog& log) { return log.CanAttachCrash(); }

size_t DefaultGameLog(const std::vector<GameLog>& logs) {
    const auto crashed = std::find_if(logs.begin(), logs.end(), [](const GameLog& log) { return log.Crashed(); });
    if (crashed != logs.end()) return size_t(crashed - logs.begin());
    const auto unsaved = std::find_if(logs.begin(), logs.end(), [](const GameLog& log) { return log.storage_failure; });
    if (unsaved != logs.end()) return size_t(unsaved - logs.begin());
    const auto started = std::find_if(logs.begin(), logs.end(), [](const GameLog& log) { return log.activity != LogActivity::kLauncher; });
    const auto refused = std::find_if(logs.begin(), logs.end(), [](const GameLog& log) { return log.HasEditionDiagnostics() && !log.edition_resolved; });
    if (refused != logs.end() && (started == logs.end() || refused < started)) return size_t(refused - logs.begin());
    if (started != logs.end()) return size_t(started - logs.begin());
    const auto earlier = std::find_if(logs.begin(), logs.end(), [](const GameLog& log) {
        return log.role != LogRole::kCurrentLauncher && log.role != LogRole::kCurrentGameplay;
    });
    return earlier == logs.end() ? 0 : size_t(earlier - logs.begin());
}

size_t ChooseGameLog(const std::vector<GameLog>& logs, const fs::path& wanted) {
    const auto named = std::find_if(logs.begin(), logs.end(), [&wanted](const GameLog& log) {
        return !wanted.empty() && log.path.lexically_normal() == wanted.lexically_normal();
    });
    return named == logs.end() ? DefaultGameLog(logs) : size_t(named - logs.begin());
}

const char* LogRoleText(LogRole role) {
    switch (role) {
    case LogRole::kCurrentLauncher: return "Current launcher session";
    case LogRole::kCurrentGameplay: return "Current session \xC2\xB7 Launcher + gameplay";
    case LogRole::kLastGameplay: return "Last gameplay";
    case LogRole::kOtherGameplay: return "Gameplay session";
    case LogRole::kOtherLauncher: return "Launcher only";
    case LogRole::kNone: break;
    }
    return nullptr;
}

const char* EditionLogText(const GameLog& log) {
    if (!log.HasEditionDiagnostics()) return nullptr;
    return log.edition_resolved ? "Unknown edition diagnostics \xC2\xB7 imported later" : "Unknown edition diagnostics";
}

const char* StorageLogText(const GameLog& log) { return log.storage_failure ? "Storage problem" : nullptr; }

std::string StorageLines(std::string_view text) {
    std::vector<std::string_view> lines;
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view line = text.substr(start, end - start);
        const std::string_view message = TrimLeft(StripLogPrefix(line));
        for (const std::string_view mark : kStorageMarks) {
            if (message.starts_with(mark)) {
                if (lines.empty() || lines.back() != line) lines.push_back(line);
                break;
            }
        }
        start = end + 1;
    }
    size_t first = lines.size(), bytes = 0;
    while (first > 0 && bytes + lines[first - 1].size() + 1 <= kMostStorageBytes) bytes += lines[--first].size() + 1;
    std::string out;
    for (size_t i = first; i < lines.size(); ++i) {
        out.append(lines[i]);
        out += '\n';
    }
    return out;
}

EditionAttempt FindEditionAttempt(std::string_view text) {
    EditionAttempt found;
    int blocks = 0;
    bool inside = false;
    std::string block;
    int number = 0, candidates = 0;
    std::set<std::string> hashes;
    std::string state;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const std::string_view message = StripLogPrefix(line);
        if (!inside) {
            if (message.starts_with(kEditionDiagnosticsBegin)) {
                inside = true;
                block.assign(message);
                number = AttemptNumber(message);
                candidates = 0;
                hashes.clear();
                state.clear();
            } else if (found.attempt > 0 && message.starts_with("game imported: ")) {
                found.resolved = true;
            }
        } else {
            block += '\n';
            block.append(message);
            const std::string_view trimmed = TrimLeft(message);
            if (trimmed.starts_with(kEditionSummary)) {
                ++candidates;
                const std::string hash = SummaryValue(message, "exe_sha256");
                if (IsSha256Text(hash)) hashes.insert(hash);
                if (state.empty()) {
                    state = SummaryValue(message, "state");
                    std::replace(state.begin(), state.end(), '_', ' ');
                }
            }
            if (message.starts_with(kEditionDiagnosticsEnd)) {
                inside = false;
                ++blocks;
                found.attempt = number;
                found.block = std::move(block);
                found.exe_sha256 = hashes.size() == 1 ? *hashes.begin() : std::string();
                found.state = state;
                found.candidates = candidates;
                found.resolved = false;
                block.clear();
            } else if (block.size() > kMostBlockBytes) {
                inside = false;
                block.clear();
            }
        }
        if (end == text.size()) break;
        start = end + 1;
    }
    found.earlier_attempts = blocks > 1 ? blocks - 1 : 0;
    return found;
}

EditionAttempt ReadEditionAttempt(const fs::path& log) {
    std::error_code ec;
    const uintmax_t size = fs::file_size(log, ec);
    if (ec || size == 0) return {};
    return FindEditionAttempt(ReadPart(log, 0, size_t(std::min<uintmax_t>(size, kEditionScanBytes))));
}

const char* PreviewButtonText(bool preview_open) { return preview_open ? "Close preview" : "Open preview"; }

bool PortugueseUi() { return UiLanguage() == "pt-BR"; }

std::string LogDateText(std::time_t written, bool portuguese) {
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &written);
#else
    localtime_r(&written, &local);
#endif
    char text[40];
    if (portuguese) {
        std::snprintf(text, sizeof(text), "%02d/%02d/%04d %02d:%02d", local.tm_mday, local.tm_mon + 1, local.tm_year + 1900,
                      local.tm_hour, local.tm_min);
    } else {
        std::snprintf(text, sizeof(text), "%s %d, %04d %02d:%02d", kMonths[std::clamp(local.tm_mon, 0, 11)], local.tm_mday,
                      local.tm_year + 1900, local.tm_hour, local.tm_min);
    }
    return text;
}

std::string LogSizeText(uintmax_t bytes) {
    constexpr uintmax_t kKilobyte = 1024, kMegabyte = kKilobyte * 1024;
    char text[32];
    if (bytes < kMegabyte) {
        std::snprintf(text, sizeof(text), "%llu KB",
                      static_cast<unsigned long long>(std::max<uintmax_t>(1, (bytes + kKilobyte / 2) / kKilobyte)));
    } else {
        std::snprintf(text, sizeof(text), "%.1f MB", double(bytes) / double(kMegabyte));
    }
    return text;
}

size_t BytesOfCharacters(std::string_view text, size_t most) {
    size_t characters = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        if ((static_cast<unsigned char>(text[i]) & 0xC0) == 0x80) continue;
        if (characters == most) return i;
        ++characters;
    }
    return text.size();
}

size_t CountCharacters(std::string_view text) {
    return size_t(std::count_if(text.begin(), text.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

DraftProblem CheckDraft(std::string_view description, bool has_log) {
    if (CountCharacters(TrimmedDescription(description)) < kFewestDescriptionCharacters) return DraftProblem::kDescriptionTooShort;
    return has_log ? DraftProblem::kNone : DraftProblem::kNoLog;
}

#ifndef _WIN32
std::string ReadDmiLine(const char* path) {
    std::ifstream in(path);
    std::string line;
    std::getline(in, line);
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) line.pop_back();
    return line;
}
#endif

std::string FormatLinuxOperatingSystem(std::string_view distribution, std::string_view dmi_vendor,
                                       std::string_view dmi_product) {
    const bool steam_deck = dmi_vendor == "Valve" && (dmi_product == "Jupiter" || dmi_product == "Galileo");
    const std::string prefix = steam_deck ? "Steam Deck" : "Linux";
    return distribution.empty() ? prefix : prefix + ": " + std::string(distribution);
}

std::string OperatingSystemText() {
#ifdef _WIN32
    return WindowsVersionText();
#else
    return FormatLinuxOperatingSystem(LinuxDistributionText(), ReadDmiLine("/sys/class/dmi/id/sys_vendor"),
                                      ReadDmiLine("/sys/class/dmi/id/product_name"));
#endif
}

const std::string& IncidentPackage::Value(std::string_view key) const {
    static const std::string missing;
    const auto found = std::find_if(fields.begin(), fields.end(), [&](const IncidentField& field) { return field.key == key; });
    return found == fields.end() ? missing : found->value;
}

std::string LastBytes(std::string_view text, size_t most) {
    if (text.size() <= most) return std::string(text);
    std::string_view tail = text.substr(text.size() - most);
    while (!tail.empty() && (static_cast<unsigned char>(tail.front()) & 0xC0) == 0x80) tail.remove_prefix(1);
    const size_t line = tail.find('\n');
    if (line != std::string_view::npos && line + 1 < tail.size()) tail.remove_prefix(line + 1);
    return std::string(tail);
}

ReportFacts FactsForAttempt(const ReportFacts& facts, const EditionAttempt& attempt) {
    ReportFacts out = facts;
    const bool installed = !facts.game_build.empty() && facts.game_build != "Not installed";
    std::string build = "Unrecognised edition, not imported";
    if (installed) build += " (installed: " + facts.game_build + ")";
    out.game_build = build.substr(0, BytesOfCharacters(build, 96));
    out.game_version.clear();
    out.game_edition.clear();
    out.original_language.clear();
    out.voice_language.clear();
    out.exe_sha256 = attempt.exe_sha256;
    return out;
}

static std::string AudioSummary(std::string_view text, std::string base) {
    const size_t at = text.rfind("config: music_vol=");
    if (at == std::string_view::npos) return base;
    const size_t end = text.find('\n', at);
    const std::string line(text.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at));
    return base + "; " + line;
}

std::optional<IncidentPackage> BuildIncidentPackage(std::string_view description, const GameLog& log, const ReportFacts& facts,
                                                    const PrivateFacts& private_facts, bool attach_crash_dump) {
    std::error_code ec;
    const uintmax_t size = fs::file_size(log.path, ec);
    if (ec || size == 0) return std::nullopt;
    const uintmax_t offset = size > kLogTailBytes ? size - kLogTailBytes : 0;
    std::string raw = ReadPart(log.path, offset, size_t(size - offset));
    if (raw.empty()) return std::nullopt;
    if (offset > 0) {
        const size_t line = raw.find('\n');
        if (line != std::string::npos) raw.erase(0, line + 1);
    }
    const EditionAttempt attempt = ReadEditionAttempt(log.path);
    std::string head;
    bool head_clipped = false;
    if (attempt.attempt > 0) {
        const std::string clipped_block = ClipBlock(attempt.block, kMostEditionBytes);
        head_clipped = clipped_block.size() < attempt.block.size();
        head = "Unknown edition diagnostics of attempt " + std::to_string(attempt.attempt) + " in this session" +
               (attempt.earlier_attempts ? "; " + std::to_string(attempt.earlier_attempts) + " earlier attempt(s) left out" : std::string()) +
               "\n" + ScrubText(clipped_block, private_facts) + "\n--- end of the session log, newest lines last ---\n";
        raw = WithoutEditionBlocks(raw);
    }
    const std::string storage = StorageLines(offset > 0 ? ReadPart(log.path, 0, size_t(std::min<uintmax_t>(kSessionHeadBytes, offset))) + "\n" + raw : raw);
    if (!storage.empty()) {
        head = "Storage and settings lines of this session\n" + ScrubText(storage, private_facts) + "--- end of the storage lines ---\n" + head;
    }
    // The privacy filter can lengthen what was clipped before it (a short network path becomes <network-path>).
    if (head.size() > kMostLogBytes) {
        const size_t cut = head.rfind('\n', kMostLogBytes - 1);
        head.resize(cut == std::string::npos ? 0 : cut + 1);
        head_clipped = true;
    }
    const std::string scrubbed = ScrubText(raw, private_facts);
    std::string text = head + LastBytes(scrubbed, kMostLogBytes - head.size());
    if (text.find_first_not_of(" \t\n") == std::string::npos) return std::nullopt;
    const bool clipped = offset > 0 || head_clipped || text.size() < head.size() + scrubbed.size();
    const ReportFacts effective = attempt.attempt > 0 && !attempt.resolved ? FactsForAttempt(facts, attempt) : facts;

    std::string summary = ScrubText(TrimmedDescription(description), private_facts);
    summary.resize(BytesOfCharacters(summary, kMostDescriptionCharacters));
    if (summary.empty()) return std::nullopt;

    const std::string stem = log.name.substr(0, log.name.size() - kLogSuffix.size());
    std::string values[] = {
        std::move(summary), effective.project, effective.launcher_version, effective.build, effective.game_build, effective.game_version,
        effective.game_edition, effective.original_language, effective.text_language, effective.voice_language, effective.exe_sha256,
        effective.operating_system, effective.cpu, effective.gpu, effective.gpu_driver, effective.ram, effective.resolution, effective.dpi,
        effective.renderer, effective.render_resolution, effective.filter, AudioSummary(scrubbed, effective.audio), effective.gameplay,
        effective.cheats, effective.navigation, effective.video_subtitles, effective.skip_dialogue, effective.controller, stem,
        CrashSummary(log, private_facts), log.name, clipped ? "yes" : "no", std::move(text),
    };
    static_assert(std::size(values) == std::size(kFieldNames), "one value per field");
    IncidentPackage package;
    for (size_t i = 0; i < std::size(kFieldNames); ++i)
        package.fields.push_back({kFieldNames[i].key, kFieldNames[i].label, std::move(values[i])});
    package.crash_dump_requested = attach_crash_dump;
    if (attach_crash_dump && log.crash && CheckCrashDump(log, log.crash->path) == DumpProblem::kNone) {
        std::error_code size_error;
        package.crash_dump = CrashDump{log.crash->path, log.crash->name, fs::file_size(log.crash->path, size_error)};
    }
    return package;
}

std::string IncidentPreviewText(const IncidentPackage& package) {
    std::string out;
    for (const IncidentField& field : package.fields) {
        const std::string label = Tr(std::string(field.label));
        if (field.value.empty() && field.key != kDescriptionKey && field.key != kLogTextKey) continue;
        if (field.key == kDescriptionKey || field.key == kLogTextKey || field.key == "crash") {
            out += (out.empty() ? "" : "\n") + label + ":\n" + field.value + "\n";
            if (field.key != kLogTextKey) out += "\n";
        } else {
            out += label + ": " + field.value + "\n";
        }
    }
    if (package.crash_dump) {
        out += "\n" + std::string(Tr("Crash report")) + ": " + package.crash_dump->name + " (" +
               LogSizeText(package.crash_dump->bytes) + ", " + Tr("sent as a file, not shown here") + ")\n";
    }
    return out;
}

std::string IncidentRequestJson(const IncidentPackage& package, std::string_view client_id) {
    std::string out = "{";
    bool first = true;
    auto add_string = [&](std::string_view key, std::string_view value) {
        if (!first) out += ',';
        first = false;
        out += json::Quote(key) + ':' + json::Quote(value);
    };
    for (const IncidentField& field : package.fields) add_string(field.key, field.value);
    if (package.crash_dump) {
        add_string("dump_file", package.crash_dump->name);
        out += "," + json::Quote("dump_bytes") + ':' + std::to_string(package.crash_dump->bytes);
    }
    if (!client_id.empty()) add_string("client_id", client_id);
    out += '}';
    return out;
}

std::vector<uint8_t> BuildDumpFrame(const uint8_t* payload, size_t size) {
    std::vector<uint8_t> frame(sizeof(kDumpFrameHeader) + size);
    std::copy(std::begin(kDumpFrameHeader), std::end(kDumpFrameHeader), frame.begin());
    if (size > 0 && payload) std::copy(payload, payload + size, frame.begin() + sizeof(kDumpFrameHeader));
    return frame;
}

}  // namespace sk
