// Damage Multiplier against stand-ins for the game's routines: 0x4156C2 (armor, then 0x4359B0 queues the damage on the
// creature) called from Drake's melee, from a projectile or effect he owns, from a companion, from an enemy or a trap.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
#include "recomp_types.h"
#include "runtime/damage_multiplier.h"
#include "runtime/enemy_health.h"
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

int16_t& Word(uint32_t va) { return *reinterpret_cast<int16_t*>(&g_guest[va]); }
uint32_t& Dword(uint32_t va) { return *reinterpret_cast<uint32_t*>(&g_guest[va]); }
uint32_t Actor(int i) { return EH_ACTORS_VA + static_cast<uint32_t>(i) * EH_ACTOR_SIZE; }
int16_t& Pending(int i) { return Word(Actor(i) + EH_ACTOR_PENDING); }
int16_t& Health(int i) { return Word(Actor(i) + EH_ACTOR_HEALTH); }
uint32_t Record(int i) { return SK_PROJECTILES_VA + static_cast<uint32_t>(i) * SK_PROJECTILE_SIZE; }

uint32_t HandPointer(int slot, int hand) {
    return SK_PARTY_RECORDS_VA + static_cast<uint32_t>(slot) * SK_PARTY_RECORD_SIZE + SK_PARTY_HAND_POINTERS + static_cast<uint32_t>(hand) * 4;
}
constexpr int kFistIndex = 0, kWeaponIndex = 5, kHeldIndex = 9, kStarterIndex = 22;
int16_t& ItemType(int index) { return Word(SK_ITEM_TYPES_VA + static_cast<uint32_t>(index) * SK_ITEM_TYPE_SIZE); }
uint32_t ItemRecord(int index) { return SK_ITEM_TYPES_VA + static_cast<uint32_t>(index) * SK_ITEM_TYPE_SIZE; }

constexpr int kSharga = 8, kNpc = 19, kDrake = 22, kKing = 30, kAnt = 2;
constexpr int kMonster = 5;

int g_ticks;      // what 0x4359B0's reaction would do: once for each damage that is not zero
int g_armor;      // taken off each component by 0x4156C2
int g_target;     // the creature the stand-in swings at
int g_comp;       // the weapon's component
uint32_t g_edx_seen;

void World() {
    std::memset(g_guest.data(), 0, g_guest.size());
    for (int slot = 0; slot < SK_PARTY_SLOTS; ++slot) Word(SK_PARTY_RECORDS_VA + static_cast<uint32_t>(slot) * SK_PARTY_RECORD_SIZE) = -1;
    Word(SK_PARTY_RECORDS_VA) = SK_DRAKE_ID;
    Word(SK_PARTY_RECORDS_VA + SK_PARTY_RECORD_SIZE) = 3;
    std::memcpy(&g_guest[EH_TYPES_VA + kSharga * EH_TYPE_SIZE], "SHARGA", 7);
    Word(Actor(kMonster) + EH_ACTOR_TYPE) = kSharga;
    Health(kMonster) = 40;
    Word(Actor(kMonster) + EH_ACTOR_STATE) = -1;
    for (int slot = 0; slot < SK_PARTY_SLOTS; ++slot)
        for (int hand = 0; hand < SK_HANDS; ++hand) Dword(HandPointer(slot, hand)) = SK_FIST_RECORD_VA;
    ItemType(kFistIndex) = SK_FIST_ID;
    ItemType(kWeaponIndex) = 30;
    ItemType(kHeldIndex) = 38;
    ItemType(kStarterIndex) = SK_STARTER_WEAPON_ID;
    ItemType(kStarterIndex + 1) = -1;
    for (int i = 0; i < 3; ++i) {
        Word(ItemRecord(kFistIndex) + SK_ITEM_PERCENT + 2 * i) = static_cast<int16_t>(i == 0 ? 100 : 0);
        Word(ItemRecord(kStarterIndex) + SK_ITEM_PERCENT + 2 * i) = static_cast<int16_t>(i == 2 ? 100 : 0);
    }
    g_esp = 0x700000;
    g_ticks = 0;
    g_armor = 0;
    g_target = kMonster;
    g_comp = 10;
    sk_damage_multiplier_set(1);
    sk_combat_reset();
}

// 0x4359B0: the creature's pending word grows by the damage, in 16 bits.
void Queue() {
    const int monster = static_cast<int16_t>(g_eax);
    const int16_t damage = static_cast<int16_t>(g_edx);
    g_edx_seen = g_edx;
    if (damage == 0) return;
    Pending(monster) = static_cast<int16_t>(Pending(monster) + damage);
    ++g_ticks;
}

// 0x4156C2: armor off the component, then the sum is queued with 0x4359B0; the original sum comes back.
int Strike(int monster, int comp) {
    int sum = comp - g_armor;
    if (sum < 0) sum = 0;
    g_eax = static_cast<uint32_t>(monster);
    g_edx = static_cast<uint32_t>(sum);
    sk_monster_damage(Queue);
    return sum;
}

int g_returned;
void Melee() { g_returned = Strike(g_target, g_comp); }

void MeleeBy(int slot) {
    g_eax = static_cast<uint32_t>(slot);
    sk_party_melee(Melee);
}

