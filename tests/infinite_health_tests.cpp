// Infinite Health and Infinite Ally Health against a stand-in for the game's damage routine (0x4367A0): the hit's side
// effects still run, the protected character's health never changes, and nobody else is protected.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

extern "C" {
#include "recomp_types.h"
#include "runtime/infinite_health.h"

uint32_t g_eax, g_ebx, g_ecx, g_edx, g_esp, g_cur_func;
std::vector<uint8_t> g_guest(0x800000);
uint8_t* dos32_mem(uint32_t va) { return g_guest.data() + va; }
}

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

constexpr uint32_t kRecord = SK_PARTY_RECORDS_VA;

uint32_t Record(int slot) { return kRecord + static_cast<uint32_t>(slot) * SK_PARTY_RECORD_SIZE; }
int16_t& Word(uint32_t va) { return *reinterpret_cast<int16_t*>(&g_guest[va]); }
int16_t& Health(int slot) { return Word(Record(slot) + SK_HEALTH_OFFSET); }
int16_t& MaxHealth(int slot) { return Word(Record(slot) + 0x147); }

int g_reactions;      // pain voice, low-health display: what the game does after the subtraction
int g_deaths;         // Drake's death
int g_ally_deaths;    // a companion falling (what 0x479397 does)
bool g_item_cancels;  // the armor that cancels a hit (the 1% path: damage becomes 0)

// What 0x4367A0 does to the party record: subtract in 16 bits, clamp at 0, die at 0, react.
void Routine() {
    const int slot = static_cast<int16_t>(g_eax);
    int damage = static_cast<int16_t>(g_edx);
    if (g_item_cancels) damage = 0;
    if (damage == 0) return;
    int16_t& hp = Health(slot);
    hp = static_cast<int16_t>(hp - damage);
    if (hp <= 0) hp = 0;
    if (slot == 0 && hp == 0) ++g_deaths;
    if (slot != 0 && hp == 0) ++g_ally_deaths;
    ++g_reactions;
}

void Hit(int slot, int damage) {
    g_eax = static_cast<uint32_t>(slot);
    g_edx = static_cast<uint32_t>(damage);
    sk_apply_damage(Routine);
}

void Party() {
    std::memset(&g_guest[kRecord], 0, SK_PARTY_RECORD_SIZE * SK_PARTY_SLOTS);
    for (int slot = 0; slot < SK_PARTY_SLOTS; ++slot) Word(Record(slot)) = -1;
    Word(Record(0)) = SK_DRAKE_ID;
    Health(0) = 60;
    MaxHealth(0) = 60;
    Word(Record(1)) = 8; // Farli
    Health(1) = 40;
    MaxHealth(1) = 40;
    g_reactions = g_deaths = g_ally_deaths = 0;
    g_item_cancels = false;
    sk_infinite_health_set(0);
    sk_infinite_ally_health_set(0);
}

void Join(int slot, int id, int health) {
    Word(Record(slot)) = static_cast<int16_t>(id);
    Health(slot) = static_cast<int16_t>(health);
    MaxHealth(slot) = static_cast<int16_t>(health);
}

void TestPredicate() {
    Check(sk_infinite_health_absorbs(1, 0, 7, 5, 60) == 1, "Drake's hit is absorbed");
    Check(sk_infinite_health_absorbs(0, 0, 7, 5, 60) == 0, "off: nothing is absorbed");
    Check(sk_infinite_health_absorbs(1, 1, 7, 5, 60) == 0, "another slot is not Drake");
    Check(sk_infinite_health_absorbs(1, 0, 3, 5, 60) == 0, "slot 0 holding another character is not Drake");
    Check(sk_infinite_health_absorbs(1, 0, -1, 5, 60) == 0, "an empty slot is nobody");
    Check(sk_infinite_health_absorbs(1, 0, 7, 0, 60) == 0 && sk_infinite_health_absorbs(1, 0, 7, -9, 60) == 0,
          "a zero hit or a heal is not damage");
    Check(sk_infinite_health_absorbs(1, 0, 7, 5, 0) == 0, "a dead Drake is left to the game");
}

