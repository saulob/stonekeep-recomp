#include "launcher/save_edit.h"

#include <algorithm>
#include <map>
#include <system_error>

#include "core/paths.h"
#include "launcher/save_game.h"

namespace sk::save {
namespace {

int Clamp(int value, Range range) { return std::clamp(value, range.min, range.max); }

bool HpConsistent(const GameInfo& info, int member) {
    return info.Hp(member) >= 1 && info.Hp(member) <= info.MaxHp(member) && info.MaxHp(member) <= kMostHp;
}

std::string LowerAscii(std::string text) {
    for (char& ch : text) ch = (ch >= 'A' && ch <= 'Z') ? char(ch - 'A' + 'a') : ch;
    return text;
}

std::map<std::string, std::filesystem::path> SavedFloorFiles(const std::filesystem::path& folder) {
    std::map<std::string, std::filesystem::path> names;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const std::filesystem::path& path = it->path();
        if (LowerAscii(sk::PathToUtf8(path.extension())) == ".sav" && it->is_regular_file(ec)) names.emplace(LowerAscii(sk::PathToUtf8(path.stem())), path);
    }
    return names;
}

} // namespace

bool ValidGameInfo(const std::vector<uint8_t>& bytes, std::string* problem) {
    return GameInfo::Parse(bytes, problem).has_value();
}

std::optional<SaveEdit> SaveEdit::Open(SlotRef slot, std::string* problem) {
    std::vector<uint8_t> bytes;
    if (!ReadFileBytes(GameInfoPath(slot.slot_folder), bytes)) {
        if (problem) *problem = "the save could not be read";
        return std::nullopt;
    }
    std::optional<GameInfo> info = GameInfo::Parse(std::move(bytes), problem);
    if (!info) return std::nullopt;
    return SaveEdit(std::move(slot), std::move(*info));
}

SaveEdit::SaveEdit(SlotRef slot, GameInfo info)
    : slot_(std::move(slot)), persisted_(info), working_(std::move(info)), floor_files_(SavedFloorFiles(slot_.slot_folder)) {}

bool SaveEdit::FloorEditable() const { return FloorFile(persisted_.Where().floor) != nullptr; }

bool SaveEdit::SetFloor(int floor) {
    if (!FloorEditable()) return false;
    if (floor == persisted_.Where().floor) {
        working_.WriteLocation(persisted_.Where());
        return true;
    }
    const std::optional<Location> entrance = Entrance(floor);
    if (!entrance) return false;
    working_.WriteLocation(*entrance);
    return true;
}

bool SaveEdit::FloorVisited(int floor) const {
    const char* file = FloorFile(floor);
    return file && (floor == persisted_.Where().floor || floor_files_.count(file) != 0);
}

std::optional<Location> SaveEdit::Entrance(int floor) const {
    std::vector<uint8_t> saved;
    const char* file = FloorFile(floor);
    const auto it = file ? floor_files_.find(file) : floor_files_.end();
    const bool read = it != floor_files_.end() && ReadFileBytes(it->second, saved);
    return FloorEntrance(floor, read ? &saved : nullptr);
}

Lock SaveEdit::HpLock(int member) const { return persisted_.HpLock(member); }

Lock SaveEdit::AttributeLock(int member, Attribute attribute) const {
    const Lock hp = persisted_.HpLock(member);
    if (hp == Lock::kNotAlive || hp == Lock::kUnknownCharacter) return hp;
    const Lock lock = persisted_.AttributeLock(member, attribute);
    if (lock == Lock::kNone && attribute == Attribute::kHealth && hp != Lock::kNone) return hp;
    return lock;
}

Lock SaveEdit::SkillLock(int member, Skill skill) const {
    const Lock hp = persisted_.HpLock(member);
    if (hp == Lock::kNotAlive || hp == Lock::kUnknownCharacter) return hp;
    return persisted_.SkillLock(member, skill);
}

void SaveEdit::SetAttribute(int member, Attribute attribute, int level) {
    if (AttributeLock(member, attribute) != Lock::kNone) return;
    level = Clamp(level, kAttributeRange);
    const int previous = working_.AttributeLevel(member, attribute);
    if (level == previous) return;
    if (level == persisted_.AttributeLevel(member, attribute)) working_.CopyAttribute(member, attribute, persisted_);
    else working_.WriteAttribute(member, attribute, level);
    if (attribute == Attribute::kHealth) {
        const int step = (level - previous) * kHpPerHealthLevel;
        const int max = std::clamp(working_.MaxHp(member) + step, 1, kMostHp);
        working_.WriteHp(member, std::clamp(working_.Hp(member) + step, 1, max), max);
    }
}

