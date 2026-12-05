// Skip Dialogue without the game: the press mailbox, the edge of a button or key, and the page plan against the game's own
// paging rule (0x430D52).
#include <cstdint>
#include <cstdio>
#include <initializer_list>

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

}  // namespace

int main() {
    TestAPressReachesOnlyTheLineThatIsPlaying();
    TestAButtonCountsOnItsEdgeOnly();
    TestEveryPageButTheLastSeeksToWhereTheGameTurnsIt();
    TestThePlanKeepsTheGamesOwnWays();
    sk_skip_set_enabled(1);
    Check(sk_skip_enabled() == 1, "the setting switches on");
    sk_skip_set_enabled(0);
    Check(sk_skip_enabled() == 0, "and off");
    if (g_failures == 0) std::printf("dialogue skip tests passed\n");
    return g_failures == 0 ? 0 : 1;
}
