#include "launcher/save_game.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <system_error>

#include "core/paths.h"
#include "runtime/floor_entry.h"

namespace sk::save {
namespace {

constexpr size_t kTypeOffset = 0;
constexpr size_t kLocationX = kLocationOffset;
constexpr size_t kLocationY = kLocationOffset + 2;
constexpr size_t kLocationFacing = kLocationOffset + 4;
constexpr size_t kLocationFloor = kLocationOffset + 6;
constexpr size_t kVersionOffset = 2;
constexpr uint8_t kRevisionText[2][kRevisionBytes] = {{'1', '.', '0', '5', 0}, {'1', '.', '3', 0, 0}};

constexpr size_t kStats = 0x10D;
constexpr size_t kAttributeRecords = kStats + 0x14;
constexpr size_t kAttributeRecordBytes = 12;
constexpr size_t kAttributeEffect = 8;
constexpr size_t kHp = kStats + 0x38;
constexpr size_t kMaxHp = kStats + 0x3A;
constexpr size_t kSkillRecords = kStats + 0x3C;
constexpr size_t kSkillRecordBytes = 6;
constexpr size_t kCompanionFirst = kStats + 0x168;
constexpr size_t kCompanionSecond = kStats + 0x16A;
constexpr size_t kLevelProgressThreshold = 6;

constexpr int kAttributeThresholds[] = {1, 40, 100, 200, 350, 500, 700, 900, 1100, 1400, -1};
constexpr int kWeaponThresholds[] = {20, 100, 220, 450, 1000, -1};
constexpr int kLoreThresholds[] = {40, 150, 300, 600, 1500, -1};

size_t MemberBase(int member) { return kPartyOffset + size_t(member) * kMemberBytes; }
size_t AttributeRecord(int member, Attribute attribute) {
    return MemberBase(member) + kAttributeRecords + size_t(attribute) * kAttributeRecordBytes;
}
size_t SkillRecord(int member, Skill skill) { return MemberBase(member) + kSkillRecords + size_t(skill) * kSkillRecordBytes; }

int SkillThreshold(Skill skill, int level) {
    const bool lore = skill == Skill::kStealth || skill == Skill::kMagick;
    return lore ? kLoreThresholds[level] : kWeaponThresholds[level];
}

struct CompanionFormula {
    Skill first;
    Skill second_a;
    Skill second_b;
};
// For Farli (8) to Wahooka (14), the game's own pairing.
constexpr CompanionFormula kCompanionFormulas[] = {
    {Skill::kHammer, Skill::kShield, Skill::kAxe},     {Skill::kAxe, Skill::kShield, Skill::kHammer},
    {Skill::kDagger, Skill::kAxe, Skill::kShield},     {Skill::kDagger, Skill::kPolearm, Skill::kSword},
    {Skill::kMissile, Skill::kShield, Skill::kMagick}, {Skill::kMagick, Skill::kSword, Skill::kShield},
    {Skill::kMagick, Skill::kShield, Skill::kSword},
};

constexpr const char* kFloorAreas[FE_FLOORS] = {
    nullptr,       "Ruins",         "Lower Keep",       "Sewers",           "Mines",        "Lower Mines",
    "Temple Entrance", "Throggi Temple", "Feeding Grounds", "Upper Feeding Grounds", "Clan Hall", "Faerie Realm",
    "Ice Caves",   "Gate of the Ancients", "Pits",      "Entrance",         "Palace",       "Tower 1",
    "Tower 2",     "Tower 3",       "Tower 4",          "Tower Nook",       "End Game",
};

bool KnownCompanion(int type) { return type > kDrake && type <= kLastCompanion; }

std::string LowerAscii(std::string text) {
    for (char& ch : text) ch = (ch >= 'A' && ch <= 'Z') ? char(ch - 'A' + 'a') : ch;
    return text;
}

// The file in `folder` named `name` without regard to case; `folder / name` when there is none.
std::filesystem::path FileNoCase(const std::filesystem::path& folder, const std::string& name) {
    std::error_code ec;
    const std::string wanted = LowerAscii(name);
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (LowerAscii(sk::PathToUtf8(it->path().filename())) == wanted) return it->path();
    }
    return folder / name;
}

} // namespace

