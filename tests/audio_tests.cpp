#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <complex>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

extern "C" {
#include "runtime/midi_out.h"
#include "runtime/sk_audio.h"
#include "audio/audio_limiter.h"
#include "audio/sk_mixer.h"
}

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

struct Recorded {
    std::vector<std::vector<uint8_t>> messages;
};

void Record(const uint8_t* message, int length, void* user) {
    static_cast<Recorded*>(user)->messages.emplace_back(message, message + length);
}

void TestMessageLengths() {
    Check(sk_midi_message_length(0x90) == 3, "note on has two data bytes");
    Check(sk_midi_message_length(0xC5) == 2, "program change has one data byte");
    Check(sk_midi_message_length(0xD0) == 2, "channel pressure has one data byte");
    Check(sk_midi_message_length(0xE3) == 3, "pitch bend has two data bytes");
}

void TestParseSplitsMessagesAndHonoursRunningStatus() {
    const uint8_t stream[] = {0x90, 60, 100, 62, 90, 0xC1, 5, 0xB0, 7, 100};
    Recorded recorded;
    int count = sk_midi_parse(stream, sizeof stream, Record, &recorded);
    Check(count == 4, "four messages in the stream");
    Check(recorded.messages.size() == 4, "all messages reach the sink");
    if (recorded.messages.size() == 4) {
        Check(recorded.messages[1] == std::vector<uint8_t>({0x90, 62, 90}), "running status repeats the note on");
        Check(recorded.messages[2] == std::vector<uint8_t>({0xC1, 5}), "program change keeps two bytes");
    }
}

void TestParseKeepsSystemExclusiveWhole() {
    const uint8_t stream[] = {0xF0, 0x7E, 0x7F, 0x09, 0x01, 0xF7, 0x90, 60, 1};
    Recorded recorded;
    sk_midi_parse(stream, sizeof stream, Record, &recorded);
    Check(recorded.messages.size() == 2, "sysex plus one note");
    Check(!recorded.messages.empty() && recorded.messages[0].size() == 6, "sysex is delivered as one message");
}

void TestTruncatedMessageIsDropped() {
    const uint8_t stream[] = {0x90, 60};
    Recorded recorded;
    Check(sk_midi_parse(stream, sizeof stream, Record, &recorded) == 0, "a truncated note is not sent");
}

void TestMusicVolumeScalesChannelVolume() {
    Recorded recorded;
    sk_midi_set_recorder(Record, &recorded);
    sk_midi_set_volume(64);
    const uint8_t volume[] = {0xB2, 7, 100};
    sk_midi_send(volume, sizeof volume);
    Check(recorded.messages.size() == 1 && recorded.messages[0][2] == 50, "channel volume is scaled by the music gain");
    recorded.messages.clear();
    sk_midi_set_volume(127);
    Check(recorded.messages.size() == 1 && recorded.messages[0][2] == 100,
          "changing the gain re-sends the remembered channel volume");
    sk_midi_set_recorder(nullptr, nullptr);
}

void TestSettingsGainsAndMute() {
    sk_audio_settings settings = sk_audio_default_settings();
    settings.master = 50;
    settings.music = 50;
    settings.sfx = 100;
    settings.voice = 0;
    sk_audio_configure(&settings);
    Check(sk_audio_gain(SK_GROUP_MUSIC) == 127 * 25 / 100, "master and group volumes multiply");
    Check(sk_audio_gain(SK_GROUP_SFX) == 127 * 50 / 100, "effects follow the master volume");
    Check(sk_audio_gain(SK_GROUP_VOICE) == 0, "a zero group is silent");
    settings.mute = 1;
    sk_audio_configure(&settings);
    Check(sk_audio_gain(SK_GROUP_SFX) == 0, "mute silences every group");
    settings = sk_audio_default_settings();
    settings.master = 400;
    settings.music = -3;
    sk_audio_configure(&settings);
    Check(sk_audio_gain(SK_GROUP_SFX) == 127, "out-of-range volumes are clamped");
    Check(sk_audio_gain(SK_GROUP_MUSIC) == 0, "negative volumes clamp to zero");
}