void ProjectileOwnedBy(int kind, int slot) {
    Word(Record(2) + SK_PROJECTILE_OWNER_KIND) = static_cast<int16_t>(kind);
    Word(Record(2) + SK_PROJECTILE_OWNER_SLOT) = static_cast<int16_t>(slot);
    g_eax = Record(2);
    sk_projectile_hit(Melee);
}

void EffectOwnedBy(int kind, int slot) {
    Word(Record(7) + SK_PROJECTILE_OWNER_KIND) = static_cast<int16_t>(kind);
    Word(Record(7) + SK_PROJECTILE_OWNER_SLOT) = static_cast<int16_t>(slot);
    Word(g_esp + 4) = 7;
    sk_effect_impact(Melee);
}

// The swing as 0x415607 makes it: 0x41554E fills three words, then 0x4156C2 is asked with them. The stand-ins model the
// game's roll (the seed, advanced once for each call) and give the fist (p, 0, 0) and the starting weapon (0, 0, p): the
// same power, in the component a Sharga's armor weakens most.
constexpr uint32_t kOut = 0x7F0000, kSeed = 0x4F8EBC, kSoundArg = 0x14;
int g_calls;         // 0x41554E calls
int g_sounds;        // 0x4156C2 calls that would play the hit sound
int g_sound_class;
bool g_immune;       // the type 0x2D answer: 0 before anything is queued

int ClassArmor(int index) { return Word(EH_CLASSES_VA + static_cast<uint32_t>(SK_ARMOR_OFFSET) + 2u * static_cast<uint32_t>(index)); }

void ComponentsLifted() {
    const int slot = static_cast<int16_t>(g_eax), hand = static_cast<int16_t>(g_edx);
    const uint32_t out[3] = {g_ebx, g_ecx, Dword(g_esp + 4)};
    const int id = Word(Dword(HandPointer(slot, hand)));
    const int seed = static_cast<int>(Dword(kSeed));
    const int p = 1 + seed % 4;
    Dword(kSeed) = static_cast<uint32_t>(seed + 7);
    int c[3] = {0, 0, 0};
    if (id == SK_FIST_ID) c[0] = p;
    else if (id == SK_STARTER_WEAPON_ID) c[2] = p;
    else if (id == 30) c[1] = 6;
    for (int i = 0; i < 3; ++i) Word(out[i]) = static_cast<int16_t>(c[i]);
    ++g_calls;
}

void StrikeLifted() {
    const int monster = static_cast<int16_t>(g_eax);
    const uint32_t esp = g_esp;
    int sum = 0;
    for (int i = 0; i < 3; ++i) {
        const int c = static_cast<int16_t>(Word(esp + 4 + 4 * i)) - ClassArmor(i == 0 ? 1 : i == 1 ? 0 : 2);
        sum += c > 0 ? c : 0;
    }
    if (static_cast<int32_t>(Dword(esp + kSoundArg)) != -1) {
        ++g_sounds;
        g_sound_class = static_cast<int>(Dword(esp + kSoundArg));
    }
    if (g_immune) {
        g_eax = 0;
        return;
    }
    g_eax = static_cast<uint32_t>(monster);
    g_edx = static_cast<uint32_t>(sum);
    sk_monster_damage(Queue);
    g_eax = static_cast<uint32_t>(sum);
}

void SwingBody() {
    const int slot = static_cast<int16_t>(g_eax), hand = static_cast<int16_t>(g_edx), monster = static_cast<int16_t>(g_ebx);
    const uint32_t esp = g_esp;
    g_eax = static_cast<uint32_t>(slot), g_edx = static_cast<uint32_t>(hand), g_ebx = kOut, g_ecx = kOut + 2;
    Dword(esp + 4) = kOut + 4;
    sk_melee_components(ComponentsLifted);
    for (int i = 0; i < 3; ++i) Dword(esp + 4 + 4 * i) = static_cast<uint32_t>(static_cast<int32_t>(Word(kOut + 2 * i)));
    Dword(esp + 4 * 4) = 1;
    Dword(esp + kSoundArg) = 1;
    g_eax = static_cast<uint32_t>(monster), g_edx = static_cast<uint32_t>(hand);
    sk_monster_strike(StrikeLifted);
    g_returned = static_cast<int16_t>(g_eax);
}

void Punch(int slot, int hand, int monster = kMonster) {
    g_eax = static_cast<uint32_t>(slot), g_edx = static_cast<uint32_t>(hand), g_ebx = static_cast<uint32_t>(monster);
    sk_party_melee(SwingBody);
}

void Reset(int armor_fist, int armor_third, int seed = 0) {
    World();
    g_calls = g_sounds = g_sound_class = 0;
    for (int i = 0; i < 3; ++i) Word(EH_CLASSES_VA + static_cast<uint32_t>(SK_ARMOR_OFFSET) + 2u * static_cast<uint32_t>(i)) = static_cast<int16_t>(i == 2 ? armor_third : armor_fist);
    g_immune = false;
    g_returned = -1;
    Dword(kSeed) = static_cast<uint32_t>(seed);
}

