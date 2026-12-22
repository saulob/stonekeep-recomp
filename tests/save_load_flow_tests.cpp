// The whole cycle a player makes: the recompiled program from its entry point, a campaign, the Save screen, the end of the process, and in
// another process the Load screen and the game's own loop, on the prepared game data (read only), the real dos32.c, redirect and save guard.
// Stand-ins: the mouse, sound, movies, the dungeon picture, the question box, the frame limiter and the creatures' own turns.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "core/game_version.h"
#include "core/paths.h"
#include "core/save_guard.h"
#include "core/save_vfs.h"
#include "dos32.h"
#include "support/dos32_host.h"
#include "support/test_isolation.h"

#ifdef _WIN32
#include <shellapi.h>
#else
#include <csignal>
#include <sys/wait.h>
#endif

extern "C" {
#include "floor_entry.h"
#include "menu_state.h"
#include "recomp_types.h"
#include "sprite_code.h"
#include "sprite_host.h"

extern const uint32_t recomp_image_base, recomp_image_size, recomp_image_stack;
extern const uint8_t recomp_image[];
extern const recomp_dispatch_entry_t save_load_routines[];
extern const uint32_t save_load_routines_count;

void lifted_trap(uint32_t address);
void sub_0040582F(void);
void sub_0040B313(void);
void sub_0042C231(void);
void sub_0042DC7A(void);
void sub_0043AF9D(void);
void sub_0044DC10(void);
void sub_0046C355(void);
void sub_0046D8A0(void);
void sub_0041B000(void);
}

namespace {

namespace fs = std::filesystem;

// ---- files -----------------------------------------------------------------------------------------------------------------------

using Files = std::map<std::string, std::string>;

std::string ReadAll(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream all;
    all << in.rdbuf();
    return all.str();
}

void WriteAll(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}

std::string Lower(std::string text) {
    for (char& c : text) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    return text;
}

Files Tree(const fs::path& root) {
    Files found;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code status;
        if (it->is_regular_file(status)) found[Lower(sk::PathToUtf8(fs::relative(it->path(), root)))] = ReadAll(it->path());
    }
    return found;
}

// Names, sizes and times: enough to see that nothing touched the original data, without reading a CD each time.
std::map<std::string, std::string> Stamp(const fs::path& root) {
    std::map<std::string, std::string> found;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code status;
        const bool file = it->is_regular_file(status);
        found[sk::PathToUtf8(it->path())] =
            file ? std::to_string(it->file_size(status)) + " " + std::to_string(static_cast<long long>(it->last_write_time(status).time_since_epoch().count())) : "folder";
    }
    return found;
}

// ---- the campaign's state --------------------------------------------------------------------------------------------------------

constexpr uint32_t kFloor = 0x69C6A0, kX = 0x69C69A, kY = 0x69C698, kFacing = 0x69C6AE;
constexpr uint32_t kParty = 0x69A1E0, kPartyRecord = 0x4CF, kItems = 0x67E2E0, kItemRecord = 0x2F;
constexpr int kItemCount = 2000;
constexpr uint32_t kHand = 0x69C6A8, kBackpack = 0x69C69C, kBackpackCount = 0x69C678, kCells = 0x4ECD0D, kMapHeight = 0x69C4F2;
constexpr uint32_t kCreatures = 0x6771F8, kCreatureRecord = 0x111, kCreatureHealth = 0x46, kRunes = 0x69C188;
constexpr uint32_t kHealth = 0x145, kHealthMost = 0x147, kStrength = 0x121, kSkills = 0x149, kCellBytes = 21;

struct Region {
    const char* name;
    uint32_t address, record, count;
    uint32_t pointer = 0, pointer_bytes = 0; // an address in the heap in each record, given anew by every run
    uint32_t saved = 0;                      // how much of each record a save holds, when not all
};

const Region kRegions[] = {
    {"level", kFloor, 2, 1},
    {"position", kY, 4, 1},
    {"orientation", kFacing, 2, 1},
    {"party", kParty, kPartyRecord, 4, 0x0D, 4},
    {"characters", 0x63B890, 0x236, 8},
    {"characters", 0x69CC00, 0x54, 1},
    {"characters", 0x69C710, 2, 1},
    {"equipment", 0x6624B4, 0x38, 8, 0, 0, 2},
    {"items", kItems, kItemRecord, kItemCount},
    {"items", 0x69C584, 2, 1},
    {"hand and backpack", kHand, 2, 1},
    {"hand and backpack", kBackpack, 2, 1},
    {"hand and backpack", kBackpackCount, 2, 1},
    {"keyrings", 0x69C804, 0x91, 5},
    {"runes", kRunes, 0x42, 1},
    {"journal", 0x69C6AC, 2, 1},
    {"journal", 0x651FEC, 4, 1},
    {"journal", 0x69B530, 500, 1},
    {"journal", 0x69C69E, 2, 1},
    {"campaign events", 0x6980F0, 0x66, 0x40},
    {"campaign events", 0x67E0E0, 512, 1},
    {"campaign events", 0x69C1CA, 0xFA, 1},
    {"campaign events", 0x69C2EA, 130, 1},
    {"campaign events", 0x699B20, 0x190, 1},
    {"campaign events", 0x69CAD9, 0x1B, 1},
    {"campaign events", 0x69C36C, 90, 1},
    {"campaign events", 0x699A70, 0xB0, 1},
    {"campaign events", 0x69C2D8, 0x12, 1},
    {"campaign events", 0x69C2C4, 20, 1},
    {"campaign events", 0x69B51C, 20, 1},
    {"campaign events", 0x69B738, 20, 1},
    {"campaign events", 0x69B724, 20, 1},
    {"campaign events", 0x69A1CC, 20, 1},
    {"campaign events", 0x69A1B8, 20, 1},
    {"creatures", kCreatures, kCreatureRecord, 0x68, 0x54, 4},
    {"creatures", 0x4F0E30, 0x52, 0x32, 0, 0, 4},
    {"level objects", 0x695210, 0x30, 250},
    {"level objects", 0x675F38, 12, 0x190},
    {"level objects", 0x69C4E8, 2, 1},
    {"level objects", 0x673E80, 0xB64, 2},
    {"level objects", 0x69BF80, 25, 6},
    {"map size", kMapHeight, 4, 1},
};

using State = std::map<std::string, std::string>;

uint32_t Dword(uint32_t va) {
    uint32_t value;
    std::memcpy(&value, dos32_mem(va), sizeof value);
    return value;
}
int Word(uint32_t va) {
    int16_t value;
    std::memcpy(&value, dos32_mem(va), sizeof value);
    return value;
}
void PutWord(uint32_t va, int value) {
    const uint16_t word = static_cast<uint16_t>(value);
    std::memcpy(dos32_mem(va), &word, sizeof word);
}
void PutDword(uint32_t va, uint32_t value) { std::memcpy(dos32_mem(va), &value, sizeof value); }

State Capture() {
    State state;
    for (const Region& region : kRegions) {
        std::string bytes(reinterpret_cast<const char*>(dos32_mem(region.address)), region.record * region.count);
        const auto blank = [&](uint32_t from, uint32_t size) { std::fill_n(bytes.begin() + static_cast<std::ptrdiff_t>(from), size, '\0'); };
        for (uint32_t i = 0; i < region.count; ++i) {
            blank(i * region.record + region.pointer, region.pointer_bytes);
            if (region.address == kCreatures) blank(i * region.record + 0x3E, 2); // set again by the game when it reads a floor (0x44D70C)
            if (region.saved) blank(i * region.record + region.saved, region.record - region.saved);
        }
        state[region.name] += bytes;
    }
    const size_t cells = static_cast<size_t>(Word(kMapHeight)) * static_cast<size_t>(Word(kMapHeight + 2)) * kCellBytes;
    state["map"].assign(reinterpret_cast<const char*>(dos32_mem(Dword(kCells))), cells);
    return state;
}