int PeakOf(const std::vector<int16_t>& pcm) {
    int peak = 0;
    for (int16_t s : pcm) peak = std::max(peak, std::abs(static_cast<int>(s)));
    return peak;
}

void TestMixerPlaysLoopsAndPansWithoutADevice() {
    audio_init(1);
    audio_master(127);
    std::vector<uint8_t> tone(2205);
    for (size_t i = 0; i < tone.size(); ++i) tone[i] = (i / 10) % 2 ? 255 : 0;

    int voice = audio_play_ch(tone.data(), static_cast<uint32_t>(tone.size()), 8, 0, 1, 22050, 127, 0, 0);
    Check(voice != 0, "a voice starts");
    std::vector<int16_t> pcm(2048 * 2);
    audio_render(pcm.data(), 2048);
    Check(PeakOf(pcm) > 8000, "the mix is not silent");
    bool left_only = true;
    for (size_t i = 0; i < pcm.size(); i += 2) {
        if (pcm[i + 1] != 0) left_only = false;
    }
    Check(left_only, "pan 0 plays only on the left");
    audio_render(pcm.data(), 2048);
    audio_render(pcm.data(), 2048);
    Check(!audio_playing(voice), "a one-shot voice ends after its length");

    int looping = audio_play_ch(tone.data(), static_cast<uint32_t>(tone.size()), 8, 0, 1, 22050, 127, 64, -1);
    for (int block = 0; block < 6; ++block) audio_render(pcm.data(), 2048);
    Check(audio_playing(looping), "a looping voice keeps playing");
    audio_set(looping, 0, -1, -1);
    audio_render(pcm.data(), 2048);
    Check(PeakOf(pcm) == 0, "volume zero silences the voice");
    audio_stop(looping);
    Check(!audio_playing(looping), "stop frees the voice");
    audio_stop_all();
}

void TestMasterVolumeScalesTheMix() {
    audio_init(1);
    std::vector<uint8_t> tone(4000, 255);
    std::vector<int16_t> loud(1024 * 2), quiet(1024 * 2);
    audio_master(127);
    audio_play_ch(tone.data(), static_cast<uint32_t>(tone.size()), 8, 0, 1, 44100, 127, 64, 0);
    audio_render(loud.data(), 1024);
    audio_stop_all();
    audio_master(32);
    audio_play_ch(tone.data(), static_cast<uint32_t>(tone.size()), 8, 0, 1, 44100, 127, 64, 0);
    audio_render(quiet.data(), 1024);
    audio_stop_all();
    Check(PeakOf(quiet) * 3 < PeakOf(loud) && PeakOf(quiet) > 0, "a quarter master volume is about a quarter as loud");
}

// The launcher no longer has volume or mute settings: the host mixes every group at full level and the game's own
// CONFIG volumes apply.
void TestHostLevelsAreFullWithoutLauncherSettings() {
    sk_audio_settings settings = sk_audio_default_settings();
    Check(!settings.mute && settings.master == 100 && settings.music == 100 && settings.sfx == 100 && settings.voice == 100,
          "the defaults are full volume and unmuted");
    sk_audio_configure(&settings);
    Check(sk_audio_gain(SK_GROUP_MUSIC) == 127 && sk_audio_gain(SK_GROUP_SFX) == 127 && sk_audio_gain(SK_GROUP_VOICE) == 127,
          "music, effects and speech play at full level");
}

// A stream's blocks (speech, movie sound) are one signal: the frame between the last sample of a block and the first of
// the next is interpolated across them, never a held step.
void TestStreamBlocksJoinWithoutAStep() {
    audio_init(1);
    audio_master(127);
    std::vector<uint8_t> first(64), second(64);
    for (int i = 0; i < 64; ++i) {
        first[i] = static_cast<uint8_t>(i * 2);
        second[i] = static_cast<uint8_t>(128 + i * 2);
    }
    const int voice = audio_play_ch(first.data(), 64, 8, 0, 1, audio_rate() / 2, 127, 0, 0);
    Check(voice != 0 && audio_queue(voice, second.data(), 64), "a stream voice takes its next block");
    std::vector<int16_t> pcm(256 * 2);
    audio_render(pcm.data(), 256);
    bool rising = true;
    for (int f = 1; f < 255; ++f)
        if (pcm[f * 2] <= pcm[(f - 1) * 2]) rising = false;
    Check(rising, "a rising signal keeps rising across the block boundary");
    audio_stop_all();
}