void TestParse() {
    Check(sk_damage_multiplier_parse("1") == 1 && sk_damage_multiplier_parse("2") == 2 && sk_damage_multiplier_parse("4") == 4 &&
              sk_damage_multiplier_parse("6") == 6 && sk_damage_multiplier_parse("10") == 10 && sk_damage_multiplier_parse("100") == 100,
          "the six keys parse");
    Check(sk_damage_multiplier_parse("3") == 1 && sk_damage_multiplier_parse("") == 1 && sk_damage_multiplier_parse(nullptr) == 1 &&
              sk_damage_multiplier_parse("10x") == 1 && sk_damage_multiplier_parse("-4") == 1 && sk_damage_multiplier_parse("1000") == 1,
          "anything else is 1x");
    sk_damage_multiplier_set(7);
    Check(sk_damage_multiplier() == 1, "an unknown factor is refused");
    sk_damage_multiplier_set(100);
    Check(sk_damage_multiplier() == 100, "100x is accepted");
}

void TestArithmetic() {
    Check(sk_damage_scaled(1, 5, 0) == 5, "1x is the damage");
    Check(sk_damage_scaled(10, 5, 0) == 50, "10x of 5 is 50");
    Check(sk_damage_scaled(100, 0, 0) == 0 && sk_damage_scaled(100, -3, 0) == -3, "zero stays zero, a heal is never scaled");
    Check(sk_damage_scaled(100, 5000, 0) == SK_PENDING_MAX, "100x of 5000 stops at the word's limit");
    Check(sk_damage_scaled(100, 32767, 0) == 32767, "the largest damage is not changed");
    Check(sk_damage_scaled(100, 400, 32000) == 767, "damage already pending leaves less room");
    Check(sk_damage_scaled(100, 400, 32767) == 0, "no room left: nothing more is queued, the word never wraps");
    Check(sk_damage_scaled(1, 400, 32767) == 400, "1x is always the game's damage");
    Check(sk_damage_scaled(2, 10, -50) == 20, "a negative pending word does not widen the room");
    for (int f : {2, 4, 6, 10, 100})
        for (int d : {1, 2, 7, 99, 327, 328, 1000, 32767})
            for (int p : {0, 1, 1000, 32766}) {
                const int r = sk_damage_scaled(f, d, p);
                if (!(r >= 0 && p + r <= SK_PENDING_MAX && (r == d * f || p + r == SK_PENDING_MAX))) {
                    Check(false, "scaled damage is the product, or what fills the pending word, and never overflows it");
                    return;
                }
            }
}

void TestOneTimes() {
    World();
    MeleeBy(0);
    Check(Pending(kMonster) == 10 && g_returned == 10 && g_ticks == 1, "1x: the damage is the game's");
    Check(g_edx_seen == 10, "1x: the register is not touched");
    World();
    g_edx = 0xABCD0000u;
    g_armor = 100;
    MeleeBy(0);
    Check(Pending(kMonster) == 0, "armor that absorbs everything leaves nothing");
}

void TestFactors() {
    const struct { int factor; int expected; } cases[] = {{1, 10}, {2, 20}, {4, 40}, {6, 60}, {10, 100}, {100, 1000}};
    for (const auto& c : cases) {
        World();
        sk_damage_multiplier_set(c.factor);
        MeleeBy(0);
        Check(Pending(kMonster) == c.expected, "Drake's melee is multiplied once");
        Check(g_returned == 10, "the routine still returns the unscaled damage, so skills and experience stay the game's");
        Check(g_ticks == 1, "the creature is told once");
    }
}

void TestZeroAndBlocked() {
    World();
    sk_damage_multiplier_set(100);
    g_comp = 0;
    MeleeBy(0);
    Check(Pending(kMonster) == 0 && g_ticks == 0, "a hit of zero stays zero at 100x");
    World();
    sk_damage_multiplier_set(100);
    g_comp = 4;
    g_armor = 4;
    MeleeBy(0);
    Check(Pending(kMonster) == 0 && sk_combat_stats().no_damage == 1 && sk_combat_stats().hits == 0,
          "a hit armor absorbs is never made positive");
}

void TestLethalAndOverflow() {
    World();
    sk_damage_multiplier_set(10);
    g_comp = 5;
    MeleeBy(0);
    Check(Pending(kMonster) == 50 && Health(kMonster) == 40 && sk_combat_stats().lethal == 1,
          "a lethal hit is queued for the game's own tick; the health is not written");
    World();
    sk_damage_multiplier_set(100);
    g_comp = 5000;
    MeleeBy(0);
    Check(Pending(kMonster) == SK_PENDING_MAX && Pending(kMonster) > 0, "100x of 5000: the word is saturated, not negative");
    World();
    sk_damage_multiplier_set(100);
    g_comp = 400;
    for (int i = 0; i < 8; ++i) MeleeBy(0);
    Check(Pending(kMonster) == SK_PENDING_MAX, "many scaled hits before a tick fill the pending word and never wrap it negative");
}

