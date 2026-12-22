#include <algorithm>
#include <atomic>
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
#include <string>
#include <thread>
#include <vector>

#include "support/french_release.h"

extern "C" {
#include "audio/sk_mixer.h"
#include "audio/sk_speech.h"
#include "recomp_types.h"
#include "runtime/midi_out.h"
#include "runtime/sk_audio.h"
#include "runtime/sk_levels.h"
#include "runtime/sk_music.h"
#include "runtime/dialogue_skip.h"
#include "runtime/sos_host.h"
#include "voice_pages.h"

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
// The game's streamer for the dialogue tests: each _SAMPLE_PROCESSED of its sample continues it with the next block.
uint32_t g_stream_sample, g_stream_source, g_stream_next, g_stream_blocks;
// sosDIGIStopSample(driver, sample), the game's answer to Space: the library clears the sample.
constexpr uint32_t kStopSample = 0x4A918B;
struct Stop {
    uint32_t driver, sample;
};
std::vector<Stop> g_stops;
uint32_t dos32_call(uint32_t va, int n, const uint32_t* args) {
    if (va == kStopSample) {
        g_stops.push_back({g_eax, g_edx});
        const uint32_t sample = g_edx < SOS_SLOTS ? *reinterpret_cast<uint32_t*>(&g_guest[SOS_SLOT_TABLE_VA + g_edx * 6]) : 0;
        if (sample) g_guest[sample + SOS_SAMPLE_FLAGS + 1] &= 0x7F;
        return 0;
    }
    g_callbacks.push_back({va, std::vector<uint32_t>(args, args + n)});
    if (n == 4 && args[2] == 0 && g_stream_sample && g_stream_next < g_stream_blocks) {
        const uint32_t next = g_stream_source + g_stream_next++ * 4096;
        std::memcpy(&g_guest[g_stream_sample + 0x08], &next, 4);
    }
    if (n == 4 && args[2] == 2) g_done_while_speech_played = sk_speech_playing();
    if (n == 4 && args[2] == 0 && g_continue_sample && g_continue_with) {
        std::memcpy(&g_guest[g_continue_sample + 0x08], &g_continue_with, 4);
        g_continue_with = 0;
    }
    return 0;
}
void sk_host_call_register(uint32_t va, void (*fn)(void)) { g_host_calls[va] = fn; }
// dos32_idle(0) is one poll: the timer interrupt runs the game's SOS service.
std::atomic<int> g_idles;
void dos32_idle(double) {
    ++g_idles;
    sk_sos_digital_service();
}
void sk_runtime_log(const char*) {}

void sos_digi_init_driver(void (*lifted)(void));
void sos_digi_caps(void (*lifted)(void));
void sos_digi_bytes_played(void (*lifted)(void));
void sos_digi_start(void (*lifted)(void));
void sos_digi_position(void (*lifted)(void));
void sos_speech_step(void (*lifted)(void));
void sos_speech_session(void (*lifted)(void));
void sos_speech_tick(void (*lifted)(void));
void sos_digi_master_volume(void (*lifted)(void));
void sos_midi_init_song(void (*lifted)(void));
void sos_midi_start_song(void (*lifted)(void));
void sos_midi_set_song_volume(void (*lifted)(void));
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

struct LogCapture {
    std::string line;
    int lines = 0;
};
LogCapture* g_capture;

void CaptureLog(const char* line, int) {
    if (!g_capture || std::strstr(line, "game thread CPU") == nullptr) return;
    g_capture->line = line;
    ++g_capture->lines;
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
std::vector<uint8_t> SyntheticVoices(const std::vector<std::vector<uint8_t>>& speeches, uint32_t pages = 1) {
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
                              static_cast<uint32_t>(sizeof text), pages};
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

size_t DoneCallbacks() {
    size_t done = 0;
    for (const Callback& c : g_callbacks) done += c.args.size() == 4 && c.args[2] == SOS_CALLBACK_DONE;
    return done;
}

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
    constexpr int kPassFrames = 512;
    // Three quarters of the track, in mixer passes: the end is the next stage's to reach, with the game not yet told.
    const int observed = static_cast<int>(static_cast<double>(kBytes / 2) * audio_rate() / 22050.0 / kPassFrames * 0.75);
    Check(observed >= 8, "the clock is observed over several passes");
    for (int pass = 0; pass < observed; ++pass) {
        std::vector<int16_t> chunk(kPassFrames * 2);
        audio_render(chunk.data(), kPassFrames);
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
    Check(sk_speech_playing(), "the speech outlasts the passes that observe its clock");
    Check(g_lifted_position_calls == 0, "while a speech plays the host answers the clock");
    Check(monotonic && exact, "the clock is the track position in source bytes, never behind it");
    Check(previous > 0, "the clock moved with the audio");

    // The mixer reaches the end of the track; the timer has not serviced the sample since, so the game has not been told.
    g_lifted_position_calls = 0;
    const size_t told = DoneCallbacks();
    for (int pass = 0; pass < 400 && sk_speech_playing(); ++pass) {
        std::vector<int16_t> chunk(kPassFrames * 2);
        audio_render(chunk.data(), kPassFrames);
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
    Check(!sk_speech_playing() && (Get16(Sample(1) + SOS_SAMPLE_FLAGS) & SOS_ACTIVE) && DoneCallbacks() == told,
          "the track has ended and the game has not been told");
    Check(AskPosition() == kBytes && AskPosition() == kBytes && g_lifted_position_calls == 0,
          "after the track ended the clock reads the whole length until the game is told");
    sk_sos_digital_service();
    Check(!(Get16(Sample(1) + SOS_SAMPLE_FLAGS) & SOS_ACTIVE) && DoneCallbacks() == told + 1, "the game is told once, and the sample is released");
    sk_sos_digital_service();
    Check(DoneCallbacks() == told + 1, "and not told again");
    AskPosition();
    Check(g_lifted_position_calls == 1, "once the game is told the speech is done its own routine answers again");

    sos_speech_step([] {});
    sk_speech_stop_engine();
    audio_stop_all();
    std::error_code ec;
    fs::remove_all(folder, ec);
}

// ---- Skip Dialogue and the speech loop's wait (0x43129A, its tick 0x430F7A)

constexpr uint32_t kPageVa = 0x63864C, kPagesVa = 0x4E4F50, kPageStartVa = 0x638648, kPageUnitsVa = 0x4E4F48, kLagVa = 0x4E4F44,
                   kByKeyVa = 0x6385E0, kNextKeyVa = 0x6385D4, kLastPageVa = 0x6385DC, kDigitalVa = 0x4E4F5C, kDriverVa = 0x6385D0,
                   kSampleVa = 0x638554;
constexpr uint32_t kLineSource = 0x50000, kLineSlot = 1;

int g_native_space;
uint64_t g_emulated_ticks;

// 0x430F7A as the game has it: the clock (0x432550, the host's), the page (0x430D52), the gestures (0x430E39), then the keys.
void EmulatedTick() {
    ++g_emulated_ticks;
    const uint32_t bytes = AskPosition();
    const int32_t unit = static_cast<int32_t>((bytes + Get32(kLagVa)) / SK_SPEECH_UNIT_BYTES);
    if (Get32(kPagesVa)) {
        if (Get32(kByKeyVa)) {
            if (Get32(kNextKeyVa)) {
                Put32(kNextKeyVa, 0);
                Put32(kPageVa, Get32(kPageVa) + 1);
            }
        } else if (unit - static_cast<int32_t>(Get32(kPageStartVa)) > static_cast<int32_t>(Get32(kPageUnitsVa))) {
            Put32(kPageStartVa, static_cast<uint32_t>(unit));
            Put32(kPageVa, Get32(kPageVa) + 1);
        }
        if (Get32(kPageVa) >= Get32(kPagesVa)) Put32(kLastPageVa, 1);
    }
    sos_speech_step([] {});
    g_eax = 0;
    if (g_native_space) {
        g_native_space = 0;
        g_eax = Get32(kDriverVa);
        g_edx = Get32(kSampleVa);
        dos32_call(kStopSample, 0, nullptr);
        g_eax = 1;
    }
}

// The test is the audio thread too: it renders, then wakes the tick so the test never waits on itself.
uint32_t Tick() {
    sk_speech_wake();
    sos_speech_tick(EmulatedTick);
    return g_eax;
}

int Render(int frames) {
    std::vector<int16_t> chunk(static_cast<size_t>(frames) * 2);
    audio_render(chunk.data(), frames);
    return Peak(chunk);
}

struct LineFiles {
    std::filesystem::path folder;
    ~LineFiles() {
        std::error_code ec;
        if (!folder.empty() && folder.parent_path() == std::filesystem::weakly_canonical(std::filesystem::temp_directory_path()))
            std::filesystem::remove_all(folder, ec);
    }
};

bool OpenVoices(LineFiles* files, const char* tag, const std::vector<std::vector<uint8_t>>& speeches, uint32_t pages) {
    namespace fs = std::filesystem;
    files->folder = fs::weakly_canonical(fs::temp_directory_path()) /
                    (std::string("stonekeep_sos_") + tag + "_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(files->folder);
    {
        const std::vector<uint8_t> voices = SyntheticVoices(speeches, pages);
        std::ofstream(files->folder / "VOICES", std::ios::binary)
            .write(reinterpret_cast<const char*>(voices.data()), static_cast<std::streamsize>(voices.size()));
    }
    audio_init(1);
    audio_master(127);
    sk_audio_settings settings = sk_audio_default_settings();
    sk_audio_configure(&settings);
    return sk_speech_start() && sk_speech_open_voices((files->folder / "VOICES").string().c_str());
}

bool OpenVoices(LineFiles* files, const char* tag, const std::vector<uint8_t>& speech, uint32_t pages) {
    return OpenVoices(files, tag, std::vector<std::vector<uint8_t>>{speech}, pages);
}

// What 0x43129A has done when its loop starts: the speech's first block started, its pages read from the resource.
void StartLine(const uint8_t* pcm, uint32_t bytes, uint32_t pages) {
    for (int i = 0; i < 256; ++i) g_guest[kEvenVa + i] = g_guest[kOddVa + i] = static_cast<uint8_t>(i);
    Put32(kLengthVa, bytes);
    std::memcpy(&g_guest[kLineSource], pcm, bytes);
    InitDriver();
    g_cur_func = 0x43129A;
    g_eax = kLineSlot;
    sos_digi_start([] { g_eax = kLineSlot; });
    Activate(kLineSlot, 0x10, 0);
    Put32(Sample(kLineSlot) + SOS_SAMPLE_DATA, kLineSource);
    Put32(Sample(kLineSlot) + SOS_SAMPLE_LENGTH, 4096);
    Put16(Sample(kLineSlot) + SOS_SAMPLE_CHANNEL, SOS_INTERLEAVED);
    Put32(Sample(kLineSlot) + SOS_SAMPLE_CALLBACK, 0x430648);
    g_stream_sample = Sample(kLineSlot);
    g_stream_source = kLineSource;
    g_stream_next = 1;
    g_stream_blocks = (bytes + 4095) / 4096;
    for (uint32_t va : {kPageVa, kPageStartVa, kLagVa, kByKeyVa, kNextKeyVa, kLastPageVa, kDriverVa}) Put32(va, 0);
    Put32(kPagesVa, pages);
    Put32(kPageUnitsVa, sk_skip_page_units(bytes, pages));
    Put32(kDigitalVa, 1);
    Put32(kSampleVa, kLineSlot);
    g_native_space = 0;
    g_stops.clear();
    sk_sos_digital_service();
}

void EndStream() {
    g_stream_sample = 0;
    Put16(Sample(kLineSlot) + SOS_SAMPLE_FLAGS, 0);
    sk_sos_digital_service();
}

// One step of the loop: the mixer renders a little, the timer runs the service, the game ticks.
void Step() {
    Render(256);
    sk_sos_digital_service();
    Tick();
}

uint32_t Page() { return Get32(kPageVa); }

// A track stopped at once leaves at most the resampler's last frames (a fraction of a millisecond); then nothing.
bool SilentAfterTheTail() {
    std::vector<int16_t> tail(256 * 2);
    audio_render(tail.data(), 256);
    size_t sounding = 0;
    for (size_t i = 0; i < tail.size(); i += 2)
        if (tail[i] != 0 || tail[i + 1] != 0) sounding = i / 2 + 1;
    return sounding <= 4 && Render(1024) == 0;
}

// What the press does, on the game thread, the way the next tick takes it.
uint32_t Press(sk_skip_source_t source) {
    Check(sk_skip_post(source) == 1, "the press reaches the line");
    return Tick();
}

uint32_t g_line_bytes, g_line_pages;
std::vector<uint32_t> g_pages_seen;
bool g_line_ok;

// The loop of a line of N pages with a press on each: each but the last turns one page, the last ends the line.
void SkipEveryPageSession() {
    for (int i = 0; i < 4; ++i) Step();
    g_pages_seen.assign(1, Page());
    const sk_speech_stats before = sk_speech_get_stats();
    for (uint32_t press = 0; press + 1 < g_line_pages; ++press) {
        const uint32_t from = Page();
        const uint32_t heard = static_cast<uint32_t>(sk_speech_position() * 2);
        Check(Press(press % 2 ? SK_SKIP_KEYBOARD : SK_SKIP_CONTROLLER) == 0, "a page skip does not end the line");
        const uint32_t now = static_cast<uint32_t>(sk_speech_position() * 2);
        Check(now > heard && AskPosition() == now, "the audio moved on, and the game's clock is the track right after the seek");
        Tick();
        Check(Page() == from + 1, "the game turns the page on its next tick");
        g_pages_seen.push_back(Page());
        for (int i = 0; i < 3; ++i) Step();
        Check(Page() == from + 1, "one press, one page");
    }
    const size_t done = DoneCallbacks();
    const uint32_t ended = Press(SK_SKIP_KEYBOARD);
    Check(ended == 1 && g_stops.size() == 1 && g_stops[0].driver == 0 && g_stops[0].sample == kLineSlot,
          "the last page ends the line the game's own way, once");
    const sk_speech_stats after = sk_speech_get_stats();
    Check(!sk_speech_playing() && sk_speech_current() == -1, "the track is stopped");
    Check(after.skipped == before.skipped + 1 && after.started == before.started && after.interrupted == before.interrupted &&
              after.completed == before.completed,
          "counted once, as skipped");
    sk_sos_digital_service();
    Check(SilentAfterTheTail(), "nothing more is heard");
    Check(DoneCallbacks() == done, "no done callback after the game stopped the sample");
}

void TestSkipDialogueTurnsEachPageThenEndsTheLine() {
    for (uint32_t pages : {1u, 2u, 3u, 5u}) {
        constexpr uint32_t kBytes = 4096 * 30;
        const std::vector<uint8_t> speech = Speech(0.2 * pages, kBytes);
        LineFiles files;
        Check(OpenVoices(&files, "skip", speech, pages), "the skip test has its resource");
        StartLine(speech.data(), kBytes, pages);
        g_line_bytes = kBytes;
        g_line_pages = pages;
        g_line_ok = true;
        sos_speech_session(SkipEveryPageSession);
        Check(g_line_ok, "every press but the last turns one page, the last ends the line once, silently");
        bool in_order = g_pages_seen.size() == pages;
        for (uint32_t i = 0; i < g_pages_seen.size(); ++i) in_order &= g_pages_seen[i] == i;
        Check(in_order, "the pages are shown one by one, none skipped twice");
        Check(sk_skip_post(SK_SKIP_KEYBOARD) == 0, "after the line no press is taken");

        // The streamer starts what is left of its ring (the middle of the speech): it is not heard again.
        const uint64_t started = sk_speech_get_stats().started;
        std::memcpy(&g_guest[kLineSource], speech.data() + 8192, 4096);
        g_cur_func = 0x43129A;
        g_eax = kLineSlot;
        sos_digi_start([] { g_eax = kLineSlot; });
        Activate(kLineSlot, 0x10, 0);
        Put32(Sample(kLineSlot) + SOS_SAMPLE_DATA, kLineSource);
        Put32(Sample(kLineSlot) + SOS_SAMPLE_LENGTH, 4096);
        Put16(Sample(kLineSlot) + SOS_SAMPLE_CHANNEL, SOS_INTERLEAVED);
        sk_sos_digital_service();
        Check(Render(1024) == 0 && sk_speech_get_stats().started == started && !(Get16(Sample(kLineSlot) + SOS_SAMPLE_FLAGS) & SOS_ACTIVE),
              "what is left of a skipped speech is not played, and the game is told it is done");
        EndStream();
        sk_speech_stop_engine();
        audio_stop_all();
    }
}

void PlayToTheEndSession() {
    for (int i = 0; i < 4000 && (Get16(Sample(kLineSlot) + SOS_SAMPLE_FLAGS) & SOS_ACTIVE); ++i) {
        Step();
        if (Page() + 1 > g_pages_seen.size()) g_pages_seen.push_back(Page());
    }
}

// Off (or no press): the line is the game's own, start to end; Space is the game's own too.
void TestWithoutAPressTheLinePlaysAsBefore() {
    constexpr uint32_t kBytes = 4096 * 20, kPages = 3;
    const std::vector<uint8_t> speech = Speech(0.9, kBytes);
    LineFiles files;
    Check(OpenVoices(&files, "off", speech, kPages), "the Off test has its resource");
    sk_skip_set_enabled(0);
    StartLine(speech.data(), kBytes, kPages);
    const sk_speech_stats before = sk_speech_get_stats();
    g_pages_seen.assign(1, 0);
    g_callbacks.clear();
    sos_speech_session(PlayToTheEndSession);
    const sk_speech_stats after = sk_speech_get_stats();
    Check(after.completed == before.completed + 1 && after.skipped == before.skipped, "it plays to its end and completes");
    Check(after.frames_consumed - before.frames_consumed == kBytes / 2, "every frame is heard");
    Check(g_pages_seen.size() >= kPages && Page() >= kPages - 1, "the pages turn with the audio");
    Check(DoneCallbacks() == 1 && g_stops.empty(), "the game is told once that it is done, nothing is stopped");

    // The game's own Space (Skip Dialogue Off) still ends the line, and the track with it.
    StartLine(speech.data(), kBytes, kPages);
    struct Session {
        static void Run() {
            for (int i = 0; i < 4; ++i) Step();
            g_native_space = 1;
            g_line_ok = Tick() == 1 && g_stops.size() == 1;
            g_line_ok &= !sk_speech_playing();
            sk_sos_digital_service();
            g_line_ok &= SilentAfterTheTail();
        }
    };
    const uint64_t skipped = sk_speech_get_stats().skipped;
    sos_speech_session(Session::Run);
    Check(g_line_ok && sk_speech_get_stats().skipped == skipped + 1, "the game's own Space stops the track once, as a skip");
    EndStream();
    sk_speech_stop_engine();
    audio_stop_all();
}

// Enter switched the subtitles to paging by key: a press is the game's own paging key, and the last page ends the line.
void TestPagingByKeyUsesTheGamesOwnKey() {
    constexpr uint32_t kBytes = 4096 * 20, kPages = 3;
    const std::vector<uint8_t> speech = Speech(1.7, kBytes);
    LineFiles files;
    Check(OpenVoices(&files, "manual", speech, kPages), "the paging test has its resource");
    StartLine(speech.data(), kBytes, kPages);
    struct Session {
        static void Run() {
            Step();
            Put32(kByKeyVa, 1);
            const int64_t at = sk_speech_position();
            g_line_ok = Press(SK_SKIP_KEYBOARD) == 0 && Get32(kNextKeyVa) == 1;
            g_line_ok &= sk_speech_position() - at < 2048;  // the audio is not moved
            Tick();
            g_line_ok &= Page() == 1;
            Press(SK_SKIP_CONTROLLER);
            Tick();
            g_line_ok &= Page() == 2;
            g_line_ok &= Press(SK_SKIP_KEYBOARD) == 1 && g_stops.size() == 1 && !sk_speech_playing();
        }
    };
    sos_speech_session(Session::Run);
    Check(g_line_ok, "by key, each press is one page and the last ends the line");
    EndStream();
    sk_speech_stop_engine();
    audio_stop_all();
}

// The game quits in the middle of a line.
void TestShutdownDuringALine() {
    constexpr uint32_t kBytes = 4096 * 20;
    const std::vector<uint8_t> speech = Speech(2.3, kBytes);
    LineFiles files;
    Check(OpenVoices(&files, "quit", speech, 2), "the shutdown test has its resource");
    StartLine(speech.data(), kBytes, 2);
    LogCapture capture;
    g_capture = &capture;
    audio_set_logger(CaptureLog);
    struct Session {
        static void Run() {
            for (int i = 0; i < 4; ++i) Step();
            const sk_speech_stats before = sk_speech_get_stats();
            sk_sos_shutdown();
            const sk_speech_stats after = sk_speech_get_stats();
            g_line_ok = after.interrupted == before.interrupted + 1 && after.skipped == before.skipped && !sk_speech_playing();
            g_line_ok &= sk_skip_post(SK_SKIP_KEYBOARD) == 0;
        }
    };
    sos_speech_session(Session::Run);
    audio_set_logger(nullptr);
    g_capture = nullptr;
    Check(g_line_ok, "a line cut by the shutdown stops as interrupted and takes no more presses");
    Check(capture.lines == 1 && capture.line.find("game thread CPU ") != std::string::npos &&
              capture.line.find("unavailable") == std::string::npos,
          "ending on the line's own thread reports its CPU");
    Check(SilentAfterTheTail(), "and is not heard after");
    EndStream();
    sk_speech_stop_engine();
    audio_stop_all();
}

std::atomic<int> g_quit_started{0};
std::atomic<int> g_quit_release{0};

void QuitSession() {
    g_quit_started = 1;
    while (!g_quit_release.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

// The window closes: the game thread leaves the speech loop, and the presenter thread ends the line.
void TestShutdownOnAnotherThreadDoesNotUnderflow() {
    constexpr uint32_t kBytes = 4096 * 20;
    const std::vector<uint8_t> speech = Speech(2.3, kBytes);
    LineFiles files;
    Check(OpenVoices(&files, "quit-thread", speech, 2), "the cross-thread shutdown test has its resource");
    StartLine(speech.data(), kBytes, 2);
    g_quit_started = 0;
    g_quit_release = 0;
    LogCapture capture;
    g_capture = &capture;
    audio_set_logger(CaptureLog);
    std::thread session([] { sos_speech_session(QuitSession); });
    for (int i = 0; i < 5000 && !g_quit_started.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Check(g_quit_started.load(), "the session thread reaches the line");
    const sk_speech_stats before = sk_speech_get_stats();
    sk_sos_shutdown();
    const sk_speech_stats after = sk_speech_get_stats();
    g_quit_release = 1;
    session.join();
    audio_set_logger(nullptr);
    g_capture = nullptr;
    Check(after.interrupted == before.interrupted + 1, "the line is interrupted once");
    Check(capture.lines == 1 && capture.line.find("game thread CPU unavailable") != std::string::npos,
          "a line ended on another thread reports its CPU as unavailable");
    Check(capture.line.find("184467") == std::string::npos, "and never prints an underflowed time");
    EndStream();
    sk_speech_stop_engine();
    audio_stop_all();
}

// The game's loop on a real clock: the audio thread renders every 10 ms, the game thread ticks. Without the wait the tick spins;
// with it, it runs once per mix. A press from the input thread is taken at once.
std::atomic<bool> g_rendering;
std::atomic<int64_t> g_posted_at_ns;
uint64_t g_wait_ticks;
double g_wait_seconds, g_skip_latency_ms;

int64_t SteadyNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void RealTimeSession() {
    const int64_t start = SteadyNs();
    const uint64_t ticks = g_emulated_ticks;
    std::thread input([] {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        g_posted_at_ns = SteadyNs();
        sk_skip_post(SK_SKIP_CONTROLLER);
        sk_speech_wake();
    });
    while ((Get16(Sample(kLineSlot) + SOS_SAMPLE_FLAGS) & SOS_ACTIVE) && SteadyNs() - start < 10000000000ll) {
        sos_speech_tick(EmulatedTick);
        if (g_skip_latency_ms < 0 && Page() == 1) g_skip_latency_ms = static_cast<double>(SteadyNs() - g_posted_at_ns) / 1e6;
    }
    input.join();
    g_wait_ticks = g_emulated_ticks - ticks;
    g_wait_seconds = static_cast<double>(SteadyNs() - start) / 1e9;
}

void TestTheLoopWaitsForTheMixerInsteadOfSpinning() {
    constexpr uint32_t kBytes = 4096 * 24, kPages = 2;
    const std::vector<uint8_t> speech = Speech(0.6, kBytes);
    LineFiles files;
    Check(OpenVoices(&files, "wait", speech, kPages), "the wait test has its resource");
    StartLine(speech.data(), kBytes, kPages);
    g_rendering = true;
    std::thread audio([] {
        const int frames = audio_rate() / 100;
        std::vector<int16_t> chunk(static_cast<size_t>(frames) * 2);
        auto next = std::chrono::steady_clock::now();
        while (g_rendering) {
            audio_render(chunk.data(), frames);
            next += std::chrono::milliseconds(10);
            std::this_thread::sleep_until(next);
        }
    });

    // The game's own loop, as lifted: the tick back to back for 100 ms.
    const int64_t spin_start = SteadyNs();
    const uint64_t spin_ticks = g_emulated_ticks;
    while (SteadyNs() - spin_start < 100000000ll) EmulatedTick();
    const double spin_rate = static_cast<double>(g_emulated_ticks - spin_ticks) / (static_cast<double>(SteadyNs() - spin_start) / 1e9);

    g_posted_at_ns = SteadyNs() + 3600000000000ll;
    g_skip_latency_ms = -1.0;
    const int idles = g_idles;
    const sk_speech_stats before = sk_speech_get_stats();
    sos_speech_session(RealTimeSession);
    g_rendering = false;
    audio.join();
    const double wait_rate = static_cast<double>(g_wait_ticks) / g_wait_seconds;
    const double reduction = 100.0 * (1.0 - wait_rate / spin_rate);
    std::printf("speech loop: %.0f position queries/s spinning, %.1f/s waiting (%.3f%% fewer), %d polls in %.2f s, "
                "a press turned the page %.2f ms after it was posted\n",
                spin_rate, wait_rate, reduction, g_idles - idles, g_wait_seconds, g_skip_latency_ms);
    const sk_speech_stats after = sk_speech_get_stats();
    Check(wait_rate < 1000.0 && reduction > 99.0, "the loop ticks with the mixer, not millions of times a second");
    Check(g_skip_latency_ms >= 0.0 && g_skip_latency_ms < 100.0, "a press is taken without waiting for the next page");
    Check(after.completed == before.completed + 1 && after.skipped == before.skipped, "the line goes on after the page skip and completes");
    Check(Page() >= kPages - 1, "and the last page is shown");
    EndStream();
    sk_speech_stop_engine();
    audio_stop_all();
}

// ---- The game's speech clock (0x432550) through the life of a line

uint32_t HeardBytes() { return static_cast<uint32_t>(sk_speech_position() * 2); }

// A line with no press and its clock asked at every step: the track's own position in source bytes, held at the full length
// from the end of the track until the game is told, and the game's routine afterwards.
void PlayLineAskingTheClock(const uint8_t* pcm, uint32_t bytes, uint32_t pages) {
    g_callbacks.clear();
    const sk_speech_stats before = sk_speech_get_stats();
    StartLine(pcm, bytes, pages);
    g_lifted_position_calls = 0;
    uint32_t previous = 0, answers = 0;
    bool monotonic = true, exact = true;
    for (int step = 0; step < 60000; ++step) {
        Render(256);
        if (!sk_speech_playing()) break;
        sk_sos_digital_service();
        Tick();
        const uint32_t answer = AskPosition();
        monotonic &= answer >= previous;
        exact &= answer == HeardBytes() && answer <= bytes;
        previous = answer;
        ++answers;
    }
    Check(answers > 10 && previous > 0 && monotonic && exact, "the clock is the track's position in source bytes, never behind it");
    Check(!sk_speech_playing() && (Get16(Sample(kLineSlot) + SOS_SAMPLE_FLAGS) & SOS_ACTIVE) && DoneCallbacks() == 0,
          "the track has ended and the game has not been told");
    Check(AskPosition() == bytes && AskPosition() == bytes, "from the end of the track the clock reads the whole length");
    Check(g_lifted_position_calls == 0, "the game's own routine was not asked while the host held the clock");
    // The tick reads the clock, then its idle poll runs the timer's service: that is the moment the game is told.
    Tick();
    Check(Page() + 1 >= pages && g_lifted_position_calls == 0, "the tick at the end read the whole length and showed the last page");
    Check(!(Get16(Sample(kLineSlot) + SOS_SAMPLE_FLAGS) & SOS_ACTIVE) && DoneCallbacks() == 1, "the game is told once, and the sample is released");
    AskPosition();
    Check(g_lifted_position_calls == 1, "once it is told, the clock is the game's own routine again");
    sk_sos_digital_service();
    Check(DoneCallbacks() == 1, "it is not told twice");
    const sk_speech_stats after = sk_speech_get_stats();
    Check(after.completed == before.completed + 1 && after.started == before.started + 1 && after.skipped == before.skipped &&
              after.interrupted == before.interrupted && after.frames_consumed - before.frames_consumed == bytes / 2,
          "the line completed, every frame of it heard");
    EndStream();
}

void TestTheClockServesAWholeLineAndHandsBackWhenTheGameIsTold() {
    for (uint32_t pages : {1u, 3u}) {
        constexpr uint32_t kBytes = 4096 * 12;
        const std::vector<uint8_t> speech = Speech(0.3 * pages, kBytes);
        LineFiles files;
        Check(OpenVoices(&files, "clockline", speech, pages), "the clock line has its resource");
        PlayLineAskingTheClock(speech.data(), kBytes, pages);
        sk_speech_stop_engine();
        audio_stop_all();
    }
}

void TestTheGameReleasingTheStreamEarlyHandsTheClockBack() {
    constexpr uint32_t kBytes = 4096 * 20;
    const std::vector<uint8_t> speech = Speech(0.8, kBytes);
    LineFiles files;
    Check(OpenVoices(&files, "released", speech, 2), "the release test has its resource");
    g_callbacks.clear();
    StartLine(speech.data(), kBytes, 2);
    for (int i = 0; i < 6; ++i) Step();
    g_lifted_position_calls = 0;
    const uint32_t heard = AskPosition();
    Check(heard > 0 && heard == HeardBytes() && g_lifted_position_calls == 0, "while the line plays the host answers the clock");
    const sk_speech_stats before = sk_speech_get_stats();
    EndStream();
    const sk_speech_stats after = sk_speech_get_stats();
    Check(!sk_speech_playing() && sk_speech_current() == -1 && after.interrupted == before.interrupted + 1 &&
              after.completed == before.completed && after.skipped == before.skipped,
          "a stream the game released stops the track as an interruption");
    AskPosition();
    Check(g_lifted_position_calls == 1, "and the clock is the game's own routine at once");
    Check(DoneCallbacks() == 0, "a sample the game released itself is not told it is done");
    Check(SilentAfterTheTail(), "nothing is heard after");
    sk_speech_stop_engine();
    audio_stop_all();
}

void TestTheNextSpeechTakesTheClockFromTheOneBeforeIt() {
    constexpr uint32_t kFirst = 4096 * 16, kSecond = 4096 * 8, kSource2 = 0x70000, kSlot2 = 2;
    const std::vector<uint8_t> first = Speech(0.5, kFirst), second = Speech(1.9, kSecond);
    LineFiles files;
    Check(OpenVoices(&files, "next", {first, second}, 2), "both speeches are in the resource");
    g_callbacks.clear();
    StartLine(first.data(), kFirst, 2);
    for (int i = 0; i < 8; ++i) Step();
    g_lifted_position_calls = 0;
    const uint32_t first_heard = AskPosition();
    Check(first_heard > 0 && first_heard == HeardBytes(), "the first speech runs on its own clock");

    // The game starts the next speech in another slot while the first still plays.
    Put32(kLengthVa, kSecond);
    std::memcpy(&g_guest[kSource2], second.data(), kSecond);
    g_cur_func = 0x43129A;
    g_eax = kSlot2;
    sos_digi_start([] { g_eax = kSlot2; });
    Activate(kSlot2, 0x10, 0);
    Put32(Sample(kSlot2) + SOS_SAMPLE_DATA, kSource2);
    Put32(Sample(kSlot2) + SOS_SAMPLE_LENGTH, 4096);
    Put16(Sample(kSlot2) + SOS_SAMPLE_CHANNEL, SOS_INTERLEAVED);
    Put32(Sample(kSlot2) + SOS_SAMPLE_CALLBACK, 0x430648);
    g_stream_sample = Sample(kSlot2);
    g_stream_source = kSource2;
    g_stream_next = 1;
    g_stream_blocks = kSecond / 4096;
    const sk_speech_stats before = sk_speech_get_stats();
    const size_t done = DoneCallbacks();
    sk_sos_digital_service();
    const sk_speech_stats started = sk_speech_get_stats();
    Check(started.started == before.started + 1 && started.interrupted == before.interrupted + 1 && started.completed == before.completed,
          "the next speech interrupts the first, once");
    Check(!(Get16(Sample(kLineSlot) + SOS_SAMPLE_FLAGS) & SOS_ACTIVE) && DoneCallbacks() == done + 1, "the first is told it is done, once");
    Check(AskPosition() == 0 && g_lifted_position_calls == 0, "the clock starts again from the beginning of the next speech");

    uint32_t previous = 0;
    bool monotonic = true, exact = true;
    for (int step = 0; step < 60000; ++step) {
        Render(256);
        if (!sk_speech_playing()) break;
        sk_sos_digital_service();
        const uint32_t answer = AskPosition();
        monotonic &= answer >= previous;
        exact &= answer == HeardBytes();
        previous = answer;
    }
    Check(monotonic && exact && previous > 0, "the clock follows the next speech's track");
    Check(AskPosition() == kSecond && g_lifted_position_calls == 0, "its end is the next speech's length, not the first one's");
    sk_sos_digital_service();
    Check(!(Get16(Sample(kSlot2) + SOS_SAMPLE_FLAGS) & SOS_ACTIVE) && DoneCallbacks() == done + 2, "each speech is told it is done once");
    AskPosition();
    Check(g_lifted_position_calls == 1, "then the game's own routine answers");
    EndStream();
    sk_speech_stop_engine();
    audio_stop_all();
}

// The voice level reaches the track at every service; at zero the line is silent and its clock, subtitles and end are not.
void TestVoiceVolumeChangesAndMusicLeaveTheClockAlone() {
    constexpr uint32_t kBytes = 4096 * 40;
    const std::vector<uint8_t> speech = Speech(0.4, kBytes);
    LineFiles files;
    Check(OpenVoices(&files, "volume", speech, 2), "the volume test has its resource");
    g_callbacks.clear();
    StartLine(speech.data(), kBytes, 2);
    sk_audio_settings settings = sk_audio_default_settings();
    auto level = [&](int voice) {
        settings.voice = voice;
        sk_audio_configure(&settings);
        sk_sos_digital_service();
        Render(1024);
        sk_sos_digital_service();
        return Render(1024);
    };
    g_lifted_position_calls = 0;
    const int full = level(100);
    const int half = level(50);
    Check(full > 1000, "the speech is heard at the full level");
    Check(std::abs(half * 127 - full * 63) <= full * 127 * 3 / 100, "changed while it plays, the level follows at once");
    const uint32_t before_zero = AskPosition();
    Check(level(0) == 0, "at zero the speech is silent");
    const uint32_t at_zero = AskPosition();
    Check(sk_speech_playing() && at_zero > before_zero && at_zero == HeardBytes() && g_lifted_position_calls == 0,
          "and its clock goes on, so the subtitles and the end are the same");
    const int back = level(100);
    Check(std::abs(back - full) <= full * 3 / 100, "raised again, it is heard again");
    Put16(SK_MUSIC_VOLUME_VA, 0);
    for (int i = 0; i < 40; ++i) sk_sos_audio_tick();
    Check(std::abs(level(100) - full) <= full * 3 / 100, "the Music setting at zero does not touch the speech");
    Put16(SK_MUSIC_VOLUME_VA, 9);
    Check(AskPosition() == HeardBytes() && g_lifted_position_calls == 0, "nor its clock");
    settings = sk_audio_default_settings();
    sk_audio_configure(&settings);
    EndStream();
    sk_speech_stop_engine();
    audio_stop_all();
}

// The lines the task names, from the game's own VOICES: one press per page.
void TestSkipDialogueOnRealVoices(const char* path) {
    const char* const kNames[] = {"1-1-1", "1-3-4", "1-3-5", "1-3-6"};
    const uint32_t* kPages = VoicePagesOfTheEdition();
    audio_init(1);
    audio_master(127);
    Check(sk_speech_start() && sk_speech_open_voices(path), "VOICES opens");
    for (int line = 0; line < 4; ++line) {
        int entry = -1;
        for (int i = 0; i < sk_speech_entry_count(); ++i)
            if (!std::strcmp(sk_speech_entry_name(i), kNames[line])) entry = i;
        Check(entry >= 0 && sk_speech_entry_pages(entry) == kPages[line], "the line and its pages");
        if (entry < 0) continue;
        const uint32_t bytes = sk_speech_entry_bytes(entry);
        std::vector<uint8_t> pcm(bytes);
        sk_speech_read_entry(entry, 0, pcm.data(), bytes);
        StartLine(pcm.data(), bytes, kPages[line]);
        Check(sk_speech_current() >= 0 && sk_speech_entry_bytes(sk_speech_current()) == bytes, "the game's stream is recognised as the line");
        g_line_bytes = bytes;
        g_line_pages = kPages[line];
        g_line_ok = true;
        sos_speech_session(SkipEveryPageSession);
        std::printf("%s: %u pages skipped through, %zu shown\n", kNames[line], kPages[line], g_pages_seen.size());
        Check(g_line_ok && g_pages_seen.size() == kPages[line], "each press turns one page, the last ends it");
        EndStream();
    }
    sk_speech_stop_engine();
    audio_stop_all();
}

// The same clock on the game's own lines: whole, no press, one to three pages.
void TestClockOnRealVoices(const char* path) {
    const char* const kNames[] = {"1-1-1", "1-3-4", "1-3-6"};
    audio_init(1);
    audio_master(127);
    Check(sk_speech_start() && sk_speech_open_voices(path), "VOICES opens for the clock test");
    for (const char* name : kNames) {
        int entry = -1;
        for (int i = 0; i < sk_speech_entry_count(); ++i)
            if (!std::strcmp(sk_speech_entry_name(i), name)) entry = i;
        Check(entry >= 0, "the line is in VOICES");
        if (entry < 0) continue;
        const uint32_t bytes = sk_speech_entry_bytes(entry);
        std::vector<uint8_t> pcm(bytes);
        sk_speech_read_entry(entry, 0, pcm.data(), bytes);
        PlayLineAskingTheClock(pcm.data(), bytes, sk_speech_entry_pages(entry));
    }
    sk_speech_stop_engine();
    audio_stop_all();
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


int LastChannelVolume(const Recorded& recorded) {
    int value = -1;
    for (const auto& m : recorded.messages)
        if (m.size() == 3 && m[0] == 0xB0 && m[1] == 7) value = m[2];
    return value;
}

// Music 0..9 reaches the notes: the song's level is the game's own volume for the setting, at once when a song starts,
// in steps while it plays, and never the game's fades ignored.
void TestMusicVolumeFollowsTheOptionsSetting() {
    std::vector<uint8_t> hmp = SyntheticHmp();
    const uint32_t data = 0x40000, desc = 0x41000, handle = 0x41100;
    std::memcpy(&g_guest[data], hmp.data(), hmp.size());
    Put32(desc, data);
    Put32(kStack + 4, handle);
    g_esp = kStack;
    g_eax = desc;
    Put16(SK_MUSIC_VOLUME_VA, 9);
    sos_midi_init_song(nullptr);
    const int song = static_cast<int>(Get32(handle));
    Recorded recorded;
    sk_midi_set_recorder(Record, &recorded);
    const uint8_t channel_volume[3] = {0xB0, 7, 100};
    sk_midi_send(channel_volume, 3);
    auto start = [&](int setting) {
        Put16(SK_MUSIC_VOLUME_VA, static_cast<uint16_t>(setting));
        g_esp = kStack;
        g_eax = static_cast<uint32_t>(song);
        sos_midi_start_song(nullptr);
        for (int i = 0; i < 300 && sk_music_playing(song); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    };
    start(9);
    Check(LastChannelVolume(recorded) == 100, "Music 9 is full volume: the song plays as the game wrote it");
    start(0);
    Check(LastChannelVolume(recorded) == 0, "Music 0 is silent when the song starts");
    start(4);
    Check(LastChannelVolume(recorded) == 100 * sk_music_midi_volume(4) / 127, "Music 4 is 4/9 of full");

    // A change while the song plays: immediate in direction, in steps, no jump.
    Put16(SK_MUSIC_VOLUME_VA, 9);
    sk_sos_audio_tick();
    const int first = LastChannelVolume(recorded);
    Check(first > 100 * sk_music_midi_volume(4) / 127 && first < 100, "raising Music moves the level one step, not at once");
    for (int i = 0; i < 40; ++i) sk_sos_audio_tick();
    Check(LastChannelVolume(recorded) == 100, "and reaches the full level");
    Put16(SK_MUSIC_VOLUME_VA, 0);
    for (int i = 0; i < 40; ++i) sk_sos_audio_tick();
    Check(LastChannelVolume(recorded) == 0, "Music 0 reaches silence while the song plays");

    // The game's own fades (the menu's half volume) are kept: same setting, its volume stands.
    Put16(SK_MUSIC_VOLUME_VA, 9);
    for (int i = 0; i < 40; ++i) sk_sos_audio_tick();
    g_esp = kStack;
    g_eax = static_cast<uint32_t>(song);
    g_edx = 63;
    sos_midi_set_song_volume([] {});
    for (int i = 0; i < 40; ++i) sk_sos_audio_tick();
    Check(LastChannelVolume(recorded) == 100 * 63 / 127, "a fade the game asks for at the same setting is applied");
    Put16(SK_MUSIC_VOLUME_VA, 3);
    for (int i = 0; i < 40; ++i) sk_sos_audio_tick();
    Check(LastChannelVolume(recorded) == 100 * (63 * 3 / 9) / 127, "and the setting scales it");
    sk_midi_set_recorder(nullptr, nullptr);
    sk_midi_set_volume(SK_MIDI_FULL);
    sk_music_unload(song);
}

// Sound FX reaches the speech through the game's own table scale, also after a save restored the setting without it.
void TestSoundFxReachesTheSpeechAfterALoad() {
    for (int setting : {0, 4, 9}) {
        Put16(SK_SFX_VOLUME_VA, static_cast<uint16_t>(setting));
        Put32(SK_SPEECH_VOLUME_VA, 32767);
        Put32(SK_SPEECH_VOLUME_ALT_VA, 32767);
        sos_speech_session([] {});
        const uint32_t word = static_cast<uint32_t>(3276 * (setting + 1) + 7);
        Check(Get32(SK_SPEECH_VOLUME_VA) == word && Get32(SK_SPEECH_VOLUME_ALT_VA) == word, "the speech scale is the setting's");
    }
    Put16(SK_SFX_VOLUME_VA, 99);
    sos_speech_session([] {});
    Check(Get32(SK_SPEECH_VOLUME_VA) == 3276u * 10 + 7, "a setting past 9 is held to 9");
}

}

// An argument keeps only the tests whose name contains it, so each runs alone.
#define RUN(test) if (!only || std::strstr(#test, only)) test()

int main(int argc, char** argv) {
    const char* only = argc > 1 ? argv[1] : nullptr;
    // The game's own speech routines on the French release's lines, mixed in memory.
    if (only && !std::strcmp(only, "--french")) {
        const std::filesystem::path cd = french_release::Cd(sk::PathFromUtf8(STONEKEEP_SOURCE_DIR));
        if (cd.empty()) {
            std::printf("BLOCKED: neither STONEKEEP_EDITIONS nor game/prepared holds the French release\n");
            return 1;
        }
#ifdef _WIN32
        _putenv_s("STONEKEEP_VOICES_EDITION", "gog-fr");
#else
        setenv("STONEKEEP_VOICES_EDITION", "gog-fr", 1);
#endif
        const std::string voices = sk::PathToUtf8(sk::ResolveNoCase(cd, "DATA/VOICES"));
        TestSkipDialogueOnRealVoices(voices.c_str());
        TestClockOnRealVoices(voices.c_str());
        if (g_failures == 0) std::printf("French speech host tests passed\n");
        return g_failures == 0 ? 0 : 1;
    }
    RUN(TestInitDriverFollowsTheWatcomAbi);
    RUN(TestCapsDescribeTheConfiguredCard);
    RUN(TestServicePlaysFinishesAndCallsBack);
    RUN(TestContinueSampleQueuesTheNextBlockWithoutAGap);
    RUN(TestUnderrunStillAsksForMoreAndResumes);
    RUN(TestLoopingSampleKeepsPlayingAndStopsWhenTheLibraryClearsIt);
    RUN(TestVolumePanAndMute);
    RUN(TestVolumeFieldOnlyCountsWithTheVolumeFlag);
    RUN(TestSpeechCallersUseTheVoiceGroup);
    RUN(TestSpeechIsContinuedByProcessedNotRestartedByDone);
    RUN(TestSpeechSurvivesTheGameReusingItsBuffer);
    RUN(TestSpeechPlaysWholeFromTheResourceAndEndsWhenItReallyEnds);
    RUN(TestSpeechClockFollowsTheTrackAndSurvivesItsEnd);
    RUN(TestSkipDialogueTurnsEachPageThenEndsTheLine);
    RUN(TestWithoutAPressTheLinePlaysAsBefore);
    RUN(TestPagingByKeyUsesTheGamesOwnKey);
    RUN(TestShutdownDuringALine);
    RUN(TestShutdownOnAnotherThreadDoesNotUnderflow);
    RUN(TestTheLoopWaitsForTheMixerInsteadOfSpinning);
    RUN(TestTheClockServesAWholeLineAndHandsBackWhenTheGameIsTold);
    RUN(TestTheGameReleasingTheStreamEarlyHandsTheClockBack);
    RUN(TestTheNextSpeechTakesTheClockFromTheOneBeforeIt);
    RUN(TestVoiceVolumeChangesAndMusicLeaveTheClockAlone);
    if (const char* voices = std::getenv("STONEKEEP_VOICES")) {
        if (!only || std::strstr("TestSkipDialogueOnRealVoices", only)) TestSkipDialogueOnRealVoices(voices);
        if (!only || std::strstr("TestClockOnRealVoices", only)) TestClockOnRealVoices(voices);
    }
    RUN(TestHmpParserReadsNotesAndTiming);
    RUN(TestRevision2HmpStartsItsTracksLater);
    RUN(TestRealHmpFromTheGame);
    RUN(TestSongOverridesPlayThroughTheMidiSink);
    RUN(TestMusicVolumeFollowsTheOptionsSetting);
    RUN(TestSoundFxReachesTheSpeechAfterALoad);
    if (g_failures == 0) std::printf("sos_host tests passed\n");
    return g_failures == 0 ? 0 : 1;
}
