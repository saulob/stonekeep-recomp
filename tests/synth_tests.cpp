// The music synthesizer without a device: FluidSynth renders MIDI messages into the shared float mixer. The SoundFont tests run
// when the pinned SoundFont is at third_party/soundfont (tools/fetch-soundfont.ps1) or STONEKEEP_SOUNDFONT names one.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

extern "C" {
#include "audio/sk_mixer.h"
#include "audio/sk_synth.h"
}

namespace {

int g_checks = 0;
int g_failures = 0;

void Check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

std::string FindSoundFont() {
    if (const char* env = std::getenv("STONEKEEP_SOUNDFONT"))
        if (*env) return env;
#ifdef STONEKEEP_SOURCE_DIR
    const std::filesystem::path pinned = std::filesystem::path(STONEKEEP_SOURCE_DIR) / "third_party" / "soundfont" / "GeneralUser-GS.sf2";
    if (std::filesystem::is_regular_file(pinned)) return pinned.string();
#endif
    return {};
}

std::vector<float> Render(int frames) {
    std::vector<int16_t> pcm(static_cast<size_t>(frames) * 2);
    audio_render(pcm.data(), frames);
    std::vector<float> out(pcm.size());
    for (size_t i = 0; i < pcm.size(); ++i) out[i] = static_cast<float>(pcm[i]) / 32768.0f;
    return out;
}

double Rms(const std::vector<float>& pcm, size_t from, size_t to) {
    double sum = 0;
    for (size_t i = from * 2; i < to * 2; ++i) sum += static_cast<double>(pcm[i]) * pcm[i];
    return std::sqrt(sum / static_cast<double>((to - from) * 2));
}

float Peak(const std::vector<float>& pcm) {
    float peak = 0;
    for (float v : pcm) peak = std::max(peak, std::fabs(v));
    return peak;
}

void TestStartFailsWithAReasonAndLeavesTheMixerUsable() {
    audio_init(1);
    Check(!sk_synth_start(""), "no SoundFont, no synthesizer");
    Check(std::strstr(sk_synth_error(), "SoundFont") != nullptr && !sk_synth_active(), "and the cause says why");
    Check(!sk_synth_start("no-such-soundfont.sf2") && std::strstr(sk_synth_error(), "could not be loaded") != nullptr, "an unreadable SoundFont is named");
    const uint8_t note[3] = {0x90, 60, 100};
    sk_synth_message(note, 3);
    uint8_t tone[256];
    std::memset(tone, 200, sizeof tone);
    Check(audio_play_ch(tone, sizeof tone, 8, 0, 1, audio_rate(), 127, 64, 0) != 0, "voices and effects still play");
    audio_stop_all();
}

// The fundamental by autocorrelation (a piano note's partials make zero crossings useless).
double Pitch(const std::vector<float>& pcm, size_t from, size_t to) {
    double best = 0, best_lag = 0;
    for (size_t lag = 24; lag < 960; ++lag) {
        double sum = 0;
        for (size_t f = from; f + lag < to; ++f) sum += static_cast<double>(pcm[f * 2]) * pcm[(f + lag) * 2];
        if (sum > best) {
            best = sum;
            best_lag = static_cast<double>(lag);
        }
    }
    return best_lag ? audio_rate() / best_lag : 0.0;
}

void TestSoundFontRendersGeneralMidi(const std::string& soundfont) {
    audio_init(1);
    audio_master(127);
    audio_stop_all();
    Check(sk_synth_start(soundfont.c_str()), "the synthesizer starts on the SoundFont");
    if (!sk_synth_active()) return;
    Check(std::strstr(sk_synth_description(), "FluidSynth") != nullptr, "and describes itself for the log");

    const std::vector<float> silent = Render(4800);
    Check(Peak(silent) < 1e-4f, "with no note it is silent");

    const uint8_t program[2] = {0xC0, 0};
    const uint8_t volume[3] = {0xB0, 7, 100};
    const uint8_t a4[3] = {0x90, 69, 100};
    sk_synth_message(program, 2);
    sk_synth_message(volume, 3);
    sk_synth_message(a4, 3);
    const std::vector<float> piano = Render(48000);
    Check(Rms(piano, 2400, 24000) > 0.01, "a piano note is audible");
    Check(Peak(piano) < 0.95f, "and does not clip");
    const double pitch = Pitch(piano, 4800, 28800);
    Check(pitch > 425.0 && pitch < 455.0, "A4 comes out at 440 Hz");
    const uint8_t off[3] = {0x80, 69, 0};
    sk_synth_message(off, 3);
    Render(48000 * 3);
    const std::vector<float> after = Render(4800);
    Check(Peak(after) < 0.01f, "the note ends after its release");

    const uint8_t kick[3] = {0x99, 36, 110};
    sk_synth_message(kick, 3);
    const std::vector<float> drum = Render(24000);
    Check(Rms(drum, 0, 4800) > 0.01, "General MIDI percussion on channel 10 sounds");

    const uint8_t bend[3] = {0xE0, 0, 0};
    const uint8_t lowest[3] = {0x90, 69, 100};
    sk_synth_message(bend, 3);
    sk_synth_message(lowest, 3);
    const std::vector<float> bent = Render(48000);
    Check(Pitch(bent, 4800, 28800) < pitch * 0.95, "pitch bend lowers the note");
    const uint8_t centre[3] = {0xE0, 0, 0x40};
    const uint8_t all_off[3] = {0xB0, 123, 0};
    sk_synth_message(centre, 3);
    sk_synth_message(all_off, 3);

    uint64_t frames = 0;
    int peak = 0;
    sk_synth_counters(&frames, &peak);
    Check(frames > 100000 && peak >= 1, "frames and voices are counted");

    const uint8_t chord_notes[3][3] = {{0x90, 60, 110}, {0x90, 64, 110}, {0x90, 67, 110}};
    for (const auto& n : chord_notes) sk_synth_message(n, 3);
    uint8_t voice[64];
    std::memset(voice, 200, sizeof voice);
    audio_play_ch(voice, sizeof voice, 8, 0, 1, 22050, 127, 64, -1);
    const std::vector<float> mixed = Render(9600);
    Check(Rms(mixed, 2400, 9600) > 0.01, "the music and a sound effect share the one mixer");
    sk_synth_stop();
    audio_stop_all();
    Check(!sk_synth_active(), "stopping releases the synthesizer");
}

}  // namespace

int main() {
    TestStartFailsWithAReasonAndLeavesTheMixerUsable();
    const std::string soundfont = FindSoundFont();
    if (soundfont.empty()) std::printf("no SoundFont at third_party/soundfont: the rendering tests were skipped\n");
    else TestSoundFontRendersGeneralMidi(soundfont);
    std::printf("synth tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