void TestAttackers() {
    World();
    sk_damage_multiplier_set(10);
    MeleeBy(1);
    Check(Pending(kMonster) == 10, "a companion's melee is not multiplied");
    World();
    sk_damage_multiplier_set(10);
    g_eax = 0;
    Word(SK_PARTY_RECORDS_VA) = 3;
    MeleeBy(0);
    Check(Pending(kMonster) == 10, "slot 0 holding another character is not Drake");
    World();
    sk_damage_multiplier_set(10);
    g_eax = static_cast<uint32_t>(kMonster);
    g_edx = 10;
    sk_monster_damage(Queue);
    Check(Pending(kMonster) == 10, "a hit outside Drake's attacks (an enemy, a trap) is not multiplied");
    World();
    sk_damage_multiplier_set(10);
    ProjectileOwnedBy(SK_OWNER_PARTY, 0);
    Check(Pending(kMonster) == 100, "a projectile Drake owns is multiplied");
    World();
    sk_damage_multiplier_set(10);
    ProjectileOwnedBy(SK_OWNER_PARTY, 1);
    Check(Pending(kMonster) == 10, "a projectile a companion owns is not");
    World();
    sk_damage_multiplier_set(10);
    ProjectileOwnedBy(2, 0);
    Check(Pending(kMonster) == 10, "a projectile an enemy owns is not");
    World();
    sk_damage_multiplier_set(10);
    ProjectileOwnedBy(0, 0);
    Check(Pending(kMonster) == 10, "a projectile nobody owns (a trap) is not");
    World();
    sk_damage_multiplier_set(10);
    g_eax = SK_PROJECTILES_VA + 3;
    sk_projectile_hit(Melee);
    Check(Pending(kMonster) == 10, "an address that is no effect record is nobody's");
    World();
    sk_damage_multiplier_set(10);
    EffectOwnedBy(SK_OWNER_PARTY, 0);
    Check(Pending(kMonster) == 100, "an effect impact Drake owns is multiplied");
    World();
    sk_damage_multiplier_set(10);
    EffectOwnedBy(SK_OWNER_PARTY, 2);
    Check(Pending(kMonster) == 10, "an effect a companion owns is not");
    World();
    sk_damage_multiplier_set(10);
    Word(g_esp + 4) = -1;
    sk_effect_impact(Melee);
    Check(Pending(kMonster) == 10, "no effect record: nobody");
    World();
    sk_damage_multiplier_set(10);
    MeleeBy(0);
    g_eax = static_cast<uint32_t>(kMonster);
    g_edx = 10;
    sk_monster_damage(Queue);
    Check(Pending(kMonster) == 110, "after the attack the context is gone: the next outside hit is 10, not 100");
}

void TestProtected() {
    for (int type : {kNpc, kDrake, kKing, 17, 22, 45, 46, 47}) {
        World();
        sk_damage_multiplier_set(100);
        Word(Actor(kMonster) + EH_ACTOR_TYPE) = static_cast<int16_t>(type);
        MeleeBy(0);
        Check(Pending(kMonster) == 10, "NPCs, allies and bosses take the game's damage");
    }
    Check(sk_combat_stats().protected_hits == 1, "the protected hit is counted");
    World();
    sk_damage_multiplier_set(100);
    Word(Actor(kMonster) + EH_ACTOR_TYPE) = kAnt;
    MeleeBy(0);
    Check(Pending(kMonster) == 1000, "a hostile ant is multiplied");
    World();
    sk_damage_multiplier_set(100);
    Word(Actor(kMonster) + EH_ACTOR_STATE) = -0x30;
    MeleeBy(0);
    Check(Pending(kMonster) == 10, "a dying creature is left alone");
    World();
    sk_damage_multiplier_set(100);
    Health(kMonster) = 0;
    MeleeBy(0);
    Check(Pending(kMonster) == 10, "a dead creature is left alone");
    World();
    sk_damage_multiplier_set(100);
    g_target = EH_ACTOR_COUNT + 3;
    MeleeBy(0);
    Check(g_ticks == 1, "an index outside the table is the game's");
}

void TestToggleAtRuntime() {
    World();
    MeleeBy(0);
    sk_damage_multiplier_set(4);
    MeleeBy(0);
    sk_damage_multiplier_set(1);
    MeleeBy(0);
    Check(Pending(kMonster) == 10 + 40 + 10, "the factor changes between hits and applies at once");
}

std::string g_line;
int g_lines;
void Log(const char* line) {
    g_line = line;
    ++g_lines;
}

void TestStatsAndLog() {
    World();
    g_lines = 0;
    sk_combat_set_log(Log);
    sk_damage_multiplier_set(10);
    g_comp = 5;
    Health(kMonster) = 60;
    MeleeBy(0);
    Check(g_line == "combat: enemy 5, Sharga, damage 5 x10 = 50, HP 60 -> 10 queued", g_line.c_str());
    const sk_combat_stats_t s = sk_combat_stats();
    Check(s.attacks == 1 && s.hits == 1 && s.damage == 5 && s.extra == 45 && s.scaled == 1 && s.lethal == 0, "the summary counts the hit");
    sk_damage_multiplier_set(1);
    MeleeBy(0);
    Check(g_line == "combat: enemy 5, Sharga, damage 5, HP 10 -> 5 queued", g_line.c_str());
    for (int i = 0; i < 400; ++i) MeleeBy(0);
    Check(g_lines <= 120, "the log is bounded");
    sk_combat_set_log(nullptr);
    sk_combat_reset();
    Check(sk_combat_stats().attacks == 0, "the counters reset");
}