void TestAllyPredicate() {
    for (int id = 8; id <= 14; ++id)
        Check(sk_infinite_ally_health_absorbs(1, 1, id, 5, 40) == 1, "every companion id of the game is protected in slot 1");
    Check(sk_infinite_ally_health_absorbs(1, 2, 9, 5, 40) == 1 && sk_infinite_ally_health_absorbs(1, 3, 14, 5, 40) == 1,
          "slots 2 and 3 are companions too");
    Check(sk_infinite_ally_health_absorbs(0, 1, 8, 5, 40) == 0, "off: nothing is absorbed");
    Check(sk_infinite_ally_health_absorbs(1, 0, 8, 5, 40) == 0, "slot 0 is Drake's, never an ally's");
    Check(sk_infinite_ally_health_absorbs(1, 0, 7, 5, 40) == 0, "Drake is not an ally");
    Check(sk_infinite_ally_health_absorbs(1, 1, 7, 5, 40) == 0, "a record holding Drake's id is not a companion");
    Check(sk_infinite_ally_health_absorbs(1, 1, -1, 5, 40) == 0 && sk_infinite_ally_health_absorbs(1, 1, 0, 5, 40) == 0,
          "an empty slot is nobody");
    Check(sk_infinite_ally_health_absorbs(1, -1, 8, 5, 40) == 0 && sk_infinite_ally_health_absorbs(1, SK_PARTY_SLOTS, 8, 5, 40) == 0,
          "a slot outside the party is not a companion");
    Check(sk_infinite_ally_health_absorbs(1, 1, 8, 0, 40) == 0 && sk_infinite_ally_health_absorbs(1, 1, 8, -9, 40) == 0,
          "a zero hit or a heal is not damage");
    Check(sk_infinite_ally_health_absorbs(1, 1, 8, 5, 0) == 0, "a dead companion is left to the game");
}

void TestDamageOffAndOn() {
    Party();
    sk_infinite_health_set(0);
    Hit(0, 5);
    Check(Health(0) == 55 && g_reactions == 1, "off: the game's damage applies");
    Hit(0, 100);
    Check(Health(0) == 0 && g_deaths == 1, "off: lethal damage kills");

    Party();
    sk_infinite_health_set(1);
    const unsigned before = sk_infinite_health_blocked();
    Hit(0, 5);
    Check(Health(0) == 60 && MaxHealth(0) == 60, "on: Drake keeps his health and his maximum");
    Check(g_reactions == 1, "on: the routine still ran, so the hit's reactions did");
    Check(sk_infinite_health_blocked() == before + 1, "on: the absorbed hit is counted");
    Hit(0, 32000);
    Check(Health(0) == 60 && g_deaths == 0, "on: lethal damage does not kill");
    Hit(0, 60);
    Check(Health(0) == 60 && g_deaths == 0, "on: damage equal to his health does not kill");
}

void TestOnlyDrakeIsProtected() {
    Party();
    sk_infinite_health_set(1);
    Hit(1, 15);
    Check(Health(1) == 25, "a companion takes damage");
    Hit(1, 100);
    Check(Health(1) == 0 && g_ally_deaths == 1, "and can fall");
    Word(Record(0)) = 3; // slot 0 is not Drake
    Hit(0, 20);
    Check(Health(0) == 40, "slot 0 with another character is not protected");
    Word(Record(0)) = SK_DRAKE_ID;
    Health(0) = 60;
    Hit(2, 10); // an empty slot
    Hit(7, 10); // out of range: the routine's business, never ours
    Check(Health(0) == 60, "no other slot touches Drake");
    sk_infinite_health_set(0);
}

void TestSwitchingLive() {
    Party();
    sk_infinite_health_set(0);
    Hit(0, 10);
    Check(Health(0) == 50, "off: damage");
    sk_infinite_health_set(1);
    Hit(0, 10);
    Check(Health(0) == 50, "switched on in play: the next hit is absorbed");
    sk_infinite_health_set(0);
    Hit(0, 10);
    Check(Health(0) == 40, "switched off: the next hit is the game's again, with no residue");
}

void TestNoResidueAndTheArmorThatCancelsAHit() {
    Party();
    sk_infinite_health_set(1);
    g_item_cancels = true;
    std::vector<uint8_t> before(g_guest.begin() + kRecord, g_guest.begin() + kRecord + SK_PARTY_RECORD_SIZE * SK_PARTY_SLOTS);
    Hit(0, 9);
    Check(std::memcmp(before.data(), &g_guest[kRecord], before.size()) == 0, "a hit the armor cancels leaves every byte as it was");
    g_item_cancels = false;
    Hit(0, 9);
    Check(std::memcmp(before.data(), &g_guest[kRecord], before.size()) == 0, "an absorbed hit leaves every byte as it was");
    sk_infinite_health_set(0);
}

void TestHealingAndDeadCharactersPassThrough() {
    Party();
    sk_infinite_health_set(1);
    Health(0) = 30;
    Hit(0, -10);
    Check(Health(0) == 40, "a negative hit is the game's heal");
    Health(0) = 0;
    const unsigned blocked = sk_infinite_health_blocked();
    Hit(0, 5);
    Check(Health(0) == 0 && sk_infinite_health_blocked() == blocked, "a character already at 0 is not touched");
    sk_infinite_health_set(0);
}

