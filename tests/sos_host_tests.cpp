#include <algorithm>
#include <cmath>
#include <filesystem>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <thread>
#include <vector>

extern "C" {
#include "audio/sk_mixer.h"
#include "audio/sk_speech.h"
#include "recomp_types.h"
#include "runtime/midi_out.h"
#include "runtime/sk_audio.h"
#include "runtime/sk_music.h"
#include "runtime/sos_host.h"

uint32_t g_eax, g_ebx, g_ecx, g_edx, g_esp, g_cur_func;
std::vector<uint8_t> g_guest(0x800000);
uint32_t g_heap = 0x600000;
std::map<uint32_t, void (*)(void)> g_host_calls;
struct Callback {
    uint32_t va;
    std::vector<uint32_t> args;
};
std::vector<Callback> g_callbacks;

uint8_t* dos32_mem(uint32_t va) { return g_guest.data() + va; }
uint32_t dos32_heap_alloc(uint32_t bytes) {
    uint32_t at = g_heap;
    g_heap += (bytes + 15) & ~15u;
    return at;
}
uint32_t g_continue_sample, g_continue_with;
int g_done_while_speech_played = -1;
uint32_t dos32_call(uint32_t va, int n, const uint32_t* args) {
    g_callbacks.push_back({va, std::vector<uint32_t>(args, args + n)});
    if (n == 4 && args[2] == 2) g_done_while_speech_played = sk_speech_playing();
    if (n == 4 && args[2] == 0 && g_continue_sample && g_continue_with) {
        std::memcpy(&g_guest[g_continue_sample + 0x08], &g_continue_with, 4);
        g_continue_with = 0;
    }
    return 0;
}
void sk_host_call_register(uint32_t va, void (*fn)(void)) { g_host_calls[va] = fn; }
void sk_runtime_log(const char*) {}

void sos_digi_init_driver(void (*lifted)(void));
void sos_digi_caps(void (*lifted)(void));
void sos_digi_bytes_played(void (*lifted)(void));
void sos_digi_start(void (*lifted)(void));
void sos_digi_position(void (*lifted)(void));
void sos_speech_step(void (*lifted)(void));
void sos_digi_master_volume(void (*lifted)(void));
void sos_midi_init_song(void (*lifted)(void));
void sos_midi_song_done(void (*lifted)(void));
}

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

void Put32(uint32_t va, uint32_t v) { std::memcpy(&g_guest[va], &v, 4); }
void Put16(uint32_t va, uint16_t v) { std::memcpy(&g_guest[va], &v, 2); }
uint32_t Get32(uint32_t va) {
    uint32_t v;
    std::memcpy(&v, &g_guest[va], 4);
    return v;
}
uint16_t Get16(uint32_t va) {
    uint16_t v;
    std::memcpy(&v, &g_guest[va], 2);
    return v;
}

constexpr uint32_t kInit = 0x10000;
constexpr uint32_t kHandle = 0x10100;
constexpr uint32_t kStack = 0x20000;
constexpr uint32_t kTone = 0x30000;
constexpr uint32_t kToneBytes = 22050 / 10;

void InitDriver() {
    Put32(kInit + 0x10, 22050);
    Put32(kStack + 4, kInit);
    Put32(kStack + 8, 0x178);
    Put32(kStack + 12, kHandle);
    Put32(kStack + 16, 0x178);
    g_esp = kStack;
    g_eax = 0xE016;
    sos_digi_init_driver(nullptr);
}

uint32_t Sample(uint32_t slot) { return Get32(SOS_SLOT_TABLE_VA + slot * 6); }

void Activate(uint32_t slot, uint16_t flags, uint16_t volume) {
    uint32_t sample = Sample(slot);
    Put32(sample + SOS_SAMPLE_DATA, kTone);
    Put32(sample + SOS_SAMPLE_LENGTH, kToneBytes);
    Put32(sample + SOS_SAMPLE_BYTE_LENGTH, kToneBytes);
    Put16(sample + SOS_SAMPLE_FLAGS, static_cast<uint16_t>(SOS_ACTIVE | SOS_FIRST_TIME | flags));
    Put16(sample + SOS_SAMPLE_VOLUME, volume);
    Put16(sample + SOS_SAMPLE_ID, 0x55);
    Put16(sample + SOS_SAMPLE_CHANNEL, 2);
    Put32(sample + SOS_SAMPLE_CALLBACK, 0x4C1234);
}

int Peak(const std::vector<int16_t>& pcm) {
    int peak = 0;
    for (int16_t s : pcm) peak = std::max(peak, std::abs(static_cast<int>(s)));
    return peak;
}

void TestInitDriverFollowsTheWatcomAbi() {
    InitDriver();
    Check(g_eax == 0, "init driver succeeds");
    Check(g_esp == kStack + 4 + 0x10, "init driver pops the return address and its two far pointers");
    Check(Get32(kHandle) == 0, "the driver handle is 0");
    Check(Get32(kInit + 0x1C) == SOS_DIGI_FILL_VA && Get32(kInit + 0x20) == SOS_CODE_SELECTOR,
          "the fill handler the game registers on the timer is the host service");
    for (uint32_t slot = 0; slot < SOS_SLOTS; ++slot) {
        Check(Sample(slot) != 0 && Get16(SOS_SLOT_TABLE_VA + slot * 6 + 4) == SOS_DATA_SELECTOR, "every slot has a sample");
    }
}