std::vector<uint8_t> Sine8(int frames, double cycles_per_frame, int amplitude) {
    std::vector<uint8_t> pcm(static_cast<size_t>(frames));
    for (int i = 0; i < frames; ++i)
        pcm[static_cast<size_t>(i)] = static_cast<uint8_t>(128 + std::lround(amplitude * std::sin(6.283185307179586 * cycles_per_frame * i)));
    return pcm;
}

std::vector<int16_t> Render(int frames, const std::vector<int>& chunks) {
    std::vector<int16_t> out(static_cast<size_t>(frames) * 2);
    int done = 0;
    for (size_t k = 0; done < frames; ++k) {
        const int n = std::min(frames - done, chunks[k % chunks.size()]);
        audio_render(out.data() + static_cast<size_t>(done) * 2, n);
        done += n;
    }
    return out;
}

// Speech arrives as 4096-byte blocks the game hands over one after the other. Played as chained blocks it must equal the same
// bytes played as one buffer, however the device happens to pull the mix: no seam, no repeated or lost sample.
void TestChainedSpeechBlocksEqualOneBufferWhateverTheDevicePulls() {
    const int block = 4096, blocks = 8;
    const std::vector<uint8_t> speech = Sine8(block * blocks, 0.02, 90);
    const int frames = static_cast<int>(static_cast<double>(block) * blocks * audio_rate() / 22050.0) - 8;

    audio_init(1);
    audio_master(127);
    audio_stop_all();
    Check(audio_play_ch(speech.data(), static_cast<uint32_t>(speech.size()), 8, 0, 1, 22050, 127, 64, 0) != 0, "one buffer plays");
    const std::vector<int16_t> whole = Render(frames, {1024});
    audio_stop_all();

    const int voice = audio_play_ch(speech.data(), block, 8, 0, 1, 22050, 127, 64, 0);
    int next = 1;
    std::vector<int16_t> chained(static_cast<size_t>(frames) * 2);
    int done = 0;
    const int pulls[] = {1, 7, 333, 1024, 64, 2048, 5, 480};
    for (size_t k = 0; done < frames; ++k) {
        const int n = std::min(frames - done, pulls[k % 8]);
        audio_render(chained.data() + static_cast<size_t>(done) * 2, n);
        done += n;
        while (next < blocks && !audio_queued(voice) && audio_playing(voice)) {
            Check(audio_queue(voice, speech.data() + next * block, block), "the next block is taken while the voice plays");
            ++next;
        }
    }
    Check(next == blocks, "every block was handed over before the last one ran out");
    Check(chained == whole, "chained blocks equal one buffer, with irregular pulls from the device");
    audio_stop_all();
}

int CountRisingZeroCrossings(const std::vector<int16_t>& pcm) {
    int crossings = 0;
    for (size_t f = 1; f < pcm.size() / 2; ++f)
        if (pcm[(f - 1) * 2] < 0 && pcm[f * 2] >= 0) ++crossings;
    return crossings;
}

// A recording's own rate survives the mix: the same 440 Hz tone stored at three rates comes out at 440 Hz and the same length.
void TestSourceRatesKeepPitchAndDuration() {
    audio_init(1);
    audio_master(127);
    for (int rate : {11025, 22050, 44100}) {
        audio_stop_all();
        const int source_frames = rate / 2;
        const std::vector<uint8_t> tone = Sine8(source_frames, 440.0 / rate, 100);
        audio_play_ch(tone.data(), static_cast<uint32_t>(tone.size()), 8, 0, 1, rate, 127, 64, 0);
        const int frames = audio_rate() / 2 + 64;
        const std::vector<int16_t> pcm = Render(frames, {512});
        const int crossings = CountRisingZeroCrossings(pcm);
        Check(crossings >= 218 && crossings <= 221, "a 440 Hz tone keeps its pitch whatever rate it is stored at");
        size_t last = 0;
        for (size_t f = 0; f < pcm.size() / 2; ++f)
            if (pcm[f * 2] != 0 || pcm[f * 2 + 1] != 0) last = f;
        Check(last + 400 >= static_cast<size_t>(audio_rate() / 2) && last <= static_cast<size_t>(audio_rate() / 2) + 2, "and its duration");
    }
    audio_stop_all();
}

