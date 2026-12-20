// Which way a creature looks in the Enhanced renderer (issue 5). The real gfx_trace.c and gfx_scene.c follow the blits of
// tests/npc_animation_cases.txt, whose arguments and pictures tests/test_npc_animation.py takes from the original executable
// under Unicorn. With STONEKEEP_NPC_LIFTED the pictures are drawn by the recompiled routines, from the creature's record to the
// generated blit code; without it by a stand-in that stores the original's pixels.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

extern "C" {
#include "recomp_types.h"
#include "dos32.h"
#include "runtime/gfx_scene.h"
#include "runtime/gfx_trace.h"
#include "runtime/sprite_code.h"
#ifdef STONEKEEP_NPC_LIFTED
#include "runtime/sprite_host.h"

extern const uint32_t recomp_image_base, recomp_image_size;
extern const uint8_t recomp_image[];
void sub_004190D0(void);
void sub_004201E0(void);
recomp_func_t npc_lifted_lookup(uint32_t va);
#endif

uint32_t g_eax, g_ebx, g_ecx, g_edx, g_esp, g_esi, g_edi, g_ebp, g_cur_func, g_es_base, g_cs_base;
ptrdiff_t g_mem_base;
uint32_t g_icall_trace[ICALL_TRACE_SIZE], g_icall_from[ICALL_TRACE_SIZE], g_icall_trace_idx, g_icall_count;
}

#ifndef STONEKEEP_SOURCE_DIR
#error "STONEKEEP_SOURCE_DIR names the checkout"
#endif
#define NPC_CASES_FILE STONEKEEP_SOURCE_DIR "/tests/npc_animation_cases.txt"

namespace {

constexpr uint32_t kBackbuffer = 0x663070, kShading = 0x740000, kSprite = 0x750000, kPresentedSurface = 0x5040CC;
constexpr uint32_t kMirrored = 0xFFFF8000;

std::vector<uint8_t> g_guest(0x800000);
int g_checks, g_failures;

void Check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++g_failures;
    }
}

uint32_t& Dword(uint32_t va) { return *reinterpret_cast<uint32_t*>(&g_guest[va]); }

struct Row {
    std::string name;
    int view, facing, pose, cell, percent, clip_l, clip_r, sub_x, sub_y;
    uint32_t frame, word, x, y, sw, sh, dw, dh, stride, skip_x, skip_y, mask;
    char look;
    std::vector<uint8_t> picture;
};

std::vector<Row> g_rows;
std::vector<uint8_t> g_stream, g_frames;
std::map<uint32_t, uint32_t> g_sine;
int g_sprite[4];

std::vector<uint8_t> Bytes(const std::string& hex) {
    std::vector<uint8_t> out;
    for (size_t at = 0; at + 1 < hex.size(); at += 2) out.push_back(static_cast<uint8_t>(std::strtoul(hex.substr(at, 2).c_str(), nullptr, 16)));
    return out;
}

bool LoadTable() {
    std::ifstream file(NPC_CASES_FILE);
    for (std::string line; std::getline(file, line);) {
        std::stringstream words(line);
        std::string kind, hex;
        words >> kind;
        if (kind == "sprite") {
            words >> g_sprite[0] >> g_sprite[1] >> g_sprite[2] >> g_sprite[3] >> hex;
            g_stream = Bytes(hex);
        } else if (kind == "frames") {
            words >> hex;
            g_frames = Bytes(hex);
        } else if (kind == "sine") {
            uint32_t address = 0, value = 0;
            words >> std::hex >> address >> value;
            g_sine[address] = value;
        } else if (kind == "case") {
            Row r;
            words >> r.name >> r.view >> r.facing >> r.pose >> r.cell >> r.percent >> r.clip_l >> r.clip_r >> r.sub_x >> r.sub_y >> std::hex >>
                r.frame >> r.word >> r.x >> r.y >> r.sw >> r.sh >> r.dw >> r.dh >> r.stride >> r.skip_x >> r.skip_y >> r.mask >> r.look >> hex;
            r.picture = Bytes(hex);
            if (words.fail() || r.picture.size() != size_t{r.dw} * r.dh) {
                std::fprintf(stderr, "bad table row: %s\n", line.c_str());
                return false;
            }
            g_rows.push_back(r);
        }
    }
    return !g_rows.empty() && !g_stream.empty() && !g_frames.empty();
}

