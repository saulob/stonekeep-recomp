// The pending edit of one slot's gameinfo.sav: the persisted file, a working copy, and the only path that writes it.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "launcher/save_backup.h"
#include "launcher/save_game.h"

namespace sk::save {

struct SlotRef {
    std::string edition; // the edition's folder name, "gog-en"
    std::string slot;    // "game03"
    std::filesystem::path slot_folder;
    std::filesystem::path backup_folder;
};

enum class Field { kAttribute, kSkill, kHp, kMaxHp, kFloor };

struct Change {
    int member = 0;
    Field field = Field::kAttribute;
    int index = 0; // the Attribute or the Skill
    int before = 0;
    int after = 0;
};

bool ValidGameInfo(const std::vector<uint8_t>& bytes, std::string* problem);

class SaveEdit {
public:
    enum class Result {
        kApplied,
        kNothingToApply,
        kGameRunning,
        kInvalidHp,
        kInvalidFloor,
        kInvalidSave,
        kMissing,
        kStale,
        kNoSpace,
        kBackupFailed,
        kWriteFailed
    };
    struct Checks {
        std::function<bool()> game_running;
        std::function<bool(const std::filesystem::path& folder, uintmax_t bytes)> has_room = HasRoomFor;
    };

    static std::optional<SaveEdit> Open(SlotRef slot, std::string* problem = nullptr);

    const SlotRef& slot() const { return slot_; }
    const GameInfo& persisted() const { return persisted_; }
    const GameInfo& working() const { return working_; }

    bool dirty() const { return working_.bytes() != persisted_.bytes(); }
    void Discard() { working_ = persisted_; }

    // Locks are decided on the file as it was loaded, so an edit never locks or unlocks a field.
    Lock AttributeLock(int member, Attribute attribute) const;
    Lock SkillLock(int member, Skill skill) const;
    Lock HpLock(int member) const;

    // Out-of-range values are clamped; a locked field is left alone. Health moves both HP values by 20 per level, as the
    // game does when it raises Health.
    void SetAttribute(int member, Attribute attribute, int level);
    void SetSkill(int member, Skill skill, int level);
    void SetHp(int member, int current, int max);

    // The floor is moved to by its main entrance and nothing else of the save changes: the floor's own savegame file is
    // read when the slot already holds one, so the cell chosen is still open there, and the original map otherwise. Choosing the saved floor again puts the saved
    // location back. False for a floor the game does not have or without an entrance, and when the saved floor is unknown.
    bool FloorEditable() const;
    bool SetFloor(int floor);
    Location Where() const { return working_.Where(); }
    // The slot holds the floor's savegame file, so the game takes the floor from it instead of from the original map.
    bool FloorVisited(int floor) const;

    std::vector<Change> Changes() const;

    // Checks the game is closed and the file is still the one loaded, backs up the whole slot, writes through a checked
    // temporary file and reads the result back. Nothing on disk changes unless every step succeeds.
    Result Apply(const Checks& checks);
    const std::string& detail() const { return detail_; }
    const std::optional<SlotBackup>& last_backup() const { return last_backup_; }

private:
    SaveEdit(SlotRef slot, GameInfo info);
    std::optional<Location> Entrance(int floor) const;

    SlotRef slot_;
    GameInfo persisted_;
    GameInfo working_;
    std::string detail_;
    std::optional<SlotBackup> last_backup_;
    std::map<std::string, std::filesystem::path> floor_files_; // the slot's savegame files by lower-case name without the extension
};

} // namespace sk::save
