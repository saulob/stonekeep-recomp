// The Options menu's curves (Music, Sound FX, Mouse Sensitivity) and the pointer that follows its speed, without a window.
#include <cmath>
#include <cstdio>

extern "C" {
#include "runtime/present/pointer_follow.h"
#include "runtime/sk_levels.h"
}

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

void TestMusicCurve() {
    Check(sk_music_midi_volume(0) == 0 && sk_music_midi_volume(9) == 127, "Music 0 is silent, 9 is full");
    int last = -1;
    for (int n = 0; n <= 9; ++n) {
        Check(sk_music_midi_volume(n) == n * 127 / 9, "the game's own curve: setting * 127 / 9");
        Check(sk_music_midi_volume(n) > last, "each step is louder");
        last = sk_music_midi_volume(n);
    }
    Check(sk_music_midi_volume(-3) == 0 && sk_music_midi_volume(40) == 127, "a setting is held to 0..9");

    Check(sk_music_target(127, 9, 9) == 127, "the same setting keeps the game's volume");
    Check(sk_music_target(63, 9, 9) == 63, "a fade the game asked for stands");
    Check(sk_music_target(127, 9, 0) == 0, "Music set to 0 under a loud song is silent");
    Check(sk_music_target(127, 9, 4) == 56, "and 4 is 4/9");
    Check(sk_music_target(63, 9, 3) == 21, "a faded song scales with the setting");
    Check(sk_music_target(0, 0, 5) == sk_music_midi_volume(5), "a song started at 0 comes up to the setting");
    Check(sk_music_target(127, 1, 9) == 127, "never past full");
    Check(sk_music_target(200, 9, 9) == 127 && sk_music_target(-5, 9, 9) == 0, "the game's volume is held to 0..127");
}

void TestRamp() {
    Check(sk_music_ramp(0, 127, 8) == 8 && sk_music_ramp(127, 0, 8) == 119, "a step at a time");
    Check(sk_music_ramp(100, 103, 8) == 103 && sk_music_ramp(5, 3, 8) == 3, "the last step lands on the target");
    Check(sk_music_ramp(10, 10, 8) == 10, "no change at the target");
    int level = 0, steps = 0;
    while (level != 127 && steps < 100) {
        level = sk_music_ramp(level, 127, 8);
        ++steps;
    }
    Check(steps == 16, "silence to full takes a fraction of a second at 60 ticks");
}

void TestSoundFxCurves() {
    Check(sk_speech_volume_word(0) == 3283 && sk_speech_volume_word(9) == 32767, "the speech scale: 3276 * (n + 1) + 7");
    Check(sk_speech_volume_word(4) == 16387, "mid");
    Check(sk_speech_volume_word(99) == 32767 && sk_speech_volume_word(-1) == 3283, "held to 0..9");
    Check(sk_effect_percent(0) == 0 && sk_effect_percent(9) == 100 && sk_effect_percent(3) == 33, "effects: n / 9");
    int last = -1;
    for (int n = 0; n <= 9; ++n) {
        Check(sk_speech_volume_word(n) > last, "speech grows with the setting");
        last = sk_speech_volume_word(n);
    }
}

void TestMouseCurve() {
    static const int kRatio[10] = {200, 180, 160, 140, 120, 100, 90, 80, 70, 50}; // the game's mickeys per 8 pixels (0x4E541B)
    Check(sk_mouse_percent(5) == 100, "the neutral setting is the unchanged speed");
    Check(sk_mouse_percent(0) == 50 && sk_mouse_percent(9) == 200, "the ends: half and double");
    for (int n = 0; n <= 9; ++n) {
        Check(std::abs(sk_mouse_percent(n) - 10000 / kRatio[n]) <= 1, "the inverse of the game's table");
        if (n) Check(sk_mouse_percent(n) > sk_mouse_percent(n - 1), "a higher setting is faster");
    }
    Check(sk_mouse_percent(-2) == 50 && sk_mouse_percent(30) == 200, "held to 0..9");
}

