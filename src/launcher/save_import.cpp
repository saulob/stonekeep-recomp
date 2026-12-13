#include "launcher/save_import.h"

namespace sk::save {
namespace {

std::string LowerAscii(std::string text) {
    for (char& ch : text) ch = (ch >= 'A' && ch <= 'Z') ? char(ch - 'A' + 'a') : ch;
    return text;
}

bool IsSaveFile(const std::string& name) {
    const std::string lower = LowerAscii(name);
    return lower.size() > 4 && lower.compare(lower.size() - 4, 4, ".sav") == 0;
}

} // namespace

SlotImport InspectSlot(const std::filesystem::path& slot_folder, SaveRevision revision) {
    SlotImport out;
    out.revision = revision;
    std::optional<std::vector<SlotFile>> files = ReadSlotFiles(slot_folder, &out.problem);
    if (!files) return out;
    // Original installations hold upper-case names; this port's slots are lower-case, which matters on Linux.
    for (SlotFile& file : *files) file.name = LowerAscii(file.name);
    for (size_t i = 0; i < files->size(); ++i)
        for (size_t j = i + 1; j < files->size(); ++j)
            if ((*files)[i].name == (*files)[j].name) {
                out.problem = "the slot holds two files named " + (*files)[i].name;
                return out;
            }
    std::optional<SaveRevision> found;
    const SlotFile* game_info = nullptr;
    for (SlotFile& file : *files) {
        if (!IsSaveFile(file.name)) continue;
        const std::optional<SaveRevision> own = RevisionOf(file.bytes);
        if (!own) {
            out.problem = file.name + " is not a save of a known version";
            return out;
        }
        if (found && *found != *own) {
            out.problem = "the slot mixes saves of two versions";
            return out;
        }
        found = own;
        if (*own != revision && SetRevision(&file.bytes, revision)) ++out.converted;
        if (file.name == kGameInfoFile) game_info = &file;
    }
    if (!game_info) {
        out.problem = "the slot has no gameinfo.sav";
        return out;
    }
    if (!GameInfo::Parse(game_info->bytes, &out.problem)) return out;
    out.problem.clear();
    out.found = *found;
    out.name = ReadSaveName(slot_folder);
    out.files = std::move(*files);
    out.valid = true;
    return out;
}

std::optional<std::string> CommitSlot(const SlotImport& import, const std::filesystem::path& slot_folder,
                                      const std::filesystem::path& backup_folder, std::string_view edition,
                                      std::string_view slot, std::string_view reason) {
    if (!import.valid) return "the save was not read successfully";
    uintmax_t bytes = 0;
    for (const SlotFile& file : import.files) {
        bytes += file.bytes.size();
        if (LowerAscii(file.name) == kGameInfoFile && !GameInfo::Parse(file.bytes)) return "the save is not valid";
        if (IsSaveFile(file.name) && RevisionOf(file.bytes) != import.revision) return "the save is not of the version asked for";
    }
    if (!HasRoomFor(backup_folder, bytes + SlotBytes(slot_folder))) return "there is not enough free disk space";
    return ReplaceSlotFiles(import.files, slot_folder, backup_folder, edition, slot, reason);
}

std::optional<std::string> ConvertSlot(const std::filesystem::path& slot_folder, SaveRevision revision,
                                       const std::filesystem::path& backup_folder, std::string_view edition,
                                       std::string_view slot) {
    const SlotImport import = InspectSlot(slot_folder, revision);
    if (!import.valid) return import.problem;
    if (import.converted == 0) return std::nullopt;
    return CommitSlot(import, slot_folder, backup_folder, edition, slot, "convert");
}

} // namespace sk::save