void SaveEdit::SetSkill(int member, Skill skill, int level) {
    if (SkillLock(member, skill) != Lock::kNone) return;
    level = Clamp(level, kSkillRange);
    if (level == working_.SkillLevel(member, skill)) return;
    if (level == persisted_.SkillLevel(member, skill)) working_.CopySkill(member, skill, persisted_);
    else working_.WriteSkill(member, skill, level);
    working_.UpdateCompanionValues(member);
}

void SaveEdit::SetHp(int member, int current, int max) {
    if (HpLock(member) != Lock::kNone) return;
    max = std::clamp(max, 1, kMostHp);
    working_.WriteHp(member, std::clamp(current, 1, max), max);
}

std::vector<Change> SaveEdit::Changes() const {
    std::vector<Change> changes;
    if (persisted_.Where().floor != working_.Where().floor)
        changes.push_back({0, Field::kFloor, 0, persisted_.Where().floor, working_.Where().floor});
    for (int member = 0; member < kPartySize; ++member) {
        if (!persisted_.Present(member)) continue;
        for (Attribute attribute : kAttributes) {
            const int before = persisted_.AttributeLevel(member, attribute), after = working_.AttributeLevel(member, attribute);
            if (before != after) changes.push_back({member, Field::kAttribute, int(attribute), before, after});
        }
        if (persisted_.Hp(member) != working_.Hp(member))
            changes.push_back({member, Field::kHp, 0, persisted_.Hp(member), working_.Hp(member)});
        if (persisted_.MaxHp(member) != working_.MaxHp(member))
            changes.push_back({member, Field::kMaxHp, 0, persisted_.MaxHp(member), working_.MaxHp(member)});
        for (Skill skill : kSkillDisplayOrder) {
            const int before = persisted_.SkillLevel(member, skill), after = working_.SkillLevel(member, skill);
            if (before != after) changes.push_back({member, Field::kSkill, int(skill), before, after});
        }
    }
    return changes;
}

SaveEdit::Result SaveEdit::Apply(const Checks& checks) {
    detail_.clear();
    last_backup_.reset();
    if (!dirty()) return Result::kNothingToApply;
    const auto game_running = [&checks] { return checks.game_running && checks.game_running(); };
    if (game_running()) return Result::kGameRunning;
    for (int member = 0; member < kPartySize; ++member) {
        const bool edited = persisted_.Hp(member) != working_.Hp(member) || persisted_.MaxHp(member) != working_.MaxHp(member);
        if (edited && !HpConsistent(working_, member)) return Result::kInvalidHp;
    }
    if (working_.Where() != persisted_.Where()) {
        const std::optional<Location> entrance = Entrance(working_.Where().floor);
        if (!FloorEditable() || !entrance || *entrance != working_.Where()) {
            detail_ = "the floor is not one the game can be moved to";
            return Result::kInvalidFloor;
        }
    }
    const std::vector<uint8_t>& next = working_.bytes();
    if (!ValidGameInfo(next, &detail_)) return Result::kInvalidSave;
    if (next.size() != persisted_.bytes().size()) return Result::kInvalidSave;
    for (size_t i = 0; i < next.size(); ++i) {
        if (next[i] != persisted_.bytes()[i] && !GameInfo::EditableByte(i)) {
            detail_ = "an edit reached outside the fields the editor writes";
            return Result::kInvalidSave;
        }
    }

    const std::filesystem::path file = GameInfoPath(slot_.slot_folder);
    std::vector<uint8_t> on_disk;
    if (!ReadFileBytes(file, on_disk)) return Result::kMissing;
    if (on_disk != persisted_.bytes()) return Result::kStale;
    const uintmax_t slot_bytes = SlotBytes(slot_.slot_folder);
    if (checks.has_room && (!checks.has_room(slot_.backup_folder, slot_bytes) || !checks.has_room(slot_.slot_folder, next.size() * 2)))
        return Result::kNoSpace;
    last_backup_ = CreateSlotBackup(slot_.backup_folder, slot_.slot_folder, slot_.edition, slot_.slot, "edit", &detail_);
    if (!last_backup_) return Result::kBackupFailed;
    if (game_running()) return Result::kGameRunning;
    if (!ReadFileBytes(file, on_disk)) return Result::kMissing;
    if (on_disk != persisted_.bytes()) return Result::kStale;
    if (std::optional<std::string> error = WriteFileAtomically(file, next, ValidGameInfo)) {
        detail_ = *error;
        return Result::kWriteFailed;
    }
    std::vector<uint8_t> reread;
    std::optional<GameInfo> written = ReadFileBytes(file, reread) ? GameInfo::Parse(reread) : std::nullopt;
    if (!written || written->bytes() != next) {
        detail_ = "the written save did not read back identically";
        return Result::kWriteFailed;
    }
    persisted_ = *written;
    working_ = std::move(*written);
    return Result::kApplied;
}

} // namespace sk::save
