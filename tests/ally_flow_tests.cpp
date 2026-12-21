// Infinite Health and Infinite Ally Health on the damage routine the game runs: 0x4367A0, copied unchanged from the generated
// recompilation by tools/extract_lifted.py, with the real override (infinite_health.c). Only the leaves the routine calls are
// stand-ins, and they check the registers and stack they are called with. The expectations are the rows of
// tests/ally_health_cases.txt, which tests/test_ally_health.py takes from the original executable under Unicorn: the health left,
// the leaves reached in order and every byte of guest memory the call changed.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

extern "C" {
#include "recomp_types.h"
#include "runtime/infinite_health.h"

uint32_t g_eax, g_ebx, g_ecx, g_edx, g_esp, g_esi, g_edi, g_ebp, g_cur_func, g_es_base, g_cs_base;
ptrdiff_t g_mem_base;
uint32_t g_icall_trace[ICALL_TRACE_SIZE], g_icall_from[ICALL_TRACE_SIZE], g_icall_trace_idx, g_icall_count;

void sub_004367A0(void);
}

#ifndef STONEKEEP_SOURCE_DIR
#error "STONEKEEP_SOURCE_DIR names the checkout"
#endif
#define ALLY_CASES_FILE STONEKEEP_SOURCE_DIR "/tests/ally_health_cases.txt"

namespace {

constexpr uint32_t kStackTop = 0x700000, kSpeech = 0x6386AC, kMaximum = 0x147, kFall = 0x479397, kItemCheck = 0x45B06F;
constexpr uint32_t kCompareLow = 0x400000, kCompareHigh = kStackTop - 0x1000;
constexpr uint32_t kSentinelEbx = 0xB1B1B1B1, kSentinelEsi = 0xE1E1E1E1, kSentinelEdi = 0xD1D1D1D1, kSentinelEbp = 0xB9B9B9B9;

std::vector<uint8_t> g_guest(0x800000);
int g_failures;
int g_checks;

void Check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++g_failures;
    }
}

int16_t& Word(uint32_t va) { return *reinterpret_cast<int16_t*>(&g_guest[va]); }
uint32_t& Dword(uint32_t va) { return *reinterpret_cast<uint32_t*>(&g_guest[va]); }
uint32_t Record(int slot) { return SK_PARTY_RECORDS_VA + static_cast<uint32_t>(slot) * SK_PARTY_RECORD_SIZE; }

struct Row {
    std::string name, cheats;
    int slot, record, health, maximum, damage, item, speech, after, fall, cont;
    std::vector<uint32_t> calls;
    std::map<uint32_t, int> changes;
};

std::vector<Row> g_rows;
std::map<uint32_t, int> g_primes;
std::vector<uint32_t> g_calls;
bool g_item_cancels;

void Leaf(uint32_t address, uint32_t pop) {
    g_calls.push_back(address);
    Check(Dword(g_esp) == RECOMP_RETADDR, "a leaf is called with the dummy return address on top of the stack");
    g_eax = (address == kItemCheck && g_item_cancels) ? 1u : 0u;
    g_esp += 4 + pop;
}

extern "C" {
#define LEAF(hex, pop) void sub_##hex(void) { Leaf(0x##hex, pop); }
LEAF(0045B06F, 0)
LEAF(004A70B6, 0)
LEAF(0048C984, 0)
LEAF(0046FB7D, 0)
LEAF(0045B0D8, 0)
LEAF(00475139, 0)
LEAF(004751C3, 4)
LEAF(0045AF9F, 0)
LEAF(00477CD5, 0)
LEAF(00477D35, 0)
LEAF(00479397, 0)
LEAF(0046FCA2, 0)
LEAF(0047320B, 0)
LEAF(004730DF, 0)
LEAF(00484C74, 0)
LEAF(0048C9F4, 8)
#undef LEAF

recomp_func_t recomp_lookup_manual(uint32_t) { return nullptr; }
recomp_func_t recomp_lookup_import(uint32_t) { return nullptr; }
recomp_func_t recomp_lookup(uint32_t) { return nullptr; }
uint8_t* dos32_mem(uint32_t va) { return g_guest.data() + va; }
}