const Row* Find(const std::string& name) {
    const auto found = std::find_if(g_rows.begin(), g_rows.end(), [&](const Row& row) { return row.name == name; });
    Check(found != g_rows.end(), "the table has " + name);
    return found == g_rows.end() ? nullptr : &*found;
}

std::vector<uint8_t> Screen(const Row& row) {
    std::vector<uint8_t> screen(GS_PIXELS);
    for (uint32_t y = 0; y < row.dh; ++y)
        std::copy_n(&row.picture[y * row.dw], row.dw, &screen[(row.y + y) * GS_W + row.x]);
    return screen;
}

std::vector<uint8_t> Backbuffer() { return {&g_guest[kBackbuffer], &g_guest[kBackbuffer] + GS_PIXELS}; }

#ifdef STONEKEEP_NPC_LIFTED
constexpr uint32_t kCode = 0x700000, kFixedCode = 0x708000, kBlitterBytes = 0x7BCC, kFrameTable = 0x730000, kStackTop = 0x7FF000;
constexpr uint32_t kActor = 0x6771F8, kCreature = 8;
std::vector<uint32_t> g_loaded;

uint16_t& Word(uint32_t va) { return *reinterpret_cast<uint16_t*>(&g_guest[va]); }

void Call(void (*routine)(void)) {
    g_esp = kStackTop - 4;
    Dword(g_esp) = RECOMP_RETADDR;
    routine();
    Check(g_esp == kStackTop, "the stack pointer is back where the call left it");
}

void World() {
    std::fill(g_guest.begin(), g_guest.end(), uint8_t{0});
    std::copy_n(recomp_image, recomp_image_size, &g_guest[recomp_image_base]);
    Check(sk_sprite_patch_image(&g_guest[recomp_image_base], recomp_image_base, recomp_image_size) == 0, "the image takes the sprite code patch");
    sk_sprite_configure(recomp_image_base + recomp_image_size, static_cast<uint32_t>(g_guest.size()));
    for (int i = 0; i < 0x3000; ++i) g_guest[kShading + static_cast<uint32_t>(i)] = static_cast<uint8_t>(i);
    Dword(0x650BC4) = kShading;
    Dword(0x4ECD05) = kBackbuffer;
    for (uint32_t row = 0; row < GS_H; ++row) Word(0x673470 + 2 * row) = static_cast<uint16_t>(row * GS_W);
    for (const auto& entry : g_sine) Word(entry.first) = static_cast<uint16_t>(entry.second);
    Word(0x4ECA6C) = 1;
    const uint32_t size = static_cast<uint32_t>(g_stream.size());
    const uint16_t head[6] = {1, static_cast<uint16_t>(g_sprite[0]), static_cast<uint16_t>(g_sprite[1]), static_cast<uint16_t>(g_sprite[2]),
                              static_cast<uint16_t>(g_sprite[3]), 0x140};
    std::memcpy(&g_guest[kSprite], head, sizeof head);
    Dword(kSprite + 12) = size | 0x80000000u;
    Dword(kSprite + 16) = size;
    std::copy(g_stream.begin(), g_stream.end(), &g_guest[kSprite + 20]);
    std::copy(g_frames.begin(), g_frames.end(), &g_guest[kFrameTable]);
    Dword(0x4F0E45 + 0x52 * kCreature) = kFrameTable;
    Dword(kPresentedSurface) = kBackbuffer;
    Call(sub_004190D0);
}

