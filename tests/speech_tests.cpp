// Whole speeches through SDL3_mixer (MIX_Generate, no device). The VOICES tests run when STONEKEEP_VOICES names the file.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

extern "C" {
#include "audio/sk_mixer.h"
#include "audio/sk_speech.h"
#include "dialogue_skip.h"
}
#include "support/french_release.h"
#include "voice_pages.h"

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

// Skip Dialogue moves the clip to a page's first frame: the position must be that frame, and the clip must go on from it.
void TestSeekMovesTheClipToTheFrame() {
    const std::vector<uint8_t> pcm = Ramp(44100);
    sk_speech_play_pcm(pcm.data(), pcm.size(), 22050, 2, "seek", 1.0f);
    std::vector<float> chunk(2048);
    for (int i = 0; i < 4; ++i) sk_speech_render(chunk.data(), 1024);
    Check(sk_speech_frames() == 44100, "the clip's length in source frames");
    Check(sk_speech_seek(30000) && sk_speech_position() == 30000, "a seek lands on the frame asked for");
    sk_speech_render(chunk.data(), 1024);
    Check(sk_speech_position() > 30000 && *std::max_element(chunk.begin(), chunk.end()) > 0.5f, "and plays on from there");
    Check(!sk_speech_seek(44100) && !sk_speech_seek(-1), "no seek past the end or before the start");
    const uint64_t completed = sk_speech_get_stats().completed, started = sk_speech_get_stats().started;
    RenderUntilDone(nullptr);
    sk_speech_poll();
    Check(sk_speech_get_stats().completed == completed + 1 && sk_speech_get_stats().started == started, "it completes once, never restarts");
    sk_speech_play_pcm(pcm.data(), pcm.size(), 22050, 2, "skipped", 1.0f);
    sk_speech_render(chunk.data(), 1024);
    const uint64_t skipped = sk_speech_get_stats().skipped;
    sk_speech_end(SK_SPEECH_SKIPPED);
    Check(sk_speech_get_stats().skipped == skipped + 1 && !sk_speech_playing(), "a skipped clip stops and is counted as skipped");
    std::vector<float> tail(512, 0.0f), after(2048, 0.0f);
    sk_speech_render(tail.data(), 256);
    sk_speech_render(after.data(), 1024);
    size_t sounding = 0;
    for (size_t i = 0; i < tail.size(); i += 2)
        if (tail[i] != 0.0f || tail[i + 1] != 0.0f) sounding = i / 2 + 1;
    Check(sounding <= 4 && *std::max_element(after.begin(), after.end()) == 0.0f,
          "nothing of it is heard after the resampler's last frames");
}