// A 320x200 picture at twice its size, at (100, 50) in the client area: frame (x, y) is client (100 + 2x, 50 + 2y).
sk_pointer_view_t Screen() {
    sk_pointer_view_t v;
    sk_pointer_view(&v, 100, 50, 740, 450, 320, 200);
    return v;
}

struct Os {
    int warp = 0, x = 0, y = 0;
};

Os Move(sk_pointer_t& p, const sk_pointer_view_t& v, int cx, int cy, int percent = 100) {
    Os os{0, cx, cy};
    int wx = 0, wy = 0;
    os.warp = sk_pointer_move(&p, &v, cx, cy, percent, &wx, &wy);
    if (os.warp) os.x = wx, os.y = wy;
    return os;
}

bool At(const sk_pointer_t& p, double x, double y) { return std::fabs(p.x - x) < 1e-6 && std::fabs(p.y - y) < 1e-6; }

// The game pointer at (x, y) with the OS pointer synced on it.
sk_pointer_t Synced(const sk_pointer_view_t& v, int x, int y) {
    sk_pointer_t p{};
    Move(p, v, 100 + 2 * x, 50 + 2 * y);
    return p;
}

void TestEnteringMovesTheOsPointerNotTheGamePointer() {
    sk_pointer_view_t v = Screen();
    const sk_game_pointer_t game{303, 74, 0, 320, 0, 200};
    sk_pointer_t p{};
    sk_pointer_game(&p, &v, &game, 1);
    const Os in = Move(p, v, 739, 250);
    Check(in.warp && in.x == 706 && in.y == 198, "entering from the right puts the OS pointer on the game's cursor");
    Check(At(p, 303, 74), "and the game pointer stays");
    for (int i = 0; i < 3; ++i) Check(!Move(p, v, 706, 198).warp && At(p, 303, 74), "the warp's own events move nothing");
    Check(!Move(p, v, 716, 198).warp && At(p, 308, 74), "then 100% follows the mouse without warping");
}

void TestClientPointsBecomeFramePoints() {
    sk_pointer_view_t v;
    sk_pointer_view(&v, 240, 0, 1680, 1080, 320, 200); // 4:3 letterboxed on 1920x1080
    sk_pointer_t p{};
    Check(!Move(p, v, 100, 540).warp && !p.anchored, "the bars are not the game's");
    Move(p, v, 960, 540);
    Check(At(p, 160, 100), "a window point in frame pixels");
    Check(!Move(p, v, 1678, 1079).warp && p.x < 320 && p.y < 200, "held inside the frame");
}

void TestTheOsPointerSitsOnTheHotspot() {
    const int sizes[][2] = {{640, 400}, {1152, 864}, {1440, 1080}, {1917, 1199}, {3840, 2160}};
    for (const auto& size : sizes) {
        sk_pointer_view_t v;
        sk_pointer_view(&v, 7, 3, 7 + size[0], 3 + size[1], 320, 200);
        for (int x = 0; x < 320; ++x) {
            sk_pointer_t p{};
            p.anchored = 1;
            p.x = x;
            p.y = x * 199 / 319;
            int cx = 0, cy = 0;
            sk_pointer_client(&p, &v, &cx, &cy);
            sk_pointer_t back{};
            sk_pointer_absolute(&back, &v, cx, cy);
            Check(static_cast<int>(back.x) == x && static_cast<int>(back.y) == static_cast<int>(p.y),
                  "the OS point reads back as the game's own pixel");
        }
    }
}

