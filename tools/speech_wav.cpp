// Writes one VOICES speech three ways for listening: the resource as it is, the project's own mixer as the game played it
// before, and SDL3_mixer (MIX_Generate) with the complete speech. Offline, no device:
//   stonekeep_speech_wav <VOICES> <entry name> <out folder> [seconds]
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
#include "audio/sk_mixer.h"
#include "audio/sk_speech.h"
}

extern "C" void host_log(const char*, const char*, ...);
extern "C" void host_log_perf(const char*, const char*, ...);

namespace {

void WriteWav(const std::string& path, const std::vector<int16_t>& stereo, int rate) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    const uint32_t bytes = static_cast<uint32_t>(stereo.size() * 2);
    const uint32_t header[11] = {0x46464952u, 36 + bytes, 0x45564157u, 0x20746D66u, 16, 0x00020001u,
                                 static_cast<uint32_t>(rate), static_cast<uint32_t>(rate) * 4, 0x00100004u, 0x61746164u, bytes};
    std::fwrite(header, 4, 11, f);
    std::fwrite(stereo.data(), 2, stereo.size(), f);
    std::fclose(f);
}

int16_t ToPcm(float v) { return static_cast<int16_t>(std::clamp(v * 32767.0f, -32768.0f, 32767.0f)); }

}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) {
        std::fprintf(stderr, "usage: %s <VOICES> <entry> <out folder> [seconds]\n", argv[0]);
        return 2;
    }
    const std::string out = argv[3];
    const double seconds = argc > 4 ? std::atof(argv[4]) : 12.0;
    audio_set_logger([](const char* line, int) { std::printf("%s\n", line); });
    audio_init(1);
    audio_master(127);
    if (!sk_speech_start()) {
        std::fprintf(stderr, "SDL3_mixer: %s\n", sk_speech_error());
        return 1;
    }
    if (!sk_speech_open_voices(argv[1])) {
        std::fprintf(stderr, "cannot read %s\n", argv[1]);
        return 1;
    }
    int entry = -1;
    for (int i = 0; i < sk_speech_entry_count(); ++i)
        if (std::strcmp(sk_speech_entry_name(i), argv[2]) == 0) entry = i;
    if (entry < 0) {
        std::fprintf(stderr, "no entry %s\n", argv[2]);
        return 1;
    }
    // Read the resource back through the same index the player uses.
    FILE* f = std::fopen(argv[1], "rb");
    std::vector<uint8_t> file;
    {
        std::fseek(f, 0, SEEK_END);
        file.resize(static_cast<size_t>(std::ftell(f)));
        std::fseek(f, 0, SEEK_SET);
        if (std::fread(file.data(), 1, file.size(), f) != file.size()) return 1;
        std::fclose(f);
    }
    auto rd32 = [&](size_t at) { uint32_t v; std::memcpy(&v, &file[at], 4); return v; };
    const uint32_t offset = rd32(0x8000 + 4 * static_cast<size_t>(entry));
    uint32_t end = static_cast<uint32_t>(file.size());
    for (int i = 0; i < sk_speech_entry_count(); ++i) {
        const uint32_t o = rd32(0x8000 + 4 * static_cast<size_t>(i));
        if (o > offset && o < end) end = o;
    }
    const uint32_t pcm_bytes = rd32(offset + 4);
    const uint8_t* pcm = &file[end - pcm_bytes];
    const size_t frames = std::min<size_t>(pcm_bytes / 2, static_cast<size_t>(seconds * 22050));
    const std::string base = out + "/" + argv[2] + "_";

    std::vector<int16_t> original(frames * 2);
    for (size_t i = 0; i < frames * 2; ++i) original[i] = static_cast<int16_t>((static_cast<int>(pcm[i]) - 128) * 256);
    WriteWav(base + "01_original_resource_22050.wav", original, 22050);

    const int out_frames = static_cast<int>(static_cast<double>(frames) * audio_rate() / 22050.0);
    std::vector<int16_t> previous(static_cast<size_t>(out_frames) * 2);
    audio_stop_all();
    audio_play_ch(pcm, static_cast<uint32_t>(frames * 2), 8, 0, 2, 22050, 127, 64, 0);
    audio_render(previous.data(), out_frames);
    WriteWav(base + "02_previous_runtime_48000.wav", previous, audio_rate());
    audio_stop_all();

    // The speech through SDL3_mixer (MIX_Generate), from the PCM and channel layout given.
    auto through_library = [&](const uint8_t* data, size_t bytes, int channels, const char* label, int64_t* position) {
        std::vector<int16_t> rendered;
        std::vector<float> chunk(1024 * 2);
        const bool started = sk_speech_play_pcm(data, bytes, 22050, channels, label, 1.0f);
        while (started && sk_speech_playing()) {
            if (!sk_speech_render(chunk.data(), 1024)) break;
            for (float v : chunk) rendered.push_back(ToPcm(v));
            if (rendered.size() > static_cast<size_t>(out_frames) * 2 + 48000 * 4) break;
        }
        if (position) *position = sk_speech_position();
        sk_speech_poll();
        return rendered;
    };
    int64_t position = 0;
    const std::vector<int16_t> library = through_library(pcm, frames * 2, 2, argv[2], &position);
    WriteWav(base + "03_sdl3_mixer_complete_speech_48000.wav", library, audio_rate());

    // Not the fix: the two channels of the resource alone, to hear what each carries.
    std::vector<uint8_t> left(frames), right(frames);
    for (size_t i = 0; i < frames; ++i) {
        left[i] = pcm[2 * i];
        right[i] = pcm[2 * i + 1];
    }
    WriteWav(base + "04_diagnostic_left_channel_only_48000.wav", through_library(left.data(), left.size(), 1, "left channel", nullptr), audio_rate());
    WriteWav(base + "05_diagnostic_right_channel_only_48000.wav", through_library(right.data(), right.size(), 1, "right channel", nullptr), audio_rate());

    size_t first = 0, last = library.size() / 2;
    while (first < last && library[first * 2] == 0) ++first;
    while (last > first && library[(last - 1) * 2] == 0) --last;
    int peak = 0;
    for (int16_t v : library) peak = std::max(peak, std::abs(static_cast<int>(v)));
    std::printf("source frames %zu (%.3f s), SDL3_mixer produced %zu frames (%.3f s), audible span %zu..%zu, position at the end %lld, peak %d\n",
                frames, static_cast<double>(frames) / 22050, library.size() / 2, static_cast<double>(library.size() / 2) / audio_rate(), first,
                last, static_cast<long long>(position), peak);
    sk_speech_stop_engine();
    return 0;
}