std::vector<uint32_t> HexList(const std::string& text) {
    std::vector<uint32_t> out;
    if (text == "-") return out;
    std::stringstream stream(text);
    for (std::string part; std::getline(stream, part, ',');) out.push_back(static_cast<uint32_t>(std::strtoul(part.c_str(), nullptr, 16)));
    return out;
}

bool LoadTable() {
    std::ifstream file(ALLY_CASES_FILE);
    if (!file) {
        std::fprintf(stderr, "cannot read %s\n", ALLY_CASES_FILE);
        return false;
    }
    for (std::string line; std::getline(file, line);) {
        std::stringstream words(line);
        std::string kind;
        words >> kind;
        if (kind == "prime") {
            std::string address, value;
            words >> address >> value;
            g_primes[static_cast<uint32_t>(std::strtoul(address.c_str(), nullptr, 16))] = static_cast<int>(std::strtoul(value.c_str(), nullptr, 16));
        } else if (kind == "case") {
            Row row;
            std::string calls, changes;
            words >> row.name >> row.slot >> row.record >> row.health >> row.maximum >> row.damage >> row.item >> row.speech >> row.cheats >>
                row.after >> row.fall >> calls >> changes >> row.cont;
            if (words.fail()) {
                std::fprintf(stderr, "bad table row: %s\n", line.c_str());
                return false;
            }
            row.calls = HexList(calls);
            if (changes != "-") {
                std::stringstream stream(changes);
                for (std::string part; std::getline(stream, part, ',');) {
                    const size_t colon = part.find(':');
                    row.changes[static_cast<uint32_t>(std::strtoul(part.substr(0, colon).c_str(), nullptr, 16))] =
                        static_cast<int>(std::strtoul(part.substr(colon + 1).c_str(), nullptr, 16));
                }
            }
            g_rows.push_back(row);
        }
    }
    return !g_rows.empty() && !g_primes.empty();
}

const Row* Find(const std::string& name) {
    for (const Row& row : g_rows)
        if (row.name == name) return &row;
    return nullptr;
}

// What each cheat setting promises, written from the feature's description and not from the override.
bool Protects(const std::string& cheats, int slot, int record, int damage, int health) {
    if (damage <= 0 || health <= 0) return false;
    if (slot == 0 && record == SK_DRAKE_ID) return cheats == "drake" || cheats == "both";
    if (slot >= 1 && slot <= 3 && record > 0 && record != SK_DRAKE_ID) return cheats == "ally" || cheats == "both";
    return false;
}

void SetCheats(const std::string& cheats) {
    sk_infinite_health_set(cheats == "drake" || cheats == "both");
    sk_infinite_ally_health_set(cheats == "ally" || cheats == "both");
}

void World() {
    std::memset(g_guest.data(), 0, g_guest.size());
    g_mem_base = reinterpret_cast<ptrdiff_t>(g_guest.data());
    for (const auto& prime : g_primes) g_guest[prime.first] = static_cast<uint8_t>(prime.second);
}

void Seat(const Row& row) {
    const uint32_t base = Record(row.slot);
    Word(base) = static_cast<int16_t>(row.record);
    Word(base + SK_HEALTH_OFFSET) = static_cast<int16_t>(row.health);
    Word(base + kMaximum) = static_cast<int16_t>(row.maximum);
    for (uint32_t word = 0; word < 16; ++word) Word(kSpeech - 16 + 2 * word) = static_cast<int16_t>(row.speech);
}

struct Outcome {
    uint32_t esp, ebx, esi, edi, ebp;
    int health;
    std::map<uint32_t, int> changes;
};

