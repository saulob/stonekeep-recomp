#include "core/storage_diagnostics.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <system_error>

#include "core/game_version.h"
#include "core/log.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace sk {
namespace {
namespace fs = std::filesystem;

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

unsigned long ProcessId() {
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return static_cast<unsigned long>(getpid());
#endif
}

bool IsSlotName(const std::string& lower) {
    return lower.size() == 6 && lower.compare(0, 4, "game") == 0 && std::isdigit(static_cast<unsigned char>(lower[4])) &&
           std::isdigit(static_cast<unsigned char>(lower[5]));
}

std::string SlotsOf(const fs::path& savegame, size_t* count) {
    std::vector<std::string> slots;
    std::error_code ec;
    for (fs::directory_iterator it(savegame, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = Lower(PathToUtf8(it->path().filename()));
        if (!IsSlotName(name) || !it->is_directory(ec)) continue;
        for (fs::directory_iterator inside(it->path(), ec), last; !ec && inside != last; inside.increment(ec)) {
            if (Lower(PathToUtf8(inside->path().filename())) == "gameinfo.sav") {
                slots.push_back(name.substr(4));
                break;
            }
        }
    }
    std::sort(slots.begin(), slots.end());
    *count = slots.size();
    std::string text;
    for (const std::string& slot : slots) text += (text.empty() ? "" : ",") + slot;
    return text;
}

size_t EntriesOf(const fs::path& folder) {
    size_t count = 0;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) ++count;
    return count;
}

bool Present(const fs::path& path) {
    std::error_code ec;
    return fs::exists(fs::symlink_status(path, ec));
}

std::string Writable(const fs::path& folder) {
    const std::string reason = ProbeWritable(folder);
    return reason.empty() ? "writable" : "NOT writable (" + reason + ")";
}

const char* ModeName(LayoutMode mode) {
    switch (mode) {
    case LayoutMode::kDevelopment: return "development";
    case LayoutMode::kUserData: return "user data (the folder of the program cannot hold the player's files)";
    case LayoutMode::kPortable: break;
    }
    return "portable";
}

}

std::string ProbeWritable(const fs::path& folder) {
    std::error_code ec, ignored;
    fs::create_directories(folder, ec);
    if (!fs::is_directory(folder, ignored)) return "cannot create " + PathToUtf8(folder) + (ec ? ": " + ec.message() : std::string());
    const fs::path probe = folder / (".stonekeep_write_probe_" + std::to_string(ProcessId()));
    std::string reason;
    {
        std::ofstream out(probe, std::ios::binary | std::ios::trunc);
        out << "probe";
        out.flush();
        if (!out) reason = "cannot write a file";
    }
    if (reason.empty() && !fs::remove(probe, ec)) reason = "cannot remove a file: " + ec.message();
    if (!reason.empty()) fs::remove(probe, ec);
    return reason;
}

SettingsLoad LoadSettingsFile(IniFile& ini, const fs::path& path) {
    SettingsLoad load;
    load.state = ini.Read(path, &load.error);
    if (load.state != IniRead::kLoaded) ini.Clear();
    load.values = ini.Size();
    return load;
}

std::string SettingsLoadLine(const fs::path& path, const SettingsLoad& load) {
    const std::string where = PathToUtf8(path);
    switch (load.state) {
    case IniRead::kLoaded: return "settings: " + std::to_string(load.values) + " value(s) read from " + where;
    case IniRead::kMissing: return "settings: " + where + " does not exist yet, the defaults are used";
    case IniRead::kUnreadable:
        return "settings: " + where + " exists but could not be read (" + load.error + "); the defaults are used and the file is not replaced";
    }
    return {};
}

std::vector<std::string> DescribeStorage(const Layout& layout, const std::string& edition) {
    std::vector<std::string> lines;
    lines.push_back(std::string("storage: ") + ModeName(layout.mode) + " layout, root " + PathToUtf8(layout.root));
    lines.push_back("storage: user " + PathToUtf8(layout.user_dir) + ", " + Writable(layout.user_dir));
    std::error_code ec;
    const bool present = Present(layout.settings_file);
    lines.push_back("storage: settings " + PathToUtf8(layout.settings_file) + (present ? ", " + std::to_string(fs::file_size(layout.settings_file, ec)) + " bytes" : ", absent"));
    lines.push_back("storage: logs " + PathToUtf8(layout.logs_dir));
    for (const GameVersion& version : KnownVersions()) {
        const std::string folder = EditionFolder(version.id);
        const fs::path saves = layout.saves_dir / folder, config = layout.config_dir / folder / "CONFIG";
        size_t slots = 0;
        const std::string list = SlotsOf(ResolveNoCase(saves, "savegame"), &slots);
        const size_t pending = EntriesOf(saves / "pending");
        const bool selected = !edition.empty() && edition == folder;
        if (!selected && slots == 0 && pending == 0 && !Present(config)) continue;
        std::string line = "storage: edition " + folder + ": saves " + PathToUtf8(saves) + ", " + std::to_string(slots) + " slot(s)";
        if (slots) line += " (" + list + ")";
        line += pending ? ", " + std::to_string(pending) + " pending item(s)" : ", nothing pending";
        line += Present(config) ? ", game configuration present" : ", game configuration absent";
        if (selected) {
            line += "; saves " + Writable(saves) + ", configuration " + Writable(config.parent_path()) + ", session files " +
                    Writable(layout.cache_dir / folder);
        }
        lines.push_back(line);
    }
    return lines;
}

void LogStorage(const std::string& edition) {
    for (const std::string& line : DescribeStorage(CurrentLayout(), edition)) {
        const bool failed = line.find("NOT writable") != std::string::npos;
        if (failed) ReportStorageFailure("folder", line.substr(std::string("storage: ").size()));
        else Log().Info(line);
    }
}

void ReportStorageFailure(const std::string& what, const std::string& detail) {
    Log().Error("storage: " + what + ": " + detail);
    Log().RetainStorage();
}

bool MarkSessionOpen(const fs::path& settings, bool open, std::string* error) {
    IniFile ini;
    if (ini.Read(settings, error) == IniRead::kUnreadable) return false;
    if (open) ini.SetInt("session", "last_exit", -1);
    else ini.Remove("session", "last_exit");
    return ini.Save(settings, error);
}

}