void Render(const Row& row) {
    std::memset(&g_guest[kActor], 0, 0x111);
    Word(kActor) = kCreature;
    Word(kActor + 4) = static_cast<uint16_t>(row.pose);
    Word(kActor + 0x14) = static_cast<uint16_t>(row.sub_y);
    Word(kActor + 0x16) = static_cast<uint16_t>(row.sub_x);
    Word(kActor + 0x22) = static_cast<uint16_t>(row.facing);
    Word(kActor + 0x2C) = 1;
    Dword(kActor + 0x32) = static_cast<uint32_t>(row.percent);
    Word(0x69C6AE) = static_cast<uint16_t>(row.view);
    Dword(0x623BA0) = static_cast<uint32_t>(row.view);
    Dword(0x623B98) = static_cast<uint32_t>(row.cell);
    Dword(0x623B9C) = 7;
    Dword(0x623B94) = static_cast<uint32_t>(row.clip_l);
    Dword(0x623BAC) = static_cast<uint32_t>(row.clip_r);
    Word(0x69C438) = 0;
    Word(0x69C422) = GS_W - 1;
    Word(0x69C436) = 0;
    Word(0x69C420) = GS_H - 1;
    Word(0x69C450) = 1;
    std::memset(&g_guest[0x69C016], 0, 110);
    g_guest[0x69C016 + 10 * static_cast<uint32_t>(row.cell)] = 1;
    g_loaded.clear();
    g_eax = g_edx = g_ebx = g_ecx = 0;
    Call(sub_004201E0);
    Check(!g_loaded.empty() && g_loaded.back() == row.frame, row.name + ": the frame the original shows");
}
#else
constexpr uint32_t kDescriptor = 0x7E0000, kStride = 0x60A108, kSkipX = 0x60A10C, kSkipY = 0x60A110;
const Row* g_row;
sk_sprite_store_trace g_trace;

void World() {
    std::fill(g_guest.begin(), g_guest.end(), uint8_t{0});
    for (int i = 0; i < 0x100; ++i) g_guest[kShading + static_cast<uint32_t>(i)] = static_cast<uint8_t>(i);
    std::copy(g_stream.begin(), g_stream.end(), &g_guest[kSprite]);
    Dword(kPresentedSurface) = kBackbuffer;
}

void OriginalPixels() {
    const Row& row = *g_row;
    Dword(kStride) = row.stride;
    Dword(kSkipX) = row.skip_x;
    Dword(kSkipY) = row.skip_y;
    for (uint32_t at = 0; at < row.picture.size(); ++at) {
        const uint32_t to = kBackbuffer + (row.y + at / row.dw) * GS_W + row.x + at % row.dw;
        if (!row.picture[at]) continue;
        g_guest[to] = row.picture[at];
        if (g_trace) g_trace(kSprite, row.picture[at], row.picture[at], to, 1);
    }
}

void Render(const Row& row) {
    const uint32_t descriptor[14] = {kSprite, kBackbuffer + row.y * GS_W + row.x, row.stride, GS_W, row.skip_x, row.skip_y, row.sw,
                                     row.sh, row.dw, row.dh, kShading, row.word, row.mask, 0};
    std::memcpy(&g_guest[kDescriptor], descriptor, sizeof descriptor);
    g_row = &row;
    g_eax = kDescriptor;
    gfx_draw_sprite(OriginalPixels);
}
#endif

void Nothing() {}

void Blank() { std::fill_n(&g_guest[kBackbuffer], GS_PIXELS, uint8_t{0}); }

using Frame = std::unique_ptr<gs_frame, void (*)(gs_frame*)>;

Frame Newest() {
    Frame frame(new gs_frame, [](gs_frame* f) { gs_release(f); delete f; });
    std::memset(frame.get(), 0, sizeof *frame);
    Check(gs_acquire(frame.get(), 0) == 1, "the frame is followed");
    return frame;
}

Frame Show(const Row& row) {
    Blank();
    Render(row);
    gfx_present_screen(Nothing);
    return Newest();
}

std::vector<uint8_t> Composed(const gs_frame& frame) {
    std::vector<uint8_t> out(GS_PIXELS);
    gs_raster(&frame, out.data());
    return out;
}