void TestNothingElseWritten() {
    World();
    sk_damage_multiplier_set(100);
    const std::vector<uint8_t> before = g_guest;
    MeleeBy(0);
    int changed = 0;
    for (size_t i = 0; i < g_guest.size(); ++i) changed += g_guest[i] != before[i];
    Check(changed == 2, "only the creature's pending word (two bytes) changes");
}

void TestUnarmedPure() {
    Check(sk_hand_is_fist(SK_FIST_RECORD_VA) && !sk_hand_is_fist(ItemRecord(kWeaponIndex)) && !sk_hand_is_fist(ItemRecord(kHeldIndex)) &&
              !sk_hand_is_fist(0),
          "only the fist record is an empty hand: a weapon or a held item with fist-like numbers is not");
    Check(sk_punch_damage(4, 0) == 1 && sk_punch_damage(4, 3) == 3 && sk_punch_damage(0, 0) == 0 && sk_punch_damage(4, -2) == 1,
          "a punch the weapon gives that armor absorbs is 1; one the weapon never gave stays 0");
    sk_unarmed_damage_set(1);
    Check(sk_unarmed_damage_enabled() == 1, "the cheat turns on");
    sk_unarmed_damage_set(0);
    Check(sk_unarmed_damage_enabled() == 0, "and off");
}

void TestUnarmedOff() {
    Reset(6, 2);
    Punch(0, 0);
    Check(Pending(kMonster) == 0 && g_ticks == 0, "Off: a punch armor absorbs deals nothing, as in the game");
    Check(g_calls == 1 && Dword(kSeed) == 7 && Dword(HandPointer(0, 0)) == SK_FIST_RECORD_VA, "Off: the game's calls, roll and hand are untouched");
    Check(sk_combat_stats().punches == 0 && sk_combat_stats().no_damage == 1, "Off: nothing is counted as a punch");
    Reset(0, 0, 2);
    Punch(0, 0);
    Check(Pending(kMonster) == 3 && g_returned == 3, "Off: an unarmored punch deals the fist's damage");
}

void TestUnarmedOn() {
    sk_unarmed_damage_set(1);
    Reset(6, 2, 2);   // roll 3: the fist's (3, 0, 0) is absorbed, the weapon's (0, 0, 3) leaves 1
    Punch(0, 0);
    Check(Pending(kMonster) == 1 && g_returned == 1, "On: the weapon's component passes the armor the fist's does not");
    Check(g_calls == 1 && Dword(kSeed) == 9, "On: the roll is drawn once, as in the game");
    Check(Dword(HandPointer(0, 0)) == SK_FIST_RECORD_VA && Dword(HandPointer(0, 1)) == SK_FIST_RECORD_VA, "On: the hand holds the fist again afterwards");
    Check(g_sounds == 1 && g_sound_class == 1, "On: the hit sound plays once, with the swing's own class");
    const sk_combat_stats_t s = sk_combat_stats();
    Check(s.punches == 1 && s.punches_benefited == 1 && s.punch_minimum == 0 && s.hits == 1 && s.damage == 1, "On: the punch is counted");
    Reset(0, 0, 2);
    Punch(0, 0);
    Check(Pending(kMonster) == 3 && sk_combat_stats().punches_benefited == 0, "On: without armor the punch is what the game deals, and benefits nothing");
    Reset(1, 1, 2);
    Punch(0, 0);
    Check(Pending(kMonster) == 2, "On: the original armor calculation is kept");
    Reset(6, 2, 3);   // roll 4: (0, 0, 4) - 2
    Punch(0, 0);
    Check(Pending(kMonster) == 2, "On: a stronger roll deals more");
    Reset(6, 2, 0);   // roll 1: (0, 0, 1) is absorbed
    Punch(0, 0);
    Check(Pending(kMonster) == 1 && sk_combat_stats().punch_minimum == 1 && g_returned == 0,
          "On: a punch armor reduces to nothing deals 1, and the routine still returns what the game computed");
    Reset(6, 2, 0);
    Punch(0, 1);
    Check(Pending(kMonster) == 1, "On: the second hand punches too");
    Reset(6, 2, 3);
    Punch(0, 0);
    Punch(0, 1);
    Check(Pending(kMonster) == 2 + 1, "On: both hands, each with its own roll");
}