void TestCapsDescribeTheConfiguredCard() {
    const uint32_t caps = 0x11000;
    g_ebx = caps;
    g_esp = kStack;
    sos_digi_caps(nullptr);
    Check(g_esp == kStack + 4 && g_eax == 0, "caps returns like a register-call function");
    Check(Get32(caps + 0x24) == 8 && Get32(caps + 0x28) == 2 && Get32(caps + 0x64) == 0xE016, "SB16 8-bit stereo caps");
}

void TestServicePlaysFinishesAndCallsBack() {
    audio_init(1);
    audio_master(127);
    for (uint32_t i = 0; i < kToneBytes; ++i) g_guest[kTone + i] = (i / 25) % 2 ? 230 : 26;
    g_esp = kStack;
    g_edx = 0x7FFF;
    sos_digi_master_volume(nullptr);
    Activate(3, 0, 0x7FFF);
    sk_sos_digital_service();
    uint32_t sample = Sample(3);
    Check((Get16(sample + SOS_SAMPLE_FLAGS) & SOS_FIRST_TIME) == 0, "the first-time flag is consumed");

    std::vector<int16_t> pcm(1024 * 2);
    audio_render(pcm.data(), 1024);
    Check(Peak(pcm) > 10000, "the sample is heard");
    sk_sos_digital_service();
    uint32_t played = Get32(sample + SOS_SAMPLE_PROCESSED);
    Check(played > 0 && played < kToneBytes, "bytes processed follow the mixer");

    g_esp = kStack;
    g_eax = 0;
    g_edx = 3;
    sos_digi_bytes_played(nullptr);
    Check(g_eax == played && g_esp == kStack + 4, "bytes played reports the same position");

    Check(g_callbacks.size() == 1 && g_callbacks[0].args == std::vector<uint32_t>({SOS_CODE_SELECTOR, 0, 0, 0x55}),
          "the driver asks for the next block (_SAMPLE_PROCESSED) before the end, with a far frame");
    for (int i = 0; i < 8; ++i) audio_render(pcm.data(), 1024);
    g_callbacks.clear();
    sk_sos_digital_service();
    Check((Get16(sample + SOS_SAMPLE_FLAGS) & SOS_ACTIVE) == 0, "a finished sample is no longer active");
    Check(Get32(sample + SOS_SAMPLE_PROCESSED) == kToneBytes, "processed reaches the length at the end");
    Check(g_callbacks.size() == 1 && g_callbacks[0].va == 0x4C1234, "the done callback runs once");
    if (g_callbacks.size() == 1)
        Check(g_callbacks[0].args == std::vector<uint32_t>({SOS_CODE_SELECTOR, 0, SOS_CALLBACK_DONE, 0x55}),
              "callback gets (driver, done, id)");
}

void TestContinueSampleQueuesTheNextBlockWithoutAGap() {
    constexpr uint32_t kSecond = 0x31000;
    for (uint32_t i = 0; i < kToneBytes; ++i) g_guest[kSecond + i] = (i / 50) % 2 ? 200 : 56;
    Activate(8, 0, 0x7FFF);
    uint32_t sample = Sample(8);
    Put32(sample + SOS_SAMPLE_CALLBACK, 0x4C2000);
    g_callbacks.clear();
    sk_sos_digital_service();
    std::vector<int16_t> pcm(1024 * 2);
    audio_render(pcm.data(), 1024);
    Put32(sample + SOS_SAMPLE_DATA, kSecond);
    sk_sos_digital_service();
    Check(!g_callbacks.empty() && g_callbacks.back().args[2] == 0, "the callback was asked for more");
    for (int i = 0; i < 4; ++i) {
        audio_render(pcm.data(), 1024);
        sk_sos_digital_service();
        Check((Get16(sample + SOS_SAMPLE_FLAGS) & SOS_ACTIVE) != 0 || i > 1, "the continued sample stays active");
    }
    Check(Get32(sample + SOS_SAMPLE_PROCESSED) > kToneBytes, "processed counts across continued blocks");
    Put16(sample + SOS_SAMPLE_FLAGS, 0);
    sk_sos_digital_service();
    audio_stop_all();
}

