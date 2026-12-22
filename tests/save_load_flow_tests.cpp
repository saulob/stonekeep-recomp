// The whole cycle a player makes: the recompiled program from its entry point, a campaign, the Save screen, the end of the process, and in
// another process the Load screen and the game's own loop, on the prepared game data (read only), the real dos32.c, redirect and save guard.
// Stand-ins: the mouse, sound, movies, the dungeon picture, the question box, the frame limiter and the creatures' own turns.
// With --french the original French CD is imported by the product's own importer into a temporary folder and played there.
// The text a start prepares, what a write in the game's folder means and the inventory panel's input are the program's own code.
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/discovery.h"
#include "core/game_text.h"
#include "core/game_version.h"
#include "core/ini.h"
#include "core/install.h"
#include "core/paths.h"
#include "core/save_guard.h"
#include "core/save_vfs.h"
#include "core/sha256.h"
#include "core/text_language.h"
#include "dos32.h"
#include "support/dos32_host.h"
#include "support/french_release.h"
#include "support/test_isolation.h"

#ifdef _WIN32
#include <shellapi.h>
#else
#include <csignal>
#include <linux/magic.h>
#include <sys/vfs.h>
#include <sys/wait.h>
#endif

#include "text_setup.h"

extern "C" {
#include "floor_entry.h"
#include "gamepad.h"
#include "inventory_hook.h"
#include "journal_state.h"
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
void sub_0043F862(void);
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
constexpr uint32_t kHasJournal = 0x69C6AC, kEffect = 0x69C442;
constexpr int kSpeechOver = 0x43, kLessonSpeech = 0x3D;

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

// A visit to the inventory or the journal: opened with its key (the first lesson by the game itself), left as `how` says, and play goes on.
struct Visit {
    std::string how; // empty: none
    bool journal = false, was_open = false;
    int polls = 0;
    uint32_t inventories = 0, journals = 0;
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
    Visit visit;
    std::string program;
    bool own_folder = false, marker = false;
    const dos32_virtual_files* text = nullptr;
    bool composed = false; // the text of another language than the release's
    std::set<std::string> text_read;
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
    if (mapped.redirected) return mapped.path;
    const std::string relative = sk::RelativeToGame(g_session->roots.game, path);
    const sk::OwnWrite kind = sk::ClassifyOwnWrite(g_session->roots.game, g_session->program, relative, static_cast<sk::PathOp>(op));
    if (kind == sk::OwnWrite::kUnexpected) EndProcess(kExitFailed, std::string("the game would write in its own folder: ") + path);
    if (kind == sk::OwnWrite::kNone) return mapped.path;
    if (op == DOS32_PATH_DELETE || g_session->own_folder) {
        g_session->marker = g_session->marker || kind == sk::OwnWrite::kFirstRunMarker;
        return mapped.path;
    }
    // The folder of game/prepared is only read, played before or not.
    std::snprintf(buf, size, "%s", sk::PathToUtf8(g_session->report.parent_path() / sk::PathFromUtf8(relative)).c_str());
    return buf;
}
void* OpenText(const char* path, uint64_t* size) {
    void* const file = g_session->text->open(path, size);
    if (file) g_session->text_read.insert(Lower(sk::PathToUtf8(sk::PathFromUtf8(sk::RelativeToGame(g_session->roots.game, path)))));
    return file;
}
dos32_virtual_files g_noted_text;

// The text the program prepares at every start, noting which of its files the game opens.
void SetUpText(const std::string& edition, const std::string& chosen) {
    const sk::TextSetup setup = sk::SetUpText(edition, chosen, g_session->roots.game);
    g_session->composed = setup.language != setup.edition_language;
    Expect(chosen.empty() || setup.language == chosen, "the chosen text language is composed: " + chosen);
    Expect(!setup.menu_labels.empty(), "the menus have their labels in " + setup.language);
    if (!setup.voices_index.empty()) g_session->roots.voices_index = setup.voices_index;
    if (!setup.files) return;
    g_session->text = setup.files;
    g_noted_text = *setup.files;
    g_noted_text.open = OpenText;
    dos32_virtual = &g_noted_text;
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

std::string Trail();

// ---- the inventory and the journal --------------------------------------------------------------------------------------------------------

void StartVisit(bool journal, const std::string& how) {
    Session& s = *g_session;
    s.visit = {};
    s.visit.how = how;
    s.visit.journal = journal;
    sk_inventory_screen_active(&s.visit.inventories);
    sk_journal_screen_active(&s.visit.journals, nullptr);
    if (how != "lesson") Type(journal ? 9 : 'i');
}

// One look of the game at the mouse while a visit lasts. The panel's part is what InventoryUpdate and InventoryCommand do.
void GoOnVisiting() {
    Session& s = *g_session;
    Visit& v = s.visit;
    uint32_t inventories = 0, journals = 0;
    const bool inventory = sk_inventory_screen_active(&inventories) != 0, journal = sk_journal_screen_active(&journals, nullptr) != 0;
    const bool open = v.journal ? journal : inventory;
    const std::string who = std::string(v.journal ? "the journal" : "the inventory") + " (" + v.how + ")";
    ++v.polls;
    if (v.polls > 4000) EndProcess(kExitFailed, "FAIL: " + who + (v.was_open ? " does not close," : " does not open,") + Trail());
    if (!v.was_open) {
        if (!open) return;
        v.was_open = true;
        v.polls = 0;
    }
    if (open) {
        Expect((sk_inventory_lesson_screen() != 0) == (v.how == "lesson"), who + ": the lesson keeps the classic screen, no other opening does");
        const bool modern = v.how.rfind("modern", 0) == 0 || (v.how == "switch" && (v.polls < 8 || v.polls >= 16)) || (v.how == "back to classic" && v.polls < 8);
        sk_inventory_engage(modern);
        if (v.polls < 24 || v.polls % 24) return;
        if (!modern) {
            PressKey(kEscape);
            return;
        }
        inv_snapshot_t snapshot;
        inv_queue_t queue = {};
        Expect(sk_inventory_acquire(&snapshot) != 0 && snapshot.valid, who + ": the panel reads the backpack");
        inv_ui_t panel = {};
        inv_command_t command = {};
        const int order[INV_MAX] = {};
        inv_ui_open(&panel);
        if (v.how == "modern pad") inv_ui_pad(&panel, 0, order, SK_PAD_BIT_B, &command);
        else inv_ui_key(&panel, 0, order, kEscape, 1, 0, &command);
        Expect(command.cmd == INV_CMD_CLOSE && inv_queue_close(&queue) != 0, who + ": the panel closes the screen");
        sk_inventory_submit(&queue);
        return;
    }
    sk_inventory_engage(0);
    if (journal) {
        Expect(false, who + ": closing it opens the journal");
        PressKey(kEscape);
        return;
    }
    if (!s.in_game || s.idle < 2 * kSettled) return;
    Expect(inventories == v.inventories + (v.journal ? 0u : 1u), who + ": the inventory opened as often as it was asked for");
    Expect(journals == v.journals + (v.journal ? 1u : 0u), who + ": the journal opened as often as it was asked for");
    Expect((sk_inventory_lesson_over() != 0) == (v.how == "lesson"), who + ": only the campaign's first lesson is a lesson");
    v.how.clear();
}

// ---- the steps ----------------------------------------------------------------------------------------------------------------------

// Steps that need no input are done at once; the others leave theirs in the queue.
void RunSteps() {
    Session& s = *g_session;
    while (s.inputs.empty() && !s.until_game && s.visit.how.empty()) {
        if (s.next >= s.steps.size()) EndProcess(kExitPassed, "done");
        const std::string step = TakeStep();
        if (step == "first") {
            Expect(s.in_game && Word(kFloor) == 15 && Word(kX) == 3 && Word(kY) == 16 && Word(kFacing) == 2, "without saves the program starts the campaign on level01a");
        } else if (step == "lesson") {
            // Speech is a stand-in here: the cell's script is told that Thera's is over, as the game does.
            StartVisit(false, "lesson");
            PutWord(kEffect, kLessonSpeech);
            g_eax = kSpeechOver;
            Call(sub_0043F862);
        } else if (step == "inventory") {
            StartVisit(false, TakeStep());
        } else if (step == "journal") {
            PutWord(kHasJournal, 1);
            StartVisit(true, "classic");
        } else if (step == "marker") {
            const bool made = TakeNumber() != 0;
            Expect(s.marker == made, made ? "the first run leaves its marker" : "a later run leaves no marker");
        } else if (step == "text") {
            // With the completed caption font in both copies of GROUP24.
            const std::set<std::string> all = {"cd\\data\\group24", "data\\group24", "patch\\bookfont.mmp", "patch\\bookint.enc",
                                               "patch\\menufont.mmp"};
            std::string read;
            for (const std::string& name : s.text_read) read += " " + name;
            // A composed language also brings the dialogues, the word pictures and the caption font.
            const bool right = s.composed ? std::includes(s.text_read.begin(), s.text_read.end(), all.begin(), all.end()) : s.text_read == all;
            Expect(right, "the game reads the prepared book and both fonts:" + read);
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
    if (s.inputs.empty() && !s.visit.how.empty()) {
        GoOnVisiting();
        return 0;
    }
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
    session.program = arguments.at(4);
    session.own_folder = session.steps.front() == "own folder";
    if (session.own_folder) session.steps.erase(session.steps.begin());
    std::string chosen;
    if (session.steps.front() == "language") {
        chosen = session.steps.at(1);
        session.steps.erase(session.steps.begin(), session.steps.begin() + 2);
    }
    session.roots = sk::SaveRoots{game, user / "config" / sk::PathFromUtf8(edition), user / "saves" / sk::PathFromUtf8(edition), user / "cache" / sk::PathFromUtf8(edition), {}};
    std::string error;
    sk::RecoverSaves(session.roots.saves_dir, &error);
    Expect(error.empty(), "the start settles what an earlier session left: " + error);
    WriteAll(session.roots.config_dir / "CONFIG", kConfig);

    SetUpText(edition, chosen);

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
void sk_exit_text_death(void) {}
void sk_exit_text_ending(void) {}

LIFTED(gfx_blit_prepare)
LIFTED(gfx_blit_build)
LIFTED(gfx_draw_sprite)
LIFTED(gfx_present_screen)
LIFTED(sk_option_adjusted)
LIFTED(hmi_midi_init)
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

// Keeps the game's own names (level02.SAV): the redirected lookup is case sensitive on Linux.
void CopyTree(const fs::path& from, const fs::path& to) {
    fs::create_directories(to);
    fs::copy(from, to, fs::copy_options::recursive | fs::copy_options::overwrite_existing);
}

fs::path SaveFile(const Player& player, int slot, const std::string& name) { return sk::ResolveNoCase(player.Slot(slot), name); }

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
    // SK-R9HXME: eight files, each new in the pending folder, made 0.1.2 count "8 failed file operations".
    Check(old.size() == 8, player.who + ": a save before the first stairs holds " + std::to_string(old.size()) + " files");
    Play(player, "a save refused as in 0.1.2", {"load", "3", "shot", "old loaded", "word", "69A325", "77", "refuse", "1", "save", "3", "Refused", "refuse", "0", "close", "walk", "U"});
    Same(player, "old", "old loaded", "a save of 0.1.0 and 0.1.1");
    Check(Tree(player.Slot(3)) == old, player.who + ": a refused save leaves the earlier one byte for byte");
    Play(player, "the load after it", {"load", "3", "shot", "old kept", "save", "3", "New", "load", "3", "shot", "converted"});
    Same(player, "old", "old kept", "the earlier save after a refused one");
    Same(player, "old", "converted", "an earlier version's save, saved again");
    Check(NameIn(player.Slot(3)) == "New" && Tree(player.Slot(3)).size() == old.size(), player.who + ": the existing slot was saved over");
}

size_t Entries(const fs::path& folder) {
    std::error_code ec;
    return static_cast<size_t>(std::distance(fs::directory_iterator(folder, ec), fs::directory_iterator()));
}

// No two entries that DOS would take for one.
bool NoTwinNames(const fs::path& folder) {
    std::set<std::string> names;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(folder, ec))
        if (!names.insert(Lower(sk::PathToUtf8(entry.path().filename()))).second) return false;
    return !ec;
}

void Rename(const fs::path& from, const fs::path& to) {
    const fs::path aside = from.parent_path() / "renaming";
    fs::rename(from, aside);
    fs::rename(aside, to);
}

// Saves brought in under other names: upper case as a DOS installation's, lower case as the Save Editor imports them.
void TestSavesWithOtherCasing(const Player& player) {
    Play(player, "a save to bring in", {"first", "floor", "1", "floor", "2", "mark", "adventure items", "0", "save", "0", "Mine"});
    Play(player, "the save as it is", {"load", "0", "shot", "own", "floor", "1", "shot", "own floor"});
    const std::pair<int, bool> brought[] = {{1, true}, {2, false}};
    for (const auto& [slot, upper] : brought) {
        fs::create_directories(player.Slot(slot));
        for (const auto& entry : fs::directory_iterator(player.Slot(0))) {
            std::string name = sk::PathToUtf8(entry.path().filename());
            for (char& c : name) c = static_cast<char>(upper ? std::toupper(static_cast<unsigned char>(c)) : std::tolower(static_cast<unsigned char>(c)));
            fs::copy_file(entry.path(), player.Slot(slot) / sk::PathFromUtf8(name));
        }
    }
    for (const auto& [slot, upper] : brought) {
        const std::string number = std::to_string(slot), what = upper ? "upper-case names" : "lower-case names";
        Play(player, "a save with " + what, {"load", number, "shot", "brought", "floor", "1", "shot", "brought floor", "load", number, "save", number, "Again",
                                              "load", number, "shot", "brought again"});
        Same(player, "own", "brought", "a save with " + what);
        Same(player, "own floor", "brought floor", "another floor of a save with " + what);
        Same(player, "own", "brought again", "a save with " + what + ", saved over");
        Check(Entries(player.Slot(slot)) == Entries(player.Slot(0)) && NameIn(player.Slot(slot)) == "Again",
              player.who + ": " + what + " saved over leave one file of each name");
    }
    Rename(player.Slot(1), player.Slot(1).parent_path() / "GAME01");
    Rename(player.Saves() / "savegame", player.Saves() / "SAVEGAME");
    Play(player, "a whole SAVEGAME folder brought in", {"load", "1", "shot", "folders", "save", "1", "Third", "load", "1", "shot", "folders again"});
    Same(player, "own", "folders", "a save in upper-case folders");
    Same(player, "own", "folders again", "a save in upper-case folders, saved over");
    const fs::path savegame = sk::ResolveNoCase(player.Saves(), "savegame");
    Check(NoTwinNames(player.Saves()) && NoTwinNames(savegame) && NameIn(sk::ResolveNoCase(savegame, "game01")) == "Third",
          player.who + ": no second folder is made beside an upper-case one");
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
        const fs::path file = SaveFile(player, slot, name);
        std::string bytes = ReadAll(file);
        Check(!bytes.empty() || name == "inven.txt", player.who + ": the save has " + name);
        if (change) {
            change(bytes);
            WriteAll(file, bytes);
        } else {
            fs::remove(file);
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

    std::string party = ReadAll(SaveFile(player, 0, "gameinfo.sav")), floor = ReadAll(SaveFile(player, 0, "level01a.sav"));
    party[15 + kHealth] = static_cast<char>(party[15 + kHealth] + 1);
    CopyTree(player.Slot(0), player.Slot(2));
    WriteAll(SaveFile(player, 2, "gameinfo.sav"), party);
    floor[11 + 5 * kCellBytes + 9] = static_cast<char>(floor[11 + 5 * kCellBytes + 9] ^ 0x40);
    CopyTree(player.Slot(0), player.Slot(3));
    WriteAll(SaveFile(player, 3, "level01a.sav"), floor);
    CopyTree(player.Slot(0), player.Slot(4));
    WriteAll(SaveFile(player, 4, "gameinfo.sav"), ReadAll(SaveFile(player, 1, "gameinfo.sav")));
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
    for (size_t i = 0; i < slots.size(); ++i) CopyTree(slots[i], player.Slot(static_cast<int>(i)));
    // A session for each save: its length, and so its time limit, does not depend on how many this computer has.
    for (size_t i = 0; i < slots.size(); ++i) {
        const std::string slot = std::to_string(i), copy = std::to_string(10 + i);
        Play(player, "save " + slot + " made in play", {"load", slot, "shot", "real " + slot, "save", copy, "Copy", "shot", "after " + slot, "load", copy, "shot", "copy " + slot});
        Same(player, "real " + slot, "after " + slot, "saving save " + slot + " made in play");
        Same(player, "real " + slot, "copy " + slot, "save " + slot + " made in play, saved again");
        Play(player, "save " + slot + " saved over", {"load", slot, "save", slot, "Over", "load", slot, "shot", "over " + slot});
        Same(player, "real " + slot, "over " + slot, "save " + slot + " made in play, saved over");
        Check(NameIn(player.Slot(static_cast<int>(i))) == "Over", player.who + ": save " + slot + " made in play was saved over");
    }
}

// Every way out of the inventory and the journal ends in play: 0.1.2 left Modern Inventory with the journal's click.
void TestInventoryAndJournal(const Player& player) {
    Play(player, "the inventory and the journal", {"first", "lesson", "adventure items", "0", "shot", "before", "inventory", "classic", "inventory", "modern", "inventory", "switch",
                                                  "inventory", "back to classic", "inventory", "modern pad", "shot", "after", "walk", "U", "journal", "inventory", "modern", "walk", "L", "journal", "save", "0", "After"});
    const std::set<std::string> changed = Differences(player.Shot("before"), player.Shot("after"));
    for (const char* name : {"level", "position", "orientation", "party", "equipment", "items", "hand and backpack", "keyrings", "runes", "journal", "map"})
        Check(changed.count(name) == 0, player.who + ": opening and closing the inventory leaves as it was: " + name);
    Play(player, "the same after a load", {"load", "0", "inventory", "modern", "journal", "inventory", "classic", "walk", "R"});
}

// The text of another language over a release, as Gameplay > Language gives it to the program.
void TestTextLanguage(const Player& player, const std::string& language) {
    Play(player, "text in " + language, {"language", language, "first", "lesson", "walk", "U", "inventory", "modern", "journal", "save", "0", "Texte", "text"});
    Play(player, "a load with text in " + language, {"language", language, "load", "0", "journal", "walk", "R", "text"});
    Play(player, "the save without it", {"load", "0", "walk", "L"});
}

// ---- the French release ------------------------------------------------------------------------------------------------------------------

std::map<std::string, std::string> Digests(const fs::path& root) {
    std::map<std::string, std::string> found;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code status;
        std::string digest;
        if (it->is_regular_file(status)) Check(sk::Sha256File(it->path(), &digest), "a file of the CD is read");
        found[sk::PathToUtf8(it->path())] = digest;
    }
    return found;
}

// The release's own text is served with every glyph its dialogue uses, and the installed font keeps its empty cell.
void TestPlayersCaptionFont(const fs::path& game, const fs::path& group) {
    const sk::TextSetup setup = sk::SetUpText("gog-fr", "", game);
    uint64_t size = 0;
    void* const file = setup.files ? setup.files->open(sk::PathToUtf8(group).c_str(), &size) : nullptr;
    std::string served(static_cast<size_t>(size), '\0');
    if (file) setup.files->read(file, 0, served.data(), static_cast<uint32_t>(size));
    if (file) setup.files->close(file);
    const fs::path copy = game.parent_path() / "served_group24";
    std::ofstream(copy, std::ios::binary) << served;
    std::string font, error;
    for (const auto& [from, drawn] : {std::pair{copy, true}, std::pair{group, false}}) {
        sk::GlyphCells cells;
        Check(sk::ReadGroupResource(from, "CCFONT.SCX", &font, nullptr, &error) && sk::ReadGlyphCells(font, &cells, &error) &&
                  (cells[0x8B].find('2') != std::string::npos) == drawn,
              std::string(drawn ? "the served" : "the installed") + " caption font's cell 8Bh: " + error);
    }
    std::error_code ec;
    fs::remove(copy, ec);
}

// What the player's original CD showed, in the files of the CD at hand and in their import.
void TestPlayersCd(const sk::ImportResult& result, const sk::InstallCheck& check, const fs::path& game) {
    Check(result.files == french_release::kImportFiles && result.bytes == french_release::kImportBytes,
          "the import is the player's: " + std::to_string(result.files) + " files, " + std::to_string(result.bytes) + " bytes");
    std::string code, error, book;
    Check(sk::Sha256File(sk::ResolveNoCase(game, check.exe), &code) && code == french_release::kExeSha256,
          "the French SK.EXE imported is the player's: " + check.exe);
    Check(check.exe_sha256 == french_release::kExeSha256 && check.code_sha256 == french_release::kCodeSha256,
          "the program and the code that plays it are the ones the player's log names");
    const fs::path group = sk::ResolveNoCase(game, "CD/DATA/GROUP24");
    TestPlayersCaptionFont(game, group);
    for (const char* bank : {"MELODIC.BNK", "DRUM.BNK"}) {
        std::string bytes;
        Check(sk::ReadGroupResource(group, bank, &bytes, nullptr, &error) && bytes.size() == french_release::kFmBankBytes,
              std::string("the player's FM bank ") + bank);
    }
    std::unordered_map<std::string, std::string> names;
    Check(sk::ReadGroupResource(group, sk::kBookResource, &book, nullptr, &error) && sk::ReadBookItemNames(book, "fr", &names, &error) &&
              names.size() == french_release::kItemNames,
          "the inventory has the player's " + std::to_string(french_release::kItemNames) + " item names, not " + std::to_string(names.size()));
    const std::vector<fs::path> voices = sk::InstalledVoices(game);
    sk::VoicesFile file;
    Check(!voices.empty() && sk::ReadVoices(voices.front(), &file, &error) && file.entries.size() == french_release::kVoicesEntries,
          "the speeches are read from the CD's VOICES: " + error);
}

bool HasGogFiles(const fs::path& folder) {
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(folder, ec))
        if (Lower(sk::PathToUtf8(entry.path().filename())).rfind("goggame-", 0) == 0) return true;
    return false;
}

// Imported as the launcher does, from the CD's INSTALL.EXE when it is there.
Edition ImportFrench(const fs::path& cd, const fs::path& base) {
    std::error_code ec;
    const fs::path installer = sk::ResolveNoCase(cd, "INSTALL.EXE");
    const bool gog = HasGogFiles(cd.parent_path());
    sk::DiscoveryOptions discovery;
    sk::DiscoveryResult found;
    for (const fs::path& selection : {cd, installer}) {
        if (!fs::exists(selection, ec)) continue;
        found = sk::DiscoverInstallations(selection, discovery);
        const std::string from = sk::PathToUtf8(selection.filename());
        Check(found.candidates.size() == 1 && sk::ReadyCandidates(found).size() == 1 && found.candidates[0].check.version_id == "gog-fr",
              "the French release is found from " + from + ": " + found.error);
    }
    Check(fs::is_regular_file(installer, ec), "the CD has its INSTALL.EXE");
    // The GOG.com installation around the CD stays GOG.com's, as an earlier version imported and named it.
    if (gog) {
        const sk::DiscoveryResult installed = sk::DiscoverInstallations(cd.parent_path(), discovery);
        const std::vector<const sk::Candidate*> whole = sk::ReadyCandidates(installed);
        sk::ImportPlan plan;
        std::string why;
        sk::InstallRoots roots;
        if (whole.size() == 1) {
            roots = {whole[0]->root, whole[0]->cd_root};
            roots.patch = whole[0]->patch;
        }
        Check(whole.size() == 1 && !whole[0]->cd_only && whole[0]->check.version_name == "GOG.com French v1.05" &&
                  sk::ShownEdition(whole[0]->check) == "GOG.com French" && sk::BuildImportPlan(roots, &plan, &why) && !plan.original_cd,
              "the GOG.com installation is named GOG.com French: " + why);
    }
    // A folder installed by GOG.com, or an edition of game/prepared, is an installation with its CD: the CD is taken alone.
    if (found.candidates.size() == 1 && !found.candidates[0].cd_only) {
        discovery.cd_alone = true;
        found = sk::DiscoverInstallations(cd, discovery);
        found.candidates.erase(std::remove_if(found.candidates.begin(), found.candidates.end(), [](const sk::Candidate& c) { return !c.cd_only; }), found.candidates.end());
    }
    const std::vector<const sk::Candidate*> ready = sk::ReadyCandidates(found);
    Check(ready.size() == 1, "the French CD is found by itself");
    if (ready.size() != 1) return {};
    const sk::Candidate& candidate = *ready.front();
    const std::string name = gog ? "GOG.com French v1.05" : "French CD-ROM v1.05";
    Check(candidate.check.version_id == "gog-fr" && candidate.cd_only && candidate.check.version_name == name, "the French CD is named " + candidate.check.version_name);

    sk::ImportOptions options;
    options.source = candidate.root;
    options.cd_root = candidate.cd_root;
    options.disc = candidate.disc;
    options.cd_only = candidate.cd_only;
    options.media = candidate.media;
    options.destination = base / "game" / "prepared" / "gog-fr";
    options.staging_root = base / "staging";
    const auto started = std::chrono::steady_clock::now();
    const sk::ImportResult result = sk::ImportGame(options, nullptr, nullptr);
    std::printf("the French CD was imported in %.0f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count());
    std::fflush(stdout);
    Check(result.ok && result.hd_from_cd && result.version_name == name, "the French CD is imported: " + result.error);
    if (!result.ok) return {};

    sk::InstallCheck check = sk::ValidateInstalled(options.destination);
    Check(check.ok && check.version_name == name && check.text_language == "French" && check.voice_language == "English", "the imported French CD is " + check.version_name);
    // The same files as a CD with nothing of GOG.com's beside it, and a folder prepared by an earlier version.
    sk::InstallRoots by_itself(options.destination, sk::ResolveNoCase(options.destination, "CD"));
    by_itself.cd_only = true;
    const sk::InstallCheck alone = sk::ValidateRoots(by_itself);
    Check(alone.ok && alone.version_name == "French CD-ROM v1.05" && sk::ShownEdition(alone) == "French CD-ROM",
          "a CD by itself is named " + alone.version_name);
    TestPlayersCd(result, check, options.destination);
    sk::IniFile manifest;
    Check(manifest.Load(options.destination / "install.ini"), "the import writes its manifest");
    manifest.Remove("install", "original_cd");
    Check(manifest.Save(options.destination / "install.ini"), "the manifest is written");
    check = sk::ValidateInstalled(options.destination);
    Check(check.ok && check.version_id == "gog-fr" && check.version_name == "French CD-ROM v1.05", "a CD imported by 0.1.2 keeps its folder and saves and is named " + check.version_name);

    std::string subtitles, font, error;
    sk::EmbeddedText embedded;
    sk::TextPack text;
    Check(sk::ExtractTextPack(sk::ResolveNoCase(options.destination, "CD"), "fr", &subtitles, &font, &error) && sk::ParseSubtitles(subtitles, "fr", &text, &error) &&
              sk::LoadEmbeddedText("fr", &embedded, &error) && text.pages.size() == 1369 && text.pages == embedded.pack.pages,
          "every dialogue's French subtitle is read: " + error);
    return {"gog-fr", check.run_as, options.destination};
}

void TestFrenchStart(const Player& player) {
    const auto before = Stamp(player.edition.game);
    Play(player, "the first run", {"own folder", "first", "marker", "1", "lesson", "walk", "U", "inventory", "modern", "journal", "save", "0", "Debut", "text"});
    auto after = Stamp(player.edition.game);
    const fs::path marker = sk::ResolveNoCase(player.edition.game, "SK_V12.DAT");
    std::error_code ec;
    Check(fs::is_regular_file(marker, ec) && fs::file_size(marker, ec) == 0 && after.erase(sk::PathToUtf8(marker)) == 1, player.who + ": the first run leaves its empty marker");
    if (!before.count(sk::PathToUtf8(player.edition.game / "PATCH"))) after.erase(sk::PathToUtf8(player.edition.game / "PATCH"));
    Check(after == before, player.who + ": and at most an empty PATCH folder: every file of the prepared folder is as it was");
    Play(player, "the second run", {"own folder", "load", "0", "marker", "0", "floor", "1", "floor", "2", "inventory", "switch", "journal", "text", "walk", "R"});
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

// Windows folders seen from WSL: each lookup takes long enough there to use up a session's time limit.
bool IsWindowsFolderInWsl(const fs::path& folder) {
#ifdef _WIN32
    (void)folder;
    return false;
#else
    struct statfs volume = {};
    return statfs(folder.c_str(), &volume) == 0 && volume.f_type == V9FS_MAGIC;
#endif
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

    const bool french = arguments.size() == 1 && arguments[0] == "--french";
    const fs::path cd = french ? french_release::Cd(STONEKEEP_SOURCE_DIR) : fs::path();
    if (french && cd.empty()) {
        std::fprintf(stderr, "BLOCKED: neither STONEKEEP_EDITIONS nor game/prepared holds the French CD (DATA with its SK.EXE, and MOVIES)\n");
        return 1;
    }
    std::vector<Edition> editions = french ? std::vector<Edition>{{"gog-fr", "", cd}} : PreparedEditions();
    if (editions.empty()) {
        std::fprintf(stderr, "no prepared edition in game/prepared: import one first\n");
        return 1;
    }
    isolation::TestTemporaryRoot temporary("sk-save-load-flow", STONEKEEP_SOURCE_DIR);
    const fs::path base = temporary.path();
    std::vector<fs::path> watched;
    for (const Edition& edition : editions) watched.push_back(edition.game);
    if (french) {
        watched.push_back(cd.parent_path());
    } else {
        for (Edition& edition : editions) {
            if (!IsWindowsFolderInWsl(edition.game)) continue;
            const fs::path local = base / "game data" / sk::PathFromUtf8(edition.id);
            CopyTree(edition.game, local);
            edition.game = local;
            watched.push_back(local);
        }
    }
    const auto stamps = [&] {
        std::map<std::string, std::string> found;
        for (const fs::path& folder : watched) found.merge(Stamp(folder));
        return found;
    };
    const std::map<std::string, std::string> original = stamps();
    const std::map<std::string, std::string> cd_digests = french ? Digests(cd) : std::map<std::string, std::string>();
    const auto player = [&](const std::string& folder, const Edition& edition) { return Player{edition, base / sk::PathFromUtf8(folder), folder + " (" + edition.id + ")"}; };

    std::deque<std::function<void()>> tests;
    size_t real = 0;
    Edition imported;
    if (french) {
        imported = ImportFrench(cd, base);
        if (!imported.game.empty()) {
            TestFrenchStart(player("french start", imported));
            tests.push_back([&] { TestEveryFloor(player("french floors", imported)); });
            tests.push_back([&] { TestTheWholeCycle(player("french cycle", imported)); });
            tests.push_back([&] { TestInventoryAndJournal(player("french inventory", imported)); });
            tests.push_back([&] { TestSavesOfEarlierVersions(player("french earlier versions", imported)); });
            tests.push_back([&] { TestTextLanguage(player("french in another language", imported), "pt-BR"); });
        }
    }
    const Edition& main_edition = editions.front();
    if (!french) {
        tests.push_back([&] { TestInventoryAndJournal(player("inventory", main_edition)); });
        tests.push_back([&] { TestTextLanguage(player("another language", main_edition), sk::EditionLanguage(main_edition.id) == "fr" ? "de" : "fr"); });
        tests.push_back([&] { TestEveryFloor(player("every floor", main_edition)); });
        tests.push_back([&] { TestALateCampaign(player("late campaign", main_edition)); });
        tests.push_back([&] { TestDamagedSaves(player("damaged", main_edition)); });
        tests.push_back([&] { TestTheWholeCycle(player("plain", main_edition)); });
        const char* const folders[] = {"with several  spaces", "K\xC3\xB6nig stra\xC3\x9Fzug", "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 \xE6\xB5\x8B\xE8\xAF\x95"};
        for (size_t i = 0; i < std::max<size_t>(3, editions.size() - 1); ++i)
            tests.push_back([&, i] { TestTheWholeCycle(player(folders[i % 3], editions[(i + 1) % editions.size()])); });
        tests.push_back([&] { TestSavesOfEarlierVersions(player("earlier versions", main_edition)); });
        tests.push_back([&] { TestSavesWithOtherCasing(player("other casing", main_edition)); });
        tests.push_back([&] { TestInterruptedSaves(player("interrupted", main_edition)); });
        tests.push_back([&] { TestWrongStatesAreSeen(player("wrong on purpose", main_edition)); });
        Edition beside = editions.size() > 1 ? editions[1] : main_edition;
        if (editions.size() == 1) beside.id = "another-edition";
        tests.push_back([&, beside] { TestSlotsAndEditionsAreApart(player("two editions", main_edition), beside); });
        for (const Edition& edition : editions) {
            const std::vector<fs::path> slots = SavesOfThisComputer(edition.id);
            real += slots.size();
            if (!slots.empty()) tests.push_back([&, slots, edition] { TestSavesOfThisComputer(player("made in play " + edition.id, edition), slots); });
        }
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

    if (french) Check(!cd_digests.empty() && Digests(cd) == cd_digests, "every file of the CD is byte for byte as it was");
    Check(original == stamps(), "the original data is as it was");
    std::printf("%s: %d checks, %d failures; %zu editions, %zu saves made in play\n", french ? "french campaign" : "save and load flow tests", g_checks, g_failures, editions.size(), real);
    if (!temporary.Cleanup()) {
        std::fprintf(stderr, "the temporary folder was not removed\n");
        return 1;
    }
    return g_failures == 0 ? 0 : 1;
}