void TestSampleFormatsAndChannels() {
    audio_init(1);
    audio_master(127);
    audio_stop_all();
    const uint8_t silence8[16] = {128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128};
    audio_play_ch(silence8, 16, 8, 0, 1, audio_rate(), 127, 64, 0);
    std::vector<int16_t> pcm(32);
    audio_render(pcm.data(), 16);
    Check(*std::max_element(pcm.begin(), pcm.end()) == 0 && *std::min_element(pcm.begin(), pcm.end()) == 0, "unsigned 8-bit 128 is silence");
    audio_stop_all();
    const int16_t stereo[8] = {16384, -16384, 16384, -16384, 16384, -16384, 16384, -16384};
    audio_play_ch(stereo, sizeof stereo, 16, 1, 2, audio_rate(), 127, 0, 0);
    audio_render(pcm.data(), 4);
    Check(pcm[0] > 16000 && pcm[0] < 16500 && pcm[1] < -16000 && pcm[1] > -16500, "signed 16-bit stereo keeps its channels apart");
    audio_stop_all();
    Check(audio_play_ch(silence8, 16, 8, 1, 1, 22050, 127, 64, 0) == 0, "signed 8-bit data is refused, not misread");
    const int left = audio_play_ch(silence8, 16, 8, 0, 1, 22050, 127, 0, 0);
    Check(left != 0, "a voice panned hard left plays");
    audio_stop_all();
}

void TestLimiterScalesPeaksAndLeavesQuietAudioAlone() {
    audio_limiter_t limiter;
    audio_limiter_init(&limiter);
    std::vector<float> scratch(8192);
    std::vector<float> quiet(2 * 1024, 0.5f);
    const std::vector<float> original = quiet;
    audio_limiter_process(&limiter, quiet.data(), 1024, 48000, scratch.data());
    Check(quiet == original && limiter.limited_frames == 0, "audio under the ceiling is untouched");

    std::vector<float> loud(2 * 2048, 0.3f);
    for (int i = 1000; i < 1100; i++) loud[2 * i] = loud[2 * i + 1] = 2.2f;
    const float peak = audio_limiter_process(&limiter, loud.data(), 2048, 48000, scratch.data());
    float worst = 0.0f;
    for (float v : loud) worst = std::max(worst, std::fabs(v));
    Check(peak > 2.19f && worst <= 1.0f, "a 2.2 peak is brought under full scale without a flat cut");
    Check(loud[200] == 0.3f, "frames well before the peak keep their level");
    Check(loud[2 * 1050] > 0.99f && loud[2 * 1050] <= 1.0f && loud[2 * 999] < 0.3f, "the peak lands on full scale by gain, with the lead-in ramping down");
    Check(limiter.lowest_gain < 0.5f && limiter.lowest_gain > 0.4f, "the gain reaches ceiling over peak");
    std::vector<float> after(2 * 8192, 0.3f);
    audio_limiter_process(&limiter, after.data(), 8192, 48000, scratch.data());
    Check(after[2 * 8000] == 0.3f && limiter.gain >= 1.0f, "the gain returns to unity within the release");
}