const char* AttributeName(Attribute attribute) {
    switch (attribute) {
    case Attribute::kStrength: return "Strength";
    case Attribute::kAgility: return "Agility";
    case Attribute::kHealth: return "Health";
    }
    return "";
}

const char* SkillName(Skill skill) {
    switch (skill) {
    case Skill::kMissile: return "Missile";
    case Skill::kAxe: return "Axe";
    case Skill::kBrawl: return "Brawl";
    case Skill::kDagger: return "Dagger";
    case Skill::kHammer: return "Hammer";
    case Skill::kPolearm: return "Polearm";
    case Skill::kSword: return "Sword";
    case Skill::kShield: return "Shield";
    case Skill::kStealth: return "Stealth";
    case Skill::kMagick: return "Magick";
    }
    return "";
}

std::vector<int> SelectableFloors() {
    std::vector<int> floors;
    for (int i = 0; i < fe_progression_count(); ++i) floors.push_back(fe_progression_at(i));
    return floors;
}

const char* FloorFile(int floor) { return fe_file(floor); }

const char* FloorArea(int floor) { return fe_entry(floor, nullptr) ? kFloorAreas[floor] : nullptr; }

namespace {

constexpr size_t kLevelSaveHeader = 11; // word 2, the revision's five bytes, then the grid's height and width
constexpr size_t kLevelSaveCell = 21;

std::optional<fe_grid_t> LevelSaveGrid(const std::vector<uint8_t>& bytes) {
    if (bytes.size() < kLevelSaveHeader || bytes[0] != 2 || bytes[1] != 0 || !RevisionOf(bytes)) return std::nullopt;
    const int height = bytes[7] | (bytes[8] << 8);
    const int width = bytes[9] | (bytes[10] << 8);
    if (width <= 0 || height <= 0 || size_t(width) * size_t(height) * kLevelSaveCell > bytes.size() - kLevelSaveHeader)
        return std::nullopt;
    return fe_grid_t{width, height, bytes.data() + kLevelSaveHeader};
}

} // namespace

std::optional<Location> FloorEntrance(int floor, const std::vector<uint8_t>* floor_save) {
    std::optional<fe_grid_t> grid;
    if (floor_save) grid = LevelSaveGrid(*floor_save);
    fe_entry_t entry;
    if (!fe_entry_in(floor, grid ? &*grid : nullptr, &entry)) return std::nullopt;
    return Location{floor, entry.x, entry.y, entry.facing};
}

const char* CharacterName(int type) {
    static constexpr const char* kNames[] = {"Drake", "Farli", "Karzak", "Dombur", "Skuz", "Enigma", "Sparkle", "Wahooka"};
    return type >= kDrake && type <= kLastCompanion ? kNames[type - kDrake] : nullptr;
}

std::string SaveVersionOf(const std::vector<uint8_t>& bytes) {
    if (bytes.size() <= kVersionOffset) return {};
    const size_t limit = std::min<size_t>(bytes.size() - kVersionOffset, 5);
    const char* text = reinterpret_cast<const char*>(bytes.data() + kVersionOffset);
    return std::string(text, strnlen(text, limit));
}

const char* RevisionName(SaveRevision revision) { return revision == SaveRevision::k105 ? "1.05" : "1.3"; }

std::optional<SaveRevision> RevisionOf(const std::vector<uint8_t>& bytes) {
    if (bytes.size() < kVersionOffset + kRevisionBytes || bytes[1] != 0 || (bytes[0] != 1 && bytes[0] != 2)) return std::nullopt;
    for (const SaveRevision revision : {SaveRevision::k105, SaveRevision::k13})
        if (std::memcmp(bytes.data() + kVersionOffset, kRevisionText[int(revision)], kRevisionBytes) == 0) return revision;
    return std::nullopt;
}