std::string Pack(const State& state) {
    std::string text;
    for (const auto& [name, bytes] : state) text += name + '\n' + std::to_string(bytes.size()) + '\n' + bytes;
    return text;
}

State Unpack(const std::string& text) {
    State state;
    for (size_t at = 0; at < text.size();) {
        const size_t name = text.find('\n', at), size = text.find('\n', name + 1);
        if (name == std::string::npos || size == std::string::npos) break;
        const size_t bytes = std::strtoul(text.c_str() + name + 1, nullptr, 10);
        state[text.substr(at, name - at)] = text.substr(size + 1, bytes);
        at = size + 1 + bytes;
    }
    return state;
}

std::set<std::string> Differences(const State& before, const State& after) {
    std::set<std::string> names;
    for (const auto& [name, bytes] : before)
        if (!after.count(name) || after.at(name) != bytes) names.insert(name);
    for (const auto& [name, bytes] : after)
        if (!before.count(name)) names.insert(name);
    return names;
}

std::string Describe(const State& before, const State& after) {
    std::string text;
    for (const std::string& name : Differences(before, after)) {
        const std::string a = before.count(name) ? before.at(name) : "", b = after.count(name) ? after.at(name) : "";
        size_t at = 0;
        while (at < a.size() && at < b.size() && a[at] == b[at]) ++at;
        text += (text.empty() ? "" : ", ") + name + " from byte " + std::to_string(at) + " of " + std::to_string(a.size());
    }
    return text.empty() ? "equal" : text;
}

// ---- one session: a process that runs the program and the steps it was given ---------------------------------------------------------

constexpr uint32_t kMenuState = 0x6388C6, kEntry = 0x4A87F0;
constexpr uint32_t kKeyTail = 0x4E4FC4, kKeyHead = 0x4E4FC0, kKeys = 0x6387C0;
constexpr int kGameMenu = 1, kSaving = 10, kLoading = 11, kSaved = 0x10, kLoaded = 0x11, kEnter = 13, kEscape = 27, kHome = 0x47, kPageDown = 0x51, kSettled = 4;
constexpr auto kSessionLimit = std::chrono::seconds(30);
constexpr int kExitPassed = 0, kExitFailed = 1, kExitGameError = 7, kExitLeft = 8;

constexpr uint32_t kGameIdle = 0x4224B3, kAfterSave = 0x45D061, kInventory = 0x4380E3;

struct Input {
    int key = -1, scan = -1;
    int row = -1; // a click on that row of the page
};

struct Session {
    std::vector<std::string> steps;
    size_t next = 0;
    fs::path shots, report;
    int checks = 0, failures = 0;
    sk::SaveRoots roots;
    sk::SlotSave slot_save;
    sk::RedirectLog redirect_log;
    std::string refused_because, first_file_error, answer, asked;
    std::deque<Input> inputs;
    std::function<void()> then;
    bool in_game = false, until_game = false, on_page = false, refuse = false, abandon = false;
    int prompts = 0, passes = 0, idle = 0, was = 0;
    uint32_t changed = 0;
    int16_t pointer_x = 5, pointer_y = 5;
};
Session* g_session;

[[noreturn]] void EndProcess(int code, const std::string& why) {
    std::string text = g_session->answer + why + "\n";
    text += "checks " + std::to_string(g_session->checks) + "\nfailures " + std::to_string(g_session->failures) + "\n";
    WriteAll(g_session->report, text);
    std::_Exit(code);
}

void Expect(bool ok, const std::string& what) {
    ++g_session->checks;
    if (ok) return;
    ++g_session->failures;
    g_session->answer += "FAIL: " + what + "\n";
}

const std::string& NextStep() {
    static const std::string none;
    return g_session->next < g_session->steps.size() ? g_session->steps[g_session->next] : none;
}
std::string TakeStep() {
    const std::string step = NextStep();
    ++g_session->next;
    return step;
}
int TakeNumber() { return std::atoi(TakeStep().c_str()); }

const char* MapPath(const char* path, dos32_path_op op, char* buf, size_t size) {
    const sk::DosPath mapped = sk::MapDosPath(g_session->roots, g_session->slot_save.slot, path, static_cast<sk::PathOp>(op), buf, size, &g_session->redirect_log);
    std::error_code ec;
    if (!mapped.redirected && op != DOS32_PATH_READ && op != DOS32_PATH_FIND && !(op == DOS32_PATH_MKDIR && fs::is_directory(sk::PathFromUtf8(path), ec)))
        EndProcess(kExitFailed, std::string("the game would write in its own folder: ") + path);
    return mapped.path;
}
void NoteFileError(const char* operation, const char* name, int) {
    if (g_session->first_file_error.empty()) g_session->first_file_error = std::string(operation) + " " + name;
}
int BeginSave(int slot) {
    return sk::BeginSlotSave(g_session->roots.saves_dir, slot, dos32_file_errors(), &g_session->slot_save, &g_session->refused_because);
}
int FinishSave(int slot, int written) {
    if (g_session->abandon) EndProcess(kExitPassed, "ended during a save");
    const bool saved = sk::FinishSlotSave(g_session->roots.saves_dir, slot, &g_session->slot_save, written != 0 && !g_session->refuse,
                                          dos32_file_errors(), &g_session->refused_because);
    if (!saved)
        g_session->answer += "slot " + std::to_string(slot) + " was not saved (" + std::to_string(g_session->slot_save.failures) +
                             " failed file operations): " + g_session->refused_because + "\n";
    return saved;
}

void Return(uint32_t value) {
    g_eax = value;
    g_esp += 4;
}

void Call(void (*routine)(void), const std::vector<uint32_t>& pushed = {}) {
    const uint32_t stack = g_esp;
    for (const uint32_t value : pushed) PutDword(g_esp -= 4, value);
    PutDword(g_esp -= 4, RECOMP_RETADDR);
    routine();
    Expect(g_esp == stack, "a routine of the game left the stack as it was");
    g_esp = stack;
}

void PressKey(int character) {
    const uint32_t tail = Dword(kKeyTail);
    *dos32_mem(kKeys + tail) = static_cast<uint8_t>(character);
    PutDword(kKeyTail, (tail + 1) % 0x20);
}

// ---- the player's hands ----------------------------------------------------------------------------------------------------------------

void Type(int key) { g_session->inputs.push_back({key, -1, -1}); }
void Scan(int scan) { g_session->inputs.push_back({0, scan, -1}); }

// The page of the slot, from the title menu, the game or the page itself, and the row of the slot on it.
int OpenPage(char letter, int slot) {
    Session& s = *g_session;
    if (s.in_game) Type(kEscape);
    if (!s.on_page) Type(letter);
    Scan(kHome);
    const int pages = slot < 18 ? slot / 3 : 6;
    for (int i = 0; i < pages; ++i) Scan(kPageDown);
    return slot - std::min(pages * 3, 17);
}

void Click(int row) { g_session->inputs.push_back({-1, -1, row}); }

void SaveTo(int slot, const std::string& name) {
    Session& s = *g_session;
    const unsigned errors = dos32_file_errors();
    const int prompts = s.prompts;
    Click(OpenPage('s', slot));
    for (int i = 0; i < 24; ++i) Type(8);
    for (const char c : name) Type(static_cast<unsigned char>(c));
    Type(kEnter);
    const std::string who = "saving \"" + name + "\" to slot " + std::to_string(slot);
    s.until_game = !s.refuse;
    s.then = [=, &s] {
        if (s.refuse) {
            Expect(Word(kMenuState) == kSaving && s.prompts == prompts + 1, who + " is refused and said once");
            return;
        }
        Expect(dos32_file_errors() == errors, who + ": no file operation fails (" + s.first_file_error + ")");
        Expect(Word(kMenuState) == kSaved && s.prompts == prompts, who + " closes the page (" + s.refused_because + ")");
        Expect(Tree(s.roots.saves_dir / "pending").empty(), who + ": the transaction is over");
    };
}

