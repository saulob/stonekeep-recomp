#include "launcher/save_backup.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

#include "core/paths.h"
#include "core/sha256.h"
#include "launcher/save_game.h"

namespace sk::save {
namespace {

constexpr char kMetaHeader[] = "stonekeep-slot-backup=1";
constexpr size_t kMostToken = 64;
constexpr uintmax_t kMostMetaBytes = 64 * 1024;
constexpr uintmax_t kMostSlotFileBytes = uintmax_t(64) << 20;
constexpr int kMostSlotFiles = 256;
constexpr int kMostNameAttempts = 100;
constexpr uintmax_t kSpareBytes = uintmax_t(16) << 20;

std::string Timestamp() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t time = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &time);
#else
    localtime_r(&time, &tm);
#endif
    char stamp[24];
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm);
    const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
    char result[32];
    std::snprintf(result, sizeof result, "%s-%03d", stamp, int(millis));
    return result;
}

bool Digits(std::string_view text) {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](char ch) { return ch >= '0' && ch <= '9'; });
}

bool IsStamp(std::string_view text) {
    if (text.size() < 19 || !Digits(text.substr(0, 8)) || text[8] != '-' || !Digits(text.substr(9, 6)) || text[15] != '-' ||
        !Digits(text.substr(16, 3)))
        return false;
    return text.size() == 19 || (text[19] == '_' && Digits(text.substr(20)) && text.size() <= 24);
}

// Slot file names and the meta's fields: plain names only, never a path.
bool PlainToken(std::string_view text) {
    if (text.empty() || text.size() > kMostToken || text.front() == '.') return false;
    return std::all_of(text.begin(), text.end(), [](char ch) {
        return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' ||
               ch == '.';
    });
}

std::string LowerAscii(std::string text) {
    for (char& ch : text) ch = (ch >= 'A' && ch <= 'Z') ? char(ch - 'A' + 'a') : ch;
    return text;
}

bool SamePath(const std::filesystem::path& a, const std::filesystem::path& b) {
    std::error_code first, second;
    const std::filesystem::path left = std::filesystem::weakly_canonical(sk::Absolute(a), first);
    const std::filesystem::path right = std::filesystem::weakly_canonical(sk::Absolute(b), second);
    return !first && !second && left == right;
}

// The bytes reach the disk before the caller renames or reports the file, so a power loss leaves a whole file.
bool WriteBytes(const std::filesystem::path& path, const std::vector<uint8_t>& bytes) {
#ifdef _WIN32
    FILE* out = _wfopen(path.c_str(), L"wb");
#else
    FILE* out = std::fopen(path.c_str(), "wb");
#endif
    if (!out) return false;
    bool ok = std::fwrite(bytes.data(), 1, bytes.size(), out) == bytes.size() && std::fflush(out) == 0;
#ifdef _WIN32
    ok = ok && FlushFileBuffers(HANDLE(_get_osfhandle(_fileno(out))));
#else
    ok = ok && fsync(fileno(out)) == 0;
#endif
    return std::fclose(out) == 0 && ok;
}

bool ReplaceDurably(const std::filesystem::path& from, const std::filesystem::path& to, std::error_code& ec) {
#ifdef _WIN32
    if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    ec.assign(int(GetLastError()), std::system_category());
#else
    if (std::rename(from.c_str(), to.c_str()) == 0) {
        const int folder = open(to.parent_path().c_str(), O_RDONLY | O_DIRECTORY);
        if (folder >= 0) {
            fsync(folder);
            close(folder);
        }
        return true;
    }
    ec.assign(errno, std::generic_category());
#endif
    return false;
}

bool WriteText(const std::filesystem::path& path, const std::string& text) {
    return WriteBytes(path, std::vector<uint8_t>(text.begin(), text.end()));
}

std::string Hash(const std::vector<uint8_t>& bytes) { return sk::Sha256Hex(bytes.data(), bytes.size()); }