void TestSensitivityNeverPartsTheTwoPointers() {
    sk_pointer_view_t v = Screen();
    sk_pointer_t p = Synced(v, 160, 100);
    Os os = Move(p, v, 460, 270, 50);
    Check(At(p, 170, 105) && os.warp && os.x == 440 && os.y == 260, "50%: half the move, the OS pointer brought back");
    Check(!Move(p, v, os.x, os.y, 50).warp && At(p, 170, 105), "the warp's event is not a move");
    os = Move(p, v, 420, 260, 200);
    Check(At(p, 150, 105) && os.warp && os.x == 400, "200%: twice the move");

    p = Synced(v, 160, 100);
    int x = 420;
    for (int i = 0; i < 100; ++i) {
        x = Move(p, v, x + 1, 250, 50).x;
        int cx = 0, cy = 0;
        sk_pointer_client(&p, &v, &cx, &cy);
        Check(std::abs(cx - x) <= 2, "slow single pixels never open a gap");
    }
    Check(At(p, 185, 100), "and no fraction of them is lost");
}

void TestLeavingTheWindowTakesTheGamePointerToTheEdge() {
    sk_pointer_view_t v = Screen();
    sk_pointer_t p = Synced(v, 300, 100);
    Check(!Move(p, v, 760, 250).warp && !p.tracked && p.x > 319.9, "out through the right edge");
    Check(!Move(p, v, 800, 300).warp && At(p, 320 - 1e-3, 100), "outside, it stays");
    const Os back = Move(p, v, 101, 60);
    Check(back.warp && back.x >= 738 && At(p, 320 - 1e-3, 100), "coming back syncs again");

    p = Synced(v, 300, 100);
    const Os pulled = Move(p, v, 750, 250, 50);
    Check(pulled.warp && pulled.x == 725 && At(p, 312.5, 100) && p.tracked, "slow: taken back until the cursor gets there");
}

void TestFastSpeedReachesTheEdgeBeforeTheMouseLeaves() {
    sk_pointer_view_t v = Screen();
    sk_pointer_t p = Synced(v, 300, 100);
    Os os = Move(p, v, 730, 250, 200);
    Check(os.warp && os.x == 739 && p.x > 319.9, "200%: the OS pointer arrives at the edge with the cursor");
    os = Move(p, v, 739, 252, 100);
    Check(!os.warp, "moving along the edge stays");
    Check(!Move(p, v, 743, 252, 200).warp && !p.tracked, "and one more push leaves");
}

void TestTheGamesLimitsDoNotTrapTheMouse() {
    sk_pointer_view_t v = Screen();
    const sk_game_pointer_t game{100, 100, 0, 300, 0, 200};
    sk_pointer_t p{};
    sk_pointer_game(&p, &v, &game, 1);
    Move(p, v, 400, 250);
    Os os = Move(p, v, 720, 250);
    Check(os.x == 701 && static_cast<int>(p.x) == 300, "the pointer stops at the game's limit, the OS pointer with it");
    os = Move(p, v, 711, 250);
    Check(!os.warp, "a further push is let through");
    Check(!Move(p, v, 731, 250).warp && !Move(p, v, 745, 250).warp && !p.tracked, "and reaches the outside");

    p = Synced(v, 160, 100);
    sk_pointer_game(&p, &v, &game, 0);
    Move(p, v, 720, 250);
    Move(p, v, 730, 250);
    os = Move(p, v, 710, 250);
    Check(os.warp && os.x < 700 && p.x < 300, "turning back answers at once, still synced");
}

void TestThePadHandsOverWithoutAJump() {
    sk_pointer_view_t v = Screen();
    sk_pointer_t p = Synced(v, 100, 100);
    sk_pointer_nudge(&p, &v, 50, 20);
    const Os os = Move(p, v, 310, 250);
    Check(At(p, 155, 120) && os.warp && os.x == 410 && os.y == 290, "the mouse goes on from where the pad left the cursor");
    sk_pointer_nudge(&p, &v, 1000, 1000);
    Check(p.x < 320 && p.y < 200, "the pad stays on the picture");
}