void LoadFrom(int slot, bool there) {
    Session& s = *g_session;
    Click(OpenPage('l', slot));
    s.until_game = there;
    s.then = [=, &s] {
        const std::string who = "slot " + std::to_string(slot);
        Expect(Word(kMenuState) == (there ? kLoaded : kLoading), who + (there ? " loads" : " does not load"));
        s.on_page = !there;
    };
}

// ---- a campaign ----------------------------------------------------------------------------------------------------------------------

uint32_t Item(int index) { return kItems + static_cast<uint32_t>(index) * kItemRecord; }

int NewItem(int type, int quantity) {
    g_eax = 0xFFFFFFFFu, g_edx = static_cast<uint32_t>(type), g_ebx = 0xFFFFFFFFu, g_ecx = 0;
    Call(sub_0046D8A0, {0, 0});
    const int index = static_cast<int16_t>(g_eax);
    Expect(index >= 0 && Word(Item(index)) == type, "the game makes an item");
    if (index >= 0) PutWord(Item(index) + 0x1A, quantity);
    return index;
}

void PutInBackpack(int type, int quantity) {
    g_eax = static_cast<uint32_t>(NewItem(type, quantity));
    Call(sub_0042DC7A);
    g_eax = 0;
    Call(sub_0043AF9D);
}

void GoTo(int floor) {
    fe_entry_t at;
    Expect(fe_arrival(floor, &at) != 0, "the campaign enters floor " + std::to_string(floor));
    PutWord(0x69C404, at.x);
    PutWord(0x69C406, at.y);
    PutWord(0x69C414, at.facing);
    g_eax = static_cast<uint32_t>(Word(kFloor));
    g_edx = static_cast<uint32_t>(floor);
    Call(sub_0044DC10);
    Expect(Word(kFloor) == floor && Word(kX) == at.x && Word(kY) == at.y && Word(kFacing) == at.facing, "the party is on floor " + std::to_string(floor));
}

// The companion with that id joins, taken from the creature that stands for it on this floor.
void Join(int slot, int companion) {
    int creature = 0;
    while (creature < 0x60 && Word(kCreatures + static_cast<uint32_t>(creature) * kCreatureRecord) != companion + 5) ++creature;
    g_eax = static_cast<uint32_t>(creature), g_edx = static_cast<uint32_t>(slot);
    Expect(creature < 0x60, "companion " + std::to_string(companion) + " is on floor " + std::to_string(Word(kFloor)));
    if (creature < 0x60) Call(sub_0046C355);
    Expect(Word(kParty + static_cast<uint32_t>(slot) * kPartyRecord) == companion, "companion " + std::to_string(companion) + " joins");
}

// What `round` leaves in the campaign, in the values a player would look at after a load.
struct Campaign {
    int health, strength, skill, quantity, companion, rune, held;
};
Campaign CampaignOf(int round) { return {41 + round, 4 + round, 1 + round % 4, 7 + 3 * round, 8 + round, 5 + round, 2 + 2 * round}; }

void Adventure(int round, bool companion) {
    const Campaign now = CampaignOf(round);
    PutWord(kParty + kHealth, now.health);
    PutWord(kParty + kHealthMost, now.health + 60);
    PutWord(kParty + kStrength, now.strength);
    PutWord(kParty + kSkills, now.skill);
    if (companion) {
        Join(1, now.companion);
        PutWord(kParty + kPartyRecord + kHealth, now.health + 1);
    }
    PutInBackpack(1 + 2 * round, 1);
    PutInBackpack(0x60, now.quantity);
    g_eax = static_cast<uint32_t>(NewItem(now.held, 1));
    Call(sub_0042DC7A);
    g_eax = static_cast<uint32_t>(now.rune);
    Call(sub_0040B313);
    Call(sub_0040582F);
}

void ExpectCampaign(int round) {
    const Campaign now = CampaignOf(round);
    const std::string who = "after round " + std::to_string(round) + ": ";
    Expect(Word(kParty + kHealth) == now.health && Word(kParty + kHealthMost) == now.health + 60, who + "Drake's health");
    Expect(Word(kParty + kStrength) == now.strength && Word(kParty + kSkills) == now.skill, who + "an attribute and a skill");
    Expect(Word(kParty + kPartyRecord) == now.companion && Word(kParty + kPartyRecord + kHealth) == now.health + 1, who + "the companion");
    Expect(Word(Item(Word(kHand))) == now.held, who + "the item in the hand");
    bool found = false;
    int items = 0;
    for (int at = Word(kBackpack); at != -4 && items < kItemCount; at = Word(Item(at) + 0x18), ++items)
        found = found || (Word(Item(at)) == 0x60 && Word(Item(at) + 0x1A) == now.quantity);
    Expect(found && items == Word(kBackpackCount), who + "the backpack and the quantity in it");
    for (int i = 0; i <= round; ++i) Expect(Word(kRunes + 2 * static_cast<uint32_t>(CampaignOf(i).rune)) == 1, who + "the runes");
}

// The first creature that lives, and a row of cells: what a visit changes on a floor.
int FirstCreature() {
    int creature = 0;
    while (creature < 0x60 && Word(kCreatures + static_cast<uint32_t>(creature) * kCreatureRecord) < 0) ++creature;
    return creature;
}

void MarkFloor() {
    for (int x = 1; x < 9; ++x) {
        g_eax = 3, g_edx = static_cast<uint32_t>(Word(kFloor) % 7 + 2), g_ebx = static_cast<uint32_t>(x), g_ecx = 1;
        Call(sub_0042C231);
    }
    if (FirstCreature() < 0x60) PutWord(kCreatures + static_cast<uint32_t>(FirstCreature()) * kCreatureRecord + kCreatureHealth, 3 + Word(kFloor));
}

void ExpectMarkedFloor() {
    const std::string who = "floor " + std::to_string(Word(kFloor)) + " as it was left: ";
    for (int x = 1; x < 9; ++x) {
        const int cell = (Word(kFloor) % 7 + 2) * Word(kMapHeight + 2) + x;
        Expect((*dos32_mem(Dword(kCells) + static_cast<uint32_t>(cell) * kCellBytes) & 1) == 1, who + "a visited cell");
    }
    if (FirstCreature() < 0x60)
        Expect(Word(kCreatures + static_cast<uint32_t>(FirstCreature()) * kCreatureRecord + kCreatureHealth) == 3 + Word(kFloor), who + "a wounded creature");
}

// ---- the steps ----------------------------------------------------------------------------------------------------------------------