std::optional<std::vector<SlotFile>> ReadSlot(const std::filesystem::path& slot_folder, std::string* error) {
    std::vector<SlotFile> files;
    std::error_code ec;
    if (IsLink(slot_folder) || !std::filesystem::is_directory(slot_folder, ec)) {
        if (error) *error = "the save slot is not a folder";
        return std::nullopt;
    }
    for (std::filesystem::directory_iterator it(slot_folder, ec), end; it != end; it.increment(ec)) {
        if (ec) break;
        const std::filesystem::path& path = it->path();
        const std::string name = sk::PathToUtf8(path.filename());
        if (IsLink(path) || !std::filesystem::is_regular_file(path, ec) || !PlainToken(name) || int(files.size()) >= kMostSlotFiles) {
            if (error) *error = "the save slot holds something that is not a save file: " + name;
            return std::nullopt;
        }
        SlotFile file;
        file.name = name;
        if (!ReadFileBytes(path, file.bytes, size_t(kMostSlotFileBytes))) {
            if (error) *error = "could not read " + name;
            return std::nullopt;
        }
        files.push_back(std::move(file));
    }
    if (ec) {
        if (error) *error = "could not list the save slot";
        return std::nullopt;
    }
    std::sort(files.begin(), files.end(), [](const SlotFile& a, const SlotFile& b) { return a.name < b.name; });
    return files;
}

std::optional<std::string> SlotFileProblem(const std::vector<SlotFile>& files) {
    if (int(files.size()) > kMostSlotFiles) return "the save slot holds too many files";
    for (const SlotFile& file : files)
        if (!PlainToken(file.name) || file.bytes.size() > kMostSlotFileBytes) return "not a save file: " + file.name;
    return std::nullopt;
}

std::string MetaText(const SlotBackup& backup) {
    std::ostringstream text;
    text << kMetaHeader << "\n"
         << "timestamp=" << backup.timestamp << "\n"
         << "edition=" << backup.edition << "\n"
         << "slot=" << backup.slot << "\n"
         << "reason=" << backup.reason << "\n"
         << "original_path=" << backup.original_path << "\n";
    for (const BackupFile& file : backup.files) text << "file=" << file.name << "\t" << file.size << "\t" << file.sha256 << "\n";
    return text.str();
}

bool IsHex64(const std::string& text) {
    return text.size() == 64 &&
           std::all_of(text.begin(), text.end(), [](char ch) { return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'); });
}

SlotBackup ReadBackup(const std::filesystem::path& folder) {
    SlotBackup backup;
    backup.folder = folder;
    const std::filesystem::path meta = folder / kBackupMetaFile;
    std::vector<uint8_t> bytes;
    if (!ReadFileBytes(meta, bytes, size_t(kMostMetaBytes))) return backup;
    std::istringstream lines(std::string(bytes.begin(), bytes.end()));
    std::string line;
    bool header = false;
    bool files_ok = true;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line == kMetaHeader) {
            header = true;
            continue;
        }
        const size_t at = line.find('=');
        if (at == std::string::npos) continue;
        const std::string key = line.substr(0, at), value = line.substr(at + 1);
        if (key == "timestamp") backup.timestamp = value;
        else if (key == "edition") backup.edition = value;
        else if (key == "slot") backup.slot = value;
        else if (key == "reason") backup.reason = value;
        else if (key == "original_path") backup.original_path = value;
        else if (key == "file") {
            BackupFile file;
            std::istringstream fields(value);
            std::string size;
            std::getline(fields, file.name, '\t');
            std::getline(fields, size, '\t');
            std::getline(fields, file.sha256, '\t');
            files_ok = files_ok && PlainToken(file.name) && Digits(size) && size.size() < 16 && IsHex64(file.sha256);
            if (files_ok) file.size = std::stoull(size);
            backup.files.push_back(std::move(file));
        }
    }
    const bool has_game_info = std::any_of(backup.files.begin(), backup.files.end(),
                                           [](const BackupFile& file) { return LowerAscii(file.name) == kGameInfoFile; });
    backup.valid = header && files_ok && has_game_info && IsStamp(backup.timestamp) && PlainToken(backup.edition) &&
                   PlainToken(backup.slot) && PlainToken(backup.reason);
    if (!backup.valid) backup.files.clear();
    return backup;
}