// The routine as its callers reach it: slot in eax, damage in edx, the caller's own values in the other registers.
Outcome Call(const Row& row) {
    std::vector<uint8_t> before(g_guest.begin() + kCompareLow, g_guest.begin() + kCompareHigh);
    g_calls.clear();
    g_item_cancels = row.item != 0;
    uint32_t sp = kStackTop - 4;
    Dword(sp) = RECOMP_RETADDR;
    g_esp = sp;
    g_eax = static_cast<uint32_t>(row.slot);
    g_edx = static_cast<uint32_t>(row.damage);
    g_ebx = kSentinelEbx, g_esi = kSentinelEsi, g_edi = kSentinelEdi, g_ebp = kSentinelEbp, g_ecx = 0;
    sub_004367A0();
    Outcome out{g_esp, g_ebx, g_esi, g_edi, g_ebp, Word(Record(row.slot) + SK_HEALTH_OFFSET), {}};
    for (uint32_t address = kCompareLow; address < kCompareHigh; ++address)
        if (g_guest[address] != before[address - kCompareLow]) out.changes[address] = g_guest[address];
    return out;
}

std::string Describe(const Row& row) { return row.name + ": "; }

struct Counters {
    unsigned drake, ally;
};
Counters Blocked() { return {sk_infinite_health_blocked(), sk_infinite_ally_health_blocked()}; }

void Verify(const Row& row, const Outcome& out, const Counters& before) {
    const std::string who = Describe(row);
    Check(out.esp == kStackTop, who + "the caller's stack pointer is back where the call left it");
    Check(out.ebx == kSentinelEbx && out.esi == kSentinelEsi && out.edi == kSentinelEdi && out.ebp == kSentinelEbp,
          who + "the caller's registers are intact");
    Check(out.health == row.after, who + "health " + std::to_string(out.health) + ", the original leaves " + std::to_string(row.after));
    Check(g_calls == row.calls, who + "the leaves reached, in order, are the original's");
    Check((std::find(g_calls.begin(), g_calls.end(), kFall) != g_calls.end()) == (row.fall != 0), who + "the fall happens as in the original");
    Check(out.changes == row.changes, who + "every byte of guest memory the call changed is the original's");
    const bool protects = Protects(row.cheats, row.slot, row.record, row.damage, row.health);
    const Counters after = Blocked();
    const unsigned drake = (protects && row.slot == 0) ? 1u : 0u;
    const unsigned ally = (protects && row.slot != 0) ? 1u : 0u;
    Check(after.drake - before.drake == drake && after.ally - before.ally == ally, who + "the blocked-hit counters count this hit alone");
    if (protects) {
        Check(out.health == row.health, who + "a protected hit leaves the health it found");
        Check(row.fall == 0, who + "a protected hit never falls");
    }
}

void RunRow(const Row& row) {
    World();
    Seat(row);
    SetCheats(row.cheats);
    const Counters before = Blocked();
    const Outcome out = Call(row);
    Verify(row, out, before);
}

void TestEveryRow() {
    for (const Row& row : g_rows) RunRow(row);
    Check(g_rows.size() >= 300, "the table holds the whole matrix");
}

void TestCompanionsAndSlots() {
    static const char* const kNames[] = {"Farli", "Karzak", "Dombur", "Skuz", "Enigma", "Sparkle", "Wahooka"};
    for (const char* name : kNames) {
        for (int slot = 1; slot <= 3; ++slot) {
            for (const char* kind : {"hit", "lethal"}) {
                for (const char* cheats : {"none", "drake", "ally", "both"}) {
                    const std::string key = std::string(name) + "_s" + std::to_string(slot) + "_" + kind + "." + cheats;
                    const Row* row = Find(key);
                    Check(row != nullptr, "the table has " + key);
                    if (!row) continue;
                    const bool on = std::string(cheats) == "ally" || std::string(cheats) == "both";
                    Check(row->after == (on ? 40 : (std::string(kind) == "hit" ? 35 : 0)), key + ": the companion's health afterwards");
                    Check((row->fall != 0) == (!on && std::string(kind) == "lethal"), key + ": only an unprotected lethal hit falls");
                }
            }
        }
    }
}