void TestSaveAndLoadKeepTheCheatOutOfTheSave() {
    Party();
    sk_infinite_health_set(1);
    Hit(0, 25);
    std::vector<uint8_t> save(g_guest.begin() + kRecord, g_guest.begin() + kRecord + SK_PARTY_RECORD_SIZE * SK_PARTY_SLOTS);
    Check(Word(Record(0) + SK_HEALTH_OFFSET) == 60, "the saved health is the real one");
    sk_infinite_health_set(0);
    std::memcpy(&g_guest[kRecord], save.data(), save.size()); // a load
    Hit(0, 25);
    Check(Health(0) == 35, "after a load with the cheat off the damage is the game's");
    sk_infinite_health_set(1);
    std::memcpy(&g_guest[kRecord], save.data(), save.size());
    Hit(0, 25);
    Check(Health(0) == 60, "after a load with the cheat on Drake is protected again");
    sk_infinite_health_set(0);
}

void TestAllyHealthOffAndOn() {
    Party();
    Hit(1, 15);
    Check(Health(1) == 25 && g_reactions == 1, "off: the companion takes the game's damage");
    Hit(1, 100);
    Check(Health(1) == 0 && g_ally_deaths == 1, "off: lethal damage makes the companion fall");

    Party();
    sk_infinite_ally_health_set(1);
    const unsigned before = sk_infinite_ally_health_blocked();
    const unsigned drake_before = sk_infinite_health_blocked();
    Hit(1, 15);
    Check(Health(1) == 40 && MaxHealth(1) == 40, "on: Farli keeps her health and her maximum");
    Check(g_reactions == 1, "on: the routine still ran, so the hit's reactions did");
    Check(sk_infinite_ally_health_blocked() == before + 1 && sk_infinite_health_blocked() == drake_before,
          "on: the absorbed hit is counted for the companions only");
    Hit(1, 32000);
    Check(Health(1) == 40 && g_ally_deaths == 0, "on: lethal damage does not make her fall");
    Hit(1, 32767);
    Check(Health(1) == 40 && g_ally_deaths == 0, "on: the largest hit does not either");
    Hit(1, 40);
    Check(Health(1) == 40 && g_ally_deaths == 0, "on: damage equal to her health does not kill");
}

void TestEveryCompanionAndSlot() {
    Party();
    sk_infinite_ally_health_set(1);
    for (int id = 8; id <= 14; ++id) {
        for (int slot = 1; slot < SK_PARTY_SLOTS; ++slot) {
            Join(slot, id, 25);
            Hit(slot, 500);
            Check(Health(slot) == 25 && MaxHealth(slot) == 25, "any companion in any companion slot is protected");
        }
    }
    Check(g_ally_deaths == 0, "no companion fell");
}

void TestAlliesDoNotProtectDrakeOrOthers() {
    Party();
    sk_infinite_ally_health_set(1);
    Hit(0, 10);
    Check(Health(0) == 50, "Drake is not protected by the ally cheat");
    Hit(0, 100);
    Check(Health(0) == 0 && g_deaths == 1, "and he can die");
    Party();
    sk_infinite_ally_health_set(1);
    Hit(2, 10); // an empty slot: the routine's business
    Hit(7, 10); // out of range
    Check(Health(1) == 40 && Health(0) == 60, "a hit on an empty or foreign slot protects and touches nobody");
}

void TestCheatsAreIndependent() {
    Party();
    sk_infinite_health_set(1);
    Hit(0, 20);
    Hit(1, 20);
    Check(Health(0) == 60 && Health(1) == 20, "Infinite Health only: Drake is protected, Farli is not");
    Party();
    sk_infinite_ally_health_set(1);
    Hit(0, 20);
    Hit(1, 20);
    Check(Health(0) == 40 && Health(1) == 40, "Infinite Ally Health only: Farli is protected, Drake is not");
    Party();
    sk_infinite_health_set(1);
    sk_infinite_ally_health_set(1);
    const unsigned drake = sk_infinite_health_blocked();
    const unsigned allies = sk_infinite_ally_health_blocked();
    Hit(0, 20);
    Hit(1, 20);
    Check(Health(0) == 60 && Health(1) == 40, "both: everybody is protected");
    Check(sk_infinite_health_blocked() == drake + 1 && sk_infinite_ally_health_blocked() == allies + 1, "each counts its own hits");
    sk_infinite_health_set(0);
    Hit(0, 20);
    Hit(1, 20);
    Check(Health(0) == 40 && Health(1) == 40, "switching Infinite Health off leaves the ally cheat on");
    sk_infinite_ally_health_set(0);
    Hit(1, 20);
    Check(Health(1) == 20, "both off: the game's damage");
}