// Removes a folder this module created, and only the files it put there: never a link, never anything outside `parent`.
void RemoveOwnFolder(const std::filesystem::path& folder, const std::filesystem::path& parent,
                     const std::vector<std::string>& names) {
    if (folder.empty() || !SamePath(folder.parent_path(), parent) || !sk::IsSafeRemovalTarget(folder, parent) || IsLink(folder))
        return;
    std::error_code ec;
    for (const std::string& name : names) {
        const std::filesystem::path file = folder / name;
        if (!IsLink(file) && std::filesystem::is_regular_file(file, ec)) std::filesystem::remove(file, ec);
    }
    std::filesystem::remove(folder, ec); // only when it is empty
}

bool EnsureFolder(const std::filesystem::path& folder) {
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    return std::filesystem::is_directory(folder, ec);
}

std::vector<std::string> NamesOf(const std::vector<SlotFile>& files) {
    std::vector<std::string> names;
    for (const SlotFile& file : files) names.push_back(file.name);
    return names;
}

// A new folder named after the time inside `parent`; never one that is already there.
std::optional<std::pair<std::filesystem::path, std::string>> ClaimFolder(const std::filesystem::path& parent,
                                                                         const std::string& prefix) {
    const std::string stamp = Timestamp();
    std::error_code ec;
    for (int attempt = 0; attempt < kMostNameAttempts; ++attempt) {
        const std::string name = stamp + (attempt == 0 ? std::string() : "_" + std::to_string(attempt));
        const std::filesystem::path folder = parent / (prefix + name);
        if (std::filesystem::exists(std::filesystem::symlink_status(folder, ec))) continue;
        if (std::filesystem::create_directory(folder, ec) && !ec) return std::make_pair(folder, name);
    }
    return std::nullopt;
}

bool CopyChecked(const std::vector<SlotFile>& files, const std::filesystem::path& folder) {
    for (const SlotFile& file : files) {
        std::vector<uint8_t> written;
        const std::filesystem::path path = folder / file.name;
        if (!WriteBytes(path, file.bytes) || !ReadFileBytes(path, written, size_t(kMostSlotFileBytes)) || written != file.bytes)
            return false;
    }
    return true;
}

} // namespace

std::string SlotBackup::when() const {
    if (!IsStamp(timestamp)) return {};
    return timestamp.substr(0, 4) + "-" + timestamp.substr(4, 2) + "-" + timestamp.substr(6, 2) + " " + timestamp.substr(9, 2) +
           ":" + timestamp.substr(11, 2) + ":" + timestamp.substr(13, 2);
}

std::filesystem::path BackupFolderFor(const std::filesystem::path& backups_root, const std::string& edition,
                                      const std::string& slot) {
    return backups_root / edition / slot;
}

bool HasRoomFor(const std::filesystem::path& folder, uintmax_t bytes) {
    std::filesystem::path probe = sk::Absolute(folder);
    std::error_code ec;
    while (!probe.empty() && !std::filesystem::is_directory(probe, ec)) {
        if (probe == probe.parent_path()) break;
        probe = probe.parent_path();
    }
    const std::filesystem::space_info space = std::filesystem::space(probe, ec);
    return !ec && space.available >= bytes && space.available - bytes >= kSpareBytes;
}

uintmax_t SlotBytes(const std::filesystem::path& slot_folder) {
    uintmax_t total = 0;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(slot_folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code size_ec;
        if (it->is_regular_file(size_ec)) total += it->file_size(size_ec);
    }
    return total;
}