// The head fills the upper rows of the made-up sprite on the side it looks to.
char Look(const Row& row, const std::vector<uint8_t>& screen) {
    long sum = 0, count = 0;
    for (uint32_t y = 0; y < std::max(1u, row.dh / 2); ++y)
        for (uint32_t x = 0; x < row.dw; ++x)
            if (screen[(row.y + y) * GS_W + row.x + x]) sum += x, ++count;
    return count && 2 * sum < static_cast<long>(row.dw - 1) * count ? 'L' : 'R';
}

void TestEveryRowInBothRenderers() {
    int mirrored = 0;
    for (const Row& row : g_rows) {
        const std::vector<uint8_t> expected = Screen(row);
        gfx_scene_enable(0);
        Blank();
        Render(row);
        Check(Backbuffer() == expected, row.name + ": the Original renderer shows the original's picture");

        gfx_scene_enable(1);
        const Frame frame = Show(row);
        Check(Backbuffer() == expected, row.name + ": following the blit leaves the game's own picture alone");
        Check(frame->count == 1, row.name + ": one sprite");
        if (frame->count != 1) continue;
        const gs_cmd& cmd = frame->cmds[0];
        Check(cmd.mirror == (row.word ? 1 : 0), row.name + ": the mirror of the blitter's argument, as 0 or 1 for the shader");
        Check(cmd.x == static_cast<int>(row.x) && cmd.y == static_cast<int>(row.y) && cmd.dw == static_cast<int>(row.dw) &&
                  cmd.dh == static_cast<int>(row.dh) && cmd.win_x == static_cast<int>(row.skip_x) && cmd.win_w == static_cast<int>(row.sw),
              row.name + ": place, size and window");
        const std::vector<uint8_t> composed = Composed(*frame);
        Check(composed == expected, row.name + ": the Enhanced renderer's composition is the original's picture");
        if (row.look != '-') Check(Look(row, composed) == row.look, row.name + ": the side it looks to");
        mirrored += row.word == kMirrored;
    }
    Check(mirrored > 40, "the table holds the mirrored sprites of the original");
}

// Walking or backing away across the picture, from every side of the party.
void TestMovementAndLook() {
    for (const bool retreat : {false, true})
        for (int facing = 0; facing < 4; ++facing)
            for (int view = 0; view < 4; ++view) {
                const std::string name = std::string(retreat ? "retreat" : "walk") + "_f" + std::to_string(facing) + "_v" + std::to_string(view);
                const Row* first = Find(name + "_0");
                const Row* second = Find(name + "_1");
                if (!first || !second || !((facing - view) & 1)) continue;
                const char before = Look(*first, Composed(*Show(*first)));
                const char after = Look(*second, Composed(*Show(*second)));
                const char toward = second->x > first->x ? 'R' : 'L';
                Check(before == after, name + ": it keeps looking the same way");
                Check((after == toward) != retreat, name + (retreat ? ": it backs away from where it looks" : ": it looks where it walks"));
            }
}

void TestTurningCameraAndCreature() {
    for (int facing = 0; facing < 4; ++facing) {
        std::string around;
        for (int view = 0; view < 4; ++view) {
            const Row* row = Find("walk_f" + std::to_string(facing) + "_v" + std::to_string(view) + "_0");
            if (row && ((facing - view) & 1)) around += Look(*row, Composed(*Show(*row)));
        }
        Check(around == "LR" || around == "RL", "the two sides of a walking creature, seen while the party turns, are opposite");
    }
    std::string turn;
    for (int view = 0; view < 4; ++view)
        if (const Row* row = Find("turn_v" + std::to_string(view))) turn += Look(*row, Composed(*Show(*row)));
    Check(turn == "LRRL", "each view of a turn has the original's side");
}