void TestUnarmedHands() {
    sk_unarmed_damage_set(1);
    Reset(5, 5);
    Dword(HandPointer(0, 0)) = ItemRecord(kWeaponIndex);
    Punch(0, 0);
    Check(g_calls == 1 && Pending(kMonster) == 1 && sk_combat_stats().punches == 0,
          "an equipped weapon swings as in the game (6 - 5 = 1), no punch");
    Reset(5, 5);
    Dword(HandPointer(0, 0)) = ItemRecord(kWeaponIndex);
    Punch(0, 1);
    Check(Pending(kMonster) == 1 && sk_combat_stats().punches == 1, "the empty hand beside a weapon still punches (the minimum of 1)");
    Reset(5, 5);
    Dword(HandPointer(0, 1)) = ItemRecord(kHeldIndex);
    Punch(0, 1);
    Check(g_calls == 1 && sk_combat_stats().punches == 0, "a held item that is not a weapon is not an empty hand");
    Reset(5, 5);
    Dword(HandPointer(0, 0)) = ItemRecord(kWeaponIndex);
    Dword(HandPointer(0, 1)) = ItemRecord(kWeaponIndex);
    Punch(0, 0);
    Punch(0, 1);
    Check(sk_combat_stats().punches == 0 && Pending(kMonster) == 2, "two weapons: the cheat does nothing");
    Reset(0, 0);
    Punch(0, 2);
    Punch(0, -1);
    Check(g_calls == 2 && sk_combat_stats().punches == 0, "a hand that does not exist is the game's");
    Reset(0, 0);
    ItemType(kStarterIndex) = 0;
    Punch(0, 0);
    Check(g_calls == 1 && Pending(kMonster) == 1 && sk_combat_stats().punches == 0, "without the starting weapon in the table the game is untouched");
}

void TestUnarmedTargetsAndAttackers() {
    sk_unarmed_damage_set(1);
    for (int type : {kNpc, kDrake, kKing, 17, 46, 47}) {
        Reset(6, 0);
        Word(Actor(kMonster) + EH_ACTOR_TYPE) = static_cast<int16_t>(type);
        Punch(0, 0);
        Check(Pending(kMonster) == 0 && sk_combat_stats().punches == 0 && g_calls == 1, "NPCs, allies and bosses take the game's punch");
    }
    Reset(6, 0);
    Word(Actor(kMonster) + EH_ACTOR_STATE) = -0x30;
    Punch(0, 0);
    Check(Pending(kMonster) == 0 && g_calls == 1, "a dying creature is left alone");
    Reset(6, 0);
    Health(kMonster) = 0;
    Punch(0, 0);
    Check(Pending(kMonster) == 0 && g_calls == 1, "a dead creature is left alone");
    Reset(6, 0);
    Punch(0, 0, EH_ACTOR_COUNT + 2);
    Check(g_calls == 1 && sk_combat_stats().punches == 0, "an index outside the table is the game's");
    Reset(6, 0);
    Punch(1, 0);
    Check(Pending(kMonster) == 0 && g_calls == 1 && sk_combat_stats().punches == 0, "a companion's punch is the game's");
    Reset(6, 0);
    Word(SK_PARTY_RECORDS_VA) = 3;
    Punch(0, 0);
    Check(g_calls == 1 && sk_combat_stats().punches == 0, "slot 0 holding another character is not Drake");
    Reset(6, 0);
    g_eax = static_cast<uint32_t>(kMonster);
    g_edx = 3;
    sk_monster_damage(Queue);
    Check(Pending(kMonster) == 3, "an enemy's or a trap's hit is not touched");
    Reset(6, 0);
    g_immune = true;
    Punch(0, 0);
    Check(Pending(kMonster) == 0 && g_ticks == 0 && sk_combat_stats().punches == 0, "a scripted immunity (the routine's early exit) is kept");
    Reset(6, 6);
    Punch(0, 0);
    Check(Pending(kMonster) == 1, "after the swing the context is gone ...");
    g_eax = static_cast<uint32_t>(kMonster);
    g_edx = 0;
    sk_monster_damage(Queue);
    Check(Pending(kMonster) == 1 && sk_combat_stats().punches == 1, "... a hit of zero from outside is not raised to 1");
}

void TestUnarmedWithMultiplier() {
    sk_unarmed_damage_set(1);
    for (int f : {1, 2, 4, 6, 10, 100}) {
        Reset(6, 2, 3);   // (0, 0, 4) - 2 = 2
        sk_damage_multiplier_set(f);
        Punch(0, 0);
        Check(Pending(kMonster) == 2 * f, "the multiplier scales the weapon's damage once");
        Reset(9, 9);
        sk_damage_multiplier_set(f);
        Punch(0, 0);
        Check(Pending(kMonster) == f, "the multiplier scales the minimum of 1 once");
        Check(g_ticks == 1 && g_returned == 0, "the creature is told once");
    }
    Reset(6, 2, 3);
    sk_damage_multiplier_set(100);
    Health(kMonster) = 40;
    Pending(kMonster) = 32765;
    Punch(0, 0);
    Check(Pending(kMonster) == SK_PENDING_MAX && Pending(kMonster) > 0, "overflow: the pending word saturates and never goes negative");
    Reset(9, 9);
    sk_damage_multiplier_set(10);
    Health(kMonster) = 5;
    Punch(0, 0);
    Check(Pending(kMonster) == 10 && Health(kMonster) == 5 && sk_combat_stats().lethal == 1,
          "lethal: queued for the game's own tick; the health is never written");
    sk_damage_multiplier_set(1);
}

void TestUnarmedRuntimeToggle() {
    sk_unarmed_damage_set(0);
    Reset(6, 6);
    Punch(0, 0);
    sk_unarmed_damage_set(1);
    Punch(0, 0);
    sk_unarmed_damage_set(0);
    Punch(0, 0);
    Check(Pending(kMonster) == 0 + 1 + 0 && sk_combat_stats().punches == 1, "the cheat changes between punches and applies at once");
}

