// What the session log says about where the player's settings and saves are kept, and whether writing them worked.
// Nothing here reads a save's content: slots are only counted.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "core/ini.h"
#include "core/paths.h"

namespace sk {

// A file created, written, flushed and removed in `folder` (made when missing). Empty when it all worked, else the reason.
std::string ProbeWritable(const std::filesystem::path& folder);

struct SettingsLoad {
    IniRead state = IniRead::kMissing;
    size_t values = 0;
    std::string error;
};

// Reads the settings file into `ini`; `ini` is empty (the defaults) when nothing could be read.
SettingsLoad LoadSettingsFile(IniFile& ini, const std::filesystem::path& path);
std::string SettingsLoadLine(const std::filesystem::path& path, const SettingsLoad& load);

// The "storage:" lines of the log: the layout, the folders the player's data is kept in, whether they take a write, the
// settings file and, for each edition that holds anything, its slots. `edition` also probes that edition's folders.
std::vector<std::string> DescribeStorage(const Layout& layout, const std::string& edition = {});
void LogStorage(const std::string& edition = {});

// A write that did not happen: an error in the log, and the session's log kept whatever Detailed logging says.
void ReportStorageFailure(const std::string& what, const std::string& detail);

// session.last_exit in the settings file, written without touching any other value. False, with the reason, when the file
// could not be read or written; a file that exists and cannot be read is never replaced.
bool MarkSessionOpen(const std::filesystem::path& settings, bool open, std::string* error);

}