// The monitor may show one picture of the game many times, or skip some: nothing depends on how often it asks.
void TestPresentationRate() {
    const Row* row = Find("walk_f0_v1_0");
    const Row* next = Find("walk_f0_v1_1");
    if (!row || !next) return;
    const Frame shown = Show(*row);
    const std::vector<uint8_t> first = Composed(*shown);
    for (int again = 0; again < 8; ++again) {
        const Frame same = Newest();
        Check(same->serial == shown->serial && Composed(*same) == first, "the same picture shown again is the same");
    }
    Blank();
    Render(*row);
    gfx_present_screen(Nothing);
    const Frame skipped = Show(*next);
    Check(skipped->count == 1 && Composed(*skipped) == Screen(*next), "a picture that was never shown leaves nothing in the next");
}

// The projectiles' and objects' wrappers pass 1 where creatures pass 0xFFFF8000.
void TestTheOtherMirrorArgument() {
#ifndef STONEKEEP_NPC_LIFTED
    const Row* found = Find("walk_f0_v1_0");
    if (!found) return;
    Row row = *found;
    for (const uint32_t word : {1u, 0x8000u, kMirrored, 0x100u}) {
        row.word = word;
        const Frame frame = Show(row);
        Check(frame->count == 1 && frame->cmds[0].mirror == 1 && Composed(*frame) == Screen(row), "any word but zero mirrors, as in the blitter");
    }
#endif
}

} // namespace

extern "C" {
uint8_t* dos32_mem(uint32_t va) { return g_guest.data() + va; }
void sk_runtime_log(const char* message) { std::printf("%s\n", message); }
int sk_menu_begin_present(void) { return 0; }
void sk_menu_end_present(void) {}

#ifdef STONEKEEP_NPC_LIFTED
recomp_func_t recomp_lookup_manual(uint32_t va) { return sk_sprite_resolve(va); }
recomp_func_t recomp_lookup(uint32_t va) { return npc_lifted_lookup(va); }
recomp_func_t recomp_lookup_import(uint32_t va) {
    if (va == RECOMP_RETADDR) return nullptr;
    std::fprintf(stderr, "FAIL: nothing resolves the indirect target 0x%08X reached from 0x%08X\n", va, g_cur_func);
    std::exit(1);
}

static void Return(uint32_t value) {
    Check(Dword(g_esp) == RECOMP_RETADDR, "a leaf is called with the return address on top of the stack");
    g_eax = value;
    g_esp += 4;
}
void sub_0040F490(void) { Return(0); }
void sub_00466410(void) { Return(0); }
void sub_0045EB68(void) { Return(0); }
void sub_0045EC22(void) { Return(g_eax == kBlitterBytes ? kCode : kFixedCode); }
void sub_00499B80(void) {
    g_loaded.push_back(g_ebx & 0xFFFFu);
    Return(kSprite);
}

#define UNREACHED(hex)                                                  \
    void sub_##hex(void) {                                              \
        std::fprintf(stderr, "FAIL: 0x" #hex " is not part of a plain creature's drawing\n"); \
        std::exit(1);                                                   \
    }
UNREACHED(00402C40)
UNREACHED(00416F70)
UNREACHED(00419F90)
UNREACHED(0041AF20)
UNREACHED(0042BC00)
UNREACHED(0045C851)
UNREACHED(00466FE0)
UNREACHED(00468E30)
UNREACHED(00472622)
UNREACHED(004726A8)
UNREACHED(004726B1)
UNREACHED(00496B50)
UNREACHED(004A0F20)
#undef UNREACHED
#else
void sk_sprite_set_trace(sk_sprite_store_trace trace) { g_trace = trace; }
#endif
}

int main() {
    if (!LoadTable()) {
        std::fprintf(stderr, "cannot read %s\n", NPC_CASES_FILE);
        return 1;
    }
    g_mem_base = reinterpret_cast<ptrdiff_t>(g_guest.data());
    World();
    gfx_scene_enable(1);
    TestEveryRowInBothRenderers();
    TestMovementAndLook();
    TestTurningCameraAndCreature();
    TestPresentationRate();
    TestTheOtherMirrorArgument();
    gs_reset();
    std::printf("npc animation tests: %d rows, %d checks, %d failures\n", static_cast<int>(g_rows.size()), g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