void TestSumPastFullScaleIsLimitedAndCounted() {
    audio_init(1);
    audio_master(127);
    audio_stop_all();
    audio_diagnostics_t before;
    audio_get_diagnostics(&before);
    std::vector<uint8_t> loud(2048, 255);
    audio_play_ch(loud.data(), static_cast<uint32_t>(loud.size()), 8, 0, 1, audio_rate(), 127, 64, 0);
    std::vector<int16_t> pcm(2048 * 2);
    audio_render(pcm.data(), 1024);
    audio_diagnostics_t quiet;
    audio_get_diagnostics(&quiet);
    Check(quiet.clipped_samples == before.clipped_samples && quiet.limited_frames == before.limited_frames,
          "one full-scale voice is left alone");
    audio_play_ch(loud.data(), static_cast<uint32_t>(loud.size()), 8, 0, 1, audio_rate(), 127, 64, 0);
    audio_play_ch(loud.data(), static_cast<uint32_t>(loud.size()), 8, 0, 1, audio_rate(), 127, 64, 0);
    audio_render(pcm.data(), 1024);
    audio_diagnostics_t after;
    audio_get_diagnostics(&after);
    Check(after.limited_frames > quiet.limited_frames && after.peak > 1.0f, "voices that add past full scale are limited and counted");
    Check(after.mixed_frames >= quiet.mixed_frames + 1024 && after.voices_started >= before.voices_started + 3, "frames and voices are counted");
    audio_stop_all();
}

void TestAFinishedVoiceIsReleasedAndAStopIsNot() {
    audio_init(1);
    audio_master(127);
    audio_stop_all();
    std::vector<uint8_t> tone(64, 200);
    const int once = audio_play_ch(tone.data(), 64, 8, 0, 1, audio_rate(), 127, 64, 0);
    std::vector<int16_t> pcm(512 * 2);
    audio_render(pcm.data(), 128);
    Check(!audio_playing(once) && audio_frames(once) == -1, "a voice that played to its end is gone");
    const int twice = audio_play_ch(tone.data(), 64, 8, 0, 1, audio_rate(), 127, 64, 2);
    audio_render(pcm.data(), 150);
    Check(audio_playing(twice), "a voice told to repeat twice is still playing after one pass");
    audio_render(pcm.data(), 100);
    Check(!audio_playing(twice), "and ends after three");
    const int paused = audio_play_ch(tone.data(), 64, 8, 0, 1, audio_rate(), 127, 64, -1);
    audio_pause(paused, 1);
    audio_render(pcm.data(), 128);
    Check(audio_frames(paused) == 0, "a paused voice keeps its place");
    audio_pause(paused, 0);
    audio_render(pcm.data(), 10);
    Check(audio_frames(paused) == 10, "and goes on from it");
    audio_stop_all();
}

// The speech blocks the game really hands the driver (blocks.bin from `stonekeep --audio-diag`): STONEKEEP_AUDIO_BLOCKS names it.
std::vector<std::vector<uint8_t>> RealSpeechBlocks() {
    std::vector<std::vector<uint8_t>> blocks;
    const char* path = std::getenv("STONEKEEP_AUDIO_BLOCKS");
    if (!path) return blocks;
    std::ifstream file(path, std::ios::binary);
    const std::vector<char> data((std::istreambuf_iterator<char>(file)), {});
    size_t at = 8;
    while (data.size() >= 8 && at + 20 <= data.size()) {
        uint32_t header[5];
        std::memcpy(header, &data[at], 20);
        at += 20;
        if (at + header[4] > data.size()) break;
        if (header[1] == 1 && header[4] == 4096) blocks.emplace_back(data.begin() + static_cast<long>(at), data.begin() + static_cast<long>(at + header[4]));
        at += header[4];
    }
    return blocks;
}

double EnergyAbove(const std::vector<float>& mono, double hz, double rate) {
    size_t n = 1;
    while (n * 2 <= mono.size()) n *= 2;
    std::vector<std::complex<double>> x(n);
    for (size_t i = 0; i < n; ++i) x[i] = mono[i] * (0.5 - 0.5 * std::cos(6.283185307179586 * static_cast<double>(i) / static_cast<double>(n)));
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(x[i], x[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const std::complex<double> w(std::cos(-6.283185307179586 / static_cast<double>(len)), std::sin(-6.283185307179586 / static_cast<double>(len)));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> f(1);
            for (size_t k = 0; k < len / 2; ++k) {
                const std::complex<double> u = x[i + k], v = x[i + k + len / 2] * f;
                x[i + k] = u + v;
                x[i + k + len / 2] = u - v;
                f *= w;
            }
        }
    }
    double above = 0, total = 0;
    for (size_t k = 1; k < n / 2; ++k) {
        const double power = std::norm(x[k]);
        total += power;
        if (static_cast<double>(k) * rate / static_cast<double>(n) >= hz) above += power;
    }
    return total > 0 ? 10.0 * std::log10(above / total + 1e-12) : -200.0;
}

