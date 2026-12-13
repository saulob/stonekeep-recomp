// The party block of a Stonekeep save slot's gameinfo.sav, as SK.EXE 1.2 writes and reads it, and the slots of an edition.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace sk::save {

inline constexpr int kSlotCount = 20;
inline constexpr int kPartySize = 4;
inline constexpr int kAttributeCount = 3;
inline constexpr int kSkillCount = 10;
inline constexpr char kGameInfoFile[] = "gameinfo.sav";
inline constexpr char kSaveNameFile[] = "gameinfo.dat";
// Every supported edition plays this SK.EXE's recompiled code (GameVersion::code_sha256), so they share one save format.
inline constexpr char kProvenExeSha256[] = "5517ddeb49c7087d6b2449182020200c58084feb4cae55e31ac8acc6cdbdddd2";

inline constexpr size_t kLocationOffset = 7; // x, y, facing and floor, one word each
inline constexpr size_t kPartyOffset = 15;
inline constexpr size_t kMemberBytes = 0x4CF;
inline constexpr size_t kFixedBytes = kPartyOffset + kPartySize * kMemberBytes;
inline constexpr size_t kMostGameInfoBytes = size_t(4) << 20;

enum class Attribute { kStrength, kAgility, kHealth };
// In the order of the skill records of a party member.
enum class Skill { kMissile, kAxe, kBrawl, kDagger, kHammer, kPolearm, kSword, kShield, kStealth, kMagick };

inline constexpr std::array<Attribute, kAttributeCount> kAttributes = {Attribute::kStrength, Attribute::kAgility,
                                                                      Attribute::kHealth};
inline constexpr std::array<Skill, kSkillCount> kSkillDisplayOrder = {
    Skill::kAxe,     Skill::kBrawl,  Skill::kDagger, Skill::kHammer, Skill::kMagick,
    Skill::kMissile, Skill::kPolearm, Skill::kShield, Skill::kSword,  Skill::kStealth};

struct Range {
    int min = 0;
    int max = 0;
    bool Holds(int value) const { return value >= min && value <= max; }
};
inline constexpr Range kAttributeRange{1, 10};
inline constexpr Range kSkillRange{0, 5};
inline constexpr int kMostHp = 999;
inline constexpr int kHpPerHealthLevel = 20;

inline constexpr int kEmptyMember = -1;
inline constexpr int kDrake = 7;
inline constexpr int kLastCompanion = 14;

const char* AttributeName(Attribute attribute);
const char* SkillName(Skill skill);
// "Drake", "Farli"...; nullptr for a value that is not one of the game's characters.
const char* CharacterName(int type);

// Where the party stands when the game loads the save; floors are the game's own indexes (level name table 0x4E5D44).
struct Location {
    int floor = 0;
    int x = 0;
    int y = 0;
    int facing = 0; // 0 north, 1 west, 2 south, 3 east
    bool operator==(const Location&) const = default;
};

// The floors a save can be moved to, in the order the campaign reaches them; level00 has no way in and is left out.
std::vector<int> SelectableFloors();
// "level01a", the game's name of the floor and of its savegame\<name>.SAV; nullptr for an index the game has no floor for.
const char* FloorFile(int floor);
// The area the floor belongs to ("Ruins"), as the campaign's own documentation names it; nullptr when the floor is not selectable.
const char* FloorArea(int floor);
// The floor's main entrance. `floor_save` is the floor's savegame file when the slot holds one: the entrance is kept only
// while the saved cells still leave it a free view, and falls back to the stairway's own arrival cell. A file that is not a
// level save is ignored, as the game's original map is then all there is to check against.
std::optional<Location> FloorEntrance(int floor, const std::vector<uint8_t>* floor_save = nullptr);

// The version a save names after its type word: "1.05" from the CD and 1.2 executables (and this port), "1.3" from the
// localized releases' own executables.
inline constexpr char kLocalizedSaveVersion[] = "1.3";
std::string SaveVersionOf(const std::vector<uint8_t>& bytes);

