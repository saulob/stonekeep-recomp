// Drake's melee swing end to end: the lifted routines the game runs (0x415607, 0x41554E, 0x4156C2, 0x4359B0 and what
// they call, copied unchanged from the generated recompilation by tools/extract_lifted.py) with the real host overrides
// (damage_multiplier.c). Only the leaves a swing reaches (sound, reaction, experience, the creature hook, the party
// stat lookup and the random generator) are stand-ins, and they check the registers and stack they are called with.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

extern "C" {
#include "recomp_types.h"
#include "runtime/damage_multiplier.h"
#include "runtime/enemy_health.h"
#include "runtime/infinite_health.h"

uint32_t g_eax, g_ebx, g_ecx, g_edx, g_esp, g_esi, g_edi, g_ebp, g_cur_func, g_es_base, g_cs_base;
ptrdiff_t g_mem_base;
uint32_t g_icall_trace[ICALL_TRACE_SIZE], g_icall_from[ICALL_TRACE_SIZE], g_icall_trace_idx, g_icall_count;

void sub_00415607(void);
void sub_00415509(void);
void sub_00415545(void);
void sub_0041554A(void);
void sub_004155C9(void);
}

namespace {

std::vector<uint8_t> g_guest(0x800000);

constexpr uint32_t kStackTop = 0x700000, kSeed = 0x4F8EBC, kStatTerm = 0x4E47E2, kParty = SK_PARTY_RECORDS_VA;
constexpr int kSharga = 8, kDrakeSlot = 0, kMonster = 5, kOther = 9, kCarrier = 12;

int g_failures;

void Check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

int16_t& Word(uint32_t va) { return *reinterpret_cast<int16_t*>(&g_guest[va]); }
uint32_t& Dword(uint32_t va) { return *reinterpret_cast<uint32_t*>(&g_guest[va]); }
uint32_t Actor(int i) { return EH_ACTORS_VA + static_cast<uint32_t>(i) * EH_ACTOR_SIZE; }
uint32_t ItemRecord(int i) { return SK_ITEM_TYPES_VA + static_cast<uint32_t>(i) * SK_ITEM_TYPE_SIZE; }
uint32_t HandPointer(int slot, int hand) {
    return kParty + static_cast<uint32_t>(slot) * SK_PARTY_RECORD_SIZE + SK_PARTY_HAND_POINTERS + static_cast<uint32_t>(hand) * 4;
}
int16_t& Pending(int i) { return Word(Actor(i) + EH_ACTOR_PENDING); }
int16_t& Health(int i) { return Word(Actor(i) + EH_ACTOR_HEALTH); }

struct Leaves {
    int xp_calls, xp_bad, sounds, reactions, hooks, rolls;
    uint32_t xp_eax, xp_edx;
} g_leaves;

void Return(uint32_t pop = 0) {
    Check(Dword(g_esp) == RECOMP_RETADDR, "a leaf is called with the dummy return address on top of the stack");
    g_esp += 4 + pop;
}

extern "C" {
void sub_0046AEB6(void) {
    ++g_leaves.hooks;
    Return();
}

void sub_00415C52(void) {
    ++g_leaves.xp_calls;
    g_leaves.xp_eax = g_eax;
    g_leaves.xp_edx = g_edx;
    const uint32_t slot = (g_eax - kParty) / SK_PARTY_RECORD_SIZE;
    if (g_eax < kParty || (g_eax - kParty) % SK_PARTY_RECORD_SIZE || slot >= SK_PARTY_SLOTS || g_edx > 1) ++g_leaves.xp_bad;
    Return();
}

void sub_00484B41(void) {
    ++g_leaves.sounds;
    Return();
}

void sub_00468510(void) {
    ++g_leaves.reactions;
    Return();
}

void sub_0045ABCC(void) {
    Word(g_ebx) = 0;
    Return();
}

void sub_004A70B6(void) {
    ++g_leaves.rolls;
    const uint32_t edx = g_edx;
    const uint32_t seed = Dword(kSeed) * 0x41C64E6Du + 0x3039u;
    Dword(kSeed) = seed;
    g_eax = (seed >> 16) & 0x7FFF;
    g_edx = edx;
    Return();
}

recomp_func_t recomp_lookup_manual(uint32_t) { return nullptr; }
recomp_func_t recomp_lookup_import(uint32_t) { return nullptr; }
recomp_func_t recomp_lookup(uint32_t va) {
    switch (va) {
    case 0x415509: return sub_00415509;
    case 0x415545: return sub_00415545;
    case 0x41554A: return sub_0041554A;
    case 0x4155C9: return sub_004155C9;
    default: return nullptr;
    }
}
uint8_t* dos32_mem(uint32_t va) { return g_guest.data() + va; }
}

void World() {
    std::memset(g_guest.data(), 0, g_guest.size());
    g_mem_base = reinterpret_cast<ptrdiff_t>(g_guest.data());
    for (int slot = 0; slot < SK_PARTY_SLOTS; ++slot) Word(kParty + static_cast<uint32_t>(slot) * SK_PARTY_RECORD_SIZE) = -1;
    Word(kParty) = SK_DRAKE_ID;
    Word(kParty + SK_PARTY_RECORD_SIZE) = 3;
    for (int slot = 0; slot < SK_PARTY_SLOTS; ++slot)
        for (int hand = 0; hand < SK_HANDS; ++hand) Dword(HandPointer(slot, hand)) = SK_FIST_RECORD_VA;
    struct Item { int index, id, sound; int pct[3]; };
    for (const Item& item : {Item{0, SK_FIST_ID, 1, {100, 0, 0}}, Item{22, SK_STARTER_WEAPON_ID, 2, {0, 0, 100}}, Item{5, 30, 1, {0, 100, 0}}}) {
        const uint32_t record = ItemRecord(item.index);
        Word(record) = static_cast<int16_t>(item.id);
        Word(record + 4) = 4;
        Word(record + 6) = 1;
        Word(record + 8) = 1;
        Word(record + 0x18) = static_cast<int16_t>(item.sound);
        for (int i = 0; i < 3; ++i) Word(record + SK_ITEM_PERCENT + 2 * static_cast<uint32_t>(i)) = static_cast<int16_t>(item.pct[i]);
    }
    Word(ItemRecord(23)) = -1;
    Word(kStatTerm) = 1;
    std::memcpy(&g_guest[EH_TYPES_VA + kSharga * EH_TYPE_SIZE + EH_TYPE_NAME], "SHARGA", 7);
    static const int16_t kArmor[3] = {5, 6, 2};
    for (int i = 0; i < 3; ++i) Word(EH_CLASSES_VA + 29 * EH_CLASS_SIZE + SK_ARMOR_OFFSET + 2 * static_cast<uint32_t>(i)) = kArmor[i];
    for (int creature : {kMonster, kOther, kCarrier}) {
        Word(Actor(creature) + EH_ACTOR_TYPE) = kSharga;
        Word(Actor(creature) + EH_ACTOR_CLASS) = 29;
        Word(Actor(creature) + EH_ACTOR_STATE) = -1;
        Word(Actor(creature) + 0x36) = 0;
        Health(creature) = 40;
    }
    Word(Actor(kCarrier) + 0x36) = 1234;
    Dword(kSeed) = 1;
    g_leaves = {};
    sk_combat_reset();
    sk_damage_multiplier_set(1);
    sk_unarmed_damage_set(0);
}

struct Swing {
    int returned;
    uint32_t esp, esi, edi, ebp;
};

// RECOMP_CALL(sub_00415607) from a caller that keeps its own values in esi, edi and ebp.
Swing Call(int slot, int hand, int monster) {
    uint32_t sp = kStackTop;
    sp -= 4, Dword(sp) = 0;
    sp -= 4, Dword(sp) = 0;
    sp -= 4, Dword(sp) = RECOMP_RETADDR;
    g_esp = sp;
    g_eax = static_cast<uint32_t>(slot), g_edx = static_cast<uint32_t>(hand), g_ebx = static_cast<uint32_t>(monster), g_ecx = 0;
    g_esi = 0x11111111, g_edi = 0x22222222, g_ebp = 0x33333333;
    sub_00415607();
    return {static_cast<int16_t>(g_eax), g_esp, g_esi, g_edi, g_ebp};
}

void ExpectCallerIntact(const Swing& s, const char* what) {
    char text[200];
    std::snprintf(text, sizeof text, "%s: the caller's stack pointer is back where the call left it", what);
    Check(s.esp == kStackTop, text);
    std::snprintf(text, sizeof text, "%s: esi, edi and ebp are the caller's", what);
    Check(s.esi == 0x11111111 && s.edi == 0x22222222 && s.ebp == 0x33333333, text);
    std::snprintf(text, sizeof text, "%s: the experience routine got the party record and the hand", what);
    Check(g_leaves.xp_bad == 0, text);
}

int Power(uint32_t seed) {
    const uint32_t next = seed * 0x41C64E6Du + 0x3039u;
    return 1 + static_cast<int>(((next >> 16) & 0x7FFF) % 100) * 3 / 100 + 1;
}

void Tick(int monster) {
    Health(monster) = static_cast<int16_t>(Health(monster) - Pending(monster));
    Pending(monster) = 0;
    if (Health(monster) <= 0) Word(Actor(monster) + EH_ACTOR_STATE) = -0x30;
}

void TestOff() {
    World();
    const Swing s = Call(kDrakeSlot, 0, kMonster);
    ExpectCallerIntact(s, "Off");
    Check(s.returned == 0 && Pending(kMonster) == 0 && g_leaves.xp_calls == 0, "Off: the armored creature takes nothing and no experience is given");
    Check(g_leaves.sounds == 1 && Dword(kSeed) == 1u * 0x41C64E6Du + 0x3039u && g_leaves.rolls == 1, "Off: one sound, one roll");
    Check(sk_combat_stats().punches == 0, "Off: no punch counted");
}

void TestOnReturnsToTheCaller() {
    for (int hand : {0, 1})
        for (uint32_t seed = 0; seed < 40; ++seed) {
            World();
            sk_unarmed_damage_set(1);
            Dword(kSeed) = seed * 7919;
            const int power = Power(seed * 7919);
            const int armored = power - 2 > 0 ? power - 2 : 0;
            const int expected = armored > 0 ? armored : 1;
            const Swing s = Call(kDrakeSlot, hand, kMonster);
            ExpectCallerIntact(s, "On");
            Check(s.returned == armored && Pending(kMonster) == expected, "On: the game's own sum comes back, the queue holds at least 1");
            Check(g_leaves.xp_calls == (armored ? 1 : 0), "On: experience is given exactly when the game's sum is not 0");
            Check(g_leaves.xp_calls == 0 || (g_leaves.xp_eax == kParty && g_leaves.xp_edx == static_cast<uint32_t>(hand)),
                  "On: experience is asked for Drake's record and the punching hand");
            Check(g_leaves.rolls == 1 && g_leaves.sounds == 1 && g_leaves.hooks == 1, "On: one roll, one sound, one creature hook, as the game does");
            Check(Dword(HandPointer(kDrakeSlot, hand)) == SK_FIST_RECORD_VA, "On: the hand holds the fist again");
            Check(sk_combat_stats().punches == 1, "On: the punch is counted");
        }
}

void TestMemoryWrites() {
    World();
    sk_unarmed_damage_set(1);
    Dword(kSeed) = 99;
    const std::vector<uint8_t> before = g_guest;
    Call(kDrakeSlot, 0, kMonster);
    for (size_t i = 0; i < g_guest.size(); ++i) {
        if (g_guest[i] == before[i]) continue;
        // 0x4359B0 copies the creature's state, type, facing and stance into +0x5A..+0x61 before it adds to the pending word.
        const bool pending = i >= Actor(kMonster) + 0x5A && i < Actor(kMonster) + EH_ACTOR_PENDING + 2;
        const bool seed = i >= kSeed && i < kSeed + 4;
        const bool stack = i >= kStackTop - 0x200 && i < kStackTop;
        if (!pending && !seed && !stack) {
            std::fprintf(stderr, "FAIL: a punch wrote guest byte 0x%zX\n", i);
            ++g_failures;
            return;
        }
    }
}

void TestMultiplier() {
    for (int factor : {1, 2, 4, 6, 10, 100}) {
        World();
        sk_unarmed_damage_set(1);
        sk_damage_multiplier_set(factor);
        Dword(kSeed) = 5;
        const int power = Power(5);
        const int expected = (power - 2 > 0 ? power - 2 : 1) * factor;
        const Swing s = Call(kDrakeSlot, 1, kMonster);
        ExpectCallerIntact(s, "multiplier");
        Check(Pending(kMonster) == expected, "the multiplier scales the punch once");
        Check(s.returned == (power - 2 > 0 ? power - 2 : 0), "the multiplier does not change what the swing returns");
    }
}

void TestKillsThroughTheTick() {
    for (int factor : {1, 100}) {
        World();
        sk_unarmed_damage_set(1);
        sk_damage_multiplier_set(factor);
        int punches = 0;
        while (Health(kCarrier) > 0 && punches < 200) {
            const Swing s = Call(kDrakeSlot, punches & 1, kCarrier);
            ExpectCallerIntact(s, "kill");
            Tick(kCarrier);
            sk_combat_poll();
            ++punches;
        }
        Check(Health(kCarrier) <= 0 && Word(Actor(kCarrier) + EH_ACTOR_STATE) == -0x30, "punches alone kill an armored creature the game's way");
        Check(factor == 1 ? punches > 10 && punches <= 40 : punches == 1, "1x needs many punches, 100x one");
        Check(Word(Actor(kCarrier) + 0x36) == 1234, "the item the creature carries is untouched, for the game's own drop");
        Check(sk_combat_stats().applied == static_cast<unsigned>(punches), "every punch was reported as applied by the game");
    }
}

void TestSeveralCreatures() {
    World();
    sk_unarmed_damage_set(1);
    sk_damage_multiplier_set(10);
    for (int round = 0; round < 6; ++round)
        for (int creature : {kMonster, kOther, kCarrier}) {
            const Swing s = Call(kDrakeSlot, round & 1, creature);
            ExpectCallerIntact(s, "several creatures");
        }
    Check(Pending(kMonster) > 0 && Pending(kOther) > 0 && Pending(kCarrier) > 0, "each creature is hit");
    Tick(kMonster);
    Tick(kOther);
    Tick(kCarrier);
    sk_combat_poll();
    Check(sk_combat_stats().applied == 3 && sk_combat_stats().punches == 18, "three creatures hit several times each are reported once each");
}

void TestOtherAttackers() {
    World();
    sk_unarmed_damage_set(1);
    const Swing companion = Call(1, 0, kMonster);
    ExpectCallerIntact(companion, "companion");
    Check(sk_combat_stats().punches == 0 && Pending(kMonster) == 0, "a companion's punch is the game's");
    Word(Actor(kMonster) + EH_ACTOR_TYPE) = 19;
    const Swing npc = Call(kDrakeSlot, 0, kMonster);
    ExpectCallerIntact(npc, "protected creature");
    Check(sk_combat_stats().punches == 0 && Pending(kMonster) == 0, "a protected creature takes the game's punch");
    Word(Actor(kMonster) + EH_ACTOR_TYPE) = kSharga;
    Dword(HandPointer(kDrakeSlot, 0)) = ItemRecord(5);
    const Swing armed = Call(kDrakeSlot, 0, kMonster);
    ExpectCallerIntact(armed, "weapon");
    Check(sk_combat_stats().punches == 0, "a weapon in the hand is the game's swing");
}

} // namespace

int main() {
    TestOff();
    TestOnReturnsToTheCaller();
    TestMemoryWrites();
    TestMultiplier();
    TestKillsThroughTheTick();
    TestSeveralCreatures();
    TestOtherAttackers();
    if (g_failures) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    std::puts("melee flow: all checks passed");
    return 0;
}
