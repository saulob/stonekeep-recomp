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

void TestPointerPassesThroughAtTheNeutralSpeed() {
    sk_pointer_t p{};
    sk_pointer_follow(&p, 100.25, 50.5, 100, 320, 200);
    Check(p.x == 100.25 && p.y == 50.5, "100%: the game pointer is the OS pointer");
    sk_pointer_follow(&p, 319.9999, 0, 100, 320, 200);
    Check(p.x < 320 && p.y == 0, "and stays inside the frame");
    sk_pointer_follow(&p, 400, 300, 100, 320, 200);
    Check(p.x < 320 && p.y < 200, "even when the point is past it");
}

void TestPointerScalesMovesNotPositions() {
    sk_pointer_t p{};
    sk_pointer_follow(&p, 160, 100, 50, 320, 200); // the first point places it
    Check(p.x == 160 && p.y == 100, "the first point places the pointer");
    sk_pointer_follow(&p, 180, 110, 50, 320, 200);
    Check(std::fabs(p.x - 170) < 1e-9 && std::fabs(p.y - 105) < 1e-9, "50%: 20 pixels of mouse are 10 of pointer");
    sk_pointer_follow(&p, 180, 110, 50, 320, 200);
    Check(std::fabs(p.x - 170) < 1e-9, "no move, no motion (a click does not drift)");
    sk_pointer_follow(&p, 170, 110, 200, 320, 200);
    Check(std::fabs(p.x - 150) < 1e-9, "200%: 10 pixels of mouse back are 20 of pointer");
    sk_pointer_follow(&p, 171.5, 110, 100, 320, 200);
    Check(p.x == 171.5, "back at 100% the pointer is the mouse again");
}

void TestPointerReachesEveryEdge() {
    sk_pointer_t p{};
    sk_pointer_follow(&p, 160, 100, 50, 320, 200);
    sk_pointer_follow(&p, 0, 0, 50, 320, 200);
    Check(p.x == 0 && p.y == 0, "slow: the mouse at the top left corner puts the pointer there");
    sk_pointer_follow(&p, 319.9999, 199.9999, 50, 320, 200);
    Check(p.x > 319.99 && p.y > 199.99 && p.x < 320 && p.y < 200, "and at the bottom right");
    sk_pointer_follow(&p, 300, 190, 200, 320, 200);
    sk_pointer_follow(&p, 20, 10, 200, 320, 200);
    Check(p.x == 0 && p.y == 0, "fast: it never leaves the frame");
}

void TestPointerKeepsItsPlaceAcrossThePad() {
    sk_pointer_t p{};
    sk_pointer_follow(&p, 100, 100, 50, 320, 200);
    sk_pointer_put(&p, 200, 150); // the controller's cursor moved it
    sk_pointer_follow(&p, 110, 100, 50, 320, 200);
    Check(std::fabs(p.x - 205) < 1e-9 && std::fabs(p.y - 150) < 1e-9, "the mouse's next move starts from where the pad left it");
}

void TestPointerDoesNotJumpAfterTheMenuOrTheFocus() {
    sk_pointer_t p{};
    sk_pointer_follow(&p, 100, 100, 50, 320, 200);
    sk_pointer_untrack(&p); // the menu or another window had the mouse
    sk_pointer_follow(&p, 250, 40, 50, 320, 200);
    Check(p.x == 100 && p.y == 100, "the first point after it only re-anchors");
    sk_pointer_follow(&p, 260, 40, 50, 320, 200);
    Check(std::fabs(p.x - 105) < 1e-9, "then the pointer follows again");
    sk_pointer_untrack(&p);
    sk_pointer_follow(&p, 10, 10, 100, 320, 200);
    Check(p.x == 10 && p.y == 10, "at 100% a re-anchor is the mouse's own place, as before the setting existed");
    sk_pointer_reset(&p);
    sk_pointer_follow(&p, 50, 60, 50, 640, 480);
    Check(p.x == 50 && p.y == 60, "a new picture size places it from the mouse again");
}

} // namespace

int main() {
    TestMusicCurve();
    TestRamp();
    TestSoundFxCurves();
    TestMouseCurve();
    TestPointerPassesThroughAtTheNeutralSpeed();
    TestPointerScalesMovesNotPositions();
    TestPointerReachesEveryEdge();
    TestPointerKeepsItsPlaceAcrossThePad();
    TestPointerDoesNotJumpAfterTheMenuOrTheFocus();
    if (g_failures == 0) std::printf("levels tests passed\n");
    return g_failures == 0 ? 0 : 1;
}
