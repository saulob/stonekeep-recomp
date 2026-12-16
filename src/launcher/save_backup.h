// Whole-slot backups for the Save Editor, adapted from the Dragon's Crown Pro launcher's save_backup: a backup is never
// overwritten, is verified when written, and a restore backs up the slot it replaces first.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sk::save {

struct BackupFile {
    std::string name;
    uintmax_t size = 0;
    std::string sha256;
};

struct SlotBackup {
    std::filesystem::path folder;
    std::string timestamp;     // "20261211-180400-123", with "_<n>" when two fell in the same millisecond
    std::string edition;
    std::string slot;          // "game03"
    std::string reason;        // "edit", "restore"
    std::string original_path;
    std::vector<BackupFile> files;
    bool valid = false;        // its information file is complete
    std::string when() const;  // "2026-12-11 18:04:00"
};

inline constexpr char kBackupMetaFile[] = "backup.meta";

struct SlotFile {
    std::string name;
    std::vector<uint8_t> bytes;
};

// <backups root>\<edition>\<slot>: one folder per backup inside it.
std::filesystem::path BackupFolderFor(const std::filesystem::path& backups_root, const std::string& edition,
                                      const std::string& slot);

// Copies every file of the slot into a new folder and checks each copy. Nothing is left behind when it fails.
std::optional<SlotBackup> CreateSlotBackup(const std::filesystem::path& backup_folder, const std::filesystem::path& slot_folder,
                                           std::string_view edition, std::string_view slot, std::string_view reason,
                                           std::string* error = nullptr);
// Newest first. Links and folders that are not named like a backup are left out.
std::vector<SlotBackup> ListSlotBackups(const std::filesystem::path& backup_folder);
bool BackupBelongsTo(const SlotBackup& backup, std::string_view edition, std::string_view slot);
// Every file is still there with the size and SHA-256 it was backed up with.
std::optional<std::string> VerifySlotBackup(const SlotBackup& backup);

using BytesValidator = bool (*)(const std::vector<uint8_t>& bytes, std::string* problem);
// Writes `target`.tmp, reopens it, replaces `target` with it and reads the result back.
std::optional<std::string> WriteFileAtomically(const std::filesystem::path& target, const std::vector<uint8_t>& bytes,
                                               BytesValidator validate);

// Puts the slot back as the backup holds it, files the backup lacks included: the backup is checked, the current slot is
// backed up, the copy is assembled and checked beside the backups, then swapped in for the slot folder.
std::optional<std::string> RestoreSlotBackup(const SlotBackup& backup, const std::filesystem::path& slot_folder,
                                             const std::filesystem::path& backup_folder, std::string_view edition,
                                             std::string_view slot, BytesValidator validate_game_info);

// Every file of a slot folder, by name; nothing when it holds anything else (a folder, a link, a strange name).
std::optional<std::vector<SlotFile>> ReadSlotFiles(const std::filesystem::path& slot_folder, std::string* error = nullptr);
// Puts `files` in place of the slot folder, which need not exist: a slot that holds files is backed up first (for
// `reason`), the copy is assembled and checked beside the backups, swapped in, and read back.
std::optional<std::string> ReplaceSlotFiles(const std::vector<SlotFile>& files, const std::filesystem::path& slot_folder,
                                            const std::filesystem::path& backup_folder, std::string_view edition,
                                            std::string_view slot, std::string_view reason);

// Whether the volume of `folder` (or its nearest existing parent) has `bytes` free, with room to spare.
bool HasRoomFor(const std::filesystem::path& folder, uintmax_t bytes);
uintmax_t SlotBytes(const std::filesystem::path& slot_folder);

} // namespace sk::save
