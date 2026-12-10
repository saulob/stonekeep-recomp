// The movie clock (src/runtime/movie_clock.h) against a stand-in for the guest's memory: the frame counter of the original
// player at 0x69D848 is what the clock reports, a run that ends or is skipped stops it at once, and a movie started
// again begins a new one. The subtitle session on top of it is exercised with a small pack of its own and the embedded
// French and English packs.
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

// The cue boundaries belong to the track, not to any transcription: a cue shows from its own frame until the next one,
// an empty cue clears, and opening another movie replaces the one before it even when that movie has no cues.
void TestTrackFrames() {
    sk::VideoSubtitles pack;
    pack["END1"] = {{10, "one"}, {12, ""}, {15, "two\nlines"}, {20, ""}};

    sk::VideoSubtitleTrack track;
    CHECK(track.Open(true, pack, "D:\\MOVIES\\END1H.MVE"));
    CHECK(track.open() && track.cues() && track.cues()->size() == 4);
    CHECK(track.Frame(1, 0).empty() && track.Frame(1, 9).empty());
    CHECK(track.Frame(1, 10) == "one" && track.Frame(1, 11) == "one");
    CHECK(track.Frame(1, 12).empty() && track.Frame(1, 14).empty());
    CHECK(track.Frame(1, 15) == "two\nlines" && track.Frame(1, 19) == "two\nlines");
    CHECK(track.Frame(1, 20).empty() && track.Frame(1, 9999).empty());

    CHECK(track.Open(true, pack, "D:\\MOVIES\\END1L.MVE"));
    CHECK(track.Frame(2, 19) == "two\nlines");

    CHECK(!track.Open(true, pack, "D:\\MOVIES\\ETTIN.MVE"));
    CHECK(track.open() && !track.cues() && track.Frame(3, 20).empty());
}

// The game opens the MVE before it starts the player: 0x46A4A0's int 21h open builds the run's serial only later, so the
// track must take the open's movie and the run's frames independently. The opening is SKINTROH.MVE after IPLOGOH.MVE.
void TestTrackOpensBeforeTheRun() {
    sk::VideoSubtitles pack;
    std::string error;
    CHECK(sk::LoadEmbeddedVideo("en", &pack, &error));

    sk::VideoSubtitleTrack track;
    CHECK(!track.Open(true, pack, "D:\\MOVIES\\IPLOGOH.MVE"));
    CHECK(track.Frame(7, 196).empty());
    CHECK(track.open());

    CHECK(track.Open(true, pack, "D:\\MOVIES\\SKINTROH.MVE"));
    CHECK(track.open() && track.cues() && track.cues()->size() == 33);
    CHECK(track.Frame(8, 1).empty() && track.Frame(8, 194).empty());
    CHECK(track.Frame(8, 195) == "Thanks, my lady." && track.Frame(8, 204) == "Thanks, my lady.");
    CHECK(track.Frame(8, 205).empty() && track.Frame(8, 309).empty());
    CHECK(track.Frame(8, 310) == "A careful one, would you?");
    CHECK(track.Frame(8, 1402).empty() && track.Frame(8, 1403) == "I am Thera, Goddess of Earth.");
    CHECK(track.Frame(8, 1738) == "forever." && track.Frame(8, 1749).empty());

    CHECK(track.Open(true, pack, "D:\\MOVIES\\SKINTROH.MVE", "de"));
    CHECK(track.Frame(8, 187).empty() && track.Frame(8, 188) == "Thanks, my lady.");

    CHECK(track.Open(true, pack, "D:\\MOVIES\\SKINTROL.MVE"));
    CHECK(track.Frame(9, 195) == "Thanks, my lady.");
    CHECK(track.Open(true, pack, "D:\\MOVIES\\END1L.MVE"));
    CHECK(track.Frame(10, 85).empty() &&
          track.Frame(10, 86) == "Well done, my hero. You have\nfreed the gods from their prisons.");

    CHECK(!track.Open(false, pack, "D:\\MOVIES\\END1H.MVE"));
    CHECK(track.Frame(11, 100).empty());

    CHECK(track.Open(true, pack, "D:\\MOVIES\\FQUEEN1.MVE"));
    CHECK(track.Frame(12, 28) == "I am Iaenni, Queen of the Fae." && track.Frame(12, 29).empty());
    track.Close();
    CHECK(track.Frame(12, 30).empty());
    CHECK(track.Open(true, pack, "D:\\MOVIES\\FQUEEN1.MVE"));
    CHECK(track.Frame(12, 1) == "I am Iaenni, Queen of the Fae.");
    CHECK(track.Frame(12, 32).empty() && track.Frame(12, 33) == "Please sit a while and enjoy some refreshments,");
    CHECK(!track.Open(true, pack, "D:\\MOVIES\\ETTIN.MVE"));
}

}  // namespace

int main() {
    TestClock();
    TestSessionOnClock();
    TestTrackFrames();
    TestTrackOpensBeforeTheRun();
    if (g_failures) {
        std::fprintf(stderr, "movie_clock: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("movie_clock: ok\n");
    return 0;
}