// Real speech is 8-bit, 22050 Hz: nothing above 11025 Hz belongs in the 48 kHz mix, and the blocks join with no seam.
void TestRealSpeechKeepsItsBandwidthAndItsSeams() {
    const std::vector<std::vector<uint8_t>> blocks = RealSpeechBlocks();
    if (blocks.size() < 34) {
        std::printf("no real speech blocks (STONEKEEP_AUDIO_BLOCKS): the real-data resampling test was skipped\n");
        return;
    }
    audio_init(1);
    audio_master(127);
    audio_stop_all();
    const size_t first = 24, count = 10;
    std::vector<uint8_t> whole;
    for (size_t i = 0; i < count; ++i) whole.insert(whole.end(), blocks[first + i].begin(), blocks[first + i].end());
    audio_play_ch(whole.data(), static_cast<uint32_t>(whole.size()), 8, 0, 2, 22050, 127, 64, 0);
    const int frames = static_cast<int>(static_cast<double>(whole.size() / 2) * audio_rate() / 22050.0) - 64;
    const std::vector<int16_t> mixed = Render(frames, {1024});
    audio_stop_all();
    std::vector<float> mono(mixed.size() / 2);
    for (size_t i = 0; i < mono.size(); ++i) mono[i] = (static_cast<float>(mixed[i * 2]) + static_cast<float>(mixed[i * 2 + 1])) * 0.5f / 32768.0f;
    const double imaging = EnergyAbove(mono, 11025.0, audio_rate());
    std::printf("real speech: %.1f dB of the mix lies above 11025 Hz\n", imaging);
    Check(imaging < -19.0, "the mix of real speech has no spectrum above its source's Nyquist frequency");

    const int voice = audio_play_ch(blocks[first].data(), 4096, 8, 0, 2, 22050, 127, 64, 0);
    std::vector<int16_t> chained(static_cast<size_t>(frames) * 2);
    int done = 0;
    size_t next = 1;
    for (size_t pull = 0; done < frames; ++pull) {
        const int n = std::min(frames - done, 480 + static_cast<int>(pull % 5) * 300);
        audio_render(chained.data() + static_cast<size_t>(done) * 2, n);
        done += n;
        while (next < count && !audio_queued(voice) && audio_playing(voice)) audio_queue(voice, blocks[first + next++].data(), 4096);
    }
    audio_stop_all();
    size_t differing = 0;
    for (size_t i = 0; i < chained.size(); ++i) differing += chained[i] != mixed[i];
    Check(differing == 0, "real speech played as chained blocks equals the same bytes as one buffer");
}

}

int main() {
    TestMessageLengths();
    TestParseSplitsMessagesAndHonoursRunningStatus();
    TestParseKeepsSystemExclusiveWhole();
    TestTruncatedMessageIsDropped();
    TestMusicVolumeScalesChannelVolume();
    TestSettingsGainsAndMute();
    TestMixerPlaysLoopsAndPansWithoutADevice();
    TestMasterVolumeScalesTheMix();
    TestHostLevelsAreFullWithoutLauncherSettings();
    TestStreamBlocksJoinWithoutAStep();
    TestChainedSpeechBlocksEqualOneBufferWhateverTheDevicePulls();
    TestSourceRatesKeepPitchAndDuration();
    TestSampleFormatsAndChannels();
    TestSumPastFullScaleIsLimitedAndCounted();
    TestLimiterScalesPeaksAndLeavesQuietAudioAlone();
    TestAFinishedVoiceIsReleasedAndAStopIsNot();
    TestRealSpeechKeepsItsBandwidthAndItsSeams();
    if (g_failures == 0) std::printf("audio tests passed\n");
    return g_failures == 0 ? 0 : 1;
}