void TestUnderrunStillAsksForMoreAndResumes() {
    constexpr uint32_t kSecond = 0x32000;
    for (uint32_t i = 0; i < kToneBytes; ++i) g_guest[kSecond + i] = (i / 40) % 2 ? 210 : 46;
    Activate(9, 0, 0x7FFF);
    uint32_t sample = Sample(9);
    sk_sos_digital_service();
    std::vector<int16_t> pcm(1024 * 2);
    for (int i = 0; i < 6; ++i) audio_render(pcm.data(), 1024);
    g_callbacks.clear();
    g_continue_sample = sample;
    g_continue_with = kSecond;
    sk_sos_digital_service();
    g_continue_sample = 0;
    Check(!g_callbacks.empty() && g_callbacks[0].args[2] == 0, "a late service still asks for the next block");
    bool done = false;
    for (auto& c : g_callbacks) {
        if (c.args[2] == SOS_CALLBACK_DONE) done = true;
    }
    Check(!done && (Get16(sample + SOS_SAMPLE_FLAGS) & SOS_ACTIVE), "a continued sample is not reported done");
    audio_render(pcm.data(), 1024);
    Check(Peak(pcm) > 10000, "the continued block is heard after the underrun");
    Put16(sample + SOS_SAMPLE_FLAGS, 0);
    sk_sos_digital_service();
    audio_stop_all();
}

void TestLoopingSampleKeepsPlayingAndStopsWhenTheLibraryClearsIt() {
    Activate(4, SOS_LOOPING, 0x7FFF);
    Put16(Sample(4) + SOS_SAMPLE_LOOP_COUNT, 0xFFFF);
    sk_sos_digital_service();
    std::vector<int16_t> pcm(1024 * 2);
    for (int i = 0; i < 12; ++i) audio_render(pcm.data(), 1024);
    sk_sos_digital_service();
    Check((Get16(Sample(4) + SOS_SAMPLE_FLAGS) & SOS_ACTIVE) != 0, "an endless loop stays active");
    Check(Peak(pcm) > 10000, "the loop is still heard");
    Put16(Sample(4) + SOS_SAMPLE_FLAGS, 0);
    sk_sos_digital_service();
    audio_render(pcm.data(), 1024);
    Check(Peak(pcm) == 0, "stopping the slot silences it");
}

void TestVolumePanAndMute() {
    std::vector<int16_t> loud(1024 * 2), quiet(1024 * 2);
    Activate(5, SOS_PANNING, 0x7FFF);
    Put16(Sample(5) + SOS_SAMPLE_PAN, 0);
    sk_sos_digital_service();
    audio_render(loud.data(), 1024);
    bool left_only = true;
    for (size_t i = 0; i < loud.size(); i += 2) {
        if (loud[i + 1] != 0) left_only = false;
    }
    Check(left_only && Peak(loud) > 0, "pan 0 plays on the left only");
    audio_stop_all();
    Put16(Sample(5) + SOS_SAMPLE_FLAGS, 0);
    sk_sos_digital_service();

    Activate(6, SOS_VOLUME, 0x2000);
    sk_sos_digital_service();
    audio_render(quiet.data(), 1024);
    Check(Peak(quiet) * 3 < Peak(loud) * 2, "a quarter sample volume is quieter");

    sk_audio_settings settings = sk_audio_default_settings();
    settings.mute = 1;
    sk_audio_configure(&settings);
    sk_sos_digital_service();
    audio_render(quiet.data(), 1024);
    Check(Peak(quiet) == 0, "mute silences digital samples");
    settings.mute = 0;
    sk_audio_configure(&settings);
    Put16(Sample(6) + SOS_SAMPLE_FLAGS, 0);
    sk_sos_digital_service();
}

void TestVolumeFieldOnlyCountsWithTheVolumeFlag() {
    Activate(10, 0, 0);
    sk_sos_digital_service();
    std::vector<int16_t> pcm(1024 * 2);
    audio_render(pcm.data(), 1024);
    Check(Peak(pcm) > 10000, "a sample without the volume flag plays at full volume even with the field at 0");
    Put16(Sample(10) + SOS_SAMPLE_FLAGS, 0);
    sk_sos_digital_service();
    audio_stop_all();
}

void StartSpeechBlock(uint32_t slot, uint32_t data, uint32_t length) {
    uint32_t sample = Sample(slot);
    Put32(sample + SOS_SAMPLE_DATA, data);
    Put32(sample + SOS_SAMPLE_LENGTH, length);
    Put16(sample + SOS_SAMPLE_FLAGS, static_cast<uint16_t>(SOS_ACTIVE | 0x10));
    Put16(sample + SOS_SAMPLE_VOLUME, 0);
    Put16(sample + SOS_SAMPLE_ID, 0x1000);
    Put16(sample + SOS_SAMPLE_CHANNEL, SOS_INTERLEAVED);
    Put32(sample + SOS_SAMPLE_CALLBACK, 0);
    g_cur_func = 0x43129A;
    g_eax = slot;
    sos_digi_start([] {});
}

