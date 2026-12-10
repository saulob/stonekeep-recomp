#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

extern "C" {
#include "recomp_types.h"
#include "runtime/hmi_host.h"

uint32_t g_eax, g_esp;
int g_logged;
uint8_t g_guest[0x600000];
std::vector<std::vector<uint8_t>> g_midi;
std::map<uint32_t, void (*)(void)> g_registered;

void sk_runtime_log(const char*) { ++g_logged; }
uint8_t* dos32_mem(uint32_t va) { return g_guest + va; }
void sk_host_call_register(uint32_t va, void (*fn)(void)) {
    g_registered[va] = fn;
}
void sk_midi_send(const uint8_t* data, size_t size) { g_midi.emplace_back(data, data + size); }

void hmi_midi_init(void (*lifted)(void));
void hmi_midi_driver(void (*lifted)(void));
}

namespace {

int g_failures = 0;
int g_lifted_runs = 0;
uint32_t g_board_seen = 0;

void Lifted() {
    ++g_lifted_runs;
    g_board_seen = g_eax;
}

void Check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

uint32_t Read32(uint32_t at) {
    uint32_t value;
    std::memcpy(&value, g_guest + at, 4);
    return value;
}

uint16_t Read16(uint32_t at) {
    uint16_t value;
    std::memcpy(&value, g_guest + at, 2);
    return value;
}

void TestVoiceIndexRunsTheGamesOwnCode() {
    g_lifted_runs = 0;
    g_esp = 0x1000;
    hmi_midi_init(Lifted);
    Check(g_lifted_runs == 1, "the voice index initializer is not replaced");
    Check(g_esp == 0x1000, "the lifted function pops its own return address");
}

void TestMidiDriverUsesTheBuiltInCallbackDriver() {
    const uint32_t structure = 0x4000;
    g_lifted_runs = 0;
    g_esp = 0x1000;
    std::memset(g_guest + HMI_CALLBACK_POINTER_VA, 0, 6);
    std::memcpy(g_guest + g_esp + 4, &structure, 4);
    g_eax = 0xA009;
    hmi_midi_driver(Lifted);
    Check(g_lifted_runs == 1, "the game's own driver loader still runs");
    Check(g_board_seen == HMI_BOARD_MIDI_CALLBACK, "the loader sees the MIDI callback board");
    Check(Read32(structure + HMI_INIT_CALLBACK_OFFSET) == HMI_MIDI_CALLBACK_VA, "the callback offset is in the init structure");
    Check(Read32(structure + HMI_INIT_CALLBACK_OFFSET + 4) == HMI_CODE_SELECTOR, "the callback selector is in the init structure");
    Check(Read32(HMI_CALLBACK_POINTER_VA) == HMI_MIDI_CALLBACK_VA, "the driver installs the host callback");
    Check(Read16(HMI_CALLBACK_POINTER_VA + 4) == HMI_CODE_SELECTOR, "with the callback selector");
    Check(g_esp == 0x1000, "the lifted loader pops its own arguments");
}

void TestFarCallbackPopsReturnAndSelectorAndForwardsMidi() {
    sk_hmi_register_host_calls();
    Check(g_registered.count(HMI_MIDI_CALLBACK_VA) == 1, "the callback is registered");
    uint32_t frame = 0x2000;
    uint32_t data = 0x3000;
    const uint8_t note_on[3] = {0x90, 60, 100};
    std::memcpy(g_guest + data, note_on, 3);
    uint32_t arguments[4] = {data, 0x178, 3, 0};
    std::memcpy(g_guest + frame + 8, arguments, sizeof arguments);
    g_esp = frame;
    g_eax = 7;
    g_midi.clear();
    g_registered[HMI_MIDI_CALLBACK_VA]();
    Check(g_esp == frame + 8, "a far callee pops the return address and the pushed CS");
    Check(g_eax == 0, "the callback reports success only after sending");
    Check(g_midi.size() == 1 && g_midi[0] == std::vector<uint8_t>(note_on, note_on + 3), "the MIDI bytes reach the sink");

    Check(g_registered.count(HMI_CALLBACK_SETTER_VA) == 1, "the callback setter is taken over");
    g_esp = frame;
    g_midi.clear();
    g_registered[HMI_CALLBACK_SETTER_VA]();
    Check(g_esp == frame + 8 && g_eax == 0 && g_midi.empty(), "the setter pops its far frame and sends nothing");
    Check(Read32(HMI_CALLBACK_POINTER_VA) == HMI_MIDI_CALLBACK_VA, "the setter keeps the host callback");
}

}

int main() {
    TestVoiceIndexRunsTheGamesOwnCode();
    TestMidiDriverUsesTheBuiltInCallbackDriver();
    TestFarCallbackPopsReturnAndSelectorAndForwardsMidi();
    if (g_failures == 0) std::printf("hmi_host tests passed\n");
    return g_failures == 0 ? 0 : 1;
}