void TestUnarmedKillsAnArmoredCreature() {
    sk_unarmed_damage_set(1);
    Reset(6, 2);
    Health(kMonster) = 40;
    int punches = 0;
    while (Health(kMonster) - Pending(kMonster) > 0 && punches < 1000) {
        Punch(0, punches & 1);
        ++punches;
    }
    Check(punches > 10 && punches <= 40, "with the cheat on, an armored creature of 40 HP falls to punches alone");
    sk_unarmed_damage_set(0);
    Reset(6, 2);
    Health(kMonster) = 40;
    for (int i = 0; i < 200; ++i) Punch(0, i & 1);
    Check(Pending(kMonster) == 0, "with it off, the same punches leave the armored creature untouched");
}

void TestUnarmedStatsAndLog() {
    sk_unarmed_damage_set(1);
    Reset(6, 4, 0);
    g_lines = 0;
    sk_combat_set_log(Log);
    sk_damage_multiplier_set(10);
    Health(kMonster) = 60;
    Punch(0, 0);
    Check(g_line == "combat: enemy 5, Sharga, unarmed punch: original 0, cheat base 1, after armor 0, minimum applied, x10 = 10, HP 60 -> 50 queued",
          g_line.c_str());
    g_lines = 0;
    Reset(6, 2, 2);
    sk_damage_multiplier_set(1);
    Health(kMonster) = 60;
    Punch(0, 0);
    Check(g_line == "combat: enemy 5, Sharga, unarmed punch: original 0, cheat base 3, after armor 1, minimum no, x1 = 1, HP 60 -> 59 queued",
          g_line.c_str());
    const sk_combat_stats_t s = sk_combat_stats();
    Check(s.punches == 1 && s.punches_benefited == 1 && s.punch_minimum == 0, "the summary counts the punch");
    const int lines = g_lines;
    for (int i = 0; i < 400; ++i) Punch(0, 0);
    Check(g_lines <= 120 && g_lines > lines, "the log is bounded");
    sk_combat_set_log(nullptr);
    sk_combat_reset();
    sk_damage_multiplier_set(1);
    Check(sk_combat_stats().punches == 0, "the counters reset");
}

void TestUnarmedWritesLittle() {
    sk_unarmed_damage_set(1);
    Reset(0, 0);
    const std::vector<uint8_t> before = g_guest;
    Punch(0, 0);
    int changed = 0;
    for (size_t i = 0; i < g_guest.size(); ++i) {
        if (g_guest[i] == before[i]) continue;
        const uint32_t pending = Actor(kMonster) + EH_ACTOR_PENDING;
        const bool pending_word = i >= pending && i < pending + 2;
        const bool seed = i >= kSeed && i < kSeed + 4;
        const bool out = i >= kOut && i < kOut + 6;
        const bool stack = i >= g_esp && i < g_esp + 0x20;
        if (!pending_word && !seed && !out && !stack) ++changed;
    }
    Check(changed == 0, "a punch writes the creature's pending word, the roll, the swing's scratch words and the stack, nothing else");
    sk_unarmed_damage_set(0);
}

// The game's armor for the Sharga classes of the captures, read from the class table (0x4EDCC5 + class * 0x28 + 0x1A).
void TestPunchArmoredMatchesTheGame() {
    // Unicorn on the original 0x4156C2: a punch (p, 0, 0) is 0 for p 1..4; the weapon's (0, 0, p) leaves p - word 2.
    static const int kClass29[3] = {5, 6, 2}, kClass39[3] = {4, 5, 1}, kClass38[3] = {9, 12, 7};
    const struct { const int* armor; int third[4]; } kClasses[] = {{kClass29, {0, 0, 1, 2}}, {kClass39, {0, 1, 2, 3}}, {kClass38, {0, 0, 0, 0}}};
    for (const auto& c : kClasses)
        for (int p = 1; p <= 4; ++p) {
            const int fist[3] = {p, 0, 0}, weapon[3] = {0, 0, p};
            Check(sk_punch_armored(fist, kSharga, c.armor) == 0, "a punch of power 1 to 4 is absorbed by a Sharga's armor");
            Check(sk_punch_armored(weapon, kSharga, c.armor) == c.third[p - 1], "the weapon's component leaves what the game leaves");
        }
    const int strong[3] = {9, 0, 0}, mixed[3] = {6, 6, 6};
    Check(sk_punch_armored(strong, kSharga, kClass29) == 3, "component 1 loses armor word 1: class 29 leaves 3 of 9");
    Check(sk_punch_armored(mixed, kSharga, kClass29) == 0 + 1 + 4, "each component loses its own armor word");
    Check(sk_punch_armored(strong, SK_TYPE_IMMUNE, kClass29) == 0, "the immune type takes nothing");
}

// The creature's tick: the pending word comes off the health, and a creature at zero starts dying.
void Tick(int monster) {
    Health(monster) = static_cast<int16_t>(Health(monster) - Pending(monster));
    Pending(monster) = 0;
    if (Health(monster) <= 0) Word(Actor(monster) + EH_ACTOR_STATE) = -0x30;
}

