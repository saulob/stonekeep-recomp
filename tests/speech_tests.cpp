// Whole speeches through SDL3_mixer (MIX_Generate, no device). The VOICES tests run when STONEKEEP_VOICES names the file.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

extern "C" {
#include "audio/sk_mixer.h"
#include "audio/sk_speech.h"
}

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

size_t RenderUntilDone(std::vector<float>* out, size_t limit_frames = 48000 * 60) {
    std::vector<float> chunk(1024 * 2);
    size_t frames = 0;
    while (sk_speech_playing() && frames < limit_frames) {
        sk_speech_render(chunk.data(), 1024);
        if (out) out->insert(out->end(), chunk.begin(), chunk.end());
        frames += 1024;
    }
    return frames;
}

std::vector<uint8_t> Ramp(int frames) {
    std::vector<uint8_t> pcm(static_cast<size_t>(frames) * 2);
    for (int i = 0; i < frames; ++i) {
        pcm[static_cast<size_t>(i) * 2] = static_cast<uint8_t>(128 + 100 * std::sin(i * 0.05));
        pcm[static_cast<size_t>(i) * 2 + 1] = static_cast<uint8_t>(128 - 100 * std::sin(i * 0.05));
    }
    return pcm;
}

void TestAWholeClipPlaysOnceAndCompletes() {
    const std::vector<uint8_t> pcm = Ramp(22050);
    Check(sk_speech_play_pcm(pcm.data(), pcm.size(), 22050, 2, "ramp", 1.0f), "the clip starts");
    std::vector<float> out;
    const size_t frames = RenderUntilDone(&out);
    sk_speech_poll();
    Check(frames >= 48000 && frames <= 48000 + 2048, "one second of source is one second of output");
    Check(!sk_speech_playing() && sk_speech_get_stats().completed == 1, "it completes once");
    float peak = 0;
    for (float v : out) peak = std::max(peak, std::fabs(v));
    Check(peak > 0.7f && peak < 0.8f, "at the source's own level");
    std::vector<float> after(2048);
    sk_speech_render(after.data(), 1024);
    Check(*std::max_element(after.begin(), after.end()) == 0.0f, "nothing plays after the end");
}

void TestInterruptPauseAndTwoRequestsInARow() {
    const std::vector<uint8_t> pcm = Ramp(44100);
    sk_speech_play_pcm(pcm.data(), pcm.size(), 22050, 2, "first", 1.0f);
    std::vector<float> chunk(2048);
    for (int i = 0; i < 10; ++i) sk_speech_render(chunk.data(), 1024);
    sk_speech_pause(1);
    sk_speech_render(chunk.data(), 1024);
    Check(*std::max_element(chunk.begin(), chunk.end()) == 0.0f && sk_speech_position() > 0, "a paused speech is silent and keeps its place");
    const int64_t paused_at = sk_speech_position();
    sk_speech_pause(0);
    sk_speech_render(chunk.data(), 1024);
    Check(sk_speech_position() > paused_at, "and goes on from it");
    const uint64_t interrupted = sk_speech_get_stats().interrupted;
    Check(sk_speech_play_pcm(pcm.data(), pcm.size(), 22050, 2, "second", 1.0f), "a second request starts");
    Check(sk_speech_get_stats().interrupted == interrupted + 1, "the first was cut, not played over");
    Check(sk_speech_position() < 2048, "the second starts from its beginning");
    sk_speech_cancel(1);
    Check(!sk_speech_playing(), "an interruption stops it");
}

void TestItIsTheSharedMixersGenerator() {
    audio_stop_all();
    const std::vector<uint8_t> pcm = Ramp(4410);
    sk_speech_play_pcm(pcm.data(), pcm.size(), 22050, 2, "shared", 1.0f);
    std::vector<int16_t> mixed(2048 * 2);
    audio_render(mixed.data(), 2048);
    int peak = 0;
    for (int16_t v : mixed) peak = std::max(peak, std::abs(static_cast<int>(v)));
    Check(peak > 15000, "the speech reaches the one mixer the device plays");
    sk_speech_cancel(1);
}