bool SetRevision(std::vector<uint8_t>* bytes, SaveRevision revision) {
    if (!RevisionOf(*bytes)) return false;
    std::memcpy(bytes->data() + kVersionOffset, kRevisionText[int(revision)], kRevisionBytes);
    return true;
}

std::optional<GameInfo> GameInfo::Parse(std::vector<uint8_t> bytes, std::string* problem) {
    const auto refuse = [problem](const char* why) -> std::optional<GameInfo> {
        if (problem) *problem = why;
        return std::nullopt;
    };
    if (bytes.size() < kFixedBytes) return refuse("the file is shorter than a saved party");
    if (bytes.size() > kMostGameInfoBytes) return refuse("the file is larger than any save");
    GameInfo info(std::move(bytes));
    if (info.Word(kTypeOffset) != 1) return refuse("the file is not a saved game");
    if (!RevisionOf(info.bytes_)) return refuse("the save was written by another version of the game");
    if (info.MemberType(0) != kDrake) return refuse("the party does not start with Drake");
    for (int member = 1; member < kPartySize; ++member) {
        const int type = info.MemberType(member);
        if (type != kEmptyMember && !KnownCompanion(type)) return refuse("the party holds an unknown character");
    }
    return info;
}

int GameInfo::Word(size_t offset) const {
    return int(int16_t(uint16_t(bytes_[offset] | (bytes_[offset + 1] << 8))));
}

void GameInfo::SetWord(size_t offset, int value) {
    const uint16_t word = uint16_t(int16_t(value));
    bytes_[offset] = uint8_t(word & 0xFF);
    bytes_[offset + 1] = uint8_t(word >> 8);
}

int GameInfo::MemberType(int member) const { return Word(MemberBase(member) + kTypeOffset); }
bool GameInfo::Present(int member) const { return CharacterName(MemberType(member)) != nullptr; }
int GameInfo::AttributeLevel(int member, Attribute attribute) const { return Word(AttributeRecord(member, attribute)); }
int GameInfo::SkillLevel(int member, Skill skill) const { return Word(SkillRecord(member, skill)); }
int GameInfo::Hp(int member) const { return Word(MemberBase(member) + kHp); }
int GameInfo::MaxHp(int member) const { return Word(MemberBase(member) + kMaxHp); }

Location GameInfo::Where() const {
    return {Word(kLocationFloor), Word(kLocationX), Word(kLocationY), Word(kLocationFacing)};
}

Lock GameInfo::AttributeLock(int member, Attribute attribute) const {
    if (!Present(member)) return Lock::kUnknownCharacter;
    const size_t record = AttributeRecord(member, attribute);
    const uint32_t effect = uint32_t(bytes_[record + kAttributeEffect]) | uint32_t(bytes_[record + kAttributeEffect + 1]) << 8 |
                            uint32_t(bytes_[record + kAttributeEffect + 2]) << 16 |
                            uint32_t(bytes_[record + kAttributeEffect + 3]) << 24;
    // While a potion or a spell holds the attribute, the game keeps the real level aside and puts it back later.
    if (effect != 0) return Lock::kEffect;
    return kAttributeRange.Holds(AttributeLevel(member, attribute)) ? Lock::kNone : Lock::kOutOfRange;
}

Lock GameInfo::SkillLock(int member, Skill skill) const {
    if (!Present(member)) return Lock::kUnknownCharacter;
    if (!CompanionValuesMatch(member)) return Lock::kCompanionValues;
    return kSkillRange.Holds(SkillLevel(member, skill)) ? Lock::kNone : Lock::kOutOfRange;
}

Lock GameInfo::HpLock(int member) const {
    if (!Present(member)) return Lock::kUnknownCharacter;
    if (Hp(member) < 1) return Lock::kNotAlive;
    return MaxHp(member) <= kMostHp && Hp(member) <= MaxHp(member) ? Lock::kNone : Lock::kOutOfRange;
}

