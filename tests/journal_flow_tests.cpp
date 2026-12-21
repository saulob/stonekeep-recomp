// The journal's opening on the routines the game runs: the key handler 0x422554, copied unchanged from the generated
// recompilation by tools/extract_lifted.py, against the rows tests/test_journal.py takes from the original executable under
// Unicorn; and the host's two wrappers around the original routines (sk_journal_screen, sk_message_prompt) with their real
// sources, around stand-ins for the routines they wrap. Only the key handler's callees are stand-ins.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

extern "C" {
#include "recomp_types.h"
#include "exit_text.h"
#include "journal_state.h"

uint32_t g_eax, g_ebx, g_ecx, g_edx, g_esp, g_esi, g_edi, g_ebp, g_cur_func, g_es_base, g_cs_base;
ptrdiff_t g_mem_base;
uint32_t g_icall_trace[ICALL_TRACE_SIZE], g_icall_from[ICALL_TRACE_SIZE], g_icall_trace_idx, g_icall_count;

void sub_00422554(void);
void sk_journal_screen(void (*lifted)(void));
}

#ifndef STONEKEEP_SOURCE_DIR
#error "STONEKEEP_SOURCE_DIR names the checkout"
#endif
#define JOURNAL_CASES_FILE STONEKEEP_SOURCE_DIR "/tests/journal_cases.txt"