void TestSwitchingAlliesLive() {
    Party();
    Hit(1, 10);
    Check(Health(1) == 30, "off: damage");
    sk_infinite_ally_health_set(1);
    Hit(1, 10);
    Check(Health(1) == 30, "switched on in play: the next hit is absorbed");
    sk_infinite_ally_health_set(0);
    Hit(1, 10);
    Check(Health(1) == 20, "switched off: the next hit is the game's again, with no residue");
}

void TestDeadCompanionsAndThePartyChanging() {
    Party();
    sk_infinite_ally_health_set(1);
    Health(1) = 0; // fell before the cheat
    const unsigned blocked = sk_infinite_ally_health_blocked();
    Hit(1, 5);
    Check(Health(1) == 0 && sk_infinite_ally_health_blocked() == blocked, "a companion already at 0 is not revived or touched");
    Join(2, 9, 30); // Karzak joins
    Hit(2, 12);
    Check(Health(2) == 30, "a companion who joins is protected at once");
    Word(Record(2)) = -1; // and leaves
    Hit(2, 12);
    Check(Health(2) == 18, "a companion who left is nobody: the game's damage applies");
    Join(1, 10, 22); // another takes Farli's slot
    Hit(1, 12);
    Check(Health(1) == 22, "the record in the slot decides, not the slot's earlier occupant");
    Hit(1, -10);
    Check(Health(1) == 32, "a heal is the game's");
}

void TestScriptedDeathsAreNotUndone() {
    Party();
    sk_infinite_ally_health_set(1);
    Hit(1, 10);
    Health(1) = 0; // a story event takes her health without a hit: it never goes through the damage routine
    Hit(1, 10);
    Check(Health(1) == 0, "a scripted death stays, and later hits do not bring her back");
    Word(Record(1)) = -1; // a story event removes her from the party
    Hit(1, 10);
    Check(Word(Record(1)) == -1, "a scripted removal stays");
    Join(1, 8, 40); // and the story brings her back
    Hit(1, 10);
    Check(Health(1) == 40, "a companion who rejoins is protected again");
}

void TestNoResidueForAllies() {
    Party();
    sk_infinite_ally_health_set(1);
    std::vector<uint8_t> before(g_guest.begin() + kRecord, g_guest.begin() + kRecord + SK_PARTY_RECORD_SIZE * SK_PARTY_SLOTS);
    Hit(1, 0);
    Check(std::memcmp(before.data(), &g_guest[kRecord], before.size()) == 0 && g_reactions == 0, "a zero hit changes nothing");
    g_item_cancels = true;
    before.assign(g_guest.begin() + kRecord, g_guest.begin() + kRecord + SK_PARTY_RECORD_SIZE * SK_PARTY_SLOTS);
    Hit(1, 9);
    Check(std::memcmp(before.data(), &g_guest[kRecord], before.size()) == 0, "a hit the armor cancels leaves every byte as it was");
    g_item_cancels = false;
    Hit(1, 9);
    Check(std::memcmp(before.data(), &g_guest[kRecord], before.size()) == 0, "an absorbed hit leaves every byte as it was");
}

void TestAllyCheatStaysOutOfTheSave() {
    Party();
    sk_infinite_ally_health_set(1);
    Hit(1, 25);
    std::vector<uint8_t> save(g_guest.begin() + kRecord, g_guest.begin() + kRecord + SK_PARTY_RECORD_SIZE * SK_PARTY_SLOTS);
    Check(Health(1) == 40, "the saved health is the real one");
    sk_infinite_ally_health_set(0);
    std::memcpy(&g_guest[kRecord], save.data(), save.size());
    Hit(1, 25);
    Check(Health(1) == 15, "after a load with the cheat off the damage is the game's");
}

} // namespace

int main() {
    TestAllyPredicate();
    TestAllyHealthOffAndOn();
    TestEveryCompanionAndSlot();
    TestAlliesDoNotProtectDrakeOrOthers();
    TestCheatsAreIndependent();
    TestSwitchingAlliesLive();
    TestDeadCompanionsAndThePartyChanging();
    TestScriptedDeathsAreNotUndone();
    TestNoResidueForAllies();
    TestAllyCheatStaysOutOfTheSave();
    TestPredicate();
    TestDamageOffAndOn();
    TestOnlyDrakeIsProtected();
    TestSwitchingLive();
    TestNoResidueAndTheArmorThatCancelsAHit();
    TestHealingAndDeadCharactersPassThrough();
    TestSaveAndLoadKeepTheCheatOutOfTheSave();
    if (g_failures == 0) std::printf("infinite health tests passed\n");
    return g_failures == 0 ? 0 : 1;
}