// Steps that need no input are done at once; the others leave theirs in the queue.
void RunSteps() {
    Session& s = *g_session;
    while (s.inputs.empty() && !s.until_game) {
        if (s.next >= s.steps.size()) EndProcess(kExitPassed, "done");
        const std::string step = TakeStep();
        if (step == "first") {
            Expect(s.in_game && Word(kFloor) == 15 && Word(kX) == 3 && Word(kY) == 16 && Word(kFacing) == 2, "without saves the program starts the campaign on level01a");
        } else if (step == "new") {
            if (s.on_page) Type(kEscape);
            Type('n');
            s.until_game = true;
            s.on_page = false;
            s.then = [] { Expect(Word(kFloor) == 15 && Word(kX) == 3 && Word(kY) == 16 && Word(kFacing) == 2, "a new game starts on level01a"); };
        } else if (step == "adventure" || step == "adventure items") {
            Adventure(TakeNumber(), step == "adventure");
            s.until_game = true;
        } else if (step == "campaign") {
            ExpectCampaign(TakeNumber());
        } else if (step == "floor") {
            GoTo(TakeNumber());
        } else if (step == "shot") {
            WriteAll(s.shots / TakeStep(), Pack(Capture()));
        } else if (step == "save") {
            const int slot = TakeNumber();
            SaveTo(slot, TakeStep());
        } else if (step == "load" || step == "no-load") {
            LoadFrom(TakeNumber(), step == "load");
        } else if (step == "word") {
            s.changed = static_cast<uint32_t>(std::strtoul(TakeStep().c_str(), nullptr, 16));
            s.was = Word(s.changed);
            PutWord(s.changed, TakeNumber());
        } else if (step == "back") {
            PutWord(s.changed, s.was);
        } else if (step == "refuse") {
            s.refuse = TakeNumber() != 0;
        } else if (step == "abandon") {
            s.abandon = true;
        } else if (step == "unguarded") {
            sk_menu_set_slot_guard(nullptr, nullptr);
        } else if (step == "close") {
            Type(kEscape);
            Type(kEscape);
            s.until_game = true;
        } else if (step == "walk") {
            const std::string keys = TakeStep();
            for (const char c : keys) Scan(c == 'U' ? 0x48 : c == 'L' ? 0x4B : c == 'R' ? 0x4D : 0x50);
            const int x = Word(kX), y = Word(kY), facing = Word(kFacing);
            s.until_game = true;
            s.then = [=] { Expect(Word(kX) != x || Word(kY) != y || Word(kFacing) != facing, "the party moves with the keys " + keys); };
        } else if (step == "mark") {
            MarkFloor();
        } else if (step == "marked") {
            ExpectMarkedFloor();
        } else {
            EndProcess(kExitFailed, "unknown step " + step);
        }
    }
}

std::string Trail() {
    char text[160];
    std::snprintf(text, sizeof text, " in 0x%08X, menu state 0x%X, %zu inputs left:", g_cur_func, static_cast<unsigned>(Word(kMenuState)), g_session->inputs.size());
    std::string trail = text;
    for (unsigned i = 1; i <= 12; ++i) {
        const unsigned at = (g_icall_trace_idx - i) & (ICALL_TRACE_SIZE - 1);
        std::snprintf(text, sizeof text, " %08X<-%08X", g_icall_trace[at], g_icall_from[at]);
        trail += text;
    }
    return trail;
}

// The game asks for the mouse buttons before it reads the keys: what the player does next is put there. Returns the buttons.
int Drive() {
    Session& s = *g_session;
    if (Dword(kKeyHead) != Dword(kKeyTail)) return 0;
    s.in_game = g_cur_func == kGameIdle;
    s.idle = s.in_game ? s.idle + 1 : 0;
    if (s.inputs.empty() && s.until_game && s.idle < kSettled) {
        // What the game opened by itself (the inventory after a companion joins) and its message after a save are left with a key.
        if (g_cur_func == kAfterSave) PressKey(' ');
        if (++s.passes % 50 == 0 && (g_cur_func == kInventory || Word(kMenuState) == kGameMenu) && !s.in_game) PressKey(kEscape);
        if (s.passes > 5000) EndProcess(kExitFailed, "FAIL: the game does not return to play," + Trail());
        return 0;
    }
    if (s.inputs.empty()) {
        s.until_game = false;
        s.passes = 0;
        if (s.then) std::exchange(s.then, nullptr)();
        RunSteps();
        if (s.inputs.empty()) return 0;
    }
    const Input input = s.inputs.front();
    s.inputs.pop_front();
    if (input.row >= 0) {
        s.pointer_x = 0x100;
        s.pointer_y = static_cast<int16_t>(0x38 + input.row * 0x29 + 8);
        return 1;
    }
    PressKey(input.key);
    if (input.key == 0) PressKey(input.scan);
    return 0;
}

dos32_resolve_fn Resolve(uint32_t address) {
    if (dos32_resolve_fn sprite = sk_sprite_resolve(address)) return sprite;
    if (address != RECOMP_RETADDR && !recomp_lookup(address)) lifted_trap(address);
    return nullptr;
}

const char kConfig[] =
    "CD=D:\\\r\nreverse=0\r\nfull=1\r\nsound=0\r\nmusic=0\r\nsoundio=0\r\nmusicio=0\r\ndma=0\r\nirq=0\r\nvideo=svga\r\ninput=keyboard\r\n"
    "vidspeed=fast\r\ncaption_on_\r\nsfx_vol=9\r\nmusic_vol=9\r\nbrightness=0\r\nmouse_sen=5\r\nMOUSE_OPTION=B\r\nMUSIC_DISABLED\r\n"
    "SFX_DISABLED\r\nSPEECH_DISABLED\r\n";

int RunSession(const std::vector<std::string>& arguments) {
    static Session session;
    g_session = &session;
    const fs::path game = sk::PathFromUtf8(arguments.at(1)), user = sk::PathFromUtf8(arguments.at(2));
    const std::string edition = arguments.at(3), progname = "C:\\" + arguments.at(4);
    session.shots = user / "shots";
    session.report = sk::PathFromUtf8(arguments.at(5));
    session.steps.assign(arguments.begin() + 6, arguments.end());
    session.roots = sk::SaveRoots{game, user / "config" / sk::PathFromUtf8(edition), user / "saves" / sk::PathFromUtf8(edition), user / "cache" / sk::PathFromUtf8(edition), {}};
    std::string error;
    sk::RecoverSaves(session.roots.saves_dir, &error);
    Expect(error.empty(), "the start settles what an earlier session left: " + error);
    WriteAll(session.roots.config_dir / "CONFIG", kConfig);

    std::vector<uint8_t> image(recomp_image, recomp_image + recomp_image_size);
    if (sk_sprite_patch_image(image.data(), recomp_image_base, recomp_image_size)) EndProcess(kExitFailed, "the image is not the expected one");
    sk_sprite_configure(recomp_image_base + recomp_image_size, 0x10000000u);
    const std::string root = sk::PathToUtf8(game), cd = sk::PathToUtf8(sk::ResolveNoCase(game, "CD"));
    dos32_config config = {};
    config.root = root.c_str();
    config.cdroot = cd.c_str();
    config.cwd = "\\";
    config.progname = progname.c_str();
    config.args = "";
    config.image = image.data();
    config.image_base = recomp_image_base;
    config.image_size = recomp_image_size;
    config.entry = kEntry;
    config.stack = recomp_image_stack;
    static std::vector<recomp_dispatch_entry_t> table(save_load_routines, save_load_routines + save_load_routines_count);
    table.push_back({0x41B000, sub_0041B000}); // menu_state.c looks the question box up
    std::sort(table.begin(), table.end(), [](const auto& a, const auto& b) { return a.address < b.address; });
    config.dispatch = table.data();
    config.dispatch_count = static_cast<uint32_t>(table.size());
    dos32_map_path = MapPath;
    dos32_on_file_error = NoteFileError;
    dos32_resolve_hook = Resolve;
    sk_menu_set_slot_guard(BeginSave, FinishSave);
    std::thread([] {
        std::this_thread::sleep_for(kSessionLimit);
        EndProcess(kExitFailed, "FAIL: no end in time, step " + std::to_string(g_session->next) + "," + Trail());
    }).detach();
    dos32_run(&config);
    EndProcess(kExitLeft, "THE GAME LEFT: " + session.asked);
}

}  // namespace