namespace {

constexpr uint32_t kStackTop = 0x700000, kKeyWord = 0x69C418, kKeyFlags = 0x4E4FD8, kKeyState = 0x69C412, kPage = 0x623F26;
constexpr uint32_t kKeyReader = 0x4224B3, kUntouchedPage = 0x7777;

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

uint16_t& Word(uint32_t va) { return *reinterpret_cast<uint16_t*>(&g_guest[va]); }
uint32_t& Dword(uint32_t va) { return *reinterpret_cast<uint32_t*>(&g_guest[va]); }

struct Case {
    uint32_t key, answer, page, esp;
    std::vector<uint32_t> calls;
};

std::vector<Case> g_cases;
std::vector<uint32_t> g_calls;

void Leaf(uint32_t address) {
    g_calls.push_back(address);
    Check(Dword(g_esp) == RECOMP_RETADDR, "a leaf is called with the dummy return address on top of the stack");
    g_eax = 0;
    g_esp += 4;
}

extern "C" {
#define LEAF(hex) void sub_##hex(void) { Leaf(0x##hex); }
LEAF(004224B3)
LEAF(00422D69)
LEAF(00422D9F)
LEAF(00422E2F)
LEAF(00423077)
LEAF(0045D0DE)
LEAF(0048C984)
LEAF(004982A6)
#undef LEAF

recomp_func_t recomp_lookup_manual(uint32_t) { return nullptr; }
recomp_func_t recomp_lookup_import(uint32_t) { return nullptr; }
recomp_func_t recomp_lookup(uint32_t) { return nullptr; }
uint8_t* dos32_mem(uint32_t va) { return g_guest.data() + va; }
uint32_t dos32_heap_alloc(uint32_t) { return 0; }
}

bool LoadTable() {
    std::ifstream file(JOURNAL_CASES_FILE);
    if (!file) {
        std::fprintf(stderr, "cannot read %s\n", JOURNAL_CASES_FILE);
        return false;
    }
    for (std::string line; std::getline(file, line);) {
        std::stringstream words(line);
        std::string kind, key, answer, page, calls, esp;
        words >> kind >> key >> answer >> page >> calls >> esp;
        if (kind != "case") continue;
        if (words.fail()) {
            std::fprintf(stderr, "bad table row: %s\n", line.c_str());
            return false;
        }
        Case row{static_cast<uint32_t>(std::strtoul(key.c_str(), nullptr, 16)), static_cast<uint32_t>(std::strtoul(answer.c_str(), nullptr, 16)),
                 static_cast<uint32_t>(std::strtoul(page.c_str(), nullptr, 16)), static_cast<uint32_t>(std::strtoul(esp.c_str(), nullptr, 16)), {}};
        if (calls != "-") {
            std::stringstream stream(calls);
            for (std::string part; std::getline(stream, part, ',');) row.calls.push_back(static_cast<uint32_t>(std::strtoul(part.c_str(), nullptr, 16)));
        }
        g_cases.push_back(row);
    }
    return g_cases.size() >= 7;
}

void World() {
    std::memset(g_guest.data(), 0, g_guest.size());
    g_mem_base = reinterpret_cast<ptrdiff_t>(g_guest.data());
}

void TestKeyHandlerMatchesTheOriginal() {
    for (const Case& row : g_cases) {
        char label[24];
        std::snprintf(label, sizeof label, "key 0x%02X: ", static_cast<unsigned>(row.key));
        const std::string who = label;
        World();
        Word(kKeyWord) = static_cast<uint16_t>(row.key);
        Word(kKeyFlags) = 0;
        Word(kKeyState) = 0;
        Word(kPage) = kUntouchedPage;
        g_calls.clear();
        const uint32_t top = kStackTop - 4;
        Dword(top) = RECOMP_RETADDR;
        g_esp = top;
        g_ebx = 0xB1B1B1B1, g_esi = 0xE1E1E1E1, g_ecx = 0xC1C1C1C1, g_edx = 0xD1D1D1D1;
        sub_00422554();
        Check((g_eax & 0xFFFF) == row.answer, who + "the answer is the original's");
        Check(Word(kPage) == row.page, who + "the page is the original's");
        Check(g_calls == row.calls, who + "the leaves reached are the original's");
        Check(g_esp - kStackTop == row.esp, who + "the stack is left as the original leaves it");
        Check(g_ebx == 0xB1B1B1B1 && g_esi == 0xE1E1E1E1 && g_ecx == 0xC1C1C1C1 && g_edx == 0xD1D1D1D1, who + "the caller's registers are intact");
        Check(!g_calls.empty() && g_calls[0] == kKeyReader, who + "the key reader runs first");
    }
}

bool g_active_inside;
int g_page_inside;
unsigned g_flips_inside;

void FakeJournal() {
    g_active_inside = sk_journal_screen_active(nullptr, &g_page_inside) != 0;
    sk_journal_note_flip();
    sk_journal_note_flip();
    g_flips_inside = sk_journal_flips();
}

void TestJournalWrapper() {
    sk_journal_reset();
    sk_journal_set_log(nullptr);
    g_eax = 0xABCD0005u;
    sk_journal_screen(FakeJournal);
    Check(g_active_inside && g_page_inside == 5, "the journal is up, on the page the game passed in the low half of eax, while it runs");
    Check(g_flips_inside == 2, "the pictures the game presents meanwhile are counted");
    Check(!sk_journal_screen_active(nullptr, nullptr), "and it is closed when the original routine returns");
    for (int page = 0; page < SK_JOURNAL_PAGES; ++page) {
        g_eax = static_cast<uint32_t>(page);
        sk_journal_screen(FakeJournal);
        Check(g_active_inside && g_page_inside == page, "each page opens as itself");
    }
    uint32_t visit = 0;
    sk_journal_enter(1);
    sk_journal_screen_active(&visit, nullptr);
    Check(visit == static_cast<uint32_t>(SK_JOURNAL_PAGES) + 2, "every opening is counted");
    sk_journal_leave();
}

std::string g_asked;
bool g_journal_up_while_asked;

void FakePrompt() {
    const char* text = sk_message_text();
    g_asked = text ? text : "(none)";
    g_journal_up_while_asked = sk_journal_screen_active(nullptr, nullptr) != 0 && sk_message_up();
    g_eax = 'Y';
}

void FakeJournalThatAsks() {
    World();
    std::strcpy(reinterpret_cast<char*>(&g_guest[0x1000]), "ERROR:  Cannot read from file.  Retry? (Y/N)");
    g_esp = kStackTop - 12;
    Dword(g_esp) = RECOMP_RETADDR;
    Dword(g_esp + 4) = 0x2000;
    Dword(g_esp + 8) = 0x1000;
    sk_message_prompt(FakePrompt);
}

void TestPromptInsideTheJournal() {
    sk_journal_reset();
    sk_journal_set_log(nullptr);
    sk_message_set_log(nullptr);
    g_eax = 5;
    sk_journal_screen(FakeJournalThatAsks);
    Check(g_asked == "ERROR:  Cannot read from file.  Retry? (Y/N)", "the question is known to the host while it waits: " + g_asked);
    Check(g_journal_up_while_asked, "with the journal still open");
    Check(g_eax == 'Y' && g_esp == kStackTop - 12 && Dword(g_esp + 4) == 0x2000 && Dword(g_esp + 8) == 0x1000,
          "the answer, the stack and the arguments are the game's");
    Check(sk_message_text() == nullptr && !sk_message_up() && !sk_journal_screen_active(nullptr, nullptr), "nothing is left behind");
}

} // namespace

int main() {
    if (!LoadTable()) return 2;
    TestKeyHandlerMatchesTheOriginal();
    TestJournalWrapper();
    TestPromptInsideTheJournal();
    if (g_failures) {
        std::fprintf(stderr, "%d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("journal flow: all %d checks passed (%zu rows of the original executable)\n", g_checks, g_cases.size());
    return 0;
}