std::optional<SlotBackup> CreateSlotBackup(const std::filesystem::path& backup_folder, const std::filesystem::path& slot_folder,
                                           std::string_view edition, std::string_view slot, std::string_view reason,
                                           std::string* error) {
    const auto fail = [error](const std::string& why) -> std::optional<SlotBackup> {
        if (error) *error = why;
        return std::nullopt;
    };
    if (!PlainToken(edition) || !PlainToken(slot) || !PlainToken(reason)) return fail("the backup has no valid name");
    std::optional<std::vector<SlotFile>> files = ReadSlot(slot_folder, error);
    if (!files) return std::nullopt;
    if (files->empty()) return fail("the save slot is empty");
    uintmax_t total = 0;
    for (const SlotFile& file : *files) total += file.bytes.size();
    if (!HasRoomFor(backup_folder, total)) return fail("there is not enough free disk space for a backup");
    std::error_code ec;
    std::filesystem::create_directories(backup_folder, ec);
    if (IsLink(backup_folder) || !std::filesystem::is_directory(backup_folder, ec)) return fail("could not create the backup folder");
    const auto claimed = ClaimFolder(backup_folder, "");
    if (!claimed) return fail("could not create a new backup folder");

    SlotBackup backup;
    backup.folder = claimed->first;
    backup.timestamp = claimed->second;
    backup.edition = std::string(edition);
    backup.slot = std::string(slot);
    backup.reason = std::string(reason);
    backup.original_path = sk::PathToUtf8(slot_folder);
    for (const SlotFile& file : *files) backup.files.push_back({file.name, file.bytes.size(), Hash(file.bytes)});
    std::vector<std::string> names = NamesOf(*files);
    names.push_back(kBackupMetaFile);
    if (!CopyChecked(*files, backup.folder) || !WriteText(backup.folder / kBackupMetaFile, MetaText(backup))) {
        RemoveOwnFolder(backup.folder, backup_folder, names);
        return fail("could not write the backup");
    }
    SlotBackup reread = ReadBackup(backup.folder);
    if (!reread.valid || VerifySlotBackup(reread)) {
        RemoveOwnFolder(backup.folder, backup_folder, names);
        return fail("the backup did not read back identically");
    }
    return reread;
}

std::vector<SlotBackup> ListSlotBackups(const std::filesystem::path& backup_folder) {
    std::vector<SlotBackup> backups;
    std::error_code ec;
    if (IsLink(backup_folder) || !std::filesystem::is_directory(backup_folder, ec)) return backups;
    for (std::filesystem::directory_iterator it(backup_folder, ec), end; !ec && it != end; it.increment(ec)) {
        const std::filesystem::path& path = it->path();
        std::error_code type_ec;
        if (IsLink(path) || !it->is_directory(type_ec) || !IsStamp(sk::PathToUtf8(path.filename()))) continue;
        backups.push_back(ReadBackup(path));
    }
    std::sort(backups.begin(), backups.end(), [](const SlotBackup& a, const SlotBackup& b) {
        return sk::PathToUtf8(a.folder.filename()) > sk::PathToUtf8(b.folder.filename());
    });
    return backups;
}

bool BackupBelongsTo(const SlotBackup& backup, std::string_view edition, std::string_view slot) {
    return backup.valid && backup.edition == edition && backup.slot == slot;
}

std::optional<std::string> VerifySlotBackup(const SlotBackup& backup) {
    if (!backup.valid) return "the backup's information file is missing or damaged";
    for (const BackupFile& file : backup.files) {
        std::vector<uint8_t> bytes;
        if (!ReadFileBytes(backup.folder / file.name, bytes, size_t(kMostSlotFileBytes))) return "a backup file is missing: " + file.name;
        if (bytes.size() != file.size || Hash(bytes) != file.sha256) return "a backup file changed: " + file.name;
    }
    return std::nullopt;
}

std::optional<std::string> WriteFileAtomically(const std::filesystem::path& target, const std::vector<uint8_t>& bytes,
                                               BytesValidator validate) {
    std::string problem;
    if (validate && !validate(bytes, &problem)) return "write refused: " + (problem.empty() ? std::string("invalid save") : problem);
    std::error_code ec;
    std::filesystem::path temporary = target;
    temporary += ".tmp";
    if (IsLink(temporary) || (std::filesystem::exists(temporary, ec) && !std::filesystem::is_regular_file(temporary, ec)))
        return "the temporary file's name is taken";
    std::filesystem::remove(temporary, ec);
    if (!WriteBytes(temporary, bytes)) {
        std::filesystem::remove(temporary, ec);
        return "could not write the temporary copy";
    }
    std::vector<uint8_t> reopened;
    if (!ReadFileBytes(temporary, reopened, bytes.size() + 1) || reopened != bytes) {
        std::filesystem::remove(temporary, ec);
        return "the temporary copy did not reopen identically";
    }
    if (!ReplaceDurably(temporary, target, ec)) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return "could not replace the save: " + ec.message();
    }
    std::vector<uint8_t> final_bytes;
    if (!ReadFileBytes(target, final_bytes, bytes.size() + 1) || final_bytes != bytes) return "the save did not read back identically";
    if (validate && !validate(final_bytes, &problem)) return "the written save failed validation: " + problem;
    return std::nullopt;
}

