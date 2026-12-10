// Skip Dialogue without the game: the press mailbox, the edge of a button or key, and the page plan against the game's own
// paging rule (0x430D52).
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <thread>

extern "C" {
#include "runtime/dialogue_skip.h"
}

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

void TestAPressReachesOnlyTheLineThatIsPlaying() {
    Check(sk_skip_post(SK_SKIP_KEYBOARD) == 0 && sk_skip_take(nullptr) == SK_SKIP_NONE, "no line, nothing is posted");
    sk_skip_dialogue_begin();
    Check(sk_skip_dialogue_eligible() == 1, "a line is playing");
    const uint64_t before = sk_skip_now_ns();
    Check(sk_skip_post(SK_SKIP_CONTROLLER) == 1, "a press is posted to the line");
    Check(sk_skip_post(SK_SKIP_KEYBOARD) == 0, "one press waits at a time");
    uint64_t posted = 0;
    Check(sk_skip_take(&posted) == SK_SKIP_CONTROLLER && posted >= before, "the game takes it with its source and time");
    Check(sk_skip_take(nullptr) == SK_SKIP_NONE, "and only once");
    Check(sk_skip_post(SK_SKIP_KEYBOARD) == 1 && sk_skip_take(nullptr) == SK_SKIP_KEYBOARD, "the next press is the next step");
    sk_skip_post(SK_SKIP_KEYBOARD);
    sk_skip_dialogue_end();
    Check(sk_skip_take(nullptr) == SK_SKIP_NONE, "a press the line did not take dies with it");
    Check(sk_skip_post(SK_SKIP_KEYBOARD) == 0, "after the line nothing is posted");
    Check(sk_skip_dialogue_eligible() == 1, "a press right after the line is still the dialogue's");
    sk_skip_dialogue_begin();
    Check(sk_skip_take(nullptr) == SK_SKIP_NONE, "the next line starts with no press");
    sk_skip_dialogue_end();
}

void TestAButtonCountsOnItsEdgeOnly() {
    sk_skip_button_t button{};
    Check(sk_skip_button(&button, 1, 0, SK_SKIP_KEYBOARD) == 0, "Off or no line: the press is the game's");
    Check(sk_skip_button(&button, 1, 1, SK_SKIP_KEYBOARD) == 0, "held from before the line, its repeats stay the game's");
    Check(sk_skip_button(&button, 0, 1, SK_SKIP_KEYBOARD) == 0, "and so does its release");

    sk_skip_dialogue_begin();
    Check(sk_skip_button(&button, 1, 1, SK_SKIP_KEYBOARD) == 1, "a new press during a line is the skip's");
    Check(sk_skip_take(nullptr) == SK_SKIP_KEYBOARD, "and posts one step");
    for (int repeat = 0; repeat < 5; ++repeat) Check(sk_skip_button(&button, 1, 1, SK_SKIP_KEYBOARD) == 1, "auto-repeat is swallowed");
    Check(sk_skip_take(nullptr) == SK_SKIP_NONE, "and never posts again");
    Check(sk_skip_button(&button, 0, 0, SK_SKIP_KEYBOARD) == 1, "the release follows its press, even after the line");
    Check(sk_skip_button(&button, 1, 1, SK_SKIP_CONTROLLER) == 1 && sk_skip_take(nullptr) == SK_SKIP_CONTROLLER,
          "pressed again, it steps again");
    sk_skip_button(&button, 0, 1, SK_SKIP_CONTROLLER);
    sk_skip_dialogue_end();
}

sk_skip_line_t Line(uint32_t page, uint32_t pages, uint32_t total, int32_t lag) {
    sk_skip_line_t line{};
    line.page = page;
    line.pages = pages;
    line.page_units = sk_skip_page_units(total, pages);
    line.page_start = sk_skip_page_unit(page, line.page_units);
    line.lag_bytes = lag;
    line.position_bytes = line.page_start * SK_SPEECH_UNIT_BYTES;
    line.total_bytes = total;
    line.seekable = 1;
    return line;
}