// The game's speech streamer (0x43129A) starts a stream's first 4096-byte block and continues it with the next block from its
// callback, on _SAMPLE_PROCESSED only; the callback ignores _SAMPLE_DONE. Every block must be played exactly once, in order.
void TestSpeechIsContinuedByProcessedNotRestartedByDone() {
    audio_init(1);
    audio_master(127);
    constexpr uint32_t kBlock = 4096, kBlocks = 12, kSource = 0x50000;
    for (uint32_t b = 0; b < kBlocks; ++b)
        for (uint32_t i = 0; i < kBlock; ++i) g_guest[kSource + b * kBlock + i] = static_cast<uint8_t>(128 + 4 * (b + 1));
    sk_audio_settings settings = sk_audio_default_settings();
    sk_audio_configure(&settings);
    Put32(kInit + 0x10, 22050);
    Put32(kStack + 4, kInit);
    Put32(kStack + 8, 0x178);
    Put32(kStack + 12, kHandle);
    Put32(kStack + 16, 0x178);
    g_esp = kStack;
    sos_digi_init_driver(nullptr);

    StartSpeechBlock(1, kSource, kBlock);
    Put32(Sample(1) + SOS_SAMPLE_CALLBACK, 0x430648);
    g_callbacks.clear();
    uint32_t next = 1;
    std::vector<int16_t> left;
    for (int pass = 0; pass < 400 && (Get16(Sample(1) + SOS_SAMPLE_FLAGS) & SOS_ACTIVE); ++pass) {
        if (next < kBlocks) {
            g_continue_sample = Sample(1);
            g_continue_with = kSource + next * kBlock;
        }
        const size_t before = g_callbacks.size();
        sk_sos_digital_service();
        for (size_t i = before; i < g_callbacks.size(); ++i)
            if (g_callbacks[i].args[2] == SOS_CALLBACK_PROCESSED && g_continue_with == 0 && next < kBlocks) ++next;
        g_continue_sample = 0;
        g_continue_with = 0;
        const int frames = 100 + (pass * 37) % 700;
        std::vector<int16_t> chunk(static_cast<size_t>(frames) * 2);
        audio_render(chunk.data(), frames);
        for (int i = 0; i < frames; ++i) left.push_back(chunk[static_cast<size_t>(i) * 2]);
    }
    Check(next == kBlocks, "the game was asked for every following block through _SAMPLE_PROCESSED");
    bool done_before_the_end = false;
    for (const Callback& c : g_callbacks) done_before_the_end |= c.args[2] == SOS_CALLBACK_DONE && next < kBlocks;
    Check(!done_before_the_end, "no block is reported done while the stream goes on");
    std::vector<int> order;
    for (int16_t v : left) {
        if (v == 0) continue;
        const int level = (v + 512) / 1024;
        if (order.empty() || order.back() != level) order.push_back(level);
    }
    bool ascending = order.size() >= kBlocks;
    for (size_t i = 1; i < order.size(); ++i) ascending &= order[i] >= order[i - 1];
    Check(ascending, "the blocks are heard once each, in order");
    Put16(Sample(1) + SOS_SAMPLE_FLAGS, 0);
    sk_sos_digital_service();
    audio_stop_all();
}

void TestSpeechSurvivesTheGameReusingItsBuffer() {
    audio_init(1);
    audio_master(127);
    constexpr uint32_t kSource = 0x58000;
    for (uint32_t i = 0; i < 4096; ++i) g_guest[kSource + i] = 220;
    StartSpeechBlock(2, kSource, 4096);
    sk_sos_digital_service();
    std::memset(&g_guest[kSource], 128, 4096);
    std::vector<int16_t> pcm(1024 * 2);
    audio_render(pcm.data(), 1024);
    Check(Peak(pcm) > 10000, "speech keeps playing after the game overwrites its block");
    Put16(Sample(2) + SOS_SAMPLE_FLAGS, 0);
    sk_sos_digital_service();
    audio_stop_all();
}

void TestSpeechCallersUseTheVoiceGroup() {
    sk_audio_settings settings = sk_audio_default_settings();
    settings.voice = 0;
    sk_audio_configure(&settings);
    g_cur_func = 0x43129A;
    g_eax = 7;
    sos_digi_start([] { g_eax = 7; });
    Activate(7, 0, 0x7FFF);
    sk_sos_digital_service();
    std::vector<int16_t> pcm(1024 * 2);
    audio_render(pcm.data(), 1024);
    Check(Peak(pcm) == 0, "speech follows the voice volume");
    Put16(Sample(7) + SOS_SAMPLE_FLAGS, 0);
    sk_sos_digital_service();
    sk_audio_configure(&settings);
    settings = sk_audio_default_settings();
    sk_audio_configure(&settings);
}

// A VOICES file in the real layout: count, 12, 0x8000, eight-byte names, offset table, then per entry six u32, text, unsigned 8-bit PCM.
std::vector<uint8_t> SyntheticVoices(const std::vector<std::vector<uint8_t>>& speeches) {
    std::vector<uint8_t> file(0x8000 + 4 * speeches.size(), 0);
    auto put = [&](size_t at, uint32_t v) { std::memcpy(&file[at], &v, 4); };
    put(0, static_cast<uint32_t>(speeches.size()));
    put(4, 12);
    put(8, 0x8000);
    for (size_t i = 0; i < speeches.size(); ++i) {
        char name[9];
        std::snprintf(name, sizeof name, "T-1-%zu", i + 1);
        std::memcpy(&file[12 + 8 * i], name, std::strlen(name));
        put(0x8000 + 4 * i, static_cast<uint32_t>(file.size()));
        const char text[] = "\1T:\0hello";
        uint32_t header[6] = {static_cast<uint32_t>(file.size() + 24 + sizeof text), static_cast<uint32_t>(speeches[i].size()), 1, 0,
                              static_cast<uint32_t>(sizeof text), 1};
        file.insert(file.end(), reinterpret_cast<uint8_t*>(header), reinterpret_cast<uint8_t*>(header) + 24);
        file.insert(file.end(), text, text + sizeof text);
        file.insert(file.end(), speeches[i].begin(), speeches[i].end());
    }
    return file;
}