void TestConsecutiveHits() {
    for (const char* cheats : {"none", "drake", "ally", "both"}) {
        World();
        SetCheats(cheats);
        Row seat = *Find(std::string("chain_1.") + cheats);
        Seat(seat);
        int health = seat.health;
        for (int hit = 1; hit <= 3; ++hit) {
            const Row* row = Find("chain_" + std::to_string(hit) + "." + cheats);
            Check(row != nullptr, "the table has the chain");
            if (!row) return;
            Check(Word(Record(1) + SK_HEALTH_OFFSET) == health, std::string(cheats) + ": the health between two hits");
            const Counters before = Blocked();
            Row step = *row;
            step.health = Word(Record(1) + SK_HEALTH_OFFSET);
            const bool protects = Protects(cheats, 1, 8, step.damage, step.health);
            const Outcome out = Call(step);
            Check(out.health == (protects ? step.health : row->after), std::string(cheats) + ": health after consecutive hit " + std::to_string(hit));
            Check(g_calls == row->calls, std::string(cheats) + ": the leaves of consecutive hit " + std::to_string(hit));
            Check(Blocked().ally - before.ally == (protects ? 1u : 0u), std::string(cheats) + ": counter of consecutive hit " + std::to_string(hit));
            health = out.health;
        }
    }
}

void TestLiveSwitching() {
    World();
    const char* order[] = {"none", "ally", "none", "drake", "both", "ally", "none"};
    Counters last = Blocked();
    for (const char* cheats : order) {
        const Row* row = Find(std::string("Farli_s1_lethal.") + cheats);
        Seat(*row);
        SetCheats(cheats);
        const Outcome out = Call(*row);
        Verify(*row, out, last);
        last = Blocked();
    }
}

void TestRecruitingAndRemoving() {
    World();
    SetCheats("ally");
    const Row* empty = Find("empty_s2.ally");
    const Row* karzak = Find("Karzak_s2_lethal.ally");
    const Row* dombur = Find("Dombur_s2_lethal.ally");
    Counters before = Blocked();
    Seat(*empty);
    Verify(*empty, Call(*empty), before);
    before = Blocked();
    Seat(*karzak);
    Verify(*karzak, Call(*karzak), before);
    before = Blocked();
    Seat(*dombur);
    Verify(*dombur, Call(*dombur), before);
    before = Blocked();
    Seat(*empty);
    Verify(*empty, Call(*empty), before);
}

void TestDeadBeforeActivation() {
    World();
    SetCheats("none");
    const Row* dead = Find("edge_s1_dead_lethal.none");
    Seat(*dead);
    Counters before = Blocked();
    Verify(*dead, Call(*dead), before);
    SetCheats("ally");
    const Row* still = Find("edge_s1_dead_lethal.ally");
    Seat(*still);
    before = Blocked();
    const Outcome out = Call(*still);
    Verify(*still, out, before);
    Check(out.health == 0, "a companion dead before the cheat was switched on stays dead");
}

void TestTheOtherCheatNeverProtects() {
    for (const Row& row : g_rows) {
        const bool companion = row.slot >= 1 && row.slot <= 3 && row.cheats == "drake";
        const bool drake = row.slot == 0 && row.cheats == "ally";
        if (!companion && !drake) continue;
        const Row* plain = Find(row.name.substr(0, row.name.rfind('.')) + ".none");
        Check(plain != nullptr, row.name + ": the table has the unprotected row");
        if (!plain) continue;
        Check(row.after == plain->after && row.calls == plain->calls && row.changes == plain->changes,
              row.name + ": the other cheat leaves the hit exactly as it is without cheats");
    }
}

} // namespace

int main() {
    if (!LoadTable()) return 2;
    TestEveryRow();
    TestCompanionsAndSlots();
    TestConsecutiveHits();
    TestLiveSwitching();
    TestRecruitingAndRemoving();
    TestDeadBeforeActivation();
    TestTheOtherCheatNeverProtects();
    if (g_failures) {
        std::fprintf(stderr, "%d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("ally flow: all %d checks passed (%zu rows of the original executable)\n", g_checks, g_rows.size());
    return 0;
}
