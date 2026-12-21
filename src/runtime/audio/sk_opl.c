#include "sk_opl.h"

#include <opl3.h>
#include <stdio.h>
#include <string.h>

#include "hmi_opl.h"
#include "sk_mixer.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static SRWLOCK g_lock = SRWLOCK_INIT;
#define LOCK() AcquireSRWLockExclusive(&g_lock)
#define UNLOCK() ReleaseSRWLockExclusive(&g_lock)
#else
#include <pthread.h>
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
#define LOCK() pthread_mutex_lock(&g_lock)
#define UNLOCK() pthread_mutex_unlock(&g_lock)
#endif

#define NUKED_OPL3_REVISION "267ec68"

enum { CHUNK = 512, FADE_MS = 250 };

static struct {
    opl3_chip chip;
    hmi_opl driver;
    hmi_bank melodic, drum;
    int active;   /* the music's synthesizer: takes messages */
    int running;  /* in the mixer */
    uint32_t tail, fade; /* frames still rendered, fading out, after the music moved away */
    int voice;
    int peak_voices;
    uint64_t frames;
    char error[256];
    char description[256];
} S;

const char* sk_opl_error(void) { return S.error; }
const char* sk_opl_description(void) { return S.description; }
int sk_opl_banks_loaded(void) { return S.melodic.bytes && S.drum.bytes; }

int sk_opl_active(void) {
    LOCK();
    const int active = S.active;
    UNLOCK();
    return active;
}

static int fail(const char* what, const char* detail) {
    snprintf(S.error, sizeof S.error, "%s%s%s", what, detail && *detail ? ": " : "", detail ? detail : "");
    return 0;
}

void sk_opl_free_banks(void) {
    sk_opl_stop();
    hmi_bank_free(&S.melodic);
    hmi_bank_free(&S.drum);
}

int sk_opl_load_banks(const uint8_t* melodic, size_t melodic_size, const uint8_t* drum, size_t drum_size) {
    char cause[160];
    hmi_bank m, d;
    S.error[0] = 0;
    if (!hmi_bank_load(&m, melodic, melodic_size, cause, sizeof cause)) return fail("MELODIC.BNK is not usable", cause);
    if (!hmi_bank_load(&d, drum, drum_size, cause, sizeof cause)) {
        hmi_bank_free(&m);
        return fail("DRUM.BNK is not usable", cause);
    }
    /* The driver finds the drum names and records at the melodic bank's offsets. */
    if (d.names != m.names || d.records != m.records) {
        hmi_bank_free(&m);
        hmi_bank_free(&d);
        return fail("DRUM.BNK is laid out unlike MELODIC.BNK", NULL);
    }
    sk_opl_free_banks();
    S.melodic = m;
    S.drum = d;
    return 1;
}

static void write_register(void* user, uint16_t reg, uint8_t value) {
    (void)user;
    OPL3_WriteRegBuffered(&S.chip, reg, value);
}

static void pull(float* stereo, uint32_t frames, void* user) {
    (void)user;
    sk_opl_render(stereo, frames);
}

void sk_opl_render(float* stereo, uint32_t frames) {
    int16_t block[CHUNK * 2];
    LOCK();
    if (!S.running || (!S.active && !S.tail)) {
        UNLOCK();
        return;
    }
    for (uint32_t done = 0; done < frames;) {
        const uint32_t n = frames - done < CHUNK ? frames - done : CHUNK;
        OPL3_GenerateStream(&S.chip, block, n);
        for (uint32_t i = 0; i < n; ++i) {
            float gain = 1.0f / 32768.0f;
            if (!S.active) {
                gain *= S.tail ? (float)S.tail / (float)S.fade : 0.0f;
                if (S.tail) --S.tail;
            }
            stereo[(done + i) * 2] += block[i * 2] * gain;
            stereo[(done + i) * 2 + 1] += block[i * 2 + 1] * gain;
        }
        done += n;
    }
    S.frames += frames;
    UNLOCK();
}

int sk_opl_start(void) {
    S.error[0] = 0;
    if (sk_opl_active()) return 1;
    if (!sk_opl_banks_loaded()) return fail("the FM instrument banks are not loaded", NULL);
    const int rate = audio_rate() > 0 ? audio_rate() : 48000;
    LOCK();
    OPL3_Reset(&S.chip, (uint32_t)rate);
    hmi_opl_init(&S.driver, &S.melodic, &S.drum, write_register, NULL);
    S.tail = 0;
    S.fade = (uint32_t)rate * FADE_MS / 1000;
    const int running = S.running;
    S.running = S.active = 1;
    UNLOCK();
    if (!running) {
        const int voice = audio_play_synth(pull, NULL, 127);
        LOCK();
        S.voice = voice;
        if (!voice) S.running = S.active = 0;
        UNLOCK();
        if (!voice) return fail("the mixer has no room for the FM synthesizer", NULL);
    }
    snprintf(S.description, sizeof S.description,
             "Nuked-OPL3 1.8 (%s), Stonekeep's HMI fmmidi3 driver model, 9 voices on both OPL3 banks, MELODIC.BNK %u and "
             "DRUM.BNK %u instruments, %d Hz",
             NUKED_OPL3_REVISION, (unsigned)S.melodic.used, (unsigned)S.drum.used, rate);
    return 1;
}

void sk_opl_release(void) {
    LOCK();
    if (S.active) {
        hmi_opl_silence(&S.driver);
        S.active = 0;
        S.tail = S.fade;
    }
    UNLOCK();
}

void sk_opl_stop(void) {
    LOCK();
    const int voice = S.voice;
    S.active = S.running = 0;
    S.tail = 0;
    S.voice = 0;
    UNLOCK();
    if (voice) audio_stop(voice);
}

void sk_opl_message(const uint8_t* message, int length) {
    LOCK();
    if (S.active) {
        hmi_opl_message(&S.driver, message, length);
        const int sounding = hmi_opl_sounding(&S.driver);
        if (sounding > S.peak_voices) S.peak_voices = sounding;
    }
    UNLOCK();
}

void sk_opl_silence(void) {
    LOCK();
    if (S.active) hmi_opl_silence(&S.driver);
    UNLOCK();
}

int sk_opl_sounding(void) {
    LOCK();
    const int sounding = S.active ? hmi_opl_sounding(&S.driver) : 0;
    UNLOCK();
    return sounding;
}

void sk_opl_counters(uint64_t* frames, int* peak_voices) {
    LOCK();
    if (frames) *frames = S.frames;
    if (peak_voices) *peak_voices = S.peak_voices;
    UNLOCK();
}