// What 0x430D52 does with the clock: the page turns once it is more than page_units past the page's start.
bool GameTurnsToTheNextPage(const sk_skip_line_t& line, uint32_t bytes) {
    const int64_t unit = (static_cast<int64_t>(bytes) + line.lag_bytes) / SK_SPEECH_UNIT_BYTES;
    return unit - line.page_start > line.page_units && unit - line.page_start <= 2 * (line.page_units + 1);
}

void TestEveryPageButTheLastSeeksToWhereTheGameTurnsIt() {
    int seeks = 0, wrong = 0, ends = 0;
    for (uint32_t pages = 1; pages <= 5; ++pages) {
        for (uint32_t total : {44100u * 3, 44100u * 7 + 1234, 600000u}) {
            for (int32_t lag : {-3000, -1, 0, 1, 1837, 3674}) {
                for (uint32_t page = 0; page < pages; ++page) {
                    const sk_skip_line_t line = Line(page, pages, total, lag);
                    uint32_t target = 0;
                    const sk_skip_action_t action = sk_skip_plan(&line, &target);
                    if (page + 1 == pages) {
                        ends += action == SK_SKIP_END;
                        wrong += action != SK_SKIP_END;
                        continue;
                    }
                    ++seeks;
                    wrong += action != SK_SKIP_SEEK || target >= total || (target & 1) || !GameTurnsToTheNextPage(line, target);
                }
            }
        }
    }
    std::printf("page plan: %d seeks, %d ends, %d wrong\n", seeks, ends, wrong);
    Check(wrong == 0 && seeks > 0 && ends == 5 * 3 * 6, "each press turns exactly one page; the last one ends the line");
}

void TestThePlanKeepsTheGamesOwnWays() {
    uint32_t target = 7;
    sk_skip_line_t line = Line(0, 3, 44100 * 6, 0);
    line.manual = 1;
    Check(sk_skip_plan(&line, &target) == SK_SKIP_NEXT_PAGE, "paging by key: the game's own key turns the page");
    line.page = 2;
    Check(sk_skip_plan(&line, &target) == SK_SKIP_END, "and the last page ends the line");
    line = Line(0, 2, 44100 * 6, 0);
    line.seekable = 0;
    Check(sk_skip_plan(&line, &target) == SK_SKIP_END, "a line SDL3_mixer does not play ends the game's own way");
    line = Line(0, 2, 44100 * 6, 0);
    line.position_bytes = line.total_bytes - 2;
    Check(sk_skip_plan(&line, &target) == SK_SKIP_SEEK && target == line.position_bytes,
          "a clock already past the turn is not moved back");
    line = Line(0, 1, 44100, 0);
    Check(sk_skip_plan(&line, &target) == SK_SKIP_END, "a line of one page ends");
    line = Line(0, 2, 44100 * 2, 3674);
    line.page_units = 100;
    Check(sk_skip_plan(&line, &target) == SK_SKIP_END, "a turn past the audio's end ends the line");
    Check(sk_skip_page_units(44100 * 2, 2) == 12 && sk_skip_page_unit(2, 12) == 26 && sk_skip_page_units(1000, 0) == 0,
          "the game's page length and page starts");
}

void TestTheCpuClockRejectsMissingAndBackwardsSamples() {
    const int64_t first = sk_skip_thread_cpu_ns();
    const int64_t second = sk_skip_thread_cpu_ns();
    Check(first >= 0 && second >= first, "the thread's CPU clock is readable and does not run backwards");
    Check(sk_skip_cpu_delta_ns(first, second) == second - first, "two valid samples give their difference");
    Check(sk_skip_cpu_delta_ns(-1, second) == -1, "a missing start is unavailable");
    Check(sk_skip_cpu_delta_ns(first, -1) == -1, "a missing end is unavailable");
    Check(sk_skip_cpu_delta_ns(200, 100) == -1, "a final sample before the start never underflows");
    Check(sk_skip_cpu_delta_ns(100, 200) == 100, "a later sample is its difference");
    Check(sk_skip_cpu_delta_ns(first, first) == 0, "the same sample is zero");
}

