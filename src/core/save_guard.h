// Writes a save beside the slot it replaces (saves/pending) and swaps it in only when it is whole: the game empties a slot
// before it writes to it (0x408C57) and ignores what closing a file answers.
#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <system_error>

namespace sk {

struct SaveGuardOptions {
    int attempts = 25; // of a step another program's open handle may refuse
    int pause_ms = 20;
    // For tests: an error here stands for the operation's own ("create", "flush", "rename" or "remove").
    std::function<std::error_code(const char* operation, const std::filesystem::path& path)> fault;
};

// The folder the game's files of the slot go to between BeginSave and FinishSave.
std::filesystem::path PendingSave(const std::filesystem::path& saves, int slot);

// The host path of a file of the slot being written; false for any other file of the game.
bool MapPendingSave(const std::filesystem::path& saves, int slot, const std::string& relative, std::string* out);

// False when the save could not be swapped in later: nothing may be written then. The slot is left as it is.
bool BeginSave(const std::filesystem::path& saves, int slot, std::string* error, const SaveGuardOptions& options = {});

// `written`: every write and close of the game succeeded. True when the slot holds the new save; the earlier one stays otherwise.
bool FinishSave(const std::filesystem::path& saves, int slot, bool written, std::string* error, const SaveGuardOptions& options = {});

// A save of the game in progress: the host's count of failed file operations since BeginSlotSave decides, together with the game's
// own answer, whether the save may take the slot.
struct SlotSave {
    int slot = -1;
    unsigned failures = 0;
    unsigned failures_at_start = 0;
};

bool BeginSlotSave(const std::filesystem::path& saves, int slot, unsigned failed_operations, SlotSave* save, std::string* error,
                   const SaveGuardOptions& options = {});

// `failed_operations`: the host's count now. A slot other than the one begun, or none begun, is refused.
bool FinishSlotSave(const std::filesystem::path& saves, int slot, SlotSave* save, bool written, unsigned failed_operations, std::string* error,
                    const SaveGuardOptions& options = {});

// Settles what a session that ended during a save left. Returns how many slots had something to settle.
int RecoverSaves(const std::filesystem::path& saves, std::string* error, const SaveGuardOptions& options = {});

}