bool GameInfo::CompanionValuesMatch(int member) const {
    const int type = MemberType(member);
    if (!KnownCompanion(type)) return true;
    const CompanionFormula& formula = kCompanionFormulas[type - kDrake - 1];
    const size_t base = MemberBase(member);
    return Word(base + kCompanionFirst) == SkillLevel(member, formula.first) &&
           Word(base + kCompanionSecond) == SkillLevel(member, formula.second_a) + SkillLevel(member, formula.second_b);
}

void GameInfo::WriteAttribute(int member, Attribute attribute, int level) {
    const size_t record = AttributeRecord(member, attribute);
    SetWord(record, level);
    SetWord(record + 2, 0);
    SetWord(record + 4, kAttributeThresholds[level]);
}

void GameInfo::WriteSkill(int member, Skill skill, int level) {
    const size_t record = SkillRecord(member, skill);
    SetWord(record, level);
    SetWord(record + 2, 0);
    SetWord(record + 4, SkillThreshold(skill, level));
}

void GameInfo::WriteHp(int member, int current, int max) {
    SetWord(MemberBase(member) + kHp, current);
    SetWord(MemberBase(member) + kMaxHp, max);
}

void GameInfo::WriteLocation(const Location& where) {
    SetWord(kLocationX, where.x);
    SetWord(kLocationY, where.y);
    SetWord(kLocationFacing, where.facing);
    SetWord(kLocationFloor, where.floor);
}

void GameInfo::CopyAttribute(int member, Attribute attribute, const GameInfo& from) {
    const size_t record = AttributeRecord(member, attribute);
    std::copy_n(from.bytes_.begin() + std::ptrdiff_t(record), kLevelProgressThreshold, bytes_.begin() + std::ptrdiff_t(record));
}

void GameInfo::CopySkill(int member, Skill skill, const GameInfo& from) {
    const size_t record = SkillRecord(member, skill);
    std::copy_n(from.bytes_.begin() + std::ptrdiff_t(record), kSkillRecordBytes, bytes_.begin() + std::ptrdiff_t(record));
}

void GameInfo::UpdateCompanionValues(int member) {
    const int type = MemberType(member);
    if (!KnownCompanion(type)) return;
    const CompanionFormula& formula = kCompanionFormulas[type - kDrake - 1];
    const size_t base = MemberBase(member);
    SetWord(base + kCompanionFirst, SkillLevel(member, formula.first));
    SetWord(base + kCompanionSecond, SkillLevel(member, formula.second_a) + SkillLevel(member, formula.second_b));
}

bool GameInfo::EditableByte(size_t offset) {
    if (offset >= kLocationOffset && offset < kPartyOffset) return true;
    if (offset < kPartyOffset || offset >= kFixedBytes) return false;
    const size_t in_member = (offset - kPartyOffset) % kMemberBytes;
    for (int attribute = 0; attribute < kAttributeCount; ++attribute) {
        const size_t record = kAttributeRecords + size_t(attribute) * kAttributeRecordBytes;
        if (in_member >= record && in_member < record + kLevelProgressThreshold) return true;
    }
    if (in_member >= kHp && in_member < kMaxHp + 2) return true;
    if (in_member >= kSkillRecords && in_member < kSkillRecords + kSkillCount * kSkillRecordBytes) return true;
    return in_member >= kCompanionFirst && in_member < kCompanionSecond + 2;
}

std::filesystem::path SlotRoot(const std::filesystem::path& saves_dir) { return FileNoCase(saves_dir, "savegame"); }

std::string SlotFolderName(int number) {
    char name[16];
    std::snprintf(name, sizeof name, "game%02d", number);
    return name;
}

bool IsLink(const std::filesystem::path& path) {
    std::error_code ec;
    return std::filesystem::is_symlink(std::filesystem::symlink_status(path, ec));
}