std::optional<std::string> RestoreSlotBackup(const SlotBackup& backup, const std::filesystem::path& slot_folder,
                                             const std::filesystem::path& backup_folder, std::string_view edition,
                                             std::string_view slot, BytesValidator validate_game_info) {
    if (!BackupBelongsTo(backup, edition, slot) || !SamePath(backup.folder.parent_path(), backup_folder))
        return "the backup belongs to another save slot";
    if (std::optional<std::string> problem = VerifySlotBackup(backup)) return problem;
    std::vector<SlotFile> files;
    uintmax_t total = 0;
    for (const BackupFile& file : backup.files) {
        SlotFile copy;
        copy.name = file.name;
        if (!ReadFileBytes(backup.folder / file.name, copy.bytes, size_t(kMostSlotFileBytes)) || Hash(copy.bytes) != file.sha256)
            return "the backup changed while it was read";
        total += copy.bytes.size();
        if (LowerAscii(file.name) == kGameInfoFile && validate_game_info) {
            std::string problem;
            if (!validate_game_info(copy.bytes, &problem)) return "the backup is not a valid save: " + problem;
        }
        files.push_back(std::move(copy));
    }
    if (!HasRoomFor(backup_folder, total + SlotBytes(slot_folder))) return "there is not enough free disk space to restore";
    return ReplaceSlotFiles(files, slot_folder, backup_folder, edition, slot, "restore");
}

std::optional<std::vector<SlotFile>> ReadSlotFiles(const std::filesystem::path& slot_folder, std::string* error) {
    return ReadSlot(slot_folder, error);
}

std::optional<std::string> ReplaceSlotFiles(const std::vector<SlotFile>& files, const std::filesystem::path& slot_folder,
                                            const std::filesystem::path& backup_folder, std::string_view edition,
                                            std::string_view slot, std::string_view reason) {
    if (std::optional<std::string> problem = SlotFileProblem(files)) return problem;
    std::error_code ec;
    const bool slot_exists = std::filesystem::exists(std::filesystem::symlink_status(slot_folder, ec));
    if (slot_exists && (IsLink(slot_folder) || !std::filesystem::is_directory(slot_folder, ec)))
        return "the save slot is not a folder";
    std::vector<std::string> current_names;
    if (slot_exists) {
        std::string error;
        const std::optional<std::vector<SlotFile>> current = ReadSlot(slot_folder, &error);
        if (!current) return error;
        current_names = NamesOf(*current);
        if (!current->empty() && !CreateSlotBackup(backup_folder, slot_folder, edition, slot, reason, &error))
            return "could not back up the current save first: " + error;
    }

    if (!EnsureFolder(backup_folder)) return "could not prepare the new copy of the save";
    const auto staging = ClaimFolder(backup_folder, ".restore-");
    if (!staging) return "could not prepare the new copy of the save";
    const std::vector<std::string> names = NamesOf(files);
    if (!CopyChecked(files, staging->first)) {
        RemoveOwnFolder(staging->first, backup_folder, names);
        return "could not prepare the new copy of the save";
    }
    std::filesystem::path aside;
    if (!slot_exists && !EnsureFolder(slot_folder.parent_path())) {
        RemoveOwnFolder(staging->first, backup_folder, names);
        return "could not create the save folder";
    }
    if (slot_exists) {
        aside = backup_folder / (".replaced-" + staging->second);
        std::filesystem::rename(slot_folder, aside, ec);
        if (ec) {
            RemoveOwnFolder(staging->first, backup_folder, names);
            return "the save slot is in use and could not be replaced";
        }
    }
    std::filesystem::rename(staging->first, slot_folder, ec);
    if (ec) {
        std::error_code back;
        if (!aside.empty()) std::filesystem::rename(aside, slot_folder, back);
        RemoveOwnFolder(staging->first, backup_folder, names);
        return "could not put the new copy of the save in place";
    }
    for (const SlotFile& file : files) {
        std::vector<uint8_t> written;
        if (!ReadFileBytes(slot_folder / file.name, written, size_t(kMostSlotFileBytes)) || written != file.bytes)
            return "the save did not read back identically";
    }
    // The slot that was replaced is already in its own backup.
    if (!aside.empty()) RemoveOwnFolder(aside, backup_folder, current_names);
    return std::nullopt;
}

} // namespace sk::save