void TestFocusAndMenusSyncAgain() {
    sk_pointer_view_t v = Screen();
    sk_pointer_t p = Synced(v, 100, 100);
    sk_pointer_untrack(&p);
    const Os os = Move(p, v, 600, 100, 50);
    Check(os.warp && os.x == 300 && os.y == 250 && At(p, 100, 100), "no jump after the menu or another window");
    sk_pointer_reset(&p);
    const sk_game_pointer_t game{40, 30, 0, 320, 0, 200};
    sk_pointer_view_t after = Screen();
    sk_pointer_game(&p, &after, &game, 0);
    Check(At(p, 40, 30), "a pointer not placed yet is the game's at once");
    sk_pointer_reset(&p);
    sk_pointer_view(&v, 0, 0, 640, 480, 640, 480);
    Move(p, v, 50, 60, 50);
    Check(At(p, 50, 60), "a new picture size places it from the mouse");
}

void TestTheGamesOwnMoveBecomesTheReference() {
    sk_pointer_view_t v = Screen();
    sk_pointer_t p = Synced(v, 100, 100);
    const sk_game_pointer_t moved{200, 50, 0, 320, 0, 200};
    sk_pointer_game(&p, &v, &moved, 0);
    Check(At(p, 100, 100), "not while the game may still be behind the last move");
    sk_pointer_game(&p, &v, &moved, 1);
    Check(At(p, 200, 50), "once settled the game's position is the pointer");
    const Os os = Move(p, v, 302, 250);
    Check(At(p, 201, 50) && os.x == 502 && os.y == 150, "and the mouse goes on from there");
}

void TestATouchPointsWhereItTouched() {
    sk_pointer_view_t v = Screen();
    sk_pointer_t p = Synced(v, 100, 100);
    sk_pointer_absolute(&p, &v, 500, 150);
    Check(At(p, 200, 50) && !p.tracked, "a touch moves the game pointer to it");
}

void TestCapturedMotionLetsThePointerOutAtAnEdge() {
    sk_pointer_view_t v = Screen();
    sk_pointer_t p{};
    Check(!sk_pointer_engage(&p, &v, 50, 250, 1, 0), "the bars are not captured");
    Check(sk_pointer_engage(&p, &v, 420, 250, 1, 0) && At(p, 160, 100), "capture over the picture");
    Check(!sk_pointer_relative(&p, &v, 40, 20, 50) && At(p, 170, 105), "captured moves at Mouse Sensitivity");
    Check(sk_pointer_relative(&p, &v, 1000, 0, 100) && p.x > 319.9 && !p.tracked, "a push past the edge lets go");
    Check(!sk_pointer_engage(&p, &v, 739, 260, 3, 0), "still pushing out: not captured again");
    Check(sk_pointer_engage(&p, &v, 700, 260, -3, 0) && p.x > 319.9, "turning back captures without a jump");
    sk_pointer_untrack(&p);
    Check(!sk_pointer_relative(&p, &v, -10, 0, 100) && p.x > 319.9, "nothing moves once let go");
}

} // namespace

int main() {
    TestMusicCurve();
    TestRamp();
    TestSoundFxCurves();
    TestMouseCurve();
    TestEnteringMovesTheOsPointerNotTheGamePointer();
    TestClientPointsBecomeFramePoints();
    TestTheOsPointerSitsOnTheHotspot();
    TestSensitivityNeverPartsTheTwoPointers();
    TestLeavingTheWindowTakesTheGamePointerToTheEdge();
    TestFastSpeedReachesTheEdgeBeforeTheMouseLeaves();
    TestTheGamesLimitsDoNotTrapTheMouse();
    TestThePadHandsOverWithoutAJump();
    TestFocusAndMenusSyncAgain();
    TestTheGamesOwnMoveBecomesTheReference();
    TestATouchPointsWhereItTouched();
    TestCapturedMotionLetsThePointerOutAtAnEdge();
    if (g_failures == 0) std::printf("levels tests passed\n");
    return g_failures == 0 ? 0 : 1;
}