void TestAppliedDamage() {
    sk_unarmed_damage_set(1);
    Reset(6, 2, 3);
    g_lines = 0;
    sk_combat_set_log(Log);
    Health(kMonster) = 25;
    Punch(0, 0);
    sk_combat_poll();
    Check(sk_combat_stats().applied == 0 && Health(kMonster) == 25, "queued is not applied: the creature's tick has not run");
    Tick(kMonster);
    sk_combat_poll();
    Check(sk_combat_stats().applied == 1 && sk_combat_stats().applied_damage == 2 && Health(kMonster) == 23, "applied is what the tick took off");
    Check(g_line == "combat: enemy 5, Sharga, applied by the game: HP 25 -> 23 (queued 2)", g_line.c_str());
    sk_combat_poll();
    Check(sk_combat_stats().applied == 1, "a hit is reported once");
    sk_combat_set_log(nullptr);
    sk_unarmed_damage_set(0);
}

void TestWhatBecameOfAHitCreature() {
    sk_unarmed_damage_set(1);
    sk_combat_set_log(Log);
    struct Case { int16_t type; int16_t health; const char* line; uint64_t damage; } cases[] = {
        {-1, 100, "record freed by the game", 14},
        {7, 100, "another creature", 14},
        {0, 30, "health went up", 0},
    };
    for (const Case& c : cases) {
        Reset(6, 2, 3);
        g_lines = 0;
        Health(kMonster) = 14;
        Punch(0, 0);
        Tick(kMonster);
        const int16_t own = Word(Actor(kMonster) + EH_ACTOR_TYPE);
        Word(Actor(kMonster) + EH_ACTOR_TYPE) = c.type ? c.type : own;
        Health(kMonster) = c.health;
        const uint64_t before = sk_combat_stats().applied_damage;
        sk_combat_poll();
        Check(sk_combat_stats().applied_damage - before == c.damage, c.line);
        Check(g_line.find(c.line) != std::string::npos, g_line.c_str());
    }
    sk_combat_set_log(nullptr);
    sk_unarmed_damage_set(0);
}

void TestPunchesKillWithTheGamesOwnTick() {
    sk_unarmed_damage_set(1);
    for (int f : {1, 100}) {
        Reset(6, 2);
        sk_damage_multiplier_set(f);
        Health(kMonster) = 40;
        int punches = 0;
        while (Health(kMonster) > 0 && punches < 200) {
            Punch(0, punches & 1);
            Tick(kMonster);
            sk_combat_poll();
            ++punches;
        }
        Check(Health(kMonster) <= 0 && Word(Actor(kMonster) + EH_ACTOR_STATE) == -0x30, "punches alone kill an armored creature, through the tick");
        Check(f == 1 ? punches > 10 && punches <= 40 : punches == 1, "100x kills a 40 HP creature with one punch");
        const sk_combat_stats_t st = sk_combat_stats();
        Check(st.applied == static_cast<unsigned>(punches) && st.lethal >= 1 && st.punches == static_cast<unsigned>(punches), "every punch was reported as applied");
        Punch(0, 0);
        Check(Pending(kMonster) == 0, "a dying creature takes no more punches");
    }
    sk_damage_multiplier_set(1);
    sk_unarmed_damage_set(0);
}

void TestSeveralCreatures() {
    sk_unarmed_damage_set(1);
    Reset(6, 2, 3);
    constexpr int kOther = 9;
    Word(Actor(kOther) + EH_ACTOR_TYPE) = kSharga;
    Health(kOther) = 60;
    sk_damage_multiplier_set(10);
    Punch(0, 0, kMonster);
    Punch(0, 1, kOther);
    Check(Pending(kMonster) == 20 && Pending(kOther) == 10, "each creature gets its own punch");
    const int first = Pending(kMonster), second = Pending(kOther);
    Tick(kMonster);
    Tick(kOther);
    sk_combat_poll();
    Check(Health(kMonster) == 40 - first && Health(kOther) == 60 - second && sk_combat_stats().applied == 2,
          "two creatures hit before a tick are both reported");
    sk_damage_multiplier_set(1);
    sk_unarmed_damage_set(0);
}

} // namespace

int main() {
    TestParse();
    TestArithmetic();
    TestOneTimes();
    TestFactors();
    TestZeroAndBlocked();
    TestLethalAndOverflow();
    TestAttackers();
    TestProtected();
    TestToggleAtRuntime();
    TestStatsAndLog();
    TestNothingElseWritten();
    TestUnarmedPure();
    TestUnarmedOff();
    TestUnarmedOn();
    TestUnarmedHands();
    TestUnarmedTargetsAndAttackers();
    TestUnarmedWithMultiplier();
    TestUnarmedRuntimeToggle();
    TestUnarmedKillsAnArmoredCreature();
    TestUnarmedStatsAndLog();
    TestUnarmedWritesLittle();
    TestPunchArmoredMatchesTheGame();
    TestAppliedDamage();
    TestWhatBecameOfAHitCreature();
    TestPunchesKillWithTheGamesOwnTick();
    TestSeveralCreatures();
    if (g_failures) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    std::puts("damage multiplier: all checks passed");
    return 0;
}