void TestAThreadIsIdentifiedSoItsCpuIsNotBorrowed() {
    const uint64_t here = sk_skip_thread_id();
    std::atomic<uint64_t> other{0};
    std::thread thread([&other] { other = sk_skip_thread_id(); });
    thread.join();
    Check(here != 0 && other.load() != 0 && here != other.load(), "another thread has another identity");
}

}  // namespace

void TestTheTargetOfAPress() {
    Check(sk_skip_target(0, 0, 1, 1) == SK_SKIP_FOR_NOTHING, "Skip Dialogue off: nothing is skipped, in a movie or a line");
    Check(sk_skip_target(0, 0, 0, 0) == SK_SKIP_FOR_NOTHING, "off and idle: the press is the game's");
    Check(sk_skip_target(1, 0, 1, 0) == SK_SKIP_FOR_MOVIE, "a movie plays: the press skips it");
    Check(sk_skip_target(1, 0, 0, 1) == SK_SKIP_FOR_DIALOGUE, "a line plays: the press advances it");
    Check(sk_skip_target(1, 0, 1, 1) == SK_SKIP_FOR_MOVIE, "a movie right after a line: one press, one target, the movie");
    Check(sk_skip_target(1, 0, 0, 0) == SK_SKIP_FOR_NOTHING, "gameplay: the press is the game's");
    Check(sk_skip_target(1, 1, 1, 1) == SK_SKIP_FOR_NOTHING, "a menu in front: the press is the menu's");
}

void TestAMoviePressIsOwnedAndNeverPostedToADialogue() {
    sk_skip_dialogue_begin();
    sk_skip_button_t a{};
    Check(sk_skip_press(&a, 1, SK_SKIP_FOR_MOVIE, SK_SKIP_CONTROLLER) == 1, "the press that skips a movie is owned");
    Check(sk_skip_take(nullptr) == SK_SKIP_NONE, "and is not also posted to a line that plays");
    Check(sk_skip_press(&a, 1, SK_SKIP_FOR_DIALOGUE, SK_SKIP_CONTROLLER) == 1, "held: still owned, so no attack or click");
    Check(sk_skip_take(nullptr) == SK_SKIP_NONE, "held: a later target does not skip a second time");
    Check(sk_skip_press(&a, 0, SK_SKIP_FOR_NOTHING, SK_SKIP_CONTROLLER) == 1, "the release is owned too");
    Check(a.held == 0 && a.owned == 0, "and clears the button");
    Check(sk_skip_press(&a, 1, SK_SKIP_FOR_NOTHING, SK_SKIP_CONTROLLER) == 0, "with Skip Dialogue off the press is the game's");
    Check(sk_skip_press(&a, 1, SK_SKIP_FOR_DIALOGUE, SK_SKIP_CONTROLLER) == 0, "a press the game owns stays the game's while held");
    Check(sk_skip_press(&a, 0, SK_SKIP_FOR_NOTHING, SK_SKIP_CONTROLLER) == 0, "and so is its release");
    Check(sk_skip_press(&a, 1, SK_SKIP_FOR_DIALOGUE, SK_SKIP_KEYBOARD) == 1 && sk_skip_take(nullptr) == SK_SKIP_KEYBOARD,
          "a dialogue press is posted to the line");
    sk_skip_dialogue_end();
}