// ---- stand-ins ------------------------------------------------------------------------------------------------------------------------

#define LIFTED(name) \
    void name(void (*lifted)(void)) { lifted(); }
#define UNREACHED(name) \
    void name(void (*)(void)) { EndProcess(kExitFailed, "reached the host's " #name); }

extern "C" {

void lifted_trap(uint32_t address) {
    char text[80];
    std::snprintf(text, sizeof text, "FAIL: reached 0x%08X, which this test does not run,", address);
    EndProcess(kExitFailed, text + Trail());
}

void sk_menu_reset_rows(void) {}
void sk_menu_stage_rows(const sk_menu_rows*) {}
void sk_runtime_log(const char*) {}
int gfx_inside_draw_sprite(void) { return 1; }
void sk_door_authorize(void) {}
void sk_inventory_loop(void) {}
void sk_exit_text_death(void) {}
void sk_exit_text_ending(void) {}

LIFTED(gfx_blit_prepare)
LIFTED(gfx_blit_build)
LIFTED(gfx_draw_sprite)
LIFTED(gfx_present_screen)
LIFTED(sk_option_adjusted)
LIFTED(sk_inventory_lesson)
LIFTED(hmi_midi_init)
LIFTED(sk_journal_screen)
LIFTED(sk_inventory_screen)
LIFTED(gfx_caption_page)
LIFTED(gfx_caption_glyph)
LIFTED(sos_speech_step)
LIFTED(sos_speech_tick)
LIFTED(sos_speech_session)
LIFTED(sos_digi_position)
LIFTED(sos_digi_bytes_played)
UNREACHED(sk_movie_run)
UNREACHED(sk_movie_frame)
UNREACHED(hmi_midi_driver)
UNREACHED(sos_digi_init_driver)
UNREACHED(sos_digi_uninit_driver)
UNREACHED(sos_digi_caps)
UNREACHED(sos_digi_master_volume)
UNREACHED(sos_digi_start)
UNREACHED(sk_apply_damage)
UNREACHED(sk_party_melee)
UNREACHED(sk_effect_impact)
UNREACHED(sk_monster_damage)
UNREACHED(sk_melee_components)
UNREACHED(sk_monster_strike)
UNREACHED(sk_projectile_hit)

// A save of a player who has music asks for songs: this machine has none playing.
#define SILENT(name, answer) \
    void name(void (*)(void)) { Return(answer); }
SILENT(sos_midi_init_song, 0)
SILENT(sos_midi_start_song, 0)
SILENT(sos_midi_stop_song, 0)
SILENT(sos_midi_uninit_song, 0)
SILENT(sos_midi_set_song_volume, 0)
SILENT(sos_midi_song_done, 1)

// The game's fatal error: it prints the message and ends the program.
void sk_message_error(void (*)(void)) {
    char text[512];
    const char* format = reinterpret_cast<const char*>(dos32_mem(Dword(g_esp + 4)));
    std::snprintf(text, sizeof text, "GAME ERROR: %s", format);
    EndProcess(kExitGameError, text);
}

// The game's question box. A question is answered with No.
void sub_0041B000(void) {
    const uint32_t answer = Dword(g_esp + 4);
    ++g_session->prompts;
    g_session->asked = reinterpret_cast<const char*>(dos32_mem(Dword(g_esp + 8)));
    if (answer) PutDword(answer, 'N');
    Return(0);
}
void sub_00416370(void) { Return(1); }
void sub_00466D10(void) { Return(0); }
void sub_00467520(void) { Return(0); }
void sub_00428EC0(void) { Return(0); }
void sub_0046A560(void) { Return(0); }
void sub_0048C984(void) { Return(0); }
void sub_00469458(void) {
    PutWord(g_eax, g_session->pointer_x);
    PutWord(g_eax + 2, g_session->pointer_y);
    g_esp += 4;
}
void sub_00469B13(void) {
    const uint32_t kept[] = {g_ebx, g_ecx, g_edx, g_esi, g_edi, g_ebp, g_cur_func};
    const int buttons = Drive();
    g_ebx = kept[0], g_ecx = kept[1], g_edx = kept[2], g_esi = kept[3], g_edi = kept[4], g_ebp = kept[5], g_cur_func = kept[6];
    Return(static_cast<uint32_t>(buttons));
}

}  // extern "C"

// ---- the player's computer: the folders of a test and the processes started in them ------------------------------------------------------

namespace {

std::mutex g_results;
int g_checks, g_failures;

void Check(bool ok, const std::string& what) {
    const std::lock_guard<std::mutex> lock(g_results);
    ++g_checks;
    if (ok) return;
    ++g_failures;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
}

int RunProcess(const std::vector<std::string>& arguments) {
    const int limit = 45000;
#ifdef _WIN32
    std::wstring module(32768, L'\0');
    module.resize(GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size())));
    std::wstring command = L"\"" + module + L"\"";
    for (const std::string& argument : arguments) command += L" \"" + sk::PathFromUtf8(argument).wstring() + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) return -1;
    DWORD code = static_cast<DWORD>(-1);
    if (WaitForSingleObject(process.hProcess, static_cast<DWORD>(limit)) != WAIT_OBJECT_0) {
        TerminateProcess(process.hProcess, code);
        WaitForSingleObject(process.hProcess, 10000);
    }
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return static_cast<int>(code);
#else
    std::vector<char*> argv{const_cast<char*>("stonekeep-save-load-flow")};
    for (const std::string& argument : arguments) argv.push_back(const_cast<char*>(argument.c_str()));
    argv.push_back(nullptr);
    const pid_t child = fork();
    if (child == 0) {
        execv("/proc/self/exe", argv.data());
        _exit(127);
    }
    for (int waited = 0; child > 0; waited += 10) {
        int status = 0;
        if (waitpid(child, &status, WNOHANG) == child) return WIFEXITED(status) ? WEXITSTATUS(status) : -2;
        if (waited > limit) kill(child, SIGKILL);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return -1;
#endif
}

struct Edition {
    std::string id, run_as;
    fs::path game;
};

struct Player {
    Edition edition;
    fs::path user;
    std::string who;

    fs::path Saves() const { return user / "saves" / sk::PathFromUtf8(edition.id); }
    fs::path Slot(int slot) const {
        char name[16];
        std::snprintf(name, sizeof name, "game%02d", slot);
        return Saves() / "savegame" / name;
    }
    State Shot(const std::string& name) const { return Unpack(ReadAll(user / "shots" / name)); }
};

struct Ending {
    int code = 0;
    std::string report;
};

using Steps = std::vector<std::string>;

Ending Start(const Player& player, const Steps& steps) {
    static std::atomic<int> count{0};
    const fs::path report = player.user / ("report" + std::to_string(++count));
    std::vector<std::string> arguments = {"--session", sk::PathToUtf8(player.edition.game), sk::PathToUtf8(player.user), player.edition.id, player.edition.run_as, sk::PathToUtf8(report)};
    arguments.insert(arguments.end(), steps.begin(), steps.end());
    Ending ending;
    ending.code = RunProcess(arguments);
    ending.report = ReadAll(report);
    const size_t at = ending.report.rfind("checks ");
    if (at != std::string::npos) {
        const std::lock_guard<std::mutex> lock(g_results);
        g_checks += std::atoi(ending.report.c_str() + at + 7);
    }
    return ending;
}

// A session that must run all its steps; what it reports is part of the test.
void Play(const Player& player, const std::string& when, const Steps& steps) {
    const Ending ending = Start(player, steps);
    const bool good = ending.code == kExitPassed && ending.report.find("failures 0\n") != std::string::npos;
    Check(good, player.who + ", " + when + ": exit " + std::to_string(ending.code) + "\n" + ending.report);
}

void Same(const Player& player, const std::string& before, const std::string& after, const std::string& what) {
    const State a = player.Shot(before), b = player.Shot(after);
    Check(a.size() > 15 && Differences(a, b).empty(), player.who + ", " + what + ": " + Describe(a, b));
}

void CopyTree(const fs::path& from, const fs::path& to) {
    for (const auto& [name, bytes] : Tree(from)) WriteAll(to / sk::PathFromUtf8(name), bytes);
}

std::string NameIn(const fs::path& slot) { return ReadAll(sk::ResolveNoCase(slot, "gameinfo.dat")).c_str(); }

// ---- tests -----------------------------------------------------------------------------------------------------------------------------

// A campaign saved, loaded by another process, played on, saved over and loaded again.
void TestTheWholeCycle(const Player& player) {
    Play(player, "the first session", {"first", "floor", "1", "floor", "2", "adventure", "0", "campaign", "0", "shot", "start", "save", "1", "First", "shot", "saved", "campaign", "0"});
    Same(player, "start", "saved", "saving changes nothing in play");
    Check(NameIn(player.Slot(1)) == "First", player.who + ": the slot has its name");
    const Files first = Tree(player.Slot(1));

    Play(player, "the second session", {"load", "1", "shot", "loaded", "campaign", "0", "save", "2", "Copy", "floor", "4", "adventure", "1", "campaign", "1", "shot", "later", "save", "1", "Second"});
    Same(player, "saved", "loaded", "the campaign after a load in another process");
    const Files copy = Tree(player.Slot(2)), second = Tree(player.Slot(1));
    Check(copy.size() == first.size(), player.who + ": a loaded campaign saves the same files");
    for (const auto& [name, bytes] : first) {
        const auto other = copy.find(name);
        Check(other != copy.end() && other->second.size() == bytes.size(), player.who + ": " + name + " has the same size in the copy");
        if (other != copy.end() && name != "gameinfo.dat" && name != "gameinfo.sav" && name.find(".sav") == std::string::npos)
            Check(other->second == bytes, player.who + ": " + name + " is the same in the copy");
    }
    Check(first.count("imptext.txt") && !first.at("imptext.txt").empty() && first.count("notes.dat") && second.at("inven.txt").size() > first.at("inven.txt").size(),
          player.who + ": the journal's notes are saved, the new ones too");
    Check(second.size() > first.size() && NameIn(player.Slot(1)) == "Second", player.who + ": the slot was saved over");
    const std::set<std::string> changed = Differences(player.Shot("loaded"), player.Shot("later"));
    for (const char* name : {"level", "position", "party", "items", "hand and backpack", "runes", "journal", "creatures", "map", "level objects"})
        Check(changed.count(name) == 1, player.who + ": playing on changes the " + name);

    Play(player, "the third session", {"load", "1", "shot", "loaded again", "campaign", "1", "load", "2", "shot", "other slot", "campaign", "0", "floor", "15", "walk", "U",
                                       "walk", "L", "shot", "walked", "save", "19", "Third"});
    Same(player, "later", "loaded again", "the campaign that was saved over the first one");
    Same(player, "saved", "other slot", "a load over a campaign in play");
    Play(player, "the fourth session", {"load", "19", "shot", "last", "campaign", "0", "walk", "R", "walk", "D"});
    Same(player, "walked", "last", "the campaign saved after walking");
}

// Every floor is left changed; after a load each is found as a session that never ended finds it.
void TestEveryFloor(const Player& player) {
    Steps play = {"first", "mark"}, again = {"save", "0", "Tour"}, load = {"load", "0"};
    const int floors = fe_progression_count();
    for (int i = 1; i < floors; ++i) play.insert(play.end(), {"floor", std::to_string(fe_progression_at(i)), "mark"});
    for (int i = 0; i < floors; ++i) {
        const std::string floor = std::to_string(fe_progression_at(i));
        again.insert(again.end(), {"floor", floor, "marked", "shot", "stayed " + floor});
        load.insert(load.end(), {"floor", floor, "marked", "shot", "loaded " + floor});
    }
    play.insert(play.end(), again.begin(), again.end());
    Play(player, "a visit to every floor", play);
    Check(Tree(player.Slot(0)).size() >= static_cast<size_t>(floors) + 4, player.who + ": the save holds every floor");
    Play(player, "the same visit after a load", load);
    for (int i = 0; i < floors; ++i) {
        const std::string floor = std::to_string(fe_progression_at(i));
        Same(player, "stayed " + floor, "loaded " + floor, "floor " + floor);
    }
}

// Before 0.1.2 the game wrote straight into the slot; 0.1.2 refused every save and left the slot as it was.
void TestSavesOfEarlierVersions(const Player& player) {
    Play(player, "a save as 0.1.0 and 0.1.1 wrote it", {"unguarded", "first", "adventure items", "0", "shot", "old", "save", "3", "Old"});
    const Files old = Tree(player.Slot(3));
    Play(player, "a save refused as in 0.1.2", {"load", "3", "shot", "old loaded", "word", "69A325", "77", "refuse", "1", "save", "3", "Refused", "refuse", "0", "close", "walk", "U"});
    Same(player, "old", "old loaded", "a save of 0.1.0 and 0.1.1");
    Check(Tree(player.Slot(3)) == old, player.who + ": a refused save leaves the earlier one byte for byte");
    Play(player, "the load after it", {"load", "3", "shot", "old kept", "save", "3", "New", "load", "3", "shot", "converted"});
    Same(player, "old", "old kept", "the earlier save after a refused one");
    Same(player, "old", "converted", "an earlier version's save, saved again");
}

void TestInterruptedSaves(const Player& player) {
    Play(player, "the save before", {"first", "adventure items", "0", "shot", "earlier", "save", "4", "Earlier"});
    const Files earlier = Tree(player.Slot(4));
    const Steps interrupted = {"load", "4", "walk", "U", "adventure items", "1", "shot", "newer", "abandon", "save", "4", "Newer"};
    Play(player, "a program that ends during a save", interrupted);
    Check(Tree(player.Slot(4)) == earlier && !Tree(player.Saves() / "pending" / "game04").empty(), player.who + ": the new files are beside the slot");
    Play(player, "the start after it", {"load", "4", "shot", "recovered"});
    Same(player, "earlier", "recovered", "an unconfirmed save is dropped");
    Check(Tree(player.Saves() / "pending").empty(), player.who + ": nothing is left pending");
    Play(player, "a program that ends during a save again", interrupted);
    WriteAll(player.Saves() / "pending" / "game04.complete", "");
    Play(player, "the start after the save was confirmed", {"load", "4", "shot", "finished", "walk", "R"});
    Same(player, "newer", "finished", "a confirmed save is finished by the next start");
}

void TestDamagedSaves(const Player& player) {
    Play(player, "a good save", {"first", "floor", "1", "floor", "2", "mark", "shot", "good", "save", "0", "Good"});
    const Files good = Tree(player.Slot(0));
    const auto damaged = [&](int slot, const std::string& name, const std::function<void(std::string&)>& change) {
        CopyTree(player.Slot(0), player.Slot(slot));
        std::string bytes = ReadAll(player.Slot(slot) / name);
        if (change) {
            change(bytes);
            WriteAll(player.Slot(slot) / name, bytes);
        } else {
            fs::remove(player.Slot(slot) / name);
        }
    };
    struct Case {
        int slot, code;
        const char *file, *what, *says;
        std::function<void(std::string&)> change;
    };
    const Case refused[] = {
        {1, kExitGameError, "gameinfo.sav", "a wrong type", "BAD TYPE", [](std::string& bytes) { bytes[0] = 9; }},
        {2, kExitGameError, "gameinfo.sav", "a wrong version", "BAD MAZE VERSION", [](std::string& bytes) { bytes[2] = '9'; }},
        {3, kExitLeft, "gameinfo.sav", "half its bytes", "Cannot read from file", [](std::string& bytes) { bytes.resize(bytes.size() / 2); }},
        {4, kExitLeft, "gameinfo.sav", "no bytes", "Cannot read from file", [](std::string& bytes) { bytes.clear(); }},
        {5, kExitLeft, "level02.sav", "half its bytes", "Cannot read from file", [](std::string& bytes) { bytes.resize(bytes.size() / 2); }},
        {6, kExitLeft, "level02.sav", "no bytes", "Cannot read from file", [](std::string& bytes) { bytes.clear(); }},
    };
    for (const Case& test : refused) {
        damaged(test.slot, test.file, test.change);
        const Files before = Tree(player.Slot(test.slot));
        const Ending ending = Start(player, {"load", std::to_string(test.slot), "shot", "never"});
        const std::string who = player.who + ", " + test.file + " with " + test.what;
        Check(ending.code == test.code && ending.report.find(test.says) != std::string::npos, who + ": the game says it and stops: exit " + std::to_string(ending.code) + "\n" + ending.report);
        Check(!fs::exists(player.user / "shots" / "never"), who + " never comes into play");
        Check(Tree(player.Slot(test.slot)) == before, who + ": the slot is as it was");
    }
    damaged(7, "gameinfo.sav", nullptr);
    damaged(8, "level02.sav", nullptr);
    for (const char* name : {"runes.dat", "bmap.dat", "inven.txt", "gameinfo.dat"}) damaged(9, name, nullptr);
    Play(player, "slots with files missing", {"no-load", "10", "no-load", "7", "load", "8", "shot", "no floor", "load", "9", "shot", "no lists", "load", "0", "marked", "shot", "good again"});
    Check(Differences(player.Shot("good"), player.Shot("no floor")).count("map") == 1, player.who + ": a floor without its file is seen to be another");
    Same(player, "good", "good again", "a good save after the damaged ones");
    Check(Tree(player.Slot(0)) == good, player.who + ": the good slot is as it was");
}

// SK-XWQ7R8: slots 0 to 3 of an earlier version, a campaign on floor 12, saved over and saved anew. A save holds seven files and one
// for each floor visited, all of them new in the pending folder.
void TestALateCampaign(const Player& player) {
    constexpr int kFloor12 = 12, kLevel12 = 15; // positions in the progression
    constexpr size_t kAtFloor12 = 7 + kFloor12 + 1, kAtLevel12 = 7 + kLevel12 + 1;
    const auto visit = [](Steps& steps, int from, int to, const char* then) {
        for (int i = from; i <= to; ++i) steps.insert(steps.end(), {"floor", std::to_string(fe_progression_at(i)), then});
    };
    const auto files = [&](int slot, size_t expected) {
        const size_t found = Tree(player.Slot(slot)).size();
        Check(found == expected, player.who + ": slot " + std::to_string(slot) + " holds " + std::to_string(found) + " files, not " + std::to_string(expected));
    };

    Steps play = {"unguarded", "first", "adventure items", "0", "mark"};
    visit(play, 1, kFloor12, "mark");
    play.insert(play.end(), {"shot", "floor 12"});
    for (int slot = 0; slot < 4; ++slot) play.insert(play.end(), {"save", std::to_string(slot), "Slot" + std::to_string(slot)});
    Play(player, "a campaign down to floor 12, saved as 0.1.1 wrote it", play);
    for (int slot = 0; slot < 4; ++slot) files(slot, kAtFloor12);
    const Files second = Tree(player.Slot(2)), third = Tree(player.Slot(3));

    Play(player, "an overwrite after a restart", {"load", "0", "shot", "floor 12 loaded", "save", "0", "Again"});
    Same(player, "floor 12", "floor 12 loaded", "the campaign on floor 12");
    Check(NameIn(player.Slot(0)) == "Again", player.who + ": the slot was saved over");
    files(0, kAtFloor12);

    Steps further = {"load", "0", "save", "4", "New"};
    visit(further, kFloor12 + 1, kLevel12, "mark");
    further.insert(further.end(), {"shot", "level12", "save", "1", "Over"});
    Play(player, "a new slot, then further down", further);
    files(4, kAtFloor12);
    files(1, kAtLevel12);
    Check(Tree(player.Slot(2)) == second && Tree(player.Slot(3)) == third, player.who + ": the other slots are byte for byte as they were");

    Steps back = {"load", "1", "shot", "level12 loaded"};
    visit(back, 0, kLevel12, "marked");
    back.insert(back.end(), {"load", "4", "shot", "new slot", "load", "3", "shot", "other slot"});
    Play(player, "both campaigns after another restart", back);
    Same(player, "level12", "level12 loaded", "the slot saved over further down");
    Same(player, "floor 12", "new slot", "the new slot");
    Same(player, "floor 12", "other slot", "a slot of the earlier version");
}

// One wrong value at a time, in memory and in the files, must be told by its name.
void TestWrongStatesAreSeen(const Player& player) {
    Play(player, "a save to damage", {"first", "adventure items", "0", "save", "0", "True", "walk", "U", "adventure items", "1", "save", "1", "Other"});
    const std::pair<const char*, const char*> wrong[] = {
        {"69C6A0", "level"}, {"69C69A", "position"}, {"69C6AE", "orientation"}, {"69A325", "party"}, {"69A301", "party"}, {"69A329", "party"},
        {"63B8C8", "characters"}, {"6624B4", "equipment"}, {"67E2FA", "items"}, {"69C6A8", "hand and backpack"}, {"69C678", "hand and backpack"},
        {"69C806", "keyrings"}, {"69C192", "runes"}, {"69C6AC", "journal"}, {"6980F2", "campaign events"}, {"69C2EA", "campaign events"},
        {"67723E", "creatures"}, {"695210", "level objects"}, {"675F38", "level objects"}};
    Steps steps = {"load", "0", "shot", "wrong 0"};
    int count = 0;
    for (const auto& [address, name] : wrong) steps.insert(steps.end(), {"word", address, "-21555", "shot", "wrong " + std::to_string(++count), "back"});
    steps.insert(steps.end(), {"shot", "right"});
    Play(player, "a load restored wrong on purpose", steps);
    Same(player, "wrong 0", "right", "the values put back");
    for (int i = 1; i <= count; ++i) {
        const std::set<std::string> seen = Differences(player.Shot("wrong 0"), player.Shot("wrong " + std::to_string(i)));
        Check(seen == std::set<std::string>{wrong[i - 1].second}, player.who + ": a wrong word at 0x" + wrong[i - 1].first + " is seen as " + wrong[i - 1].second);
    }

    std::string party = ReadAll(player.Slot(0) / "gameinfo.sav"), floor = ReadAll(player.Slot(0) / "level01a.sav");
    party[15 + kHealth] = static_cast<char>(party[15 + kHealth] + 1);
    CopyTree(player.Slot(0), player.Slot(2));
    WriteAll(player.Slot(2) / "gameinfo.sav", party);
    floor[11 + 5 * kCellBytes + 9] = static_cast<char>(floor[11 + 5 * kCellBytes + 9] ^ 0x40);
    CopyTree(player.Slot(0), player.Slot(3));
    WriteAll(player.Slot(3) / "level01a.sav", floor);
    CopyTree(player.Slot(0), player.Slot(4));
    WriteAll(player.Slot(4) / "gameinfo.sav", ReadAll(player.Slot(1) / "gameinfo.sav"));
    Play(player, "saves with a wrong byte", {"load", "0", "shot", "true", "load", "2", "shot", "health", "load", "3", "shot", "cell", "load", "4", "shot", "mixed"});
    Check(Differences(player.Shot("true"), player.Shot("health")) == std::set<std::string>{"party"}, player.who + ": one point of health in the file is seen");
    Check(Differences(player.Shot("true"), player.Shot("cell")) == std::set<std::string>{"map"}, player.who + ": one bit of a cell in the file is seen");
    const std::set<std::string> mixed = Differences(player.Shot("true"), player.Shot("mixed"));
    Check(mixed.count("party") && mixed.count("items") && mixed.count("position"), player.who + ": another save's party is seen");
}

// Two editions in one user folder, each with its own campaign in the same slot, and a slot beside it.
void TestSlotsAndEditionsAreApart(const Player& player, const Edition& other) {
    Player second = player;
    second.edition = other;
    second.who = player.who + " and " + other.id;
    Play(player, "the first edition", {"first", "adventure items", "0", "shot", "own", "save", "0", "Own", "walk", "U", "save", "1", "Beside"});
    const Files own = Tree(player.Slot(0)), beside = Tree(player.Slot(1));
    Play(second, "the second edition", {"first", "adventure items", "1", "walk", "U", "shot", "other", "save", "0", "Other", "no-load", "1", "load", "0", "shot", "other loaded"});
    Same(second, "other", "other loaded", "the second edition's campaign");
    Check(Tree(player.Slot(0)) == own && Tree(player.Slot(1)) == beside, second.who + ": the first edition's slots are as they were");
    const Files others = Tree(second.Slot(0));
    Play(player, "the first edition again", {"load", "0", "shot", "own loaded", "save", "1", "Over"});
    Same(player, "own", "own loaded", "the first edition's campaign");
    Check(Tree(player.Slot(0)) == own && Tree(second.Slot(0)) == others && Tree(player.Slot(1)) != beside, second.who + ": a save changes only its slot");
}

// Saves the player of this computer made, when there are any; they are read once and used as copies.
void TestSavesOfThisComputer(const Player& player, const std::vector<fs::path>& slots) {
    Steps steps;
    for (size_t i = 0; i < slots.size(); ++i) {
        CopyTree(slots[i], player.Slot(static_cast<int>(i)));
        const std::string slot = std::to_string(i), copy = std::to_string(10 + i);
        steps.insert(steps.end(), {"load", slot, "shot", "real " + slot, "save", copy, "Copy", "shot", "after " + slot, "load", copy, "shot", "copy " + slot});
    }
    Play(player, "saves made in play", steps);
    for (size_t i = 0; i < slots.size(); ++i) {
        const std::string slot = std::to_string(i);
        Same(player, "real " + slot, "after " + slot, "saving save " + slot + " made in play");
        Same(player, "real " + slot, "copy " + slot, "save " + slot + " made in play, saved again");
    }
}

std::vector<Edition> PreparedEditions() {
    std::vector<Edition> editions;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(fs::path(STONEKEEP_SOURCE_DIR) / "game" / "prepared", ec)) {
        const std::string id = sk::PathToUtf8(entry.path().filename());
        const sk::GameVersion* version = sk::FindVersion(id);
        if (version && fs::exists(sk::ResolveNoCase(entry.path(), "CD/DATA"), ec)) editions.push_back({id, version->run_as, entry.path()});
    }
    std::sort(editions.begin(), editions.end(), [](const Edition& a, const Edition& b) { return a.id < b.id; });
    return editions;
}

