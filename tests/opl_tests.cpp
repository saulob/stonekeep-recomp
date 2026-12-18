// Original FM (OPL3) without a device: the HMI fmmidi3 driver model's register writes, Nuked-OPL3 rendering into the shared
// mixer, the HMP track routing and the switch between the OPL3 and the General MIDI route. The banks are synthetic: the
// game's own MELODIC.BNK and DRUM.BNK are never part of the tests.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

extern "C" {
#include "audio/hmi_opl.h"
#include "audio/sk_mixer.h"
#include "audio/sk_opl.h"
#include "midi_out.h"
#include "sk_music.h"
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

void Put16(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    b[at] = static_cast<uint8_t>(v);
    b[at + 1] = static_cast<uint8_t>(v >> 8);
}

void Put32(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    Put16(b, at, v & 0xFFFF);
    Put16(b, at + 2, v >> 16);
}

// An HMI BNK in the layout of the game's banks: name entries of 12 bytes (+2 the drum key), records of 30 bytes. Even
// instruments are FM with no feedback (connection byte 0), odd ones additive with feedback 3. The carrier's waveform is
// 2 (the rectified sine, an octave above the note) unless a test measures the pitch and asks for the plain sine.
std::vector<uint8_t> MakeBank(int count, int key_base, uint8_t carrier_wave = 2) {
    const uint32_t names = 0x1C, records = names + static_cast<uint32_t>(count) * HMI_BANK_NAME;
    std::vector<uint8_t> b(records + static_cast<size_t>(count) * HMI_BANK_RECORD, 0);
    std::memcpy(&b[2], "ADLIB-", 6);
    Put16(b, 8, static_cast<uint32_t>(count));
    Put16(b, 10, static_cast<uint32_t>(count));
    Put32(b, 12, names);
    Put32(b, 16, records);
    for (int i = 0; i < count; ++i) {
        uint8_t* n = &b[names + static_cast<size_t>(i) * HMI_BANK_NAME];
        n[0] = static_cast<uint8_t>(i);
        n[2] = static_cast<uint8_t>(key_base + i % 12);
        std::snprintf(reinterpret_cast<char*>(n + 3), 9, "INST%03d", i);
        uint8_t* r = &b[records + static_cast<size_t>(i) * HMI_BANK_RECORD];
        const uint8_t odd = static_cast<uint8_t>(i & 1);
        const uint8_t op1[13] = {1, 2, static_cast<uint8_t>(odd ? 3 : 0), 15, 4, 1, 5, 6, 7, 1, 0, 1, odd};
        const uint8_t op2[13] = {0, 1, 0, 15, 2, 1, 3, 8, 0, 0, 1, 0, 0};
        std::memcpy(r + 2, op1, 13);
        std::memcpy(r + 15, op2, 13);
        r[28] = 1;
        r[29] = carrier_wave;
    }
    return b;
}

struct Writes {
    std::vector<std::pair<uint16_t, uint8_t>> log;
    int Last(uint16_t reg) const {
        for (auto it = log.rbegin(); it != log.rend(); ++it)
            if (it->first == reg) return it->second;
        return -1;
    }
    int Count(uint16_t reg) const {
        return static_cast<int>(std::count_if(log.begin(), log.end(), [reg](const auto& w) { return w.first == reg; }));
    }
    int CountValue(uint16_t reg, uint8_t value) const {
        return static_cast<int>(
            std::count_if(log.begin(), log.end(), [reg, value](const auto& w) { return w.first == reg && w.second == value; }));
    }
};

void Capture(void* user, uint16_t reg, uint8_t value) { static_cast<Writes*>(user)->log.emplace_back(reg, value); }

void Send(hmi_opl* d, uint8_t a, uint8_t b, uint8_t c = 0) {
    const uint8_t m[3] = {a, b, c};
    hmi_opl_message(d, m, (a & 0xF0) == 0xC0 ? 2 : 3);
}

struct Banks {
    hmi_bank melodic{}, drum{};
    Banks() {
        const std::vector<uint8_t> m = MakeBank(16, 60), d = MakeBank(128, 48);
        char error[128];
        hmi_bank_load(&melodic, m.data(), m.size(), error, sizeof error);
        hmi_bank_load(&drum, d.data(), d.size(), error, sizeof error);
    }
    ~Banks() {
        hmi_bank_free(&melodic);
        hmi_bank_free(&drum);
    }
};

void TestBankValidationAndPacking() {
    const std::vector<uint8_t> good = MakeBank(16, 60);
    hmi_bank bank;
    char error[128] = {};
    Check(hmi_bank_load(&bank, good.data(), good.size(), error, sizeof error) == 1, "a well-formed bank loads");
    const uint8_t* r = hmi_bank_record(&bank, 0);
    Check(r && r[0x0B] == 0xB2 && r[0x02] == 0x47 && r[0x05] == 0xF5 && r[0x06] == 0x46 && r[0x0E] == 0x00,
          "the modulator fields are packed into register bytes as fmmidi3 packs them");
    Check(r && r[0x18] == 0x61 && r[0x0F] == 0x00 && r[0x12] == 0xF3 && r[0x13] == 0x28 && r[0x1C] == 1 && r[0x1D] == 2,
          "the carrier fields and the waveforms too");
    const uint8_t* odd = hmi_bank_record(&bank, 1);
    Check(odd && odd[0x0E] == 0x07, "feedback and connection share the C0 byte");
    const uint8_t* last = hmi_bank_record(&bank, 15);
    Check(last && last[0x02] == 1 && last[0x0B] == 1, "the driver leaves the last two records unpacked");
    Check(hmi_bank_record(&bank, 16) == nullptr, "nothing is read past the bank");
    hmi_bank_free(&bank);

    struct Bad {
        std::vector<uint8_t> bytes;
        const char* cause;
        const char* what;
    };
    std::vector<Bad> bad;
    bad.push_back({std::vector<uint8_t>(good.begin(), good.begin() + 12), "shorter", "a truncated header is refused"});
    std::vector<uint8_t> v = good;
    v[2] = 'X';
    bad.push_back({v, "signature", "a file without the ADLIB- signature is refused"});
    v = good;
    Put16(v, 8, 17);
    bad.push_back({v, "counts", "more instruments used than the bank holds are refused"});
    v = good;
    Put16(v, 8, 0);
    bad.push_back({v, "counts", "a bank with no instrument is refused"});
    v = good;
    Put32(v, 12, static_cast<uint32_t>(good.size()));
    bad.push_back({v, "name table", "a name table past the end is refused"});
    v = good;
    Put32(v, 16, static_cast<uint32_t>(good.size() - 10));
    bad.push_back({v, "records", "records past the end are refused"});
    v = std::vector<uint8_t>(good.begin(), good.end() - 1);
    bad.push_back({v, "records", "a bank cut short by one byte is refused"});
    v = good;
    v.resize(HMI_BANK_LIMIT + 1);
    bad.push_back({v, "larger", "an oversized file is refused"});
    for (const Bad& b : bad) {
        error[0] = 0;
        Check(hmi_bank_load(&bank, b.bytes.data(), b.bytes.size(), error, sizeof error) == 0 && std::strstr(error, b.cause), b.what);
        Check(bank.bytes == nullptr, "a refused bank keeps nothing");
    }
    Check(hmi_bank_load(&bank, nullptr, 0, error, sizeof error) == 0, "a missing file is refused");
}

void TestFrequencyTableAndDriverQuirks() {
    Check(hmi_opl_frequency(12) == 0x157 && hmi_opl_frequency(69) == 0x1241 && hmi_opl_frequency(114) == 0x1FCA,
          "notes 12-114 use the driver's 103 block/F-number words");
    Check(hmi_opl_frequency(115) == 0x144 && hmi_opl_frequency(126) == 0xAC, "notes past 114 read the bend steps that follow");
    Check(hmi_opl_frequency(0) == 0x14151617u && hmi_opl_frequency(10) == 0x00010102u && hmi_opl_frequency(11) == 0,
          "keys below 12 read the end of the volume table, as Stonekeep's drum keys 0-10 do");
    Check(hmi_opl_frequency(127) == 0 && hmi_opl_frequency(-1) == 0, "beyond the driver's data nothing sounds");
}

void TestDriverRegisters() {
    Banks banks;
    Writes w;
    hmi_opl d;
    hmi_opl_init(&d, &banks.melodic, &banks.drum, Capture, &w);
    Check(w.log.size() == 21 && w.log[0] == std::make_pair<uint16_t, uint8_t>(0x105, 1) &&
              w.log[1] == std::make_pair<uint16_t, uint8_t>(0x104, 0) && w.log.back() == std::make_pair<uint16_t, uint8_t>(0xBD, 0),
          "init: OPL3 mode, two-operator voices, every key off on both banks, no rhythm or deep effects");

    w.log.clear();
    Send(&d, 0x90, 60, 127);
    Check(hmi_opl_sounding(&d) == 1, "a note takes a voice");
    Check(w.CountValue(0x83, 0x0F) == 5 && w.CountValue(0x183, 0x0F) == 5, "the voice is cut five times with the fastest release");
    Check(w.Last(0x20) == 0xB2 && w.Last(0x120) == 0xB2 && w.Last(0x23) == 0x61 && w.Last(0x60) == 0xF5 && w.Last(0x63) == 0xF3 &&
              w.Last(0x80) == 0x46 && w.Last(0x83) == 0x28 && w.Last(0xE0) == 1 && w.Last(0xE3) == 2,
          "the instrument goes to both operators on both banks");
    Check(w.Last(0xC0) == 0x20 && w.Last(0x1C0) == 0x10, "bank 0 plays right only, bank 1 left only");
    Check(w.Last(0x43) == 0x00 && w.Last(0x143) == 0x00 && w.Last(0x40) == 0x40,
          "full velocity and volume keep the instrument's level, on the modulator too when the connection byte is 0");
    Check(w.Last(0xA0) == 0x57 && w.Last(0xB0) == 0x31 && w.Last(0x1A0) == 0x57 && w.Last(0x1B0) == 0x31,
          "note 60 is keyed with block 4, F-number 0x157 on both banks");
    Check(w.CountValue(0xB0, 0x11) == 1, "the key is released before it is pressed");

    w.log.clear();
    Send(&d, 0x80, 60, 0);
    Check(hmi_opl_sounding(&d) == 0 && w.Last(0xB0) == 0x11 && w.Last(0x1B0) == 0x11, "note off releases the key, the block kept");

    Send(&d, 0x90, 60, 64);
    Check(w.Last(0x43) == 0x0D && w.Last(0x143) == 0x0D, "velocity 64 attenuates through the HMI volume table");
    w.log.clear();
    Send(&d, 0xB0, 7, 0);
    Check(w.Last(0x43) == 0x3F && w.Last(0x143) == 0x3F && w.Last(0x40) == 0x7F && w.Last(0x140) == 0x7F,
          "volume 0 silences carrier and modulator of the channel's voices on both banks");
    Send(&d, 0xB0, 7, 127);
    w.log.clear();
    Send(&d, 0xB0, 10, 0);
    Check(w.Count(0x43) == 0 && w.Last(0x143) == 0x3F && w.Last(0x140) == 0x7F, "pan 0 attenuates bank 1, the left output");
    w.log.clear();
    Send(&d, 0xB0, 10, 127);
    Check(w.Count(0x143) == 0 && w.Last(0x43) == 0x3F, "pan 127 attenuates bank 0, the right output");
    Send(&d, 0xB0, 10, 64);
    Send(&d, 0xB0, 123, 0);
    Check(hmi_opl_sounding(&d) == 0, "All Notes Off releases the channel's voices");

    Send(&d, 0xB0, 64, 127);
    Send(&d, 0x90, 62, 100);
    Send(&d, 0x80, 62, 0);
    Check(hmi_opl_sounding(&d) == 1, "the sustain pedal holds a released note");
    Send(&d, 0xB0, 64, 0);
    Check(hmi_opl_sounding(&d) == 0, "lifting it releases the held note");

    w.log.clear();
    Send(&d, 0xC0, 1);
    Send(&d, 0x90, 64, 100);
    Check(w.Count(0x40) == 1, "an instrument with feedback keeps its modulator level");
    Check(w.Last(0xC0) == 0x27 && w.Last(0x1C0) == 0x17, "and its connection byte reaches C0");
    Send(&d, 0x80, 64, 0);
    Send(&d, 0xC0, 0);

    w.log.clear();
    Send(&d, 0x99, 40, 100);
    const uint32_t key = hmi_opl_frequency(48 + 40 % 12);
    Check(w.Last(0xA0) == static_cast<int>(key & 0xFF) && w.Last(0xB0) == static_cast<int>(((key >> 8) | 0x20) & 0xFF),
          "a drum plays its bank record at the key of its name entry");
    Check(w.Count(0x23) == 1 && w.Count(0x123) == 1 && w.Last(0xC0) == 0x20, "drum 40 loads record 40, an FM one");
    Send(&d, 0x89, 40, 0);
    Check(hmi_opl_sounding(&d) == 0, "and stops on note off");
    Send(&d, 0x99, 41, 100);
    Check(w.Last(0xC0) == 0x27, "drum 41 loads record 41, an additive one");
    Send(&d, 0x89, 41, 0);
}

void TestAllocationAndBend() {
    Banks banks;
    Writes w;
    hmi_opl d;
    hmi_opl_init(&d, &banks.melodic, &banks.drum, Capture, &w);
    for (uint8_t n = 50; n < 59; ++n) Send(&d, 0x90, n, 100);
    Check(hmi_opl_sounding(&d) == 9, "nine voices");
    w.log.clear();
    Send(&d, 0x91, 59, 100);
    Check(hmi_opl_sounding(&d) == 9 && w.Last(0xA0) == static_cast<int>(hmi_opl_frequency(59) & 0xFF) && w.Count(0xA1) == 0,
          "a tenth note takes the first voice of the first unbent channel");
    hmi_opl_silence(&d);
    Check(hmi_opl_sounding(&d) == 0, "silence keys every voice off");

    hmi_opl_init(&d, &banks.melodic, &banks.drum, Capture, &w);
    Send(&d, 0x90, 60, 100);
    Send(&d, 0xE0, 0x00, 0x7F);
    Check(w.Last(0xA0) == 0x80 && w.Last(0xB0) == 0x31, "bend up reaches 0x1180 within the two-semitone range");
    Send(&d, 0xE0, 0x7F, 0x00);
    Check(w.Last(0xA0) == 0x33 && w.Last(0xB0) == 0x31, "bend down crosses into the bend steps: 0x1133");
    Send(&d, 0xE0, 0x00, 0x40);
    Check(w.Last(0xA0) == 0x57, "the centre restores the note");
    Send(&d, 0x90, 71, 100);
    Check(w.Last(0xA1) == 0x44 && w.Last(0xB1) == 0x35, "on a bent channel the centre spells B in the next block, as fmmidi3 does");
    Send(&d, 0xB0, 102, 12);
    Send(&d, 0xE0, 0x00, 0x7F);
    Check(w.Last(0xA0) != 0x80, "CC 102 sets the bend range");
    Send(&d, 0xB0, 121, 0);
    Send(&d, 0xE0, 0x00, 0x7F);
    Check(w.Last(0xA0) == 0x80, "Reset Controllers restores the two-semitone range");
    Send(&d, 0x99, 36, 100);
    const size_t before = w.log.size();
    Send(&d, 0xE9, 0x00, 0x7F);
    Check(w.log.size() == before, "the percussion channel ignores pitch bend");
    const uint8_t short_message[1] = {0x90};
    hmi_opl_message(&d, short_message, 1);
    Check(w.log.size() == before, "a cut message is ignored");
}

void TestTrackRouting() {
    // A device list per track, in the order of the song's device table.
    const std::vector<std::vector<uint32_t>> devices = {
        {0xA000, 0xA00A, 0xA002, 0xA007}, {0xA002}, {}, {0xA000}, {0xA009}, {0xA001, 0xA008}, {0xA000, 0, 0xA002}, {0xA000},
        {0xA000}, {0xA000}, {0xA000}, {0xA000}, {0xA000}, {0xA000}, {0xA000}, {0xA000}, {0xA000}};
    const bool expected[] = {true, true, true, false, true, false, false, false, false,
                             false, false, false, false, false, false, false, true};
    std::vector<uint8_t> h(0x388, 0);
    std::memcpy(h.data(), "HMIMIDIP013195", 14);
    Put32(h, 0x30, static_cast<uint32_t>(devices.size()));
    Put32(h, 0x38, 120);
    for (size_t t = 0; t < devices.size(); ++t)
        for (size_t k = 0; k < devices[t].size(); ++k) Put32(h, 0x80 + t * 20 + k * 4, devices[t][k]);
    for (size_t t = 0; t < devices.size(); ++t) {
        const uint8_t body[] = {0x80, 0x90, static_cast<uint8_t>(40 + t), 100, 0x80, 0xFF, 0x2F, 0x00};
        const size_t at = h.size();
        h.resize(at + 12 + sizeof body, 0);
        Put32(h, at, static_cast<uint32_t>(t));
        Put32(h, at + 4, static_cast<uint32_t>(12 + sizeof body));
        std::memcpy(&h[at + 12], body, sizeof body);
    }
    for (size_t t = 0; t < devices.size(); ++t)
        Check(sk_music_track_plays_fm(h.data(), h.size(), static_cast<uint32_t>(t)) == (expected[t] ? 1 : 0),
              "a track goes to the FM driver as the HMI sequencer routes it");
    sk_music_song song;
    Check(sk_music_parse_hmp(h.data(), h.size(), &song) == 1 && song.count == static_cast<int>(devices.size()), "the song parses");
    int right = 0;
    for (int i = 0; i < song.count; ++i) {
        const int track = static_cast<int>((song.events[i].message >> 8) & 0x7F) - 40;
        right += track >= 0 && track < static_cast<int>(devices.size()) && (song.events[i].fm != 0) == expected[track];
    }
    Check(right == song.count, "every event carries its track's route");
    sk_music_free(&song);
    Check(sk_music_track_plays_fm(h.data(), 0x90, 3) == 1, "a table cut short routes like a track without devices");
}

std::vector<float> RenderOpl(uint32_t frames) {
    std::vector<float> out(static_cast<size_t>(frames) * 2, 0.0f);
    sk_opl_render(out.data(), frames);
    return out;
}

double Rms(const std::vector<float>& pcm, int channel, size_t from, size_t to) {
    double sum = 0;
    for (size_t f = from; f < to; ++f) sum += static_cast<double>(pcm[f * 2 + channel]) * pcm[f * 2 + channel];
    return std::sqrt(sum / static_cast<double>(to - from));
}

float Peak(const std::vector<float>& pcm) {
    float peak = 0;
    for (float v : pcm) peak = std::max(peak, std::fabs(v));
    return peak;
}

double Pitch(const std::vector<float>& pcm, size_t from, size_t to) {
    double best = 0, best_lag = 0;
    for (size_t lag = 24; lag < 960; ++lag) {
        double sum = 0;
        for (size_t f = from; f + lag < to; ++f) sum += static_cast<double>(pcm[f * 2 + 1]) * pcm[(f + lag) * 2 + 1];
        if (sum > best) {
            best = sum;
            best_lag = static_cast<double>(lag);
        }
    }
    return best_lag ? audio_rate() / best_lag : 0.0;
}

void SendTrack(uint8_t a, uint8_t b, uint8_t c, int fm) {
    const uint8_t m[3] = {a, b, c};
    sk_midi_send_track(m, (a & 0xF0) == 0xC0 ? 2 : 3, fm);
}

void TestStartNeedsValidBanks() {
    audio_init(1);
    Check(!sk_opl_banks_loaded() && !sk_opl_start() && std::strstr(sk_opl_error(), "not loaded") && !sk_opl_active(),
          "without banks the OPL3 does not start and says why");
    const std::vector<uint8_t> melodic = MakeBank(128, 60);
    std::vector<uint8_t> corrupt = melodic;
    corrupt[3] = 'X';
    Check(!sk_opl_load_banks(corrupt.data(), corrupt.size(), melodic.data(), melodic.size()) &&
              std::strstr(sk_opl_error(), "MELODIC.BNK") && !sk_opl_banks_loaded(),
          "a corrupt MELODIC.BNK is named and nothing is kept");
    Check(!sk_opl_load_banks(melodic.data(), melodic.size(), nullptr, 0) && std::strstr(sk_opl_error(), "DRUM.BNK"),
          "a missing DRUM.BNK is named");
    const std::vector<uint8_t> other = MakeBank(64, 48);
    Check(!sk_opl_load_banks(melodic.data(), melodic.size(), other.data(), other.size()) &&
              std::strstr(sk_opl_error(), "laid out unlike"),
          "a drum bank the driver would misread is refused");
}

void TestRenderingAndRoutes() {
    audio_init(1);
    audio_master(127);
    audio_stop_all();
    const std::vector<uint8_t> melodic = MakeBank(128, 60, 0), drum = MakeBank(128, 48);
    Check(sk_opl_load_banks(melodic.data(), melodic.size(), drum.data(), drum.size()) == 1 && sk_opl_banks_loaded(), "valid banks load");
    sk_midi_reset_state();
    Check(sk_opl_start() && sk_opl_active(), "the OPL3 starts in the mixer");
    Check(std::strstr(sk_opl_description(), "Nuked-OPL3") && std::strstr(sk_opl_description(), "267ec68"), "and names itself for the log");
    sk_midi_use_opl(1);
    Check(sk_midi_using_opl() == 1, "the music is routed to it");
    Check(Peak(RenderOpl(4800)) < 1e-4f, "with no note it is silent");

    SendTrack(0x90, 69, 127, 1);
    const std::vector<float> tone = RenderOpl(48000);
    Check(Rms(tone, 0, 2400, 24000) > 0.01 && Rms(tone, 1, 2400, 24000) > 0.01, "a note sounds on both outputs");
    Check(Peak(tone) < 0.95f, "without clipping");
    const double pitch = Pitch(tone, 4800, 28800);
    Check(pitch > 425.0 && pitch < 450.0, "A4 comes out at the driver's 437.7 Hz (F-number 0x241, block 4)");
    SendTrack(0x80, 69, 0, 1);
    Check(sk_opl_sounding() == 0, "note off frees the voice");
    RenderOpl(48000 * 2);
    Check(Peak(RenderOpl(4800)) < 0.002f, "and the note ends after its release");

    SendTrack(0x90, 60, 127, 0);
    Check(sk_opl_sounding() == 0, "a track for other devices does not reach the FM driver");
    SendTrack(0xB0, 10, 0, 1);
    SendTrack(0x90, 60, 127, 1);
    const std::vector<float> panned = RenderOpl(9600);
    Check(Rms(panned, 1, 2400, 9600) > 4 * Rms(panned, 0, 2400, 9600), "pan 0 leaves the right output, as fmmidi3's banks do");
    SendTrack(0xB0, 10, 64, 1);

    SendTrack(0xB0, 7, 127, 1);
    sk_midi_set_volume(0);
    const std::vector<float> faded = RenderOpl(9600);
    sk_midi_set_volume(127);
    const std::vector<float> restored = RenderOpl(9600);
    Check(Rms(faded, 1, 4800, 9600) < 0.25 * Rms(restored, 1, 4800, 9600), "the music volume reaches the FM voices");

    SendTrack(0xB0, 64, 127, 1);
    SendTrack(0x90, 62, 100, 1);
    SendTrack(0x80, 62, 0, 1);
    SendTrack(0xB0, 121, 0, 1);
    SendTrack(0x90, 64, 100, 1);
    SendTrack(0x80, 64, 0, 1);
    Check(sk_opl_sounding() == 3, "the sequencer's own controllers (here 121) never reach the driver, as in SOS");
    for (uint8_t channel = 0; channel < 16; ++channel) SendTrack(static_cast<uint8_t>(0xB0 | channel), 123, 0, 1);
    SendTrack(0xB0, 64, 0, 1);
    Check(sk_opl_sounding() == 0, "the song's stop leaves no voice held");

    std::vector<int16_t> mixed(9600 * 2);
    SendTrack(0x90, 67, 120, 1);
    audio_render(mixed.data(), 9600);
    Check(*std::max_element(mixed.begin(), mixed.end()) > 300, "the chip plays through the shared mixer");
    uint64_t frames = 0;
    int peak = 0;
    sk_opl_counters(&frames, &peak);
    Check(frames > 100000 && peak >= 3, "frames and voices are counted");

    sk_midi_use_opl(0);
    Check(sk_midi_using_opl() == 0 && sk_opl_sounding() == 0, "moving to General MIDI releases the FM notes");
    sk_opl_release();
    Check(!sk_opl_active(), "and the OPL3 no longer plays the music");
    const std::vector<float> fade = RenderOpl(audio_rate() / 4 + 64);
    const std::vector<float> after = RenderOpl(4800);
    Check(Peak(after) == 0.0f, "after a quarter-second fade it is silent");
    Check(std::fabs(fade[fade.size() - 2]) < 0.01f, "the fade ends at zero, without a click");
    Check(sk_opl_start() && sk_opl_active(), "and it starts again");
    sk_opl_stop();
    Check(!sk_opl_active(), "stopping takes it out of the mixer");
}

// The song keeps playing while the route changes: the new synthesizer gets the channel state the song had set, so the
// next note sounds exactly as if the OPL3 had played from the start. A General MIDI track's program never reaches it.
void TestSwitchReplaysTheSongState() {
    audio_init(1);
    const std::vector<uint8_t> melodic = MakeBank(128, 60), drum = MakeBank(128, 48);
    sk_opl_load_banks(melodic.data(), melodic.size(), drum.data(), drum.size());

    sk_midi_reset_state();
    sk_midi_use_opl(0);
    sk_opl_start();
    sk_midi_use_opl(1);
    SendTrack(0xC0, 1, 0, 1);
    SendTrack(0xB0, 7, 90, 1);
    SendTrack(0xB0, 10, 32, 1);
    SendTrack(0x90, 60, 127, 1);
    const std::vector<float> direct = RenderOpl(9600);
    sk_midi_use_opl(0);
    sk_opl_stop();

    sk_midi_reset_state();
    SendTrack(0xC0, 1, 0, 1);
    SendTrack(0xB0, 7, 90, 1);
    SendTrack(0xB0, 10, 32, 1);
    SendTrack(0xC0, 2, 0, 0);
    sk_opl_start();
    sk_midi_use_opl(1);
    SendTrack(0x90, 60, 127, 1);
    const std::vector<float> switched = RenderOpl(9600);
    Check(Peak(direct) > 0.01f && direct == switched, "a switch mid-song resumes with the song's program, volume and pan");
    sk_midi_use_opl(0);
    sk_opl_stop();
    sk_opl_free_banks();
    Check(!sk_opl_banks_loaded(), "the banks are released");
}

void TestGeneralMidiRouteIsUnchanged() {
    std::vector<std::vector<uint8_t>> seen;
    sk_midi_set_recorder([](const uint8_t* m, int length, void* user) {
        static_cast<std::vector<std::vector<uint8_t>>*>(user)->emplace_back(m, m + length);
    }, &seen);
    sk_midi_reset_state();
    sk_midi_use_opl(0);
    sk_midi_set_volume(64);
    SendTrack(0xB0, 7, 100, 0);
    SendTrack(0xB0, 110, 1, 1);
    SendTrack(0x90, 60, 100, 0);
    Check(seen.size() == 3 && seen[0][2] == 100 * 64 / 127 && seen[1][1] == 110 && seen[2][0] == 0x90,
          "with Original FM off every track and controller goes on, the volume scaled as before");
    seen.clear();
    sk_midi_set_volume(127);
    Check(seen.size() == 1 && seen[0][2] == 100, "a volume change resends the channels the song set");
    sk_midi_set_recorder(nullptr, nullptr);
    sk_midi_reset_state();
}

}  // namespace

int main() {
    TestBankValidationAndPacking();
    TestFrequencyTableAndDriverQuirks();
    TestDriverRegisters();
    TestAllocationAndBend();
    TestTrackRouting();
    TestStartNeedsValidBanks();
    TestRenderingAndRoutes();
    TestSwitchReplaysTheSongState();
    TestGeneralMidiRouteIsUnchanged();
    audio_stop_all();
    std::printf("opl tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