void TestOneMovieKeyPulsePerPress() {
    sk_skip_movie_t movie{};
    const uint64_t ms = 1000000ull, t0 = 5000 * ms;
    Check(sk_skip_movie_step(&movie, 0, 1, t0) == SK_SKIP_MOVIE_KEY_NONE, "no press: no key");
    Check(sk_skip_movie_step(&movie, 1, 0, t0) == SK_SKIP_MOVIE_KEY_NONE && !movie.pending, "a press with no movie playing is dropped");
    Check(sk_skip_movie_step(&movie, 1, 1, t0) == SK_SKIP_MOVIE_KEY_DOWN, "a press in a movie sends Esc down");
    Check(sk_skip_movie_step(&movie, 1, 1, t0 + ms) == SK_SKIP_MOVIE_KEY_NONE, "a second request while it is down adds nothing");
    Check(sk_skip_movie_step(&movie, 0, 1, t0 + 50 * ms) == SK_SKIP_MOVIE_KEY_NONE, "the movie still plays: the key stays down");
    Check(sk_skip_movie_step(&movie, 0, 0, t0 + 60 * ms) == SK_SKIP_MOVIE_KEY_UP, "the movie ended: the key goes up at once");
    Check(sk_skip_movie_step(&movie, 0, 1, t0 + 61 * ms) == SK_SKIP_MOVIE_KEY_NONE, "and the next movie sees no key");
    Check(sk_skip_movie_step(&movie, 1, 1, t0 + 100 * ms) == SK_SKIP_MOVIE_KEY_DOWN, "a new press skips the next movie");
    Check(sk_skip_movie_step(&movie, 0, 1, t0 + 100 * ms + SK_SKIP_MOVIE_KEY_NS - 1) == SK_SKIP_MOVIE_KEY_NONE, "still within the pulse");
    Check(sk_skip_movie_step(&movie, 0, 1, t0 + 100 * ms + SK_SKIP_MOVIE_KEY_NS) == SK_SKIP_MOVIE_KEY_UP,
          "a movie that outlasts the pulse: the key goes up so it cannot skip the one after");
}

void TestAHeldButtonSkipsOneMovieOnly() {
    sk_skip_button_t a{};
    sk_skip_movie_t movie{};
    uint64_t now = 1000000000ull;
    int pulses = 0;
    for (int frame = 0; frame < 200; ++frame) {
        now += 16000000ull;
        const int in_movie = frame < 50 || (frame >= 60 && frame < 120); // two movies, a gap of ten frames
        const int press = !a.held;                                         // the button is held the whole time
        const sk_skip_target_t target = press ? sk_skip_target(1, 0, in_movie, 0) : SK_SKIP_FOR_NOTHING;
        const int owned = sk_skip_press(&a, 1, target, SK_SKIP_CONTROLLER);
        const int requested = press && owned && target == SK_SKIP_FOR_MOVIE;
        pulses += sk_skip_movie_step(&movie, requested, in_movie, now) == SK_SKIP_MOVIE_KEY_DOWN;
        if (frame > 0) Check(owned == (a.owned != 0), "ownership does not change while held");
    }
    Check(pulses == 1, "holding A through two movies skips the first only");
}

int main() {
    TestAPressReachesOnlyTheLineThatIsPlaying();
    TestAButtonCountsOnItsEdgeOnly();
    TestEveryPageButTheLastSeeksToWhereTheGameTurnsIt();
    TestThePlanKeepsTheGamesOwnWays();
    TestTheCpuClockRejectsMissingAndBackwardsSamples();
    TestAThreadIsIdentifiedSoItsCpuIsNotBorrowed();
    TestTheTargetOfAPress();
    TestAMoviePressIsOwnedAndNeverPostedToADialogue();
    TestOneMovieKeyPulsePerPress();
    TestAHeldButtonSkipsOneMovieOnly();
    sk_skip_set_enabled(1);
    Check(sk_skip_enabled() == 1, "the setting switches on");
    sk_skip_set_enabled(0);
    Check(sk_skip_enabled() == 0, "and off");
    if (g_failures == 0) std::printf("dialogue skip tests passed\n");
    return g_failures == 0 ? 0 : 1;
}