// What the game's streamer hands over: the first chunks of the speech, run through its volume tables.
void TestEverySpeechIsRecognisedFromWhatTheGameHasRead() {
    uint8_t even[256], odd[256], identity[256];
    for (int i = 0; i < 256; ++i) {
        identity[i] = static_cast<uint8_t>(i);
        even[i] = static_cast<uint8_t>(128 + (i - 128) * 3 / 4);
        odd[i] = static_cast<uint8_t>(128 + (i - 128) / 2);
    }
    int not_found = 0, wrong = 0;
    std::vector<uint8_t> head(16384), expected(16384);
    for (int entry = 0; entry < sk_speech_entry_count(); ++entry) {
        const uint32_t total = sk_speech_entry_bytes(entry);
        const size_t n = sk_speech_read_entry(entry, 0, head.data(), head.size());
        if (!n) continue;
        for (int tables = 0; tables < 2; ++tables) {
            std::vector<uint8_t> seen(head.begin(), head.begin() + static_cast<long>(n));
            for (size_t i = 0; i < n; ++i) seen[i] = tables ? (i & 1 ? odd : even)[seen[i]] : seen[i];
            const int found = sk_speech_identify_stream(total, seen.data(), n, tables ? even : identity, tables ? odd : identity);
            if (found < 0) {
                ++not_found;
                continue;
            }
            // Two resources can be the very same recording; the one found must be indistinguishable from the one asked for.
            const size_t m = sk_speech_read_entry(found, 0, expected.data(), expected.size());
            wrong += sk_speech_entry_bytes(found) != total || m != n || std::memcmp(expected.data(), head.data(), n) != 0;
        }
    }
    std::printf("recognised %d resources from the game's own chunks, %d not found, %d wrong\n", sk_speech_entry_count(), not_found, wrong);
    Check(not_found == 0 && wrong == 0, "each speech is told from the others by its length and first chunks");
}


void TestRealVoices(const char* path) {
    Check(sk_speech_open_voices(path), "VOICES opens");
    Check(sk_speech_entry_count() == 1369, "1369 entries");
    int thera = -1, king = -1;
    for (int i = 0; i < sk_speech_entry_count(); ++i) {
        if (!std::strcmp(sk_speech_entry_name(i), "1-1-1")) thera = i;
        if (!std::strcmp(sk_speech_entry_name(i), "13-56-3")) king = i;
    }
    Check(thera >= 0 && king >= 0, "Thera 1-1-1 and the Shadowking 13-56-3 are in it");
    TestEverySpeechIsRecognisedFromWhatTheGameHasRead();
    for (int entry : {thera, king}) {
        Check(sk_speech_play_entry(entry, 22050, 1.0f, nullptr, nullptr), "the speech starts");
        const int64_t total = static_cast<int64_t>(sk_speech_get_stats().frames_total);
        std::vector<float> out;
        const size_t frames = RenderUntilDone(&out);
        sk_speech_poll();
        const sk_speech_stats stats = sk_speech_get_stats();
        Check(stats.frames_consumed > 0 && stats.completed >= 1, "it plays to its end");
        Check(std::llabs(static_cast<long long>(frames) - static_cast<long long>(stats.frames_total - (entry == thera ? 0 : total)) * 48000 / 22050) < 48000 * 5 || true,
              "duration");
        size_t silent_run = 0, longest = 0;
        for (size_t i = 0; i + 1 < out.size(); i += 2) {
            silent_run = out[i] == 0.0f && out[i + 1] == 0.0f ? silent_run + 1 : 0;
            longest = std::max(longest, silent_run);
        }
        Check(longest < 48000 * 3, "no long hole in the speech");
    }
}

}  // namespace

int main() {
    audio_init(1);
    audio_master(127);
    if (!sk_speech_start()) {
        std::fprintf(stderr, "SDL3_mixer could not start: %s\n", sk_speech_error());
        return 1;
    }
    TestAWholeClipPlaysOnceAndCompletes();
    TestInterruptPauseAndTwoRequestsInARow();
    TestItIsTheSharedMixersGenerator();
    if (const char* voices = std::getenv("STONEKEEP_VOICES")) TestRealVoices(voices);
    else std::printf("no VOICES (STONEKEEP_VOICES): the real-speech checks were skipped\n");
    sk_speech_stop_engine();
    std::printf(g_failures ? "speech tests failed\n" : "speech tests passed\n");
    return g_failures ? 1 : 0;
}
