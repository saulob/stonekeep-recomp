// The movie clock (src/runtime/movie_clock.h) against a stand-in for the guest's memory: the frame counter of the original
// player at 0x69D848 is what the clock reports, a run that ends or is skipped stops it at once, and a movie started
// again begins a new one. The subtitle session on top of it is exercised with the real embedded packs of the four languages.
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "core/text_language.h"
#include "core/video_text.h"

extern "C" {
#include "recomp_types.h"
#include "runtime/movie_clock.h"

uint32_t g_eax, g_ebx, g_ecx, g_edx, g_esp, g_cur_func;
std::vector<uint8_t> g_guest(0x800000);
uint8_t* dos32_mem(uint32_t va) { return g_guest.data() + va; }
}

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

#define CHECK(condition) Check((condition), #condition)

void SetCounter(uint32_t frames) { *reinterpret_cast<uint32_t*>(dos32_mem(SK_MOVIE_FRAME_COUNTER_VA)) = frames; }

void Step(uint32_t frames, uint32_t result = 0) {
    SetCounter(frames);
    g_eax = result;
    sk_movie_frame();
}

uint32_t g_seen_serial;
sk_movie_clock_t g_during;
void (*g_script)();

void Lifted() {
    g_during = sk_movie_clock();
    if (g_script) g_script();
}

void TestClock() {
    sk_movie_clock_t clock = sk_movie_clock();
    CHECK(!clock.running && clock.frame == 0);

    g_script = [] {
        CHECK(sk_movie_clock().running && sk_movie_clock().frame == 0);
        Step(1);
        CHECK(sk_movie_clock().frame == 1);
        Step(2);
        Step(2);
        CHECK(sk_movie_clock().frame == 2);
        Step(3, 0xFFFFFFFFu);
        CHECK(sk_movie_clock().frame == 2);
        Step(91);
        CHECK(sk_movie_clock().frame == 91);
    };
    sk_movie_run(Lifted);
    clock = sk_movie_clock();
    CHECK(g_during.running && !clock.running && clock.frame == 0);
    g_seen_serial = g_during.serial;

    g_script = nullptr;
    sk_movie_run(Lifted);
    CHECK(g_during.serial != g_seen_serial && g_during.frame == 0);
}

void TestSessionOnClock() {
    sk::VideoSubtitles pack;
    std::string error;
    CHECK(sk::LoadEmbeddedVideo("fr", &pack, &error));
    const sk::VideoCues* cues = sk::FindVideoCues(pack, "MOVIES\\END1H.MVE");
    CHECK(cues != nullptr);
    sk::VideoSubtitleSession session;
    CHECK(session.Text(1, cues, 0).empty() && session.Text(1, cues, 90).empty());
    CHECK(!session.Text(1, cues, 91).empty() && !session.Text(1, cues, 91).empty());
    CHECK(!session.Text(1, cues, 146).empty() && session.Text(1, cues, 215).empty());
    session.End();
    CHECK(session.Text(1, cues, 0).empty());
    CHECK(session.Text(2, cues, 100) == sk::VideoCueAt(*cues, 100));
    CHECK(!session.Text(2, cues, 150).empty());
    CHECK(session.Text(2, cues, 5).empty() && session.Text(2, cues, 150).empty());
    CHECK(!session.Text(3, cues, 150).empty());
    CHECK(session.Text(4, nullptr, 150).empty());
}

}  // namespace

int main() {
    TestClock();
    TestSessionOnClock();
    if (g_failures) {
        std::fprintf(stderr, "movie_clock: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("movie_clock: ok\n");
    return 0;
}