std::vector<uint8_t> Speech(double phase, size_t bytes) {
    std::vector<uint8_t> pcm(bytes);
    for (size_t i = 0; i < bytes; ++i) pcm[i] = static_cast<uint8_t>(128 + 60 * std::sin(static_cast<double>(i / 2) * 0.02 + phase));
    return pcm;
}

constexpr uint32_t kLengthVa = 0x638638, kEvenVa = 0x63834C, kOddVa = 0x63844C;

void TestSpeechPlaysWholeFromTheResourceAndEndsWhenItReallyEnds() {
    namespace fs = std::filesystem;
    constexpr uint32_t kBlock = 4096, kBlocks = 6, kSource = 0x50000, kBytes = kBlock * kBlocks;
    const fs::path folder = fs::weakly_canonical(fs::temp_directory_path()) / ("stonekeep_sos_speech_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(folder);
    const std::vector<uint8_t> first = Speech(0.0, kBytes), second = Speech(1.3, kBytes);
    {
        const std::vector<uint8_t> voices = SyntheticVoices({first, second});
        std::ofstream(folder / "VOICES", std::ios::binary).write(reinterpret_cast<const char*>(voices.data()), static_cast<std::streamsize>(voices.size()));
    }
    audio_init(1);
    audio_master(127);
    sk_audio_settings settings = sk_audio_default_settings();
    sk_audio_configure(&settings);
    Check(sk_speech_start(), "SDL3_mixer starts");
    Check(sk_speech_open_voices((folder / "VOICES").string().c_str()) && sk_speech_entry_count() == 2, "the resource is indexed");
    for (int i = 0; i < 256; ++i) g_guest[kEvenVa + i] = g_guest[kOddVa + i] = static_cast<uint8_t>(i);
    Put32(kLengthVa, kBytes);
    // The game reads the second speech: the same length, told from the first only by its bytes.
    std::memcpy(&g_guest[kSource], second.data(), kBytes);
    InitDriver();
    g_cur_func = 0x43129A;
    g_eax = 1;
    sos_digi_start([] { g_eax = 1; });
    Activate(1, 0x10, 0);
    Put32(Sample(1) + SOS_SAMPLE_DATA, kSource);
    Put32(Sample(1) + SOS_SAMPLE_LENGTH, kBlock);
    Put16(Sample(1) + SOS_SAMPLE_CHANNEL, SOS_INTERLEAVED);
    Put32(Sample(1) + SOS_SAMPLE_CALLBACK, 0x430648);
    g_callbacks.clear();
    g_done_while_speech_played = -1;
    uint32_t next = 1;
    std::vector<float> heard;
    const sk_speech_stats before = sk_speech_get_stats();
    for (int pass = 0; pass < 600 && (Get16(Sample(1) + SOS_SAMPLE_FLAGS) & SOS_ACTIVE); ++pass) {
        if (next < kBlocks) {
            g_continue_sample = Sample(1);
            g_continue_with = kSource + next * kBlock;
        }
        const size_t calls = g_callbacks.size();
        sk_sos_digital_service();
        for (size_t i = calls; i < g_callbacks.size(); ++i)
            if (g_callbacks[i].args[2] == SOS_CALLBACK_PROCESSED && g_continue_with == 0 && next < kBlocks) ++next;
        g_continue_sample = 0;
        g_continue_with = 0;
        std::vector<int16_t> chunk(256 * 2);
        audio_render(chunk.data(), 256);
        for (int16_t v : chunk) heard.push_back(v);
    }
    const sk_speech_stats after = sk_speech_get_stats();
    Check(after.started == before.started + 1 && sk_speech_current() == -1, "one speech started, none left running");
    Check(after.completed == before.completed + 1 && after.interrupted == before.interrupted, "it completed, it was not cut");
    Check(after.frames_consumed - before.frames_consumed == kBytes / 2, "every frame of the resource was played");
    Check(next == kBlocks, "the game was asked for each following block");
    Check(g_done_while_speech_played == 0, "the game is told it is done only once the speech has really ended");
    size_t frames_with_sound = 0;
    for (size_t i = 0; i + 1 < heard.size(); i += 2) frames_with_sound += heard[i] != 0 || heard[i + 1] != 0;
    const double expected = static_cast<double>(kBytes / 2) * audio_rate() / 22050.0;
    Check(std::fabs(static_cast<double>(frames_with_sound) - expected) < expected * 0.02, "its length is the resource's length");
    Check(Get16(Sample(1) + SOS_SAMPLE_FLAGS) == 0x10, "the sample is released with the flags the game gave it");

    // The streamer goes on starting what is left of its ring with the length it still holds: no sound, the game is told they are done.
    const sk_speech_stats finished = sk_speech_get_stats();
    for (uint32_t i = 0; i < kBlock; ++i) g_guest[kSource + i] = static_cast<uint8_t>(200 + (i & 7));
    int leftover_sound = 0, leftover_open = 0;
    for (uint32_t stray = 0; stray < 6; ++stray) {
        g_cur_func = 0x43129A;
        g_eax = 3;
        sos_digi_start([] { g_eax = 3; });
        Activate(3, 0x10, 0);
        Put32(Sample(3) + SOS_SAMPLE_DATA, kSource);
        Put32(Sample(3) + SOS_SAMPLE_LENGTH, kBlock);
        Put16(Sample(3) + SOS_SAMPLE_CHANNEL, SOS_INTERLEAVED);
        sk_sos_digital_service();
        std::vector<int16_t> silent(512 * 2);
        audio_render(silent.data(), 512);
        leftover_sound += Peak(silent) != 0;
        leftover_open += (Get16(Sample(3) + SOS_SAMPLE_FLAGS) & SOS_ACTIVE) != 0;
    }
    Check(leftover_sound == 0, "nothing of the finished stream is played again");
    Check(leftover_open == 0, "each leftover start is answered as done, so the game never waits on it");
    Check(sk_speech_get_stats().started == finished.started && sk_speech_get_stats().fallbacks == finished.fallbacks,
          "leftovers neither start a speech nor fall back to the game's own stream");
    Check(sk_speech_get_stats().bad_restarts == finished.bad_restarts + 6, "they are counted as restarts after the end");

    // The same phrase asked for again is a new speech.
    std::memcpy(&g_guest[kSource], second.data(), kBlock);
    g_cur_func = 0x43129A;
    g_eax = 1;
    sos_digi_start([] { g_eax = 1; });
    Activate(1, 0x10, 0);
    Put32(Sample(1) + SOS_SAMPLE_DATA, kSource);
    Put32(Sample(1) + SOS_SAMPLE_LENGTH, kBlock);
    Put16(Sample(1) + SOS_SAMPLE_CHANNEL, SOS_INTERLEAVED);
    sk_sos_digital_service();
    Check(sk_speech_playing() && sk_speech_get_stats().started == finished.started + 1, "asking for the same phrase again plays it again");
    Put16(Sample(1) + SOS_SAMPLE_FLAGS, 0);
    sk_sos_digital_service();

    // The slot is released by the game while the speech runs: an interruption, not a completion.
    g_eax = 1;
    sos_digi_start([] { g_eax = 1; });
    Activate(1, 0x10, 0);
    Put32(Sample(1) + SOS_SAMPLE_DATA, kSource);
    Put32(Sample(1) + SOS_SAMPLE_LENGTH, kBlock);
    Put16(Sample(1) + SOS_SAMPLE_CHANNEL, SOS_INTERLEAVED);
    sk_sos_digital_service();
    std::vector<int16_t> chunk(1024 * 2);
    audio_render(chunk.data(), 1024);
    Check(sk_speech_playing(), "the speech runs again");
    Put16(Sample(1) + SOS_SAMPLE_FLAGS, 0);
    sk_sos_digital_service();
    Check(!sk_speech_playing() && sk_speech_get_stats().interrupted == after.interrupted + 2, "released by the game, it stops as an interruption");

    // A speech the resource does not have plays from the game's own stream, once.
    for (uint32_t i = 0; i < kBlock; ++i) g_guest[kSource + i] = 200;
    g_eax = 2;
    sos_digi_start([] { g_eax = 2; });
    Activate(2, 0x10, 0);
    Put32(Sample(2) + SOS_SAMPLE_DATA, kSource);
    Put32(Sample(2) + SOS_SAMPLE_LENGTH, kBlock);
    Put16(Sample(2) + SOS_SAMPLE_CHANNEL, SOS_INTERLEAVED);
    const uint64_t started = sk_speech_get_stats().started;
    sk_sos_digital_service();
    audio_render(chunk.data(), 1024);
    Check(sk_speech_get_stats().started == started && Peak(chunk) > 5000, "an unknown speech is not lost");
    Check(sk_speech_get_stats().fallbacks >= 1, "and the fallback is counted");
    Put16(Sample(2) + SOS_SAMPLE_FLAGS, 0);
    sk_sos_digital_service();

    sk_speech_stop_engine();
    audio_stop_all();
    std::error_code ec;
    fs::remove_all(folder, ec);
}


int g_lifted_position_calls;

uint32_t AskPosition() {
    g_esp = kStack;
    g_eax = 0;
    g_edx = 1;
    sos_digi_position([] { ++g_lifted_position_calls; g_eax = 0xDEAD; });
    return g_eax;
}

// The game's speech clock must follow the track exactly: the lifted routine would subtract a DMA lead the host does not have.
void TestSpeechClockFollowsTheTrackAndSurvivesItsEnd() {
    namespace fs = std::filesystem;
    constexpr uint32_t kBlock = 4096, kBlocks = 6, kSource = 0x50000, kBytes = kBlock * kBlocks;
    const fs::path folder = fs::weakly_canonical(fs::temp_directory_path()) / ("stonekeep_sos_clock_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(folder);
    const std::vector<uint8_t> speech = Speech(0.4, kBytes);
    {
        const std::vector<uint8_t> voices = SyntheticVoices({speech});
        std::ofstream(folder / "VOICES", std::ios::binary).write(reinterpret_cast<const char*>(voices.data()), static_cast<std::streamsize>(voices.size()));
    }
    audio_init(1);
    audio_master(127);
    sk_audio_settings settings = sk_audio_default_settings();
    sk_audio_configure(&settings);
    Check(sk_speech_start() && sk_speech_open_voices((folder / "VOICES").string().c_str()), "the clock test has its resource");
    for (int i = 0; i < 256; ++i) g_guest[kEvenVa + i] = g_guest[kOddVa + i] = static_cast<uint8_t>(i);
    Put32(kLengthVa, kBytes);
    std::memcpy(&g_guest[kSource], speech.data(), kBytes);
    InitDriver();

    g_lifted_position_calls = 0;
    AskPosition();
    Check(g_lifted_position_calls == 1, "with no speech running the game's own routine answers");

    g_cur_func = 0x43129A;
    g_eax = 1;
    sos_digi_start([] { g_eax = 1; });
    Activate(1, 0x10, 0);
    Put32(Sample(1) + SOS_SAMPLE_DATA, kSource);
    Put32(Sample(1) + SOS_SAMPLE_LENGTH, kBlock);
    Put16(Sample(1) + SOS_SAMPLE_CHANNEL, SOS_INTERLEAVED);
    Put32(Sample(1) + SOS_SAMPLE_CALLBACK, 0x430648);
    sk_sos_digital_service();

    g_lifted_position_calls = 0;
    uint32_t previous = 0;
    bool monotonic = true, exact = true;
    uint32_t next = 1;
    for (int pass = 0; pass < 60; ++pass) {
        std::vector<int16_t> chunk(512 * 2);
        audio_render(chunk.data(), 512);
        if (next < kBlocks) {
            g_continue_sample = Sample(1);
            g_continue_with = kSource + next * kBlock;
        }
        sk_sos_digital_service();
        if (g_continue_with == 0) ++next;
        g_continue_sample = 0;
        g_continue_with = 0;
        const uint32_t answer = AskPosition();
        monotonic &= answer >= previous;
        exact &= answer == static_cast<uint32_t>(sk_speech_position() * 2) || !sk_speech_playing();
        previous = answer;
    }
    Check(g_lifted_position_calls == 0, "while a speech plays the host answers the clock");
    Check(monotonic && exact, "the clock is the track position in source bytes, never behind it");
    Check(previous > 0, "the clock moved with the audio");

    for (int pass = 0; pass < 400 && sk_speech_playing(); ++pass) {
        std::vector<int16_t> chunk(512 * 2);
        audio_render(chunk.data(), 512);
        if (!sk_speech_playing()) break;
        if (next < kBlocks) {
            g_continue_sample = Sample(1);
            g_continue_with = kSource + next * kBlock;
        }
        sk_sos_digital_service();
        if (g_continue_with == 0) ++next;
        g_continue_sample = 0;
        g_continue_with = 0;
    }
    Check(AskPosition() == kBytes && g_lifted_position_calls == 0, "after the track ended the clock reads the whole length until the game is told");
    sk_sos_digital_service();
    sk_sos_digital_service();
    AskPosition();
    Check(g_lifted_position_calls == 1, "once the game is told the speech is done its own routine answers again");

    sos_speech_step([] {});
    sk_speech_stop_engine();
    audio_stop_all();
    std::error_code ec;
    fs::remove_all(folder, ec);
}

std::vector<uint8_t> SyntheticHmp() {
    std::vector<uint8_t> hmp(0x308, 0);
    std::memcpy(hmp.data(), "HMIMIDIP", 8);
    hmp[0x30] = 2;
    hmp[0x38] = 120;
    auto track = [&](std::vector<uint8_t> events) {
        uint32_t length = static_cast<uint32_t>(12 + events.size());
        std::vector<uint8_t> header(12, 0);
        std::memcpy(&header[4], &length, 4);
        hmp.insert(hmp.end(), header.begin(), header.end());
        hmp.insert(hmp.end(), events.begin(), events.end());
    };
    track({0x80, 0xFF, 0x2F, 0x00});
    track({0x80, 0xC0, 5, 0x80, 0x90, 60, 100, 0xF8, 0x80, 60, 0, 0x80, 0xFF, 0x2F, 0x00});
    return hmp;
}

void TestHmpParserReadsNotesAndTiming() {
    std::vector<uint8_t> hmp = SyntheticHmp();
    sk_music_song song;
    Check(sk_music_parse_hmp(hmp.data(), hmp.size(), &song) == 1, "a synthetic HMP parses");
    Check(song.count == 3, "program change, note on and note off");
    if (song.count == 3) {
        bool note_on = false;
        for (int i = 0; i < song.count; ++i) {
            if (song.events[i].message == (0x90u | 60u << 8 | 100u << 16) && song.events[i].tick == 0) note_on = true;
        }
        Check(note_on, "note on keeps key and velocity");
        Check(song.events[2].tick == 120, "a delta of 120 ticks is read least significant group first");
    }
    Check(song.ticks_per_second == 120 && sk_music_seconds(&song) == 1.0, "120 ticks a second, one second long");
    sk_music_free(&song);
    Check(sk_music_parse_hmp(hmp.data(), 16, &song) == 0, "a truncated file is refused");
}

void TestRevision2HmpStartsItsTracksLater() {
    std::vector<uint8_t> v1 = SyntheticHmp();
    std::vector<uint8_t> v2(v1.begin(), v1.begin() + 0x308);
    std::memcpy(&v2[8], "013195", 6);
    v2.resize(0x388, 0);
    v2.insert(v2.end(), v1.begin() + 0x308, v1.end());
    sk_music_song song;
    Check(sk_music_parse_hmp(v2.data(), v2.size(), &song) == 1 && song.count == 3,
          "an HMIMIDIP013195 song reads its tracks from 0x388");
    sk_music_free(&song);
}

void TestRealHmpFromTheGame() {
    const char* path = std::getenv("STONEKEEP_HMP");
    if (!path) return;
    std::ifstream file(path, std::ios::binary);
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    sk_music_song song;
    Check(sk_music_parse_hmp(data.data(), data.size(), &song) == 1, "the game's HMP parses");
    int notes = 0;
    for (int i = 0; i < song.count; ++i) {
        if ((song.events[i].message & 0xF0) == 0x90 && (song.events[i].message >> 16 & 0x7F) != 0) ++notes;
    }
    std::printf("hmp %s: %d events, %d notes, %.1f s\n", path, song.count, notes, sk_music_seconds(&song));
    Check(notes > 10, "the game's HMP has real notes");
    sk_music_free(&song);
}

struct Recorded {
    std::vector<std::vector<uint8_t>> messages;
};

void Record(const uint8_t* message, int length, void* user) {
    static_cast<Recorded*>(user)->messages.emplace_back(message, message + length);
}

void TestSongOverridesPlayThroughTheMidiSink() {
    std::vector<uint8_t> hmp = SyntheticHmp();
    const uint32_t data = 0x40000;
    const uint32_t desc = 0x41000;
    const uint32_t handle = 0x41100;
    std::memcpy(&g_guest[data], hmp.data(), hmp.size());
    Put32(desc, data);
    Put32(kStack + 4, handle);
    Put32(kStack + 8, 0x178);
    g_esp = kStack;
    g_eax = desc;
    sos_midi_init_song(nullptr);
    Check(g_eax == 0 && g_esp == kStack + 4 + 8, "init song succeeds and pops its far handle pointer");
    Recorded recorded;
    sk_midi_set_recorder(Record, &recorded);
    Check(sk_music_start(static_cast<int>(Get32(handle))) == 1, "the song starts");
    for (int i = 0; i < 300 && sk_music_playing(static_cast<int>(Get32(handle))); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    g_esp = kStack;
    g_eax = Get32(handle);
    sos_midi_song_done(nullptr);
    Check(g_eax == 1, "song done after it played");
    bool note = false;
    for (auto& m : recorded.messages) {
        if (m.size() == 3 && m[0] == 0x90 && m[1] == 60 && m[2] == 100) note = true;
    }
    Check(note, "the note reached the MIDI sink");
    sk_midi_set_recorder(nullptr, nullptr);
    sk_music_unload(static_cast<int>(Get32(handle)));
}

}

int main() {
    TestInitDriverFollowsTheWatcomAbi();
    TestCapsDescribeTheConfiguredCard();
    TestServicePlaysFinishesAndCallsBack();
    TestContinueSampleQueuesTheNextBlockWithoutAGap();
    TestUnderrunStillAsksForMoreAndResumes();
    TestLoopingSampleKeepsPlayingAndStopsWhenTheLibraryClearsIt();
    TestVolumePanAndMute();
    TestVolumeFieldOnlyCountsWithTheVolumeFlag();
    TestSpeechCallersUseTheVoiceGroup();
    TestSpeechIsContinuedByProcessedNotRestartedByDone();
    TestSpeechSurvivesTheGameReusingItsBuffer();
    TestSpeechPlaysWholeFromTheResourceAndEndsWhenItReallyEnds();
    TestSpeechClockFollowsTheTrackAndSurvivesItsEnd();
    TestHmpParserReadsNotesAndTiming();
    TestRevision2HmpStartsItsTracksLater();
    TestRealHmpFromTheGame();
    TestSongOverridesPlayThroughTheMidiSink();
    if (g_failures == 0) std::printf("sos_host tests passed\n");
    return g_failures == 0 ? 0 : 1;
}
