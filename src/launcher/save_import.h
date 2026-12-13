// A save slot moved between revisions, or in from another game folder, adapted from the Dragon's Crown Pro launcher's
// save_import: the slot is read and converted in memory without writing anything, then committed in one step over a
// slot that is backed up first. The folder it was read from is never written.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "launcher/save_backup.h"
#include "launcher/save_game.h"

namespace sk::save {

struct SlotImport {
    bool valid = false;
    std::string problem;
    SaveRevision found = SaveRevision::k105;    // as read
    SaveRevision revision = SaveRevision::k105; // of `files`
    int converted = 0;                          // .sav files whose version bytes were changed
    std::string name;                           // the name the player gave the save
    std::vector<SlotFile> files;
};

// Reads a slot folder (SAVEGAME\GAMEnn of an original installation, or a slot of this port) and makes it `revision`.
// Every .sav must be a gameinfo or level save of one revision, and gameinfo.sav must hold a party the editor reads.
SlotImport InspectSlot(const std::filesystem::path& slot_folder, SaveRevision revision);

// Writes an inspected slot as `slot_folder`, backing up what that slot holds first (for `reason`).
std::optional<std::string> CommitSlot(const SlotImport& import, const std::filesystem::path& slot_folder,
                                      const std::filesystem::path& backup_folder, std::string_view edition,
                                      std::string_view slot, std::string_view reason);

// The slot converted to `revision` in place: InspectSlot and CommitSlot on the same folder.
std::optional<std::string> ConvertSlot(const std::filesystem::path& slot_folder, SaveRevision revision,
                                       const std::filesystem::path& backup_folder, std::string_view edition,
                                       std::string_view slot);

} // namespace sk::save
