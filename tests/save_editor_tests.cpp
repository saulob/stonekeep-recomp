// The Save Editor without a window: the gameinfo.sav format, slot discovery, edits, whole-slot backups, restores and every
// refusal, on synthetic saves in private temporary folders. No real save is read or written.
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "core/ui_text.h"
#include "launcher/save_backup.h"
#include "launcher/save_edit.h"
#include "launcher/save_game.h"
#include "launcher/save_import.h"
#include "save_fixture.h"

namespace {

namespace save = sk::save;
using save::Attribute;
using save::Lock;
using save::Skill;

int g_failures = 0;

void Check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

std::string ReadSource(const char* path) {
    std::ifstream file(std::string(STONEKEEP_SOURCE_DIR) + "/" + path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    std::string source = text.str();
    source.erase(std::remove(source.begin(), source.end(), '\r'), source.end());
    return source;
}

// A folder of its own under the system's temporary directory; removed only when it is still that folder.
class TempFolder {
public:
    TempFolder() {
        std::random_device random;
        root_ = std::filesystem::temp_directory_path() / ("stonekeep-save-editor-test-" + std::to_string(random()));
        std::filesystem::create_directories(root_);
    }
    ~TempFolder() {
        std::error_code ec;
        std::filesystem::path temp = std::filesystem::weakly_canonical(std::filesystem::temp_directory_path(), ec);
        if (!temp.has_filename()) temp = temp.parent_path();
        const std::filesystem::path mine = std::filesystem::weakly_canonical(root_, ec);
        const std::string name = mine.filename().string();
        if (!ec && mine.parent_path() == temp && name.rfind("stonekeep-save-editor-test-", 0) == 0)
            std::filesystem::remove_all(mine, ec);
    }
    const std::filesystem::path& path() const { return root_; }

private:
    std::filesystem::path root_;
};

std::vector<uint8_t> Bytes(const std::filesystem::path& path) {
    std::vector<uint8_t> bytes;
    save::ReadFileBytes(path, bytes, size_t(64) << 20);
    return bytes;
}

save::GameInfo Parsed(std::vector<uint8_t> bytes) {
    std::optional<save::GameInfo> info = save::GameInfo::Parse(std::move(bytes));
    return *info;
}

struct Slot {
    TempFolder temp;
    std::filesystem::path saves = temp.path() / "saves" / "gog-en";
    std::filesystem::path folder = saves / "savegame" / "game02";
    std::filesystem::path backups = temp.path() / "backups" / "gog-en" / "game02";
    std::vector<uint8_t> original;

    explicit Slot(std::vector<uint8_t> game_info = fixture::GameInfo()) : original(std::move(game_info)) {
        fixture::WriteSlot(folder, "Before the gate", original);
    }
    save::SlotRef Ref() const { return {"gog-en", "game02", folder, backups}; }
    save::SaveEdit Open() const { return *save::SaveEdit::Open(Ref()); }
    size_t BackupCount() const { return save::ListSlotBackups(backups).size(); }
    size_t Entries(const std::filesystem::path& where) const {
        std::error_code ec;
        size_t count = 0;
        for (std::filesystem::directory_iterator it(where, ec), end; !ec && it != end; it.increment(ec)) ++count;
        return count;
    }
};

save::SaveEdit::Checks Closed() {
    save::SaveEdit::Checks checks;
    checks.game_running = [] { return false; };
    return checks;
}

void TestOffsetsMatchTheGameAndUge() {
    std::vector<uint8_t> bytes = fixture::GameInfo({7, 9, 13, -1});
    fixture::PutWord(bytes, fixture::kDrakeStrength, 9);
    fixture::PutWord(bytes, fixture::kDrakeStrength + 12, 8);
    fixture::PutWord(bytes, fixture::kDrakeStrength + 24, 7);
    fixture::PutWord(bytes, fixture::kDrakeHp, 345);
    fixture::PutWord(bytes, fixture::kDrakeMaxHp, 456);
    for (int skill = 0; skill < 10; ++skill) fixture::PutWord(bytes, fixture::kDrakeSkills + size_t(skill) * 6, skill % 6);
    fixture::PutWord(bytes, fixture::kDrakeStrength + fixture::kMember, 4);
    const save::GameInfo info = Parsed(bytes);
    Check(info.AttributeLevel(0, Attribute::kStrength) == 9 && info.AttributeLevel(0, Attribute::kAgility) == 8 &&
              info.AttributeLevel(0, Attribute::kHealth) == 7,
          "Drake's Strength, Agility and Health are at 304, 316 and 328");
    Check(info.Hp(0) == 345 && info.MaxHp(0) == 456, "Drake's current and maximum HP are at 340 and 342");
    Check(info.SkillLevel(0, Skill::kMissile) == 0 && info.SkillLevel(0, Skill::kAxe) == 1 && info.SkillLevel(0, Skill::kSword) == 0 &&
              info.SkillLevel(0, Skill::kMagick) == 3,
          "the skills follow at 344 in the game's order, six bytes apart");
    Check(info.AttributeLevel(1, Attribute::kStrength) == 4, "the next party member is 1231 bytes further");
    Check(info.MemberType(0) == 7 && info.MemberType(1) == 9 && info.MemberType(2) == 13 && info.MemberType(3) == -1,
          "the party's character types are read");
    Check(info.Present(0) && info.Present(1) && info.Present(2) && !info.Present(3), "an empty place is not a character");
}

void TestNamesAndRanges() {
    const char* expected[] = {"Drake", "Farli", "Karzak", "Dombur", "Skuz", "Enigma", "Sparkle", "Wahooka"};
    for (int type = 7; type <= 14; ++type) Check(std::string(save::CharacterName(type)) == expected[type - 7], "each character is named");
    Check(!save::CharacterName(-1) && !save::CharacterName(6) && !save::CharacterName(15), "other values name no character");
    std::vector<std::string> shown;
    for (Skill skill : save::kSkillDisplayOrder) shown.push_back(save::SkillName(skill));
    Check(shown == std::vector<std::string>{"Axe", "Brawl", "Dagger", "Hammer", "Magick", "Missile", "Polearm", "Shield", "Sword", "Stealth"},
          "the skills are listed as the request names them");
    Check(save::kAttributeRange.min == 1 && save::kAttributeRange.max == 10, "attributes run from 1 to 10");
    Check(save::kSkillRange.min == 0 && save::kSkillRange.max == 5, "skills run from 0 to 5");
    Check(save::kMostHp == 999, "HP stays below 1000, the most the game shows");
}

void TestParseRefusesWhatIsNotASave() {
    std::string problem;
    std::vector<uint8_t> good = fixture::GameInfo();
    Check(save::GameInfo::Parse(good, &problem).has_value(), "the synthetic save is accepted");
    Check(!save::GameInfo::Parse({}, &problem), "an empty file is refused");
    Check(!save::GameInfo::Parse(std::vector<uint8_t>(good.begin(), good.begin() + 4938), &problem), "a truncated party is refused");
    std::vector<uint8_t> bytes = good;
    fixture::PutWord(bytes, 0, 2);
    Check(!save::GameInfo::Parse(bytes, &problem), "another file type is refused");
    bytes = good;
    std::memcpy(bytes.data() + 2, "1.04", 5);
    Check(!save::GameInfo::Parse(bytes, &problem), "another maze version is refused");
    Check(save::SaveVersionOf(good) == "1.05" && save::SaveVersionOf(bytes) == "1.04" && save::SaveVersionOf({1, 0}).empty(),
          "the save's version is read from its header");
    bytes = good;
    std::memcpy(bytes.data() + 2, "1.3\0", 5);
    const std::optional<save::GameInfo> localized = save::GameInfo::Parse(bytes, &problem);
    Check(localized && localized->revision() == save::SaveRevision::k13 && save::SaveVersionOf(bytes) == save::kLocalizedSaveVersion,
          "a save of a localized release's own executable (1.3) is read: it is the same format");
    bytes = good;
    std::memcpy(bytes.data() + 2, "1.3X", 5);
    Check(!save::GameInfo::Parse(bytes, &problem), "a version that only starts like 1.3 is refused");
    bytes = good;
    fixture::PutWord(bytes, 15, 8);
    Check(!save::GameInfo::Parse(bytes, &problem), "a party without Drake first is refused");
    bytes = good;
    fixture::PutWord(bytes, 15 + fixture::kMember * 2, 21);
    Check(!save::GameInfo::Parse(bytes, &problem), "an unknown character is refused");
    Check(!save::GameInfo::Parse(std::vector<uint8_t>(save::kMostGameInfoBytes + 1, 0), &problem), "an oversized file is refused");
    Check(save::GameInfo::Parse(std::vector<uint8_t>(good.begin(), good.begin() + 4939), &problem).has_value(),
          "the fixed party block alone is enough");
}

void TestAttributeEdits() {
    Slot slot;
    save::SaveEdit edit = slot.Open();
    const size_t record = fixture::Attribute(0, 0);
    edit.SetAttribute(0, Attribute::kStrength, 5);
    const std::vector<uint8_t>& bytes = edit.working().bytes();
    Check(fixture::GetWord(bytes, record) == 5 && fixture::GetWord(bytes, record + 2) == 0 && fixture::GetWord(bytes, record + 4) == 500,
          "a new Strength level gets no progress and the game's threshold for it");
    Check(fixture::GetWord(bytes, record + 6) == 3, "the saved base level is left alone");
    edit.SetAttribute(0, Attribute::kStrength, 99);
    Check(edit.working().AttributeLevel(0, Attribute::kStrength) == 10 && fixture::GetWord(edit.working().bytes(), record + 4) == -1,
          "Strength stops at 10, where the game stops training it");
    edit.SetAttribute(0, Attribute::kStrength, -4);
    Check(edit.working().AttributeLevel(0, Attribute::kStrength) == 1, "Strength never goes below 1");
    edit.SetAttribute(0, Attribute::kStrength, 3);
    Check(!edit.dirty() && edit.working().bytes() == slot.original, "going back to the saved level restores the saved record");
}

void TestHealthMovesHpLikeTheGame() {
    Slot slot;
    save::SaveEdit edit = slot.Open();
    edit.SetAttribute(0, Attribute::kHealth, 5);
    Check(edit.working().Hp(0) == 100 && edit.working().MaxHp(0) == 120, "two Health levels add 40 current and maximum HP");
    edit.SetAttribute(0, Attribute::kHealth, 1);
    Check(edit.working().Hp(0) == 20 && edit.working().MaxHp(0) == 40, "lowering Health takes 20 HP per level");
    edit.SetAttribute(0, Attribute::kHealth, 3);
    Check(!edit.dirty(), "Health back where it was puts the HP back as well");
    edit.SetHp(0, 950, 990);
    edit.SetAttribute(0, Attribute::kHealth, 5);
    Check(edit.working().MaxHp(0) == 999 && edit.working().Hp(0) == 990, "HP raised by Health stops at 999");
}

void TestHpStaysConsistent() {
    Slot slot;
    save::SaveEdit edit = slot.Open();
    edit.SetHp(0, 500, 100);
    Check(edit.working().Hp(0) == 100 && edit.working().MaxHp(0) == 100, "current HP never exceeds the maximum");
    edit.SetHp(0, 0, 50);
    Check(edit.working().Hp(0) == 1, "current HP never drops to 0, which would end the game");
    edit.SetHp(0, 20, 5000);
    Check(edit.working().MaxHp(0) == 999, "maximum HP stops at 999");
    edit.SetHp(0, 20, 0);
    Check(edit.working().MaxHp(0) == 1 && edit.working().Hp(0) == 1, "maximum HP never drops below 1");
}

void TestSkillEdits() {
    Slot slot;
    save::SaveEdit edit = slot.Open();
    const std::vector<uint8_t>& bytes = edit.working().bytes();
    edit.SetSkill(0, Skill::kAxe, 4);
    Check(fixture::GetWord(bytes, fixture::Skill(0, 1)) == 4 && fixture::GetWord(bytes, fixture::Skill(0, 1) + 2) == 0 &&
              fixture::GetWord(bytes, fixture::Skill(0, 1) + 4) == 1000,
          "a weapon skill gets the weapon threshold");
    edit.SetSkill(0, Skill::kShield, 1);
    Check(fixture::GetWord(bytes, fixture::Skill(0, 7) + 4) == 100, "Shield trains like the weapons");
    edit.SetSkill(0, Skill::kStealth, 2);
    Check(fixture::GetWord(bytes, fixture::Skill(0, 8) + 4) == 300, "Stealth gets its own threshold");
    edit.SetSkill(0, Skill::kMagick, 9);
    Check(edit.working().SkillLevel(0, Skill::kMagick) == 5 && fixture::GetWord(bytes, fixture::Skill(0, 9) + 4) == -1,
          "skills stop at 5, where the game stops training them");
    edit.SetSkill(0, Skill::kDagger, -2);
    Check(edit.working().SkillLevel(0, Skill::kDagger) == 0, "skills never go below 0");
    edit.Discard();
    Check(!edit.dirty() && edit.working().bytes() == slot.original, "Discard puts the working copy back");
}

void TestCompanionValuesFollowSkills() {
    Slot slot(fixture::GameInfo({7, 8, 11, -1}));
    save::SaveEdit edit = slot.Open();
    edit.SetSkill(1, Skill::kHammer, 5);
    edit.SetSkill(1, Skill::kAxe, 4);
    const std::vector<uint8_t>& bytes = edit.working().bytes();
    Check(fixture::GetWord(bytes, fixture::Stats(1) + 0x168) == 5, "Farli's first value follows Hammer");
    Check(fixture::GetWord(bytes, fixture::Stats(1) + 0x16A) == 4 + fixture::GetWord(bytes, fixture::Skill(1, 7)),
          "Farli's second value is Shield plus Axe");
    edit.SetSkill(2, Skill::kSword, 5);
    Check(fixture::GetWord(bytes, fixture::Stats(2) + 0x16A) == fixture::GetWord(bytes, fixture::Skill(2, 5)) + 5,
          "Skuz's second value is Polearm plus Sword");
    edit.SetSkill(1, Skill::kHammer, 0);
    edit.SetSkill(1, Skill::kAxe, 1);
    edit.SetSkill(2, Skill::kSword, 2);
    Check(!edit.dirty(), "the companions' values return with their skills");
}

void TestLocks() {
    std::vector<uint8_t> bytes = fixture::GameInfo({7, 8, 10, -1});
    bytes[fixture::Attribute(0, 1) + 8] = 30;                    // Agility under a potion
    fixture::PutWord(bytes, fixture::Skill(0, 6), 9);            // Sword raised past the game's range
    fixture::PutWord(bytes, fixture::Stats(1) + 0x16A, 77);      // Farli's values out of step
    fixture::PutWord(bytes, fixture::Stats(2) + 0x38, 0);        // Dombur without HP
    Slot slot(bytes);
    save::SaveEdit edit = slot.Open();
    Check(edit.AttributeLock(0, Attribute::kAgility) == Lock::kEffect, "an attribute under an effect is locked");
    Check(edit.AttributeLock(0, Attribute::kStrength) == Lock::kNone, "the other attributes stay editable");
    Check(edit.SkillLock(0, Skill::kSword) == Lock::kOutOfRange && edit.SkillLock(0, Skill::kAxe) == Lock::kNone,
          "a skill outside the game's range is locked on its own");
    Check(edit.SkillLock(1, Skill::kAxe) == Lock::kCompanionValues, "a companion whose values do not match keeps its skills");
    Check(edit.HpLock(2) == Lock::kNotAlive && edit.AttributeLock(2, Attribute::kStrength) == Lock::kNotAlive &&
              edit.SkillLock(2, Skill::kAxe) == Lock::kNotAlive,
          "a character without HP is not edited, so nobody is brought back");
    Check(edit.HpLock(3) == Lock::kUnknownCharacter, "an empty place has nothing to edit");
    edit.SetAttribute(0, Attribute::kAgility, 6);
    edit.SetSkill(0, Skill::kSword, 2);
    edit.SetSkill(1, Skill::kAxe, 5);
    edit.SetHp(2, 50, 80);
    edit.SetAttribute(2, Attribute::kHealth, 6);
    Check(!edit.dirty(), "locked fields are left alone");
    std::vector<uint8_t> over = fixture::GameInfo();
    fixture::PutWord(over, fixture::kDrakeMaxHp, 1500);
    Slot high(over);
    save::SaveEdit high_edit = high.Open();
    Check(high_edit.HpLock(0) == Lock::kOutOfRange && high_edit.AttributeLock(0, Attribute::kHealth) == Lock::kOutOfRange,
          "HP above 999 and the Health that moves it are locked");
}

void TestEditsTouchOnlyTheirFields() {
    Slot slot(fixture::GameInfo({7, 12, 14, 9}));
    save::SaveEdit edit = slot.Open();
    for (int member = 0; member < 4; ++member) {
        for (Attribute attribute : save::kAttributes) edit.SetAttribute(member, attribute, 10);
        for (Skill skill : save::kSkillDisplayOrder) edit.SetSkill(member, skill, 5);
        edit.SetHp(member, 999, 999);
    }
    const std::vector<uint8_t>& after = edit.working().bytes();
    bool only_fields = after.size() == slot.original.size();
    for (size_t i = 0; only_fields && i < after.size(); ++i)
        if (after[i] != slot.original[i] && !save::GameInfo::EditableByte(i)) only_fields = false;
    Check(only_fields, "every changed byte belongs to an attribute, a skill, HP or a companion value");
    Check(std::equal(after.begin() + std::ptrdiff_t(save::kFixedBytes), after.end(),
                     slot.original.begin() + std::ptrdiff_t(save::kFixedBytes)),
          "nothing after the party block changes");
    Check(std::equal(after.begin(), after.begin() + 15, slot.original.begin()), "the header and the position never change");
    Check(!save::GameInfo::EditableByte(15) && !save::GameInfo::EditableByte(fixture::Attribute(0, 0) + 6) &&
              !save::GameInfo::EditableByte(fixture::Attribute(0, 0) + 8),
          "character types, saved base levels and effects are never written");
}

void TestSlotsAndEditions() {
    TempFolder temp;
    const std::filesystem::path english = temp.path() / "saves" / "gog-en";
    const std::filesystem::path german = temp.path() / "saves" / "gog-de";
    fixture::WriteSlot(english / "savegame" / "game00", "First", fixture::GameInfo());
    fixture::WriteSlot(english / "savegame" / "game05", "Lift\x01shaft", fixture::GameInfo());
    fixture::WriteFile(english / "savegame" / "game03" / "bmap.dat", std::string("only a map"));
    std::filesystem::create_directories(english / "savegame" / "game04");
    fixture::WriteSlot(german / "savegame" / "game07", "Zweite", fixture::GameInfo());
    const std::vector<save::SlotInfo> slots = save::ListSlots(english);
    Check(slots.size() == 2 && slots[0].number == 0 && slots[1].number == 5, "only slots with a gameinfo.sav are listed");
    Check(slots.size() == 2 && slots[0].name == "First" && slots[1].name == "Lift?shaft", "the save's own name is shown, printable");
    Check(slots.size() == 2 && slots[1].folder_name == "game05" && !slots[1].modified.empty(), "the slot folder and its date are known");
    const std::vector<save::SlotInfo> other = save::ListSlots(german);
    Check(other.size() == 1 && other[0].number == 7 && other[0].name == "Zweite", "each edition lists only its own slots");
    Check(save::ListSlots(temp.path() / "saves" / "gog-fr").empty(), "an edition without saves lists none");
}

void TestBackups() {
    Slot slot;
    std::string error;
    const std::optional<save::SlotBackup> first = save::CreateSlotBackup(slot.backups, slot.folder, "gog-en", "game02", "edit", &error);
    Check(first.has_value() && first->valid && first->files.size() == 4, "a backup holds every file of the slot");
    Check(first && Bytes(first->folder / "gameinfo.sav") == slot.original, "the backup's gameinfo.sav is the saved one");
    Check(first && save::IsLink(first->folder) == false && std::filesystem::exists(first->folder / save::kBackupMetaFile),
          "the backup describes itself");
    const std::optional<save::SlotBackup> second = save::CreateSlotBackup(slot.backups, slot.folder, "gog-en", "game02", "edit", &error);
    Check(second && first && second->folder != first->folder && !save::VerifySlotBackup(*first),
          "a second backup never replaces the first");
    const std::vector<save::SlotBackup> listed = save::ListSlotBackups(slot.backups);
    Check(listed.size() == 2 && listed[0].timestamp >= listed[1].timestamp, "backups are listed newest first");
    Check(listed.size() == 2 && save::BackupBelongsTo(listed[0], "gog-en", "game02") && !save::BackupBelongsTo(listed[0], "gog-de", "game02") &&
              !save::BackupBelongsTo(listed[0], "gog-en", "game03"),
          "a backup belongs to one edition and one slot");
    Check(listed.size() == 2 && !listed[0].when().empty(), "a backup shows when it was made");
    if (first) {
        fixture::WriteFile(first->folder / "bmap.dat", std::string("changed"));
        Check(save::VerifySlotBackup(*first).has_value(), "a changed backup file is noticed");
        std::filesystem::remove(first->folder / save::kBackupMetaFile);
        const std::vector<save::SlotBackup> again = save::ListSlotBackups(slot.backups);
        Check(std::count_if(again.begin(), again.end(), [](const save::SlotBackup& b) { return !b.valid; }) == 1,
              "a backup without its information file is listed as damaged");
    }
    fixture::WriteFile(slot.temp.path() / "not-a-folder", std::string("x"));
    Check(!save::CreateSlotBackup(slot.temp.path() / "not-a-folder", slot.folder, "gog-en", "game02", "edit", &error),
          "a backup that cannot be written is reported");
    Check(!save::CreateSlotBackup(slot.backups, slot.folder, "gog-en", "../game02", "edit", &error), "a backup name is never a path");
    std::filesystem::create_directories(slot.folder / "nested");
    Check(!save::CreateSlotBackup(slot.backups, slot.folder, "gog-en", "game02", "edit", &error),
          "a slot holding something other than save files is not backed up");
}

void TestNothingIsWrittenWithoutApply() {
    Slot slot;
    save::SaveEdit edit = slot.Open();
    edit.SetAttribute(0, Attribute::kStrength, 8);
    edit.SetSkill(0, Skill::kSword, 5);
    Check(edit.dirty() && Bytes(slot.folder / "gameinfo.sav") == slot.original && slot.BackupCount() == 0,
          "edits stay in memory until Apply");
    const std::string main = ReadSource("src/launcher/main.cpp");
    Check(main.find("ApplyChanges") == std::string::npos && main.find("->Apply(") == std::string::npos,
          "the launcher's Save, Play and Quit never apply the Save Editor's changes");
    Check(main.find("save_editor_->DirtyReason()") != std::string::npos, "Play and Quit stop while changes are unapplied");
}

void TestApplyWritesAfterABackup() {
    Slot slot;
    const std::vector<uint8_t> bmap = Bytes(slot.folder / "bmap.dat");
    save::SaveEdit edit = slot.Open();
    edit.SetAttribute(0, Attribute::kStrength, 8);
    edit.SetSkill(0, Skill::kBrawl, 5);
    const std::vector<uint8_t> expected = edit.working().bytes();
    Check(edit.Apply(Closed()) == save::SaveEdit::Result::kApplied, "Apply writes a valid edit");
    Check(Bytes(slot.folder / "gameinfo.sav") == expected, "the save holds the edit");
    Check(Bytes(slot.folder / "bmap.dat") == bmap, "the slot's other files are untouched");
    Check(!edit.dirty() && edit.persisted().bytes() == expected, "the edit becomes the loaded save");
    const std::vector<save::SlotBackup> backups = save::ListSlotBackups(slot.backups);
    Check(backups.size() == 1 && Bytes(backups[0].folder / "gameinfo.sav") == slot.original && backups[0].reason == "edit",
          "the slot as it was is backed up first");
    Check(!std::filesystem::exists(slot.folder / "gameinfo.sav.tmp"), "no temporary file is left");
    Check(edit.Apply(Closed()) == save::SaveEdit::Result::kNothingToApply && slot.BackupCount() == 1, "an empty Apply does nothing");
}

void TestApplyRefusals() {
    {
        Slot slot;
        save::SaveEdit edit = slot.Open();
        edit.SetAttribute(0, Attribute::kAgility, 9);
        save::SaveEdit::Checks running = Closed();
        running.game_running = [] { return true; };
        Check(edit.Apply(running) == save::SaveEdit::Result::kGameRunning && edit.dirty(), "Apply waits for the game to close");
        Check(Bytes(slot.folder / "gameinfo.sav") == slot.original && slot.BackupCount() == 0, "nothing is written while the game runs");
    }
    {
        Slot slot;
        save::SaveEdit edit = slot.Open();
        edit.SetAttribute(0, Attribute::kAgility, 9);
        std::vector<uint8_t> changed = slot.original;
        changed[5000] ^= 0xFF;
        fixture::WriteFile(slot.folder / "gameinfo.sav", changed);
        Check(edit.Apply(Closed()) == save::SaveEdit::Result::kStale, "a save changed by the game or a restore is not overwritten");
        Check(Bytes(slot.folder / "gameinfo.sav") == changed && slot.BackupCount() == 0, "the changed save is kept as it is");
    }
    {
        Slot slot;
        save::SaveEdit edit = slot.Open();
        edit.SetAttribute(0, Attribute::kAgility, 9);
        std::filesystem::remove(slot.folder / "gameinfo.sav");
        Check(edit.Apply(Closed()) == save::SaveEdit::Result::kMissing, "a save that disappeared is not recreated");
        Check(!std::filesystem::exists(slot.folder / "gameinfo.sav"), "nothing is written in its place");
    }
    {
        Slot slot;
        save::SaveEdit edit = slot.Open();
        edit.SetAttribute(0, Attribute::kAgility, 9);
        save::SaveEdit::Checks full = Closed();
        full.has_room = [](const std::filesystem::path&, uintmax_t) { return false; };
        Check(edit.Apply(full) == save::SaveEdit::Result::kNoSpace, "a full disk stops Apply before the backup");
        Check(Bytes(slot.folder / "gameinfo.sav") == slot.original, "the save is untouched on a full disk");
    }
    {
        Slot slot;
        fixture::WriteFile(slot.temp.path() / "backups" / "gog-en", std::string("a file where the folder belongs"));
        save::SaveEdit edit = slot.Open();
        edit.SetAttribute(0, Attribute::kAgility, 9);
        Check(edit.Apply(Closed()) == save::SaveEdit::Result::kBackupFailed, "no backup, no write");
        Check(Bytes(slot.folder / "gameinfo.sav") == slot.original, "the save is untouched when the backup fails");
    }
    {
        Slot slot;
        save::SaveEdit edit = slot.Open();
        edit.SetAttribute(0, Attribute::kAgility, 9);
        std::filesystem::create_directories(slot.folder / "gameinfo.sav.tmp");
        Check(edit.Apply(Closed()) == save::SaveEdit::Result::kBackupFailed, "a slot holding a folder is not backed up or written");
        Check(Bytes(slot.folder / "gameinfo.sav") == slot.original && slot.BackupCount() == 0, "the save is untouched");
    }
    {
        Slot slot;
        const std::filesystem::path target = slot.temp.path() / "write" / "gameinfo.sav";
        fixture::WriteFile(target, slot.original);
        std::filesystem::create_directories(slot.temp.path() / "write" / "gameinfo.sav.tmp" / "inside");
        std::vector<uint8_t> next = slot.original;
        next[400] ^= 1;
        Check(save::WriteFileAtomically(target, next, save::ValidGameInfo).has_value() && Bytes(target) == slot.original,
              "a write that cannot use its temporary file leaves the save untouched");
        std::vector<uint8_t> broken = slot.original;
        fixture::PutWord(broken, 0, 9);
        std::filesystem::remove(slot.temp.path() / "write" / "gameinfo.sav.tmp" / "inside");
        std::filesystem::remove(slot.temp.path() / "write" / "gameinfo.sav.tmp");
        Check(save::WriteFileAtomically(target, broken, save::ValidGameInfo).has_value() && Bytes(target) == slot.original,
              "an invalid save is never written");
        Check(!save::WriteFileAtomically(target, next, save::ValidGameInfo) && Bytes(target) == next,
              "a valid save replaces the old one");
    }
    {
        std::vector<uint8_t> bytes = fixture::GameInfo();
        bytes.resize(4000);
        Slot slot(bytes);
        std::string problem;
        Check(!save::SaveEdit::Open(slot.Ref(), &problem) && !problem.empty(), "a truncated save opens read-only with a reason");
    }
}

void TestRestore() {
    Slot slot;
    std::string error;
    const std::optional<save::SlotBackup> before = save::CreateSlotBackup(slot.backups, slot.folder, "gog-en", "game02", "edit", &error);
    save::SaveEdit edit = slot.Open();
    edit.SetAttribute(0, Attribute::kStrength, 10);
    Check(edit.Apply(Closed()) == save::SaveEdit::Result::kApplied, "an edit to undo");
    fixture::WriteFile(slot.folder / "level05a.SAV", std::string("a level visited later"));
    const std::vector<uint8_t> edited = Bytes(slot.folder / "gameinfo.sav");
    const size_t count = slot.BackupCount();
    Check(before.has_value(), "a backup to restore");
    if (!before) return;
    Check(!save::RestoreSlotBackup(*before, slot.folder, slot.backups, "gog-en", "game02", save::ValidGameInfo),
          "the backup is restored");
    Check(Bytes(slot.folder / "gameinfo.sav") == slot.original, "the slot's save is the backed up one");
    Check(!std::filesystem::exists(slot.folder / "level05a.SAV") && slot.Entries(slot.folder) == 4,
          "files the backup lacks are gone, so the slot is the one that was saved");
    const std::vector<save::SlotBackup> backups = save::ListSlotBackups(slot.backups);
    Check(backups.size() == count + 1 && backups[0].reason == "restore" && Bytes(backups[0].folder / "gameinfo.sav") == edited &&
              std::filesystem::exists(backups[0].folder / "level05a.SAV"),
          "the replaced slot is backed up first, every file included");
    Check(slot.Entries(slot.backups) == count + 1, "no work folder is left beside the backups");

    fixture::WriteFile(before->folder / "gameinfo.sav", std::string("damaged"));
    const std::vector<uint8_t> now = Bytes(slot.folder / "gameinfo.sav");
    Check(save::RestoreSlotBackup(*before, slot.folder, slot.backups, "gog-en", "game02", save::ValidGameInfo).has_value(),
          "a damaged backup is refused");
    Check(Bytes(slot.folder / "gameinfo.sav") == now, "the slot is untouched by a refused restore");
    Check(save::RestoreSlotBackup(backups[0], slot.folder, slot.backups, "gog-en", "game03", save::ValidGameInfo).has_value(),
          "a backup of another slot is refused");
}

std::map<std::string, std::string> Catalog(const char* language) {
    std::map<std::string, std::string> rows;
    sk::InterfaceText text;
    std::string error;
    if (sk::LoadEmbeddedInterface(language, &text, &error))
        for (const sk::InterfaceRow& row : text.rows) rows.emplace(row.english, row.text);
    return rows;
}

void TestTranslations() {
    const char* keys[] = {"Save Editor", "Strength", "Agility", "Health", "Current HP", "Max HP", "Axe", "Brawl", "Dagger", "Hammer",
                          "Magick", "Missile", "Polearm", "Shield", "Sword", "Stealth", "Apply Changes...", "Discard Changes",
                          "Reload Save", "Restore Backup...", "Unsaved changes", "Save slot", "Character", "Attributes", "Skills",
                          "No game imported", "No saves yet", "This save cannot be edited",
                          "You have unsaved changes. Apply them, discard them, or cancel.", "Slot %d", "Save version",
                          "Saved by another version of the game", "Convert to 1.05", "Original saves", "Import Save...",
                          "Import a save from another installation", "No Stonekeep saves were found in this folder.",
                          "Before a conversion", "Before an import", "Could not convert the save. The log has the reason.",
                          "Could not import the save. The log has the reason.", "Close the game before importing a save."};
    auto portuguese = Catalog("pt-BR");
    for (const char* key : keys) Check(!portuguese[key].empty(), "every Save Editor text has a row in Brazilian Portuguese");
    Check(Catalog("fr").empty() && Catalog("de").empty(), "the interface has no French or German");
    const char* names[][2] = {
        {"Strength", "For\xC3\xA7" "a"}, {"Health", "Sa\xC3\xBA" "de"}, {"Axe", "Machado"},      {"Brawl", "Luta"},
        {"Shield", "Escudo"},            {"Stealth", "Invisibilidade"}, {"Magick", "Magicka"}, {"Polearm", "Bast\xC3\xA3o"},
    };
    for (const auto& name : names)
        Check(portuguese[name[0]] == name[1], "attributes and skills use the names the game's own book gives them");
}

save::Location At(int floor, int x, int y, int facing) { return {floor, x, y, facing}; }

std::vector<std::string> FileNames(const std::filesystem::path& folder) {
    std::vector<std::string> names;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        names.push_back(it->path().filename().string());
    std::sort(names.begin(), names.end());
    return names;
}

void TestFloorList() {
    const std::vector<int> floors = save::SelectableFloors();
    Check(floors.size() == 22 && floors.front() == 15 && floors[1] == 1 && floors.back() == 22,
          "the floors are listed in the order the campaign reaches them, from level01a to the end");
    Check(std::find(floors.begin(), floors.end(), 0) == floors.end(), "level00 has no way in and is not offered");
    Check(std::string(save::FloorFile(15)) == "level01a" && std::string(save::FloorFile(5)) == "level04b" &&
              std::string(save::FloorFile(21)) == "level13e" && std::string(save::FloorFile(22)) == "end_game" &&
              std::string(save::FloorFile(0)) == "level00",
          "sublevels keep the game's own names, from its level name table");
    Check(save::FloorFile(-1) == nullptr && save::FloorFile(23) == nullptr && save::FloorFile(99) == nullptr,
          "an index the game has no floor for has no name");
    std::vector<std::string> files;
    for (int floor : floors) {
        const std::optional<save::Location> entrance = save::FloorEntrance(floor);
        Check(entrance && entrance->floor == floor && entrance->facing >= 0 && entrance->facing <= 3 && entrance->x > 0 && entrance->y > 0,
              "every offered floor has an entrance with a facing");
        Check(save::FloorFile(floor) && save::FloorArea(floor) && *save::FloorArea(floor), "every offered floor has a file name and an area");
        if (save::FloorFile(floor)) files.push_back(save::FloorFile(floor));
    }
    std::sort(files.begin(), files.end());
    Check(std::adjacent_find(files.begin(), files.end()) == files.end(), "no two floors share a file name");
    Check(save::FloorEntrance(15) == At(15, 3, 16, 2), "a new game starts level01a at (3, 16) facing south (0x49A33F)");
    Check(save::FloorEntrance(11) == At(11, 39, 1, 2) && save::FloorEntrance(22) == At(22, 8, 9, 0),
          "an arrival with a free view is the entrance as it is, the end game's included");
    Check(save::FloorEntrance(1) == At(1, 3, 2, 0) && save::FloorEntrance(2) == At(2, 2, 6, 0) && save::FloorEntrance(21) == At(21, 8, 2, 2) &&
              save::FloorEntrance(19) == At(19, 5, 6, 3) && save::FloorEntrance(10) == At(10, 8, 4, 0),
          "a stairwell closed on four sides is left by its door, or turned to its open side, instead of facing the door");
    Check(!save::FloorEntrance(0) && !save::FloorEntrance(-1) && !save::FloorEntrance(23) && !save::FloorEntrance(99),
          "floors the game does not reach have no entrance");
}

void TestFloorSelection() {
    Slot slot;
    fixture::WriteFile(slot.folder / "LEVEL02.sav", std::string("a floor left earlier"));
    save::SaveEdit edit = slot.Open();
    Check(edit.Where() == At(15, 12, 10, 2) && edit.FloorEditable(), "the current floor and place are read from the header");
    Check(edit.FloorVisited(15) && edit.FloorVisited(1) && edit.FloorVisited(2) && !edit.FloorVisited(3) && !edit.FloorVisited(99),
          "a floor is visited when the slot holds its savegame file, in any case; the current floor always is");
    Check(edit.SetFloor(5) && edit.Where() == *save::FloorEntrance(5) && edit.dirty(), "a floor is chosen by its entrance, sublevels included");
    Check(edit.SetFloor(21) && edit.Where() == At(21, 8, 2, 2), "a sublevel such as level13e has its own entrance");
    const save::Location chosen = edit.Where();
    Check(!edit.SetFloor(99) && !edit.SetFloor(-1) && !edit.SetFloor(23) && !edit.SetFloor(0) && edit.Where() == chosen,
          "a floor the game does not have is refused and nothing changes");
    Check(edit.SetFloor(2) && edit.Where() == At(2, 2, 6, 0), "a visited floor is chosen the same way");
    Check(edit.SetFloor(15) && edit.Where() == At(15, 12, 10, 2) && !edit.dirty(), "choosing the saved floor again puts the saved place back");

    edit.SetFloor(3);
    edit.SetAttribute(0, Attribute::kStrength, 9);
    const std::vector<uint8_t>& after = edit.working().bytes();
    bool only_fields = after.size() == slot.original.size();
    for (size_t i = 0; only_fields && i < after.size(); ++i)
        if (after[i] != slot.original[i] && !save::GameInfo::EditableByte(i)) only_fields = false;
    Check(only_fields && edit.Where() == *save::FloorEntrance(3), "a floor change reaches nothing beyond the location words");
    Check(edit.persisted().AttributeLevel(0, Attribute::kStrength) == 3 && edit.working().AttributeLevel(0, Attribute::kStrength) == 9,
          "the other edits are kept when the floor changes");
    const std::vector<save::Change> changes = edit.Changes();
    Check(changes.size() == 2 && changes[0].field == save::Field::kFloor && changes[0].before == 15 && changes[0].after == 3,
          "the floor is listed first among the changes");
    for (size_t i = 7; i < 15; ++i) Check(save::GameInfo::EditableByte(i), "the location words are editable bytes");
    Check(!save::GameInfo::EditableByte(6) && !save::GameInfo::EditableByte(15), "the bytes around the location are not");

    Slot unknown(fixture::GameInfo());
    std::vector<uint8_t> odd = unknown.original;
    fixture::PutWord(odd, 13, 99);
    fixture::WriteFile(unknown.folder / "gameinfo.sav", odd);
    save::SaveEdit locked = *save::SaveEdit::Open(unknown.Ref());
    Check(!locked.FloorEditable() && !locked.SetFloor(1) && locked.Where().floor == 99 && !locked.dirty(),
          "a saved floor the game does not have is shown and left alone");
    locked.SetAttribute(0, Attribute::kAgility, 9);
    Check(locked.Apply(Closed()) == save::SaveEdit::Result::kApplied && fixture::GetWord(Bytes(unknown.folder / "gameinfo.sav"), 13) == 99,
          "the other edits still apply to such a save, and its floor stays");
}

void TestApplyFloorChange() {
    Slot slot;
    fixture::WriteFile(slot.folder / "level02.SAV", std::string("level two as the game left it"));
    fixture::WriteFile(slot.folder / "runes.dat", std::string("runes"));
    const std::vector<std::string> files = FileNames(slot.folder);
    std::vector<std::vector<uint8_t>> contents;
    for (const std::string& name : files) contents.push_back(Bytes(slot.folder / name));

    save::SaveEdit visited = slot.Open();
    Check(visited.SetFloor(2) && visited.Apply(Closed()) == save::SaveEdit::Result::kApplied, "a visited floor is applied");
    const std::vector<uint8_t> after_visited = Bytes(slot.folder / "gameinfo.sav");
    Check(Parsed(after_visited).Where() == At(2, 2, 6, 0), "the save holds the floor and its entrance");
    Check(std::equal(after_visited.begin() + std::ptrdiff_t(save::kPartyOffset), after_visited.end(),
                     slot.original.begin() + std::ptrdiff_t(save::kPartyOffset)),
          "the party, items and everything after the header are as they were");
    Check(std::equal(after_visited.begin(), after_visited.begin() + 7, slot.original.begin()) && after_visited.size() == slot.original.size(),
          "the header's type and version are as they were");
    Check(FileNames(slot.folder) == files, "no file is created or removed");
    for (size_t i = 0; i < files.size(); ++i)
        if (files[i] != "gameinfo.sav") Check(Bytes(slot.folder / files[i]) == contents[i], "the slot's other files are untouched");

    save::SaveEdit unvisited = slot.Open();
    Check(!unvisited.FloorVisited(8) && unvisited.SetFloor(8) && unvisited.Apply(Closed()) == save::SaveEdit::Result::kApplied,
          "a floor the party has not been to is applied");
    Check(Parsed(Bytes(slot.folder / "gameinfo.sav")).Where() == At(8, 27, 13, 1), "it holds the entrance of the floor");
    Check(!std::filesystem::exists(slot.folder / "level06a.SAV") && FileNames(slot.folder) == files,
          "no savegame file is made for it, so the game loads the original map");

    const std::vector<save::SlotBackup> backups = save::ListSlotBackups(slot.backups);
    Check(backups.size() == 2 && backups[0].reason == "edit", "every floor change is backed up first");
    if (backups.size() == 2) {
        Check(Parsed(Bytes(backups[1].folder / "gameinfo.sav")).Where() == At(15, 12, 10, 2) && Bytes(backups[1].folder / "gameinfo.sav") == slot.original,
              "the first backup holds the slot as it was, with its location");
        std::vector<std::string> in_backup;
        for (const save::BackupFile& file : backups[1].files) in_backup.push_back(file.name);
        std::sort(in_backup.begin(), in_backup.end());
        Check(in_backup == files, "the backup holds every file of the slot");
        Check(!save::RestoreSlotBackup(backups[1], slot.folder, slot.backups, "gog-en", "game02", save::ValidGameInfo),
              "the backup is restored");
        Check(Bytes(slot.folder / "gameinfo.sav") == slot.original && Parsed(Bytes(slot.folder / "gameinfo.sav")).Where() == At(15, 12, 10, 2),
              "restoring puts the original floor and place back");
        Check(FileNames(slot.folder) == files, "restoring leaves the slot's files as they were");
    }
}

void TestFloorChangeFailures() {
    {
        Slot slot;
        save::SaveEdit edit = slot.Open();
        edit.SetFloor(4);
        fixture::WriteFile(slot.temp.path() / "backups" / "gog-en", std::string("a file where the folder belongs"));
        Check(edit.Apply(Closed()) == save::SaveEdit::Result::kBackupFailed && Bytes(slot.folder / "gameinfo.sav") == slot.original,
              "no backup, no floor change");
    }
    {
        Slot slot;
        save::SaveEdit edit = slot.Open();
        edit.SetFloor(4);
        int calls = 0;
        save::SaveEdit::Checks late = Closed();
        late.game_running = [&calls] { return ++calls > 1; };
        Check(edit.Apply(late) == save::SaveEdit::Result::kGameRunning && edit.dirty(), "a game started during the backup stops the write");
        Check(Bytes(slot.folder / "gameinfo.sav") == slot.original, "the save keeps its floor");
        const std::vector<save::SlotBackup> backups = save::ListSlotBackups(slot.backups);
        Check(backups.size() == 1 && Bytes(backups[0].folder / "gameinfo.sav") == slot.original, "the backup made before it stays");
        Check(!std::filesystem::exists(slot.folder / "gameinfo.sav.tmp"), "no temporary file is left");
    }
    {
        Slot slot;
        save::SaveEdit edit = slot.Open();
        edit.SetFloor(4);
        std::vector<uint8_t> changed = slot.original;
        fixture::PutWord(changed, 13, 2);
        fixture::WriteFile(slot.folder / "gameinfo.sav", changed);
        Check(edit.Apply(Closed()) == save::SaveEdit::Result::kStale && Bytes(slot.folder / "gameinfo.sav") == changed,
              "a floor change never overwrites a save the game changed");
    }
    {
        Slot slot;
        const std::filesystem::path target = slot.temp.path() / "write" / "gameinfo.sav";
        fixture::WriteFile(target, slot.original);
        std::filesystem::create_directories(slot.temp.path() / "write" / "gameinfo.sav.tmp" / "inside");
        std::vector<uint8_t> moved = slot.original;
        fixture::PutWord(moved, 13, 4);
        Check(save::WriteFileAtomically(target, moved, save::ValidGameInfo).has_value() && Bytes(target) == slot.original,
              "a floor write that fails leaves the save untouched");
    }
}

constexpr int kNorthWall = 0x08;
constexpr int kRockFlag = 0x10;

struct CellEdit {
    int x, y, flags, walls;
};

// A level save: word 2, "1.05", the grid's height and width, 21 bytes per cell, then what follows the grid in the game's files.
std::vector<uint8_t> LevelSave(int width, int height, const std::vector<CellEdit>& edits = {}) {
    std::vector<uint8_t> bytes(11 + size_t(width) * size_t(height) * 21 + 300, 0x5A);
    fixture::PutWord(bytes, 0, 2);
    std::memcpy(bytes.data() + 2, "1.05", 5);
    fixture::PutWord(bytes, 7, height);
    fixture::PutWord(bytes, 9, width);
    std::fill(bytes.begin() + 11, bytes.begin() + 11 + std::ptrdiff_t(width) * height * 21, uint8_t(0));
    for (const CellEdit& edit : edits) {
        uint8_t* cell = bytes.data() + 11 + (size_t(edit.y) * size_t(width) + size_t(edit.x)) * 21;
        cell[0] = uint8_t(edit.flags);
        cell[2] = uint8_t(edit.walls);
    }
    return bytes;
}

void TestEntranceOnSavedFloor() {
    const std::vector<uint8_t> clear_floor = LevelSave(40, 40);
    Check(save::FloorEntrance(1, &clear_floor) == At(1, 3, 2, 0) && save::FloorEntrance(10, &clear_floor) == At(10, 8, 4, 0) &&
              save::FloorEntrance(19, &clear_floor) == At(19, 5, 6, 3),
          "a saved floor that keeps the cells open gets the same entrance as the original map");
    const std::vector<uint8_t> walled = LevelSave(40, 40, {{3, 2, 0, kNorthWall}});
    Check(save::FloorEntrance(1, &walled) == At(1, 3, 3, 0), "a wall the game built ahead of the entrance sends the party to the stairway's own cell");
    const std::vector<uint8_t> rock = LevelSave(40, 40, {{3, 1, kRockFlag, 0}});
    Check(save::FloorEntrance(1, &rock) == At(1, 3, 3, 0), "solid rock ahead of the entrance does the same");
    const std::vector<uint8_t> sealed = LevelSave(40, 40, {{3, 2, kRockFlag, 0}, {3, 3, kRockFlag, 0}});
    Check(!save::FloorEntrance(1, &sealed), "a floor whose entrance and arrival are both rock in the save has no entrance");
    const std::vector<uint8_t> turned = LevelSave(40, 40, {{8, 4, 0, kNorthWall}});
    Check(save::FloorEntrance(10, &turned) == At(10, 8, 4, 2), "a floor turned in place goes back to the arrival's direction when its open side is gone");
    const std::vector<uint8_t> small = LevelSave(2, 2);
    Check(!save::FloorEntrance(1, &small) && save::FloorEntrance(22, &clear_floor) == At(22, 8, 9, 0), "a cell outside the saved grid is not an entrance");
    const std::vector<uint8_t> junk(300, 'l');
    Check(save::FloorEntrance(1, &junk) == save::FloorEntrance(1) && save::FloorEntrance(1, nullptr) == save::FloorEntrance(1),
          "a file that is not a level save is ignored and the original map's entrance is used");
    std::vector<uint8_t> truncated = LevelSave(40, 40);
    truncated.resize(11 + 40 * 40 * 21 - 1);
    Check(save::FloorEntrance(1, &truncated) == save::FloorEntrance(1), "a level save cut short inside its grid is ignored");
    Check(save::FloorEntrance(0, &clear_floor) == std::nullopt && save::FloorEntrance(23, &clear_floor) == std::nullopt, "a floor without an entrance has none on a save either");
}

void TestFloorChangeUsesTheSavedFloor() {
    Slot slot;
    fixture::WriteFile(slot.folder / "level01.SAV", LevelSave(40, 40, {{3, 2, 0, kNorthWall}}));
    fixture::WriteFile(slot.folder / "level05b.sav", LevelSave(40, 40));
    save::SaveEdit edit = slot.Open();
    Check(edit.SetFloor(1) && edit.Where() == At(1, 3, 3, 0), "the floor's savegame file decides the cell");
    Check(edit.Apply(Closed()) == save::SaveEdit::Result::kApplied && Parsed(Bytes(slot.folder / "gameinfo.sav")).Where() == At(1, 3, 3, 0),
          "the arrival cell is applied when the saved floor closed the entrance's view");
    save::SaveEdit moved = slot.Open();
    Check(moved.SetFloor(7) && moved.Where() == At(7, 2, 7, 2), "a saved floor that kept its cells open gets the entrance");
    Check(moved.Apply(Closed()) == save::SaveEdit::Result::kApplied && Parsed(Bytes(slot.folder / "gameinfo.sav")).Where() == At(7, 2, 7, 2),
          "it is applied");
    fixture::WriteFile(slot.folder / "LEVEL05A.sav", LevelSave(40, 40, {{32, 5, kRockFlag, 0}, {32, 4, kRockFlag, 0}}));
    save::SaveEdit shut = slot.Open();
    const save::Location before = shut.Where();
    Check(!shut.SetFloor(6) && shut.Where() == before && !shut.dirty(), "a saved floor with no open entrance is refused and nothing changes");
}

std::vector<uint8_t> Revised(std::vector<uint8_t> bytes, const char* version) {
    std::memcpy(bytes.data() + 2, version, save::kRevisionBytes);
    return bytes;
}

// A slot as a localized release's own executable leaves it: every .sav says 1.3, the other files carry no version.
void WriteLocalizedSlot(const std::filesystem::path& folder, bool upper_case) {
    const auto name = [upper_case](std::string text) {
        if (upper_case) std::transform(text.begin(), text.end(), text.begin(), [](unsigned char ch) { return char(std::toupper(ch)); });
        return text;
    };
    fixture::WriteFile(folder / name("gameinfo.sav"), Revised(fixture::GameInfo({7, 9, -1, -1}), "1.3\0\0"));
    std::vector<uint8_t> dat(4300, 0);
    std::memcpy(dat.data(), "Rome", 4);
    fixture::WriteFile(folder / name("gameinfo.dat"), dat);
    fixture::WriteFile(folder / name("bmap.dat"), std::string(512, 'b'));
    fixture::WriteFile(folder / name("level01.sav"), Revised(LevelSave(40, 40), "1.3\0\0"));
    fixture::WriteFile(folder / name("level05a.sav"), Revised(LevelSave(12, 30), "1.3\0\0"));
}

std::vector<std::pair<std::string, std::vector<uint8_t>>> Snapshot(const std::filesystem::path& folder) {
    std::vector<std::pair<std::string, std::vector<uint8_t>>> files;
    std::error_code ec;
    for (std::filesystem::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file()) files.emplace_back(it->path().lexically_relative(folder).generic_string(), Bytes(it->path()));
    std::sort(files.begin(), files.end());
    return files;
}

void TestRevisions() {
    const std::vector<uint8_t> info = fixture::GameInfo();
    const std::vector<uint8_t> level = LevelSave(40, 40);
    Check(save::RevisionOf(info) == save::SaveRevision::k105 && save::RevisionOf(level) == save::SaveRevision::k105,
          "the CD, 1.2 and this port's saves are revision 1.05");
    Check(save::RevisionOf(Revised(info, "1.3\0\0")) == save::SaveRevision::k13 &&
              save::RevisionOf(Revised(level, "1.3\0\0")) == save::SaveRevision::k13,
          "the localized executables' saves are revision 1.3");
    Check(!save::RevisionOf(Revised(info, "1.04\0")) && !save::RevisionOf(Revised(info, "1.3\0X")) && !save::RevisionOf({1, 0, '1'}),
          "other versions and short files have no revision");
    std::vector<uint8_t> other_type = info;
    fixture::PutWord(other_type, 0, 3);
    Check(!save::RevisionOf(other_type) && !save::RevisionOf(std::vector<uint8_t>(512, 'b')),
          "a file that is not a gameinfo or level save has none");
    std::vector<uint8_t> bytes = Revised(level, "1.3\0\0");
    Check(save::SetRevision(&bytes, save::SaveRevision::k105) && bytes == level, "conversion changes the five version bytes and nothing else");
    Check(save::SetRevision(&bytes, save::SaveRevision::k13) && bytes == Revised(level, "1.3\0\0"), "and converts back");
    std::vector<uint8_t> junk(300, 'l');
    Check(!save::SetRevision(&junk, save::SaveRevision::k105) && junk == std::vector<uint8_t>(300, 'l'), "a file that is not a save is left alone");
    const std::vector<uint8_t> localized_floor = Revised(LevelSave(40, 40, {{3, 2, 0, kNorthWall}}), "1.3\0\0");
    Check(save::FloorEntrance(1, &localized_floor) == At(1, 3, 3, 0), "a 1.3 level save gives its floor's cells like a 1.05 one");
    Check(std::string(save::RevisionName(save::SaveRevision::k105)) == "1.05" &&
              std::string(save::RevisionName(save::SaveRevision::k13)) == "1.3",
          "the revisions are named as the saves name them");
}

void TestConvertSlot() {
    TempFolder temp;
    const std::filesystem::path folder = temp.path() / "saves" / "gog-fr" / "savegame" / "game04";
    const std::filesystem::path backups = temp.path() / "backups" / "gog-fr" / "game04";
    WriteLocalizedSlot(folder, false);
    const auto before = Snapshot(folder);

    const save::SlotImport inspected = save::InspectSlot(folder, save::SaveRevision::k105);
    Check(inspected.valid && inspected.found == save::SaveRevision::k13 && inspected.converted == 3 && inspected.name == "Rome" &&
              inspected.files.size() == 5,
          "a 1.3 slot is read and converted in memory: gameinfo.sav and both level saves");
    Check(Snapshot(folder) == before && !std::filesystem::exists(backups), "reading a slot writes nothing");

    const std::optional<save::SaveEdit> opened = save::SaveEdit::Open({"gog-fr", "game04", folder, backups});
    Check(opened && opened->persisted().revision() == save::SaveRevision::k13, "the editor opens a 1.3 slot and knows its revision");

    Check(!save::ConvertSlot(folder, save::SaveRevision::k105, backups, "gog-fr", "game04"), "the slot is converted to 1.05");
    const auto after = Snapshot(folder);
    Check(after.size() == before.size(), "the converted slot holds the same files");
    for (size_t i = 0; i < std::min(after.size(), before.size()); ++i) {
        const std::string& name = after[i].first;
        const bool save_file = name.size() > 4 && name.compare(name.size() - 4, 4, ".sav") == 0;
        Check(name == before[i].first, "the converted files keep their names");
        Check(save_file ? after[i].second == Revised(before[i].second, "1.05\0") : after[i].second == before[i].second,
              "only the .sav version bytes change; inventory, progress, party and map bytes are kept");
    }
    Check(Parsed(Bytes(folder / "gameinfo.sav")).revision() == save::SaveRevision::k105, "the party file now reads as 1.05");
    const std::vector<save::SlotBackup> list = save::ListSlotBackups(backups);
    Check(list.size() == 1 && list[0].valid && list[0].reason == "convert" && Snapshot(list[0].folder).size() == before.size() + 1,
          "the 1.3 slot is backed up first, every file included");
    Check(!list.empty() && before.size() == 5 && Bytes(list[0].folder / "gameinfo.sav") == before[2].second,
          "the backup holds the 1.3 bytes");

    Check(!save::ConvertSlot(folder, save::SaveRevision::k105, backups, "gog-fr", "game04") && save::ListSlotBackups(backups).size() == 1,
          "a slot already at 1.05 is left alone, without another backup");
    if (!list.empty())
        Check(!save::RestoreSlotBackup(list[0], folder, backups, "gog-fr", "game04", save::ValidGameInfo) && Snapshot(folder) == before,
              "restoring the backup puts the 1.3 slot back exactly");

    fixture::WriteFile(folder / "level05a.sav", LevelSave(12, 30));
    const auto mixed = Snapshot(folder);
    const save::SlotImport mixed_import = save::InspectSlot(folder, save::SaveRevision::k105);
    Check(!mixed_import.valid && mixed_import.problem.find("two versions") != std::string::npos, "a slot that mixes 1.05 and 1.3 is refused");
    const size_t backups_before = save::ListSlotBackups(backups).size();
    Check(save::ConvertSlot(folder, save::SaveRevision::k105, backups, "gog-fr", "game04").has_value() && Snapshot(folder) == mixed &&
              save::ListSlotBackups(backups).size() == backups_before,
          "a refused conversion writes nothing and makes no backup");

    fixture::WriteFile(folder / "level05a.sav", std::string(300, 'l'));
    Check(!save::InspectSlot(folder, save::SaveRevision::k105).valid, "a .sav that is not a save of a known version is refused");
    const save::SlotImport unread = save::InspectSlot(temp.path() / "missing", save::SaveRevision::k105);
    Check(!unread.valid && save::CommitSlot(unread, folder, backups, "gog-fr", "game04", "import").has_value(),
          "an import that was not read is never written");
}

void TestImportFromOriginalInstallation() {
    TempFolder temp;
    const std::filesystem::path install = temp.path() / "GOG Games" / "Stonekeep";
    const std::filesystem::path original = install / "SAVEGAME" / "GAME03";
    WriteLocalizedSlot(original, true);
    fixture::WriteSlot(install / "SAVEGAME" / "GAME07", "Before the gate", fixture::GameInfo());
    fixture::WriteFile(install / "SAVEGAME" / "GAME07" / "level01.SAV", LevelSave(40, 40));
    const auto source = Snapshot(install);

    const std::vector<save::SlotInfo> found = save::SlotsInFolder(install);
    Check(found.size() == 2 && found[0].number == 3 && found[0].name == "Rome" && found[1].number == 7,
          "an installation's SAVEGAME slots are found from its folder, upper-case names included");
    Check(save::SlotsInFolder(install / "SAVEGAME").size() == 2, "and from its SAVEGAME folder");
    const std::vector<save::SlotInfo> single = save::SlotsInFolder(original);
    Check(single.size() == 1 && single[0].number == 3 && single[0].folder == original, "and from a slot folder chosen directly");
    Check(save::SlotsInFolder(temp.path()).empty(), "a folder without saves offers none");

    const std::filesystem::path saves = temp.path() / "user" / "saves" / "gog-de";
    const std::filesystem::path target = save::SlotRoot(saves) / "game05";
    const std::filesystem::path backups = temp.path() / "user" / "backups" / "gog-de" / "game05";
    const save::SlotImport inspected = save::InspectSlot(original, save::SaveRevision::k105);
    Check(inspected.valid && inspected.found == save::SaveRevision::k13 && inspected.converted == 3, "the original 1.3 slot is read");
    Check(!save::CommitSlot(inspected, target, backups, "gog-de", "game05", "import"), "it is imported into an empty slot");
    const auto imported = Snapshot(target);
    Check(imported.size() == 5 && imported[0].first == "bmap.dat" && imported[1].first == "gameinfo.dat" &&
              imported[2].first == "gameinfo.sav" && imported[3].first == "level01.sav" && imported[4].first == "level05a.sav",
          "the imported files are named in lower case, as this port's slots are");
    Check(Parsed(Bytes(target / "gameinfo.sav")).revision() == save::SaveRevision::k105 &&
              save::RevisionOf(Bytes(target / "level05a.sav")) == save::SaveRevision::k105,
          "the imported slot is 1.05, the version the game here loads");
    const std::vector<save::SlotInfo> listed = save::ListSlots(saves);
    Check(listed.size() == 1 && listed[0].number == 5 && listed[0].name == "Rome", "the imported slot is listed with its name");
    Check(save::ListSlotBackups(backups).empty(), "an empty slot needs no backup");

    const save::SlotImport second = save::InspectSlot(install / "SAVEGAME" / "GAME07", save::SaveRevision::k105);
    Check(second.valid && second.found == save::SaveRevision::k105 && second.converted == 0, "a 1.05 slot is imported without conversion");
    const auto repack = temp.path() / "user" / "saves" / "repack-ru";
    const auto repack_slot = save::SlotRoot(repack) / "game05";
    const auto repack_backups = temp.path() / "user" / "backups" / "repack-ru" / "game05";
    Check(!save::CommitSlot(second, repack_slot, repack_backups, "repack-ru", "game05", "import") &&
              Bytes(repack_slot / "gameinfo.sav") == fixture::GameInfo() && Snapshot(target) == imported,
          "the repack keeps 1.05 bytes in its own slot");
    Check(!save::CommitSlot(inspected, repack_slot, repack_backups, "repack-ru", "game05", "import") &&
              save::ListSlotBackups(repack_backups).size() == 1 && save::ListSlotBackups(backups).empty(),
          "a localized slot converted for the repack keeps a separate backup");
    Check(!save::CommitSlot(second, target, backups, "gog-de", "game05", "import") && Bytes(target / "gameinfo.sav") == fixture::GameInfo() &&
              !std::filesystem::exists(target / "level05a.sav"),
          "importing over a slot replaces it whole");
    const std::vector<save::SlotBackup> list = save::ListSlotBackups(backups);
    Check(list.size() == 1 && list[0].reason == "import" && std::filesystem::exists(list[0].folder / "level05a.sav"),
          "the slot it replaced is backed up first");
    Check(Snapshot(install) == source, "the original installation's saves are never written");
}

void TestEveryFloorChangesOnlyTheLocation() {
    Slot slot;
    save::SaveEdit edit = slot.Open();
    for (int floor : save::SelectableFloors()) {
        edit.Discard();
        Check(edit.SetFloor(floor), "every offered floor can be chosen");
        const std::vector<uint8_t>& after = edit.working().bytes();
        bool only_location = after.size() == slot.original.size();
        for (size_t i = 0; only_location && i < after.size(); ++i)
            if (after[i] != slot.original[i] && (i < 7 || i > 14)) only_location = false;
        Check(only_location, "a floor change writes the location words and nothing else, so objectives and flags stay as saved");
        const save::Location where = edit.Where();
        Check(where.floor == floor && where.facing >= 0 && where.facing <= 3, "the location holds the floor and a facing");
    }
}

void TestNamesOutsideTheCodePageAreHarmless() {
    Slot slot;
    const std::filesystem::path odd(u8"メモЖ.txt");
    fixture::WriteFile(slot.saves / "savegame" / odd, std::string("note"));
    fixture::WriteFile(slot.folder / odd, std::string("note"));
    std::filesystem::create_directories(slot.backups / odd);
    bool listed = false, refused = false, backups = false;
    try {
        listed = save::ListSlots(slot.saves).size() == 1;
        std::string error;
        refused = !save::CreateSlotBackup(slot.backups, slot.folder, "gog-en", "game02", "edit", &error) && !error.empty();
        backups = save::ListSlotBackups(slot.backups).empty();
    } catch (const std::exception&) {
    }
    Check(listed && refused && backups, "a file name the ANSI code page cannot spell is refused, never thrown on");
}

void TestWritesReachTheDiskBeforeTheyReplace() {
    const std::string backup = ReadSource("src/launcher/save_backup.cpp");
    Check(backup.find("FlushFileBuffers(") != std::string::npos && backup.find("fsync(fileno(out))") != std::string::npos,
          "every save and backup file is flushed to the disk before it is used");
    Check(backup.find("MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH") != std::string::npos &&
              backup.find("fsync(folder)") != std::string::npos,
          "the save is replaced with a write-through rename and its folder is synced");
    Check(backup.find("std::filesystem::rename(temporary, target") == std::string::npos,
          "the save is not replaced by a plain rename");
    // path::string() throws on Windows for a name the ANSI code page cannot spell.
    for (const char* source : {"src/launcher/save_backup.cpp", "src/launcher/save_edit.cpp", "src/launcher/save_game.cpp",
                               "src/launcher/save_editor_page.cpp"}) {
        const std::string text = ReadSource(source);
        Check(!text.empty() && text.find(").string()") == std::string::npos, "save folder names are read as UTF-8, never as ANSI");
    }
}

void TestFloorUiAndTranslations() {
    const std::string page = ReadSource("src/launcher/save_editor_page.cpp") + ReadSource("src/launcher/save_editor_page.h");
    Check(!page.empty() && page.find("ui.Row(\"Floor\"") != std::string::npos, "the page offers a Floor row");
    Check(page.find("ui.Help(kFloorProgression)") != std::string::npos && page.find("BeginCombo(\"##save_editor_floor\"") != std::string::npos,
          "the floor is a dropdown with a short notice below it");
    Check(page.find("Changing floors does not update story progression or quest objectives.") != std::string::npos,
          "the notice says progression and objectives are not updated");
    for (const char* text : {"\"Advanced\"", "\"Facing\"", "\"Position", "\"X\"", "\"Y\"", "\"Location\"", "\"North\""})
        Check(page.find(text) == std::string::npos, "the page shows no Advanced section, X, Y, position or facing");
    for (const char* language : {"en", "pt-BR"}) {
        const auto rows = Catalog(language);
        for (const char* key : {"Advanced", "Facing", "Location", "North", "Position X", "Floor %d (%s), X %d, Y %d"})
            Check(!rows.count(key), "no translation row is left for the removed position fields");
    }
    std::vector<const char*> keys = {"Floor",
        "Moves the party to the main entrance of another floor when the save is loaded. The party, attributes, skills, HP and items stay as they are.",
        "Changing the floor can skip story events or affect progression. The slot is backed up first, and Restore Backup returns to the previous floor.",
        "Changing floors does not update story progression or quest objectives.",
        "The saved floor is not one the game has, so it is shown but not changed.",
        "The chosen floor is not valid and was not saved.", "current", "visited", "not visited"};
    for (int floor : save::SelectableFloors()) keys.push_back(save::FloorArea(floor));
    const std::string english = ReadSource("assets/translations/en.interface.txt");
    for (const char* key : keys)
        Check(english.find(std::string("\n") + key + "\t" + key + "\n") != std::string::npos, "every floor text has a row in English");
    auto portuguese = Catalog("pt-BR");
    for (const char* key : keys) Check(!portuguese[key].empty(), "every floor text has a row in Brazilian Portuguese");
    Check(portuguese["Floor"] == "Andar", "the floor row is named in Portuguese");
}

} // namespace

int main() {
    TestOffsetsMatchTheGameAndUge();
    TestNamesAndRanges();
    TestParseRefusesWhatIsNotASave();
    TestAttributeEdits();
    TestHealthMovesHpLikeTheGame();
    TestHpStaysConsistent();
    TestSkillEdits();
    TestCompanionValuesFollowSkills();
    TestLocks();
    TestEditsTouchOnlyTheirFields();
    TestSlotsAndEditions();
    TestBackups();
    TestNothingIsWrittenWithoutApply();
    TestApplyWritesAfterABackup();
    TestApplyRefusals();
    TestRestore();
    TestTranslations();
    TestFloorList();
    TestFloorSelection();
    TestApplyFloorChange();
    TestFloorChangeFailures();
    TestEntranceOnSavedFloor();
    TestFloorChangeUsesTheSavedFloor();
    TestRevisions();
    TestConvertSlot();
    TestImportFromOriginalInstallation();
    TestEveryFloorChangesOnlyTheLocation();
    TestFloorUiAndTranslations();
    TestWritesReachTheDiskBeforeTheyReplace();
    TestNamesOutsideTheCodePageAreHarmless();
    if (g_failures) {
        std::fprintf(stderr, "%d save editor check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("save editor: all checks passed\n");
    return 0;
}