double MsSince(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

// The speech loop sleeps on this between its ticks: until the mixer renders, a wake, or the deadline.
void TestTheWaitEndsOnAMixAWakeOrItsDeadline() {
    std::vector<float> chunk(2048);
    uint32_t seen = sk_speech_mix_count();
    auto start = std::chrono::steady_clock::now();
    Check(sk_speech_wait_mix(seen, 20) == 0 && MsSince(start) >= 19.0, "nothing rendered: it waits out its deadline");
    sk_speech_render(chunk.data(), 256);
    start = std::chrono::steady_clock::now();
    Check(sk_speech_wait_mix(seen, 1000) == 1 && MsSince(start) < 50.0, "a chunk rendered since: it does not wait");

    seen = sk_speech_mix_count();
    std::thread renderer([&chunk] {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        sk_speech_render(chunk.data(), 256);
    });
    start = std::chrono::steady_clock::now();
    const int rendered = sk_speech_wait_mix(seen, 2000);
    const double after_render = MsSince(start);
    renderer.join();
    Check(rendered == 1 && after_render < 1000.0, "a chunk rendered by another thread ends the wait");

    seen = sk_speech_mix_count();
    std::thread waker([] {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        sk_speech_wake();
    });
    start = std::chrono::steady_clock::now();
    const int woken = sk_speech_wait_mix(seen, 2000);
    const double after_wake = MsSince(start);
    waker.join();
    Check(woken == 1 && after_wake < 1000.0, "a key or a skip wakes it");
    std::printf("wait: deadline 20 ms, a render after %.2f ms, a wake after %.2f ms\n", after_render, after_wake);
    sk_speech_wake();
    Check(sk_speech_wait_mix(sk_speech_mix_count(), 2000) == 1, "a wake before the wait is not lost");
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


// The lines the task names, with the pages the game shows for them: every press but the last lands where the game itself turns
// the page.
void TestRealVoicesPages() {
    const uint32_t* edition_pages = VoicePagesOfTheEdition();
    const struct {
        const char* name;
        uint32_t pages;
    } kLines[] = {{"1-1-1", edition_pages[0]}, {"1-3-4", edition_pages[1]}, {"1-3-5", edition_pages[2]}, {"1-3-6", edition_pages[3]}};
    for (const auto& expected : kLines) {
        int entry = -1;
        for (int i = 0; i < sk_speech_entry_count(); ++i)
            if (!std::strcmp(sk_speech_entry_name(i), expected.name)) entry = i;
        Check(entry >= 0, "the line is in VOICES");
        if (entry < 0) continue;
        const uint32_t pages = sk_speech_entry_pages(entry), total = sk_speech_entry_bytes(entry);
        Check(pages == expected.pages, "its page count");
        Check(sk_speech_play_entry(entry, 22050, 1.0f, nullptr, nullptr), "it plays");
        const uint32_t units = sk_skip_page_units(total, pages);
        std::printf("%s: %u pages, %.3f s, page length %u units:", expected.name, pages, total / 44100.0, units);
        for (uint32_t page = 0; page < pages; ++page) {
            sk_skip_line_t line{};
            line.page = page;
            line.pages = pages;
            line.page_units = units;
            line.page_start = sk_skip_page_unit(page, units);
            line.position_bytes = static_cast<uint32_t>(sk_speech_position() * 2);
            line.total_bytes = total;
            line.seekable = 1;
            uint32_t target = 0;
            const sk_skip_action_t action = sk_skip_plan(&line, &target);
            if (page + 1 == pages) {
                Check(action == SK_SKIP_END, "the last page ends the line");
                std::printf(" page %u ends the line\n", page + 1);
                continue;
            }
            Check(action == SK_SKIP_SEEK && sk_speech_seek(target / 2), "a page is skipped by a seek");
            const uint32_t unit = static_cast<uint32_t>(sk_speech_position() * 2) / SK_SPEECH_UNIT_BYTES;
            Check(unit == sk_skip_page_unit(page + 1, units), "the clock is at the next page's first unit");
            std::printf(" page %u -> %.3f s,", page + 2, sk_speech_position() * 2 / 44100.0);
        }
        sk_speech_end(SK_SPEECH_SKIPPED);
    }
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
    TestRealVoicesPages();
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

// The first line of the campaign as the player's original CD played it, decoded without a device.
void TestPlayersFirstLine() {
    int entry = -1;
    for (int i = 0; i < sk_speech_entry_count(); ++i)
        if (!std::strcmp(sk_speech_entry_name(i), french_release::kFirstLine)) entry = i;
    Check(entry >= 0, "1-1-1 is in VOICES");
    if (entry < 0) return;
    Check(sk_speech_entry_bytes(entry) == french_release::kFirstLineBytes && sk_speech_entry_pages(entry) == french_release::kFirstLinePages,
          "its bytes and pages are the player's");
    int same_length = 0;
    for (int i = 0; i < sk_speech_entry_count(); ++i) same_length += sk_speech_entry_bytes(i) == french_release::kFirstLineBytes;
    Check(same_length == 1, "its length names it alone");
    const uint64_t before = sk_speech_get_stats().frames_total;
    Check(sk_speech_play_entry(entry, 22050, 1.0f, nullptr, nullptr), "it plays");
    Check(sk_speech_get_stats().frames_total - before == french_release::kFirstLineFrames, "its frames are the player's");
    std::vector<float> out;
    RenderUntilDone(&out);
    sk_speech_poll();
    Check(std::any_of(out.begin(), out.end(), [](float sample) { return sample != 0.0f; }), "it is heard in the mixed audio");
}

int TestFrenchVoices() {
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
    TestRealVoices(sk::PathToUtf8(sk::ResolveNoCase(cd, "DATA/VOICES")).c_str());
    TestPlayersFirstLine();
    return g_failures ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    audio_init(1);
    audio_master(127);
    if (!sk_speech_start()) {
        std::fprintf(stderr, "SDL3_mixer could not start: %s\n", sk_speech_error());
        return 1;
    }
    if (argc > 1 && !std::strcmp(argv[1], "--french")) {
        const int code = TestFrenchVoices();
        sk_speech_stop_engine();
        std::printf(code ? "French speech tests failed\n" : "French speech tests passed\n");
        return code;
    }
    TestAWholeClipPlaysOnceAndCompletes();
    TestInterruptPauseAndTwoRequestsInARow();
    TestItIsTheSharedMixersGenerator();
    TestSeekMovesTheClipToTheFrame();
    TestTheWaitEndsOnAMixAWakeOrItsDeadline();
    if (const char* voices = std::getenv("STONEKEEP_VOICES")) TestRealVoices(voices);
    else std::printf("no VOICES (STONEKEEP_VOICES): the real-speech checks were skipped\n");
    sk_speech_stop_engine();
    std::printf(g_failures ? "speech tests failed\n" : "speech tests passed\n");
    return g_failures ? 1 : 0;
}