std::vector<fs::path> SavesOfThisComputer(const std::string& edition) {
    std::vector<fs::path> slots;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(fs::path(STONEKEEP_SOURCE_DIR) / "user" / "saves" / edition / "savegame", ec))
        if (fs::exists(sk::ResolveNoCase(entry.path(), "gameinfo.sav"), ec) && slots.size() < 6) slots.push_back(entry.path());
    std::sort(slots.begin(), slots.end());
    return slots;
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    std::vector<std::string> arguments;
    int count = 0;
    if (wchar_t** const wide = CommandLineToArgvW(GetCommandLineW(), &count)) {
        for (int i = 1; i < count; ++i) arguments.push_back(sk::PathToUtf8(fs::path(wide[i])));
        LocalFree(wide);
    }
    (void)argc, (void)argv;
#else
    std::vector<std::string> arguments(argv + 1, argv + argc);
#endif
    if (arguments.size() > 6 && arguments[0] == "--session") return RunSession(arguments);

    const std::vector<Edition> editions = PreparedEditions();
    if (editions.empty()) {
        std::fprintf(stderr, "no prepared edition in game/prepared: import one first\n");
        return 1;
    }
    isolation::TestTemporaryRoot temporary("sk-save-load-flow", STONEKEEP_SOURCE_DIR);
    const fs::path base = temporary.path();
    std::map<std::string, std::string> original;
    for (const Edition& edition : editions) original.merge(Stamp(edition.game));
    const auto player = [&](const std::string& folder, const Edition& edition) { return Player{edition, base / sk::PathFromUtf8(folder), folder + " (" + edition.id + ")"}; };

    std::deque<std::function<void()>> tests;
    const Edition& main_edition = editions.front();
    tests.push_back([&] { TestEveryFloor(player("every floor", main_edition)); });
    tests.push_back([&] { TestALateCampaign(player("late campaign", main_edition)); });
    tests.push_back([&] { TestDamagedSaves(player("damaged", main_edition)); });
    tests.push_back([&] { TestTheWholeCycle(player("plain", main_edition)); });
    const char* const folders[] = {"with several  spaces", "K\xC3\xB6nig stra\xC3\x9Fzug", "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 \xE6\xB5\x8B\xE8\xAF\x95"};
    for (size_t i = 0; i < std::max<size_t>(3, editions.size() - 1); ++i)
        tests.push_back([&, i] { TestTheWholeCycle(player(folders[i % 3], editions[(i + 1) % editions.size()])); });
    tests.push_back([&] { TestSavesOfEarlierVersions(player("earlier versions", main_edition)); });
    tests.push_back([&] { TestInterruptedSaves(player("interrupted", main_edition)); });
    tests.push_back([&] { TestWrongStatesAreSeen(player("wrong on purpose", main_edition)); });
    Edition beside = editions.size() > 1 ? editions[1] : main_edition;
    if (editions.size() == 1) beside.id = "another-edition";
    tests.push_back([&, beside] { TestSlotsAndEditionsAreApart(player("two editions", main_edition), beside); });
    size_t real = 0;
    for (const Edition& edition : editions) {
        const std::vector<fs::path> slots = SavesOfThisComputer(edition.id);
        real += slots.size();
        if (!slots.empty()) tests.push_back([&, slots, edition] { TestSavesOfThisComputer(player("made in play " + edition.id, edition), slots); });
    }

    std::vector<std::thread> workers;
    std::mutex queue;
    for (int i = 0; i < 2; ++i) {
        workers.emplace_back([&] {
            for (;;) {
                std::function<void()> test;
                {
                    const std::lock_guard<std::mutex> lock(queue);
                    if (tests.empty()) return;
                    test = std::move(tests.front());
                    tests.pop_front();
                }
                test();
            }
        });
    }
    for (std::thread& worker : workers) worker.join();

    std::map<std::string, std::string> after;
    for (const Edition& edition : editions) after.merge(Stamp(edition.game));
    Check(original == after, "the original data is as it was");
    std::printf("save and load flow tests: %d checks, %d failures; %zu prepared editions, %zu saves made in play\n", g_checks, g_failures, editions.size(), real);
    if (!temporary.Cleanup()) {
        std::fprintf(stderr, "the temporary folder was not removed\n");
        return 1;
    }
    return g_failures == 0 ? 0 : 1;
}