bool ReadFileBytes(const std::filesystem::path& path, std::vector<uint8_t>& out, size_t most) {
    std::error_code ec;
    if (IsLink(path) || !std::filesystem::is_regular_file(path, ec)) return false;
    const uintmax_t size = std::filesystem::file_size(path, ec);
    if (ec || size > most) return false;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.resize(size_t(size));
    in.read(reinterpret_cast<char*>(out.data()), std::streamsize(out.size()));
    if (size_t(in.gcount()) != out.size()) return false;
    return in.peek() == std::ifstream::traits_type::eof();
}

std::string ReadSaveName(const std::filesystem::path& slot_folder) {
    std::vector<uint8_t> bytes;
    if (!ReadFileBytes(FileNoCase(slot_folder, kSaveNameFile), bytes, size_t(1) << 20)) return {};
    std::string name;
    for (size_t i = 0; i < std::min<size_t>(bytes.size(), 256) && bytes[i] != 0; ++i) {
        const uint8_t ch = bytes[i];
        name += ch >= 0x20 && ch < 0x7F ? char(ch) : '?';
    }
    while (!name.empty() && name.back() == ' ') name.pop_back();
    return name;
}

std::string FileTimeText(const std::filesystem::path& file) {
    std::error_code ec;
    const std::filesystem::file_time_type modified = std::filesystem::last_write_time(file, ec);
    if (ec) return {};
    const auto system = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        modified - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
    const std::time_t time = std::chrono::system_clock::to_time_t(system);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &time);
#else
    localtime_r(&time, &tm);
#endif
    char text[32];
    std::strftime(text, sizeof text, "%Y-%m-%d %H:%M", &tm);
    return text;
}

std::vector<SlotInfo> ListSlots(const std::filesystem::path& saves_dir) { return ListSlotsIn(SlotRoot(saves_dir)); }

std::vector<SlotInfo> ListSlotsIn(const std::filesystem::path& root) {
    std::vector<SlotInfo> slots;
    std::error_code ec;
    if (IsLink(root) || !std::filesystem::is_directory(root, ec)) return slots;
    for (int number = 0; number < kSlotCount; ++number) {
        const std::filesystem::path folder = FileNoCase(root, SlotFolderName(number));
        if (IsLink(folder) || !std::filesystem::is_directory(folder, ec)) continue;
        const std::filesystem::path info = FileNoCase(folder, kGameInfoFile);
        if (IsLink(info) || !std::filesystem::is_regular_file(info, ec)) continue;
        SlotInfo slot;
        slot.number = number;
        slot.folder_name = SlotFolderName(number);
        slot.folder = folder;
        slot.name = ReadSaveName(folder);
        slot.modified = FileTimeText(info);
        slots.push_back(std::move(slot));
    }
    return slots;
}

std::filesystem::path GameInfoPath(const std::filesystem::path& slot_folder) { return FileNoCase(slot_folder, kGameInfoFile); }

std::vector<SlotInfo> SlotsInFolder(const std::filesystem::path& folder) {
    std::error_code ec;
    const std::filesystem::path info = GameInfoPath(folder);
    if (!IsLink(folder) && !IsLink(info) && std::filesystem::is_regular_file(info, ec)) {
        SlotInfo slot;
        slot.number = -1;
        const std::string leaf = LowerAscii(sk::PathToUtf8(folder.filename()));
        for (int number = 0; number < kSlotCount; ++number)
            if (leaf == SlotFolderName(number)) slot.number = number;
        slot.folder_name = slot.number >= 0 ? leaf : std::string();
        slot.folder = folder;
        slot.name = ReadSaveName(folder);
        slot.modified = FileTimeText(info);
        return {slot};
    }
    std::vector<SlotInfo> slots = ListSlotsIn(folder);
    if (slots.empty()) slots = ListSlotsIn(FileNoCase(folder, "savegame"));
    return slots;
}

} // namespace sk::save