// The two revisions are one format: the executables that write them read and write the same fields in the same order
// (0x44B81C, 0x44CDC5, 0x44D3B6, 0x44D731 and their counterparts), and differ only in the five bytes after the type word
// of gameinfo.sav (type 1) and of every levelNN.sav (type 2). The 1.2 code reads only k105.
enum class SaveRevision { k105, k13 };
inline constexpr size_t kRevisionBytes = 5;
const char* RevisionName(SaveRevision revision); // "1.05", "1.3"
// The revision of a gameinfo.sav or a level save; nothing for any other file.
std::optional<SaveRevision> RevisionOf(const std::vector<uint8_t>& bytes);
// The same save at `revision`, the version bytes alone changed; false when `bytes` is not a save of a known revision.
bool SetRevision(std::vector<uint8_t>* bytes, SaveRevision revision);

// Why a field is shown but not offered for editing.
enum class Lock { kNone, kEffect, kOutOfRange, kNotAlive, kUnknownCharacter, kCompanionValues };

class GameInfo {
public:
    // Refuses anything that is not a maze save of a known revision with Drake first and known characters in the party.
    static std::optional<GameInfo> Parse(std::vector<uint8_t> bytes, std::string* problem = nullptr);

    const std::vector<uint8_t>& bytes() const { return bytes_; }
    SaveRevision revision() const { return *RevisionOf(bytes_); }

    int MemberType(int member) const;
    bool Present(int member) const; // a known character
    int AttributeLevel(int member, Attribute attribute) const;
    int SkillLevel(int member, Skill skill) const;
    int Hp(int member) const;
    int MaxHp(int member) const;
    Location Where() const;

    Lock AttributeLock(int member, Attribute attribute) const;
    Lock SkillLock(int member, Skill skill) const;
    Lock HpLock(int member) const;

    // What the game itself writes when a level is reached: the level, no progress and that level's threshold.
    void WriteAttribute(int member, Attribute attribute, int level);
    void WriteSkill(int member, Skill skill, int level);
    void WriteHp(int member, int current, int max);
    void WriteLocation(const Location& where);
    void CopyAttribute(int member, Attribute attribute, const GameInfo& from);
    void CopySkill(int member, Skill skill, const GameInfo& from);
    // A companion's two combat values follow its skills (0x416082).
    void UpdateCompanionValues(int member);

    // The byte ranges an edit may change (the location words and the party's fields); nothing else in the file is ever written.
    static bool EditableByte(size_t offset);

private:
    explicit GameInfo(std::vector<uint8_t> bytes) : bytes_(std::move(bytes)) {}
    int Word(size_t offset) const;
    void SetWord(size_t offset, int value);
    bool CompanionValuesMatch(int member) const;

    std::vector<uint8_t> bytes_;
};

struct SlotInfo {
    int number = 0;
    std::string folder_name; // "game03"
    std::filesystem::path folder;
    std::string name;        // the name the player gave the save in the game
    std::string modified;    // "2026-12-11 18:04", local time
};

std::filesystem::path SlotRoot(const std::filesystem::path& saves_dir);
std::string SlotFolderName(int number);
// The slots that hold a gameinfo.sav, in slot order. Links and anything that is not a plain folder are left out.
std::vector<SlotInfo> ListSlots(const std::filesystem::path& saves_dir);
std::vector<SlotInfo> ListSlotsIn(const std::filesystem::path& slot_root);
// The slots a chosen folder offers: the folder itself when it is a slot, else the slots in it or in its SAVEGAME folder
// (any case). A lone slot whose folder is not named gameNN has number -1.
std::vector<SlotInfo> SlotsInFolder(const std::filesystem::path& folder);
std::filesystem::path GameInfoPath(const std::filesystem::path& slot_folder);
std::string ReadSaveName(const std::filesystem::path& slot_folder);
std::string FileTimeText(const std::filesystem::path& file);

bool ReadFileBytes(const std::filesystem::path& path, std::vector<uint8_t>& out, size_t most = kMostGameInfoBytes);
bool IsLink(const std::filesystem::path& path);

} // namespace sk::save
