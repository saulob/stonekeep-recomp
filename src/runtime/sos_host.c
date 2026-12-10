/* HMI SOS replaced at its API edge, after themepark-recomp's sound.c (MIT): the game's
 * own SOS library keeps its sample slots and the host plays them on pcrecomp's mixer in
 * place of the HMIDRV.386 driver, and HMP songs go to a host sequencer.
 * SK.EXE links the Watcom register-call build of SOS 3: arguments in eax, edx, ebx, ecx,
 * the rest on the stack, popped by the callee. */
#include "recomp_types.h"
#include "dos32.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "audio/audio_log.h"
#include "audio/sk_mixer.h"
#include "audio/sk_speech.h"
#include "dialogue_skip.h"
#include "host_calls.h"
#include "sk_audio.h"
#include "midi_out.h"
#include "sk_audio_diag.h"
#include "sk_levels.h"
#include "sk_music.h"
#include "sos_host.h"

void sk_runtime_log(const char* message);

typedef struct {
    int voice;
    uint32_t data;
    uint32_t length;
    uint32_t queued_data;
    uint32_t queued_length;
    uint32_t played_before;
    int channels;
    int group;
    int last_frame;
    int asked_for_more;
    int waiting;
    int speech; /* a whole speech plays from the VOICES resource; the blocks the game streams only keep its state */
    uint32_t speech_total;
    int suppressed;
} slot_state;

static slot_state g_slots[SOS_SLOTS];
static uint32_t g_sample_memory;
static int g_rate = 22050;
static int g_master = 0x7FFF;
static int g_next_group = SK_GROUP_SFX;
static int g_speech_slot = -1;
static uint32_t g_ended_total; /* length of the speech whose session just ended: later starts of that stream are leftovers */

/* What the game's own speech clock (0x432550 -> 0x430EEF) and its subtitle/gesture stepper (0x430E39) saw during one speech. */
enum {
    SPEECH_PAGE_VA = 0x63864C, SPEECH_PAGES_VA = 0x4E4F50, SPEECH_PAGE_START_VA = 0x638648, SPEECH_PAGE_UNITS_VA = 0x4E4F48,
    SPEECH_CLOCK_LAG_VA = 0x4E4F44, SPEECH_PAGING_BY_KEY_VA = 0x6385E0, SPEECH_NEXT_PAGE_KEY_VA = 0x6385D4,
    SPEECH_DIGITAL_VA = 0x4E4F5C, SPEECH_DRIVER_VA = 0x6385D0, SPEECH_SAMPLE_VA = 0x638554, SOS_STOP_SAMPLE_VA = 0x4A918B,
};
static struct {
    char name[12];
    uint32_t total, last_answer, page, pages_seen;
    uint64_t queries, steps, asked, supplied_blocks;
    int active;
} g_sync;
static void sync_begin(uint32_t total);
static void sync_end(uint32_t supplied, sk_speech_outcome outcome);

/* One run of the speech loop (0x43129A): a line of dialogue, whatever plays it. */
static struct {
    int active;
    char name[12];
    const char* outcome;
    uint32_t page;
    uint64_t start_ns, start_thread, ticks, waits, wait_ns, queries, steps, page_changes, skips, page_skips;
    int64_t start_cpu_ns;
    uint64_t latency_max_ns, underruns, stalls, frames;
} g_line;
static uint64_t (*g_frame_count)(void);
static void line_end(void);

/* The loop's tick sleeps until the mixer renders again (the only time the clock can move) or input arrives; this bounds it
 * so timer interrupts and keys keep coming if the audio device stops. */
enum { SPEECH_WAIT_MS = 8 };

static uint32_t m32(uint32_t va) { return *(volatile uint32_t*)dos32_mem(va); }
static uint16_t m16(uint32_t va) { return *(volatile uint16_t*)dos32_mem(va); }
static void w32(uint32_t va, uint32_t v) { *(volatile uint32_t*)dos32_mem(va) = v; }
static void w16(uint32_t va, uint16_t v) { *(volatile uint16_t*)dos32_mem(va) = v; }

static uint32_t stack_argument(int index) { return m32(g_esp + 4 + 4u * (uint32_t)index); }

static void near_return(uint32_t result, uint32_t stack_bytes) {
    g_eax = result;
    g_esp += 4 + stack_bytes;
}

static void far_return(uint32_t result) {
    g_eax = result;
    g_esp += 8;
}

static uint32_t sample_address(uint32_t slot) { return m32(SOS_SLOT_TABLE_VA + slot * 6); }

/* The driver applies a sample's volume only when the start flags ask for it (_VOLUME);
 * speech chunks leave the field 0. */
static int volume_of(uint32_t sample, int group) {
    uint16_t flags = m16(sample + SOS_SAMPLE_FLAGS);
    int volume = (flags & SOS_VOLUME) ? (m16(sample + SOS_SAMPLE_VOLUME) & 0x7FFF) : 0x7FFF;
    return (int)((long long)volume * g_master / 0x7FFF * sk_audio_gain((sk_audio_group)group) / 0x7FFF);
}

static int pan_of(uint32_t sample, uint16_t flags) {
    return (flags & SOS_PANNING) ? m16(sample + SOS_SAMPLE_PAN) >> 9 : 64;
}

static int rate_of(uint32_t sample, uint16_t flags) {
    uint32_t pitch = m32(sample + SOS_SAMPLE_PITCH);
    if (!(flags & SOS_PITCH_SHIFT) || !pitch) return g_rate;
    return (int)((uint64_t)g_rate * pitch >> 16);
}

/* The sample callback is far cdecl (WORD driver, WORD action, WORD id): the selector the
 * far call would push sits below the arguments. */
static void notify(uint32_t sample, uint32_t action) {
    uint32_t callback = m32(sample + SOS_SAMPLE_CALLBACK);
    if (!callback) return;
    uint32_t arguments[4] = {SOS_CODE_SELECTOR, 0, action, m16(sample + SOS_SAMPLE_ID)};
    dos32_call(callback, 4, arguments);
}

static int loops_of(uint32_t sample, uint16_t flags) {
    if (!(flags & SOS_LOOPING)) return 0;
    uint16_t count = m16(sample + SOS_SAMPLE_LOOP_COUNT);
    return count == 0xFFFF ? -1 : count;
}

enum { SPEECH_POOL_BLOCKS = 32, SPEECH_BLOCK_BYTES = 0x10000 };
static uint8_t g_speech_pool[SPEECH_POOL_BLOCKS][SPEECH_BLOCK_BYTES];
static unsigned g_speech_pool_next;

/* The game refills a block's buffer once it has been continued past; speech is played from a copy. */
static const void* block_bytes(int group, uint32_t guest, uint32_t length) {
    if (group != SK_GROUP_VOICE || length > SPEECH_BLOCK_BYTES) return dos32_mem(guest);
    uint8_t* copy = g_speech_pool[g_speech_pool_next++ % SPEECH_POOL_BLOCKS];
    memcpy(copy, dos32_mem(guest), length);
    return copy;
}

static void play_block(slot_state* s, uint32_t sample, uint16_t flags) {
    s->voice = audio_play_ch(block_bytes(s->group, s->data, s->length), s->length, 8, 0, s->channels, rate_of(sample, flags),
                             volume_of(sample, s->group), pan_of(sample, flags), loops_of(sample, flags));
}

static void finish(slot_state* s, uint32_t sample, uint16_t flags) {
    w16(sample + SOS_SAMPLE_FLAGS, (uint16_t)(flags & ~SOS_ACTIVE));
    w32(sample + SOS_SAMPLE_BYTES_LEFT, 0);
    w32(sample + SOS_SAMPLE_PROCESSED, s->played_before + s->length);
    s->voice = 0;
    s->waiting = 0;
    notify(sample, SOS_CALLBACK_DONE);
}

/* The streamer (0x43129A) reads the header of the speech it opens, so [0x638638] is the resource's PCM length; its
 * first chunks sit in the ring already, run through the game's volume tables. */
enum { SPEECH_LENGTH_VA = 0x638638, SPEECH_EVEN_TABLE_VA = 0x63834C, SPEECH_ODD_TABLE_VA = 0x63844C, SPEECH_IDENT_BYTES = 16384 };

static void stop_speech(slot_state* s, sk_speech_outcome outcome) {
    if (!s->speech) return;
    s->speech = 0;
    if (g_speech_slot == (int)(s - g_slots)) g_speech_slot = -1;
    if (outcome != SK_SPEECH_COMPLETED) sync_end(s->played_before + s->length, outcome);
    sk_speech_end(outcome);
}

static float speech_gain(uint32_t sample, int group) { return (float)volume_of(sample, group) / 127.0f; }

static int start_speech(slot_state* s, uint32_t sample, uint16_t flags) {
    if (s->group != SK_GROUP_VOICE || !sk_speech_active()) return 0;
    uint32_t total = m32(SPEECH_LENGTH_VA);
    size_t known = total < SPEECH_IDENT_BYTES ? total : SPEECH_IDENT_BYTES;
    const uint8_t* even = (const uint8_t*)dos32_mem(SPEECH_EVEN_TABLE_VA);
    const uint8_t* odd = (const uint8_t*)dos32_mem(SPEECH_ODD_TABLE_VA);
    int entry = sk_speech_identify_stream(total, (const uint8_t*)dos32_mem(s->data), known, even, odd);
    if (entry < 0) {
        if (total && total == g_ended_total) {
            s->suppressed = 1;
            sk_speech_note_suppressed();
            return 1;
        }
        g_ended_total = 0;
        sk_speech_note_fallback("the resource was not identified");
        return 0;
    }
    g_ended_total = 0;
    if (g_speech_slot >= 0 && g_speech_slot != (int)(s - g_slots)) {
        slot_state* old = &g_slots[g_speech_slot];
        uint32_t old_sample = sample_address((uint32_t)g_speech_slot);
        stop_speech(old, SK_SPEECH_INTERRUPTED);
        if (old_sample) finish(old, old_sample, m16(old_sample + SOS_SAMPLE_FLAGS));
        sk_speech_note_duplicate();
    }
    if (!sk_speech_play_entry(entry, rate_of(sample, flags), speech_gain(sample, s->group), even, odd)) {
        sk_speech_note_fallback("the resource could not be played");
        if (g_line.active && !g_line.outcome) g_line.outcome = "failed";
        return 0;
    }
    s->speech = 1;
    s->speech_total = total;
    sync_begin(total);
    g_speech_slot = (int)(s - g_slots);
    return 1;
}

static void start_voice(slot_state* s, uint32_t sample, uint16_t flags) {
    s->data = m32(sample + SOS_SAMPLE_DATA);
    s->length = m32(sample + SOS_SAMPLE_LENGTH);
    s->channels = m16(sample + SOS_SAMPLE_CHANNEL) == SOS_INTERLEAVED ? 2 : 1;
    s->queued_data = 0;
    s->played_before = 0;
    s->last_frame = 0;
    s->asked_for_more = 0;
    s->waiting = 0;
    if (sk_audio_diag_active()) {
        sk_audio_diag_event("start slot %d group %d data 0x%08X length %u channels %d flags 0x%04X pitch 0x%08X rate %d volume %d pan %d loops %d",
                            (int)(s - g_slots), s->group, s->data, s->length, s->channels, flags, m32(sample + SOS_SAMPLE_PITCH),
                            rate_of(sample, flags), volume_of(sample, s->group), pan_of(sample, flags), loops_of(sample, flags));
        sk_audio_diag_hex("slot", (const uint8_t*)dos32_mem(sample), SOS_SAMPLE_SIZE);
        sk_audio_diag_block((int)(s - g_slots), SK_DIAG_BLOCK_START, s->data, (const uint8_t*)dos32_mem(s->data), s->length);
    }
    if (s->voice) audio_stop(s->voice);
    s->voice = 0;
    stop_speech(s, SK_SPEECH_INTERRUPTED);
    s->suppressed = 0;
    if (!start_speech(s, sample, flags)) play_block(s, sample, flags);
    w32(sample + SOS_SAMPLE_PROCESSED, 0);
}

/* SOS asks for the next block (_SAMPLE_PROCESSED) before the current one runs out; a
 * callback that continues the sample (sosDIGIContinueSample) replaces its data pointer. */
static void ask_for_next_block(slot_state* s, uint32_t sample) {
    s->asked_for_more = 1;
    notify(sample, SOS_CALLBACK_PROCESSED);
    uint32_t next = m32(sample + SOS_SAMPLE_DATA);
    if (next == s->data) return;
    s->queued_data = next;
    s->queued_length = m32(sample + SOS_SAMPLE_LENGTH);
    if (sk_audio_diag_active())
        sk_audio_diag_block((int)(s - g_slots), SK_DIAG_BLOCK_NEXT, next, (const uint8_t*)dos32_mem(next), s->queued_length);
    audio_queue(s->voice, block_bytes(s->group, next, s->queued_length), s->queued_length);
}

static void advance_to_queued_block(slot_state* s) {
    s->played_before += s->length;
    s->data = s->queued_data;
    s->length = s->queued_length;
    s->queued_data = 0;
    s->asked_for_more = 0;
    s->last_frame = 0;
}

/* The mixer ran past the block before the timer serviced it: the game still gets its
 * _SAMPLE_PROCESSED, and a continued sample resumes instead of ending. */
static int resume_after_underrun(slot_state* s, uint32_t sample, uint16_t flags) {
    if (!s->asked_for_more) notify(sample, SOS_CALLBACK_PROCESSED);
    uint32_t next = m32(sample + SOS_SAMPLE_DATA);
    if (next == s->data) return 0;
    s->played_before += s->length;
    s->data = next;
    s->length = m32(sample + SOS_SAMPLE_LENGTH);
    s->queued_data = 0;
    s->asked_for_more = 0;
    s->last_frame = 0;
    if (sk_audio_diag_active())
        sk_audio_diag_block((int)(s - g_slots), SK_DIAG_BLOCK_RESUME, next, (const uint8_t*)dos32_mem(next), s->length);
    play_block(s, sample, flags);
    return s->voice != 0;
}


static uint32_t speech_heard_bytes(void) {
    return sk_speech_playing() ? (uint32_t)(sk_speech_position() * 2) : 0xFFFFFFFFu;
}

static void sync_begin(uint32_t total) {
    memset(&g_sync, 0, sizeof g_sync);
    const char* name = sk_speech_entry_name(sk_speech_current());
    strncpy(g_sync.name, name, sizeof g_sync.name - 1);
    g_sync.total = total;
    g_sync.page = 0xFFFFFFFFu;
    g_sync.active = 1;
    if (g_line.active) memcpy(g_line.name, g_sync.name, sizeof g_line.name);
}

static void sync_end(uint32_t supplied, sk_speech_outcome outcome) {
    static const char* const kOutcomes[] = {"completed", "interrupted", "skipped"};
    if (!g_sync.active) return;
    g_sync.active = 0;
    host_log("speech", "dialogue clock %s (%s): %llu position queries answered from the track (last %u of %u bytes), %llu subtitle/gesture "
             "steps, %u page changes, the game was asked for %llu blocks and supplied %llu, %u of %u bytes",
             g_sync.name, kOutcomes[outcome], (unsigned long long)g_sync.queries, g_sync.last_answer, g_sync.total,
             (unsigned long long)g_sync.steps, g_sync.pages_seen, (unsigned long long)g_sync.asked,
             (unsigned long long)g_sync.supplied_blocks, supplied, g_sync.total);
}

/* The game's clock for a speech is the one SDL3_mixer's track really keeps: a block counts as heard when the track has played
 * past it, the next block is asked for just before, and the speech is over when the track is over. */
static void service_speech(slot_state* s, uint32_t sample, uint16_t flags) {
    sk_speech_set_gain(speech_gain(sample, s->group));
    int playing = sk_speech_playing();
    uint32_t heard = speech_heard_bytes();
    uint32_t lead = (uint32_t)rate_of(sample, flags) / 12 * 2;
    for (int blocks = 0; blocks < 8; ++blocks) {
        uint32_t block_end = s->played_before + s->length;
        int exhausted = heard >= block_end;
        if (!s->queued_data && !(flags & SOS_LOOPING) && ((!s->asked_for_more && heard + lead >= block_end) || exhausted)) {
            s->asked_for_more = 1;
            ++g_sync.asked;
            notify(sample, SOS_CALLBACK_PROCESSED);
            uint32_t next = m32(sample + SOS_SAMPLE_DATA);
            if (next != s->data) {
                ++g_sync.supplied_blocks;
                s->queued_data = next;
                s->queued_length = m32(sample + SOS_SAMPLE_LENGTH);
                if (sk_audio_diag_active())
                    sk_audio_diag_block((int)(s - g_slots), SK_DIAG_BLOCK_NEXT, next, (const uint8_t*)dos32_mem(next), s->queued_length);
            }
        }
        if (heard >= block_end && s->queued_data) {
            advance_to_queued_block(s);
            continue;
        }
        if (!playing && s->asked_for_more && !s->queued_data) {
            uint32_t supplied = s->played_before + s->length;
            g_ended_total = s->speech_total;
            sync_end(supplied, SK_SPEECH_COMPLETED);
            stop_speech(s, SK_SPEECH_COMPLETED);
            sk_speech_note_released(supplied >= g_ended_total);
            finish(s, sample, m16(sample + SOS_SAMPLE_FLAGS));
            return;
        }
        break;
    }
    uint32_t block_end = s->played_before + s->length;
    uint32_t processed = heard < block_end ? heard : block_end;
    w32(sample + SOS_SAMPLE_PROCESSED, processed);
    w32(sample + SOS_SAMPLE_BYTES_LEFT, block_end - processed);
}

static void service_slot(slot_state* s, uint32_t sample) {
    uint16_t flags = m16(sample + SOS_SAMPLE_FLAGS);
    if (!(flags & SOS_ACTIVE)) {
        stop_speech(s, SK_SPEECH_INTERRUPTED);
        if (s->voice) audio_stop(s->voice);
        s->voice = 0;
        s->waiting = 0;
        return;
    }
    if (s->speech && !(flags & SOS_FIRST_TIME)) {
        service_speech(s, sample, flags);
        return;
    }
    if (!s->voice || (flags & SOS_FIRST_TIME)) {
        flags = (uint16_t)(flags & ~SOS_FIRST_TIME);
        w16(sample + SOS_SAMPLE_FLAGS, flags);
        start_voice(s, sample, flags);
        if (s->speech) {
            service_speech(s, sample, flags);
            return;
        }
        if (!s->voice) {
            finish(s, sample, flags);
            return;
        }
    }
    if (s->waiting) {
        if (!audio_playing(s->voice)) {
            finish(s, sample, flags);
            return;
        }
        if (audio_queued(s->voice)) return;
        s->waiting = 0;
        s->last_frame = 0;
    }
    if (s->queued_data && !audio_queued(s->voice)) advance_to_queued_block(s);
    int frames = audio_frames(s->voice);
    if (frames < 0 && !(flags & SOS_LOOPING) && resume_after_underrun(s, sample, flags)) frames = 0;
    if (frames < 0) {
        finish(s, sample, flags);
        return;
    }
    audio_set(s->voice, volume_of(sample, s->group), pan_of(sample, flags), rate_of(sample, flags));
    if ((flags & SOS_LOOPING) && frames < s->last_frame) notify(sample, SOS_CALLBACK_LOOPING);
    s->last_frame = frames;
    uint32_t block_frames = s->length / (uint32_t)s->channels;
    uint32_t lead = (uint32_t)rate_of(sample, flags) / 12;
    if (!(flags & SOS_LOOPING) && !s->asked_for_more && (uint32_t)frames + lead >= block_frames)
        ask_for_next_block(s, sample);
    uint32_t played = s->played_before + (uint32_t)frames * (uint32_t)s->channels;
    w32(sample + SOS_SAMPLE_PROCESSED, played);
    uint32_t in_block = (uint32_t)frames * (uint32_t)s->channels;
    w32(sample + SOS_SAMPLE_BYTES_LEFT, in_block < s->length ? s->length - in_block : 0);
}

void sk_sos_digital_service(void) {
    if (!g_sample_memory) return;
    for (uint32_t slot = 0; slot < SOS_SLOTS; ++slot) {
        uint32_t sample = sample_address(slot);
        if (sample) service_slot(&g_slots[slot], sample);
    }
}

static void digital_fill(void) {
    sk_sos_digital_service();
    far_return(0);
}

/* sosDIGIInitDriver(id, far *hardware, far *init, far *handle). The fill handler the
 * game hands to the timer (init +0x1C) becomes the host mixer service. */
void sos_digi_init_driver(void (*lifted)(void)) {
    (void)lifted;
    uint32_t init = stack_argument(0);
    uint32_t handle = stack_argument(2);
    if (!g_sample_memory) {
        g_sample_memory = dos32_heap_alloc(SOS_SLOTS * SOS_SAMPLE_SIZE);
        if (!g_sample_memory) {
            near_return(1, 0x10);
            return;
        }
        memset(dos32_mem(g_sample_memory), 0, SOS_SLOTS * SOS_SAMPLE_SIZE);
    }
    for (uint32_t slot = 0; slot < SOS_SLOTS; ++slot) {
        w32(SOS_SLOT_TABLE_VA + slot * 6, g_sample_memory + slot * SOS_SAMPLE_SIZE);
        w16(SOS_SLOT_TABLE_VA + slot * 6 + 4, SOS_DATA_SELECTOR);
    }
    sk_audio_diag_hex("driver init", (const uint8_t*)dos32_mem(init), 0x40);
    uint32_t rate = m32(init + 0x10);
    if (rate >= 4000 && rate <= 48000) g_rate = (int)rate;
    w32(init + 0x1C, SOS_DIGI_FILL_VA);
    w32(init + 0x20, SOS_CODE_SELECTOR);
    w32(handle, 0);
    sk_runtime_log("hmi: digital samples play on the host mixer");
    near_return(0, 0x10);
}

/* sosDIGIUnInitDriver(handle, release, release) */
void sos_digi_uninit_driver(void (*lifted)(void)) {
    (void)lifted;
    for (uint32_t slot = 0; slot < SOS_SLOTS; ++slot) {
        stop_speech(&g_slots[slot], SK_SPEECH_INTERRUPTED);
        if (g_slots[slot].voice) audio_stop(g_slots[slot].voice);
        g_slots[slot].voice = 0;
    }
    near_return(0, 0);
}

/* sosDIGIGetDeviceCaps(handle, far *caps): an 8-bit stereo Sound Blaster 16 (E016). */
void sos_digi_caps(void (*lifted)(void)) {
    (void)lifted;
    uint32_t caps = g_ebx;
    uint8_t* p = dos32_mem(caps);
    memset(p, 0, 0x6C);
    memcpy(p, "Stonekeep host mixer", 21);
    w32(caps + 0x20, 1);
    w32(caps + 0x24, 8);
    w32(caps + 0x28, 2);
    w32(caps + 0x2C, 4000);
    w32(caps + 0x30, 44100);
    w32(caps + 0x64, 0xE016);
    near_return(0, 0);
}

/* sosDIGISetMasterVolume(handle, volume 0..0x7FFF) */
void sos_digi_master_volume(void (*lifted)(void)) {
    (void)lifted;
    g_master = (int)(g_edx & 0x7FFF);
    near_return(0, 0);
}

/* Bytes of a sample heard so far; the speech streamer starts the next chunk from it. */
void sos_digi_bytes_played(void (*lifted)(void)) {
    (void)lifted;
    uint32_t slot = g_edx;
    uint32_t sample = slot < SOS_SLOTS ? sample_address(slot) : 0;
    uint32_t played = 0;
    if (sample && (m16(sample + SOS_SAMPLE_FLAGS) & SOS_ACTIVE)) played = m32(sample + SOS_SAMPLE_PROCESSED);
    near_return(played, 0);
}

/* The game's speech clock (0x432550) reads the DMA controller's count port and subtracts what is still queued from the bytes the
 * driver credited; dos32 answers that port with 0xFF, a constant 64 KiB lead. The host knows the exact position of the track. */
void sos_digi_position(void (*lifted)(void)) {
    ++g_line.queries;
    if (g_speech_slot < 0 || !sk_speech_active()) {
        lifted();
        return;
    }
    uint32_t bytes = sk_speech_playing() ? (uint32_t)(sk_speech_position() * 2) : g_sync.total;
    if (bytes > g_sync.total) bytes = g_sync.total;
    ++g_sync.queries;
    g_sync.last_answer = bytes;
    near_return(bytes, 0);
}

/* 0x430E39 turns the speech clock into the subtitle page and the gesture record of that page; only watched here. */
void sos_speech_step(void (*lifted)(void)) {
    lifted();
    ++g_line.steps;
    if (g_line.active && m32(SPEECH_PAGE_VA) != g_line.page) {
        g_line.page = m32(SPEECH_PAGE_VA);
        ++g_line.page_changes;
    }
    if (!g_sync.active) return;
    ++g_sync.steps;
    uint32_t page = m32(SPEECH_PAGE_VA);
    if (page == g_sync.page) return;
    ++g_sync.pages_seen;
    host_log_perf("speech", "%s: subtitle page %u of %u at %lld ms of audio, the game had read %u bytes", g_sync.name, page,
                  m32(SPEECH_PAGES_VA), (long long)(sk_speech_position() * 1000 / 22050), g_sync.last_answer);
    g_sync.page = page;
}

void sk_sos_set_frame_count(uint64_t (*count)(void)) { g_frame_count = count; }

static double ms(uint64_t ns) { return (double)ns / 1e6; }

static void line_begin(void) {
    audio_diagnostics_t audio;
    audio_get_diagnostics(&audio);
    memset(&g_line, 0, sizeof g_line);
    g_line.active = 1;
    g_line.page = 0xFFFFFFFFu;
    g_line.start_ns = sk_skip_now_ns();
    g_line.start_cpu_ns = sk_skip_thread_cpu_ns();
    g_line.start_thread = sk_skip_thread_id();
    g_line.underruns = audio.underruns;
    g_line.stalls = audio.producer_stalls;
    g_line.frames = g_frame_count ? g_frame_count() : 0;
    sk_skip_dialogue_begin();
}

static void line_end(void) {
    if (!g_line.active) return;
    sk_skip_dialogue_end();
    g_line.active = 0;
    audio_diagnostics_t audio;
    audio_get_diagnostics(&audio);
    const uint64_t wall = sk_skip_now_ns() - g_line.start_ns;
    const int64_t cpu = g_line.start_thread == sk_skip_thread_id()
                            ? sk_skip_cpu_delta_ns(g_line.start_cpu_ns, sk_skip_thread_cpu_ns())
                            : -1;
    const double seconds = wall > 0 ? (double)wall / 1e9 : 1.0;
    char cpu_text[64];
    if (cpu >= 0)
        snprintf(cpu_text, sizeof cpu_text, "%.3f s (%.1f%%)", (double)cpu / 1e9, 100.0 * (double)cpu / (seconds * 1e9));
    else
        snprintf(cpu_text, sizeof cpu_text, "unavailable");
    host_log_perf("speech", "dialogue %s %s after %.3f s: Skip Dialogue %s, %llu loop ticks (%.1f/s), %llu waits for the mixer (%.3f s, %.1f%%), "
             "%llu position queries (%.1f/s), %llu subtitle/gesture steps, %llu page changes, %llu skips (%llu to the next page, slowest "
             "%.2f ms after the press), game thread CPU %s, %llu frames presented, %llu underruns, %llu producer stalls",
             g_line.name[0] ? g_line.name : "(the game's own stream)", g_line.outcome ? g_line.outcome : "completed", seconds,
             sk_skip_enabled() ? "on" : "off", (unsigned long long)g_line.ticks, (double)g_line.ticks / seconds,
             (unsigned long long)g_line.waits, (double)g_line.wait_ns / 1e9, 100.0 * (double)g_line.wait_ns / (seconds * 1e9),
             (unsigned long long)g_line.queries, (double)g_line.queries / seconds, (unsigned long long)g_line.steps,
             (unsigned long long)g_line.page_changes, (unsigned long long)g_line.skips, (unsigned long long)g_line.page_skips,
             ms(g_line.latency_max_ns), cpu_text,
             (unsigned long long)((g_frame_count ? g_frame_count() : 0) - g_line.frames),
             (unsigned long long)(audio.underruns - g_line.underruns), (unsigned long long)(audio.producer_stalls - g_line.stalls));
}

/* sosDIGIStopSample cleared the slot: what the service would do at its next run, done now so nothing more is heard. */
static void stop_skipped_speech(void) {
    if (g_speech_slot < 0) return;
    slot_state* s = &g_slots[g_speech_slot];
    const uint32_t sample = sample_address((uint32_t)g_speech_slot);
    if (sample && (m16(sample + SOS_SAMPLE_FLAGS) & SOS_ACTIVE)) return;
    g_ended_total = s->speech_total;
    stop_speech(s, SK_SPEECH_SKIPPED);
}

static uint32_t speech_bytes_now(void) { return g_sync.active && sk_speech_playing() ? (uint32_t)(sk_speech_position() * 2) : 0; }

/* 0x430F7A's own answer to Space (0x430FD0): stop the speech sample, tell the loop the line is over. */
static void end_line(sk_skip_source_t source, uint64_t latency_ns) {
    const uint32_t at = speech_bytes_now(), edx = g_edx;
    if (m32(SPEECH_DIGITAL_VA)) {
        g_eax = m32(SPEECH_DRIVER_VA);
        g_edx = m32(SPEECH_SAMPLE_VA);
        dos32_call(SOS_STOP_SAMPLE_VA, 0, NULL);
    }
    stop_skipped_speech();
    g_line.outcome = "skipped";
    host_log_perf("speech", "skip %s (%s): page %u of %u was the last, the line ends at %.3f of %.3f s, %.2f ms after the press",
                  g_line.name[0] ? g_line.name : "(the game's own stream)", sk_skip_source_name(source), m32(SPEECH_PAGE_VA) + 1,
                  m32(SPEECH_PAGES_VA), at / 44100.0, g_sync.total / 44100.0, ms(latency_ns));
    g_edx = edx;
    g_eax = 1;
}

static void skip_line(sk_skip_source_t source, uint64_t posted_ns) {
    const uint64_t latency = sk_skip_now_ns() - posted_ns;
    ++g_line.skips;
    if (latency > g_line.latency_max_ns) g_line.latency_max_ns = latency;
    const sk_skip_line_t line = {m32(SPEECH_PAGE_VA), m32(SPEECH_PAGES_VA), m32(SPEECH_PAGE_START_VA), m32(SPEECH_PAGE_UNITS_VA),
                                 (int32_t)m32(SPEECH_CLOCK_LAG_VA), speech_bytes_now(), g_sync.total,
                                 m32(SPEECH_PAGING_BY_KEY_VA) != 0, g_sync.active && sk_speech_playing()};
    uint32_t target = 0;
    const sk_skip_action_t action = sk_skip_plan(&line, &target);
    if (action == SK_SKIP_SEEK && (target == line.position_bytes || sk_speech_seek(target / 2))) {
        ++g_line.page_skips;
        host_log_perf("speech", "skip %s (%s): page %u -> %u of %u, audio %.3f -> %.3f s, %.2f ms after the press", g_line.name,
                      sk_skip_source_name(source), line.page + 1, line.page + 2, line.pages, line.position_bytes / 44100.0,
                      sk_speech_position() * 2 / 44100.0, ms(latency));
        g_eax = 0;
        return;
    }
    if (action == SK_SKIP_NEXT_PAGE) {
        w32(SPEECH_NEXT_PAGE_KEY_VA, 1);
        ++g_line.page_skips;
        host_log_perf("speech", "skip %s (%s): page %u -> %u of %u by the game's own paging key, %.2f ms after the press",
                      g_line.name[0] ? g_line.name : "(the game's own stream)", sk_skip_source_name(source), line.page + 1,
                      line.page + 2, line.pages, ms(latency));
        g_eax = 0;
        return;
    }
    end_line(source, latency);
}

static void wait_for_the_mixer(uint32_t seen) {
    const uint64_t before = sk_skip_now_ns();
    sk_speech_wait_mix(seen, SPEECH_WAIT_MS);
    dos32_idle(0.0);
    ++g_line.waits;
    g_line.wait_ns += sk_skip_now_ns() - before;
}

/* Speech follows Sound FX through the two dwords 0x43090C stores when the Options screen changes the setting. A loaded
 * save restores the setting without calling it, so the speech would keep the old level: the loop gets the live one. */
static void sync_speech_volume(void) {
    const int setting = sk_option_clamp(m16(SK_SFX_VOLUME_VA));
    const uint32_t word = (uint32_t)sk_speech_volume_word(setting);
    if (m32(SK_SPEECH_VOLUME_VA) == word && m32(SK_SPEECH_VOLUME_ALT_VA) == word) return;
    host_log_perf("audio", "speech volume follows Sound FX %d: table scale %u of 32768 (was %u)", setting, word,
                  m32(SK_SPEECH_VOLUME_VA));
    w32(SK_SPEECH_VOLUME_VA, word);
    w32(SK_SPEECH_VOLUME_ALT_VA, word);
}

/* The speech loop (0x43129A): blocking from the first chunk to the end of the line. */
void sos_speech_session(void (*lifted)(void)) {
    sync_speech_volume();
    line_begin();
    lifted();
    line_end();
}

/* 0x430F7A is the loop's tick: the clock, the subtitle page and gestures (0x430E39), then the game's keys (Space ends the
 * line, Enter pages by key). The loop calls it back to back; on DOS a pass took long enough, here it spins millions of times
 * a second, so between ticks the thread sleeps until the mixer moves the clock on. */
void sos_speech_tick(void (*lifted)(void)) {
    const uint32_t seen = sk_speech_mix_count();
    lifted();
    ++g_line.ticks;
    if (g_eax) {
        stop_skipped_speech();
        g_line.outcome = "skipped";
        host_log_perf("speech", "skip %s: the game's own Space ended the line", g_line.name[0] ? g_line.name : "(the game's own stream)");
        return;
    }
    uint64_t posted = 0;
    const sk_skip_source_t source = sk_skip_take(&posted);
    if (source != SK_SKIP_NONE) {
        skip_line(source, posted);
        return;
    }
    if (sk_speech_active()) wait_for_the_mixer(seen);
}

static int is_speech_caller(uint32_t function) {
    return function >= 0x431266u && function < 0x4317B5u;
}

/* sosDIGIStartSample(handle, far *start) stays the game's own; this only notes whose sample
 * it is, so speech follows the voice volume. */
void sos_digi_start(void (*lifted)(void)) {
    g_next_group = is_speech_caller(g_cur_func) ? SK_GROUP_VOICE : SK_GROUP_SFX;
    if (sk_audio_diag_active()) {
        sk_audio_diag_event("sosDIGIStartSample from 0x%08X group %d", g_cur_func, g_next_group);
        sk_audio_diag_hex("start struct", (const uint8_t*)dos32_mem(g_ebx), 0x60);
    }
    lifted();
    if (g_eax < SOS_SLOTS) {
        g_slots[g_eax].group = g_next_group;
        stop_speech(&g_slots[g_eax], SK_SPEECH_INTERRUPTED);
        if (g_slots[g_eax].voice) audio_stop(g_slots[g_eax].voice);
        g_slots[g_eax].voice = 0;
    }
}

static uint32_t hmp_size(uint32_t data) {
    uint32_t declared = m32(data + 0x20);
    return declared >= 0x308 && declared < 0x400000 ? declared + 0x20 : 0x400000;
}

enum { MUSIC_SONGS = 16, MUSIC_RAMP_STEP = 8 };
static int g_song_volume[MUSIC_SONGS];  /* what the game gave each song: 0..127 */
static int g_song_applied[MUSIC_SONGS]; /* the Music setting at that moment */
static int g_song_current = -1;
static int g_music_level = SK_MIDI_FULL;
static int g_music_setting = -1;
static atomic_flag g_music_lock = ATOMIC_FLAG_INIT;

static int song_index(int handle) { return handle >= 0 && handle < MUSIC_SONGS ? handle : -1; }

/* The song's volume: the game's own Music setting and fades, which its sequencer applied to the notes and this host's
 * does not. The level is sent as the channels' volume (CC7 scale), at once for a song that starts and in steps while it plays. */
static void sync_music_volume(int jump) {
    while (atomic_flag_test_and_set(&g_music_lock)) {}
    const int setting = sk_option_clamp(m16(SK_MUSIC_VOLUME_VA));
    const int song = song_index(g_song_current);
    const int volume = song >= 0 ? g_song_volume[song] : SK_MIDI_FULL;
    const int applied = song >= 0 ? g_song_applied[song] : SK_OPTION_MAX;
    const int target = sk_music_target(volume, applied, setting);
    const int level = jump ? target : sk_music_ramp(g_music_level, target, MUSIC_RAMP_STEP);
    if (setting != g_music_setting) {
        host_log_perf("audio", "Music volume %d -> %d: level %d of 127 (the game set %d at setting %d), output gain %d%%",
                      g_music_setting, setting, target, volume, applied, sk_audio_gain(SK_GROUP_MUSIC) * 100 / SK_MIDI_FULL);
        g_music_setting = setting;
    }
    if (level != g_music_level || jump) {
        g_music_level = level;
        sk_midi_set_volume(level * sk_audio_gain(SK_GROUP_MUSIC) / SK_MIDI_FULL);
    }
    atomic_flag_clear(&g_music_lock);
}

static void log_sound_fx_change(void) {
    static int logged = -1;
    const int setting = sk_option_clamp(m16(SK_SFX_VOLUME_VA));
    if (setting == logged) return;
    host_log_perf("audio", "Sound FX volume %d -> %d: effects %d%% of the game's volume (0x470715), speech table scale %d of "
                  "32768, output gain effects %d%% voices %d%%",
                  logged, setting, sk_effect_percent(setting), sk_speech_volume_word(setting),
                  sk_audio_gain(SK_GROUP_SFX) * 100 / SK_MIDI_FULL, sk_audio_gain(SK_GROUP_VOICE) * 100 / SK_MIDI_FULL);
    logged = setting;
}

void sk_sos_audio_tick(void) {
    sync_music_volume(0);
    log_sound_fx_change();
}

/* sosMIDISetSongVolume(handle, volume): the game's volume and fades land here (0x46FAC8, 0x46FAA3, the fade service). */
void sos_midi_set_song_volume(void (*lifted)(void)) {
    const int song = song_index((int)g_eax);
    const int volume = (int)(g_edx & 0xFF);
    lifted();
    if (song < 0) return;
    g_song_volume[song] = volume > SK_MIDI_FULL ? SK_MIDI_FULL : volume;
    g_song_applied[song] = sk_option_clamp(m16(SK_MUSIC_VOLUME_VA));
}

/* sosMIDIInitSong(far *song, far *trackMap, far *handle); the song's HMP is the far pointer
 * at song +0. */
void sos_midi_init_song(void (*lifted)(void)) {
    (void)lifted;
    uint32_t data = m32(g_eax);
    uint32_t handle_out = stack_argument(0);
    int handle = sk_music_load(dos32_mem(data), hmp_size(data));
    if (handle < 0) {
        near_return(1, 8);
        return;
    }
    w32(handle_out, (uint32_t)handle);
    if (song_index(handle) >= 0) {
        g_song_volume[handle] = SK_MIDI_FULL;
        g_song_applied[handle] = SK_OPTION_MAX;
    }
    near_return(0, 8);
}

void sos_midi_start_song(void (*lifted)(void)) {
    (void)lifted;
    g_song_current = (int)g_eax;
    sync_music_volume(1);
    sk_music_start((int)g_eax);
    near_return(0, 0);
}

void sos_midi_stop_song(void (*lifted)(void)) {
    (void)lifted;
    sk_music_stop((int)g_eax);
    near_return(0, 0);
}

void sos_midi_uninit_song(void (*lifted)(void)) {
    (void)lifted;
    sk_music_unload((int)g_eax);
    near_return(0, 0);
}

void sos_midi_song_done(void (*lifted)(void)) {
    (void)lifted;
    near_return(sk_music_playing((int)g_eax) ? 0 : 1, 0);
}

void sk_sos_register_host_calls(void) {
    sk_host_call_register(SOS_DIGI_FILL_VA, digital_fill);
}

void sk_sos_shutdown(void) {
    sk_music_stop_all();
    if (g_line.active && !g_line.outcome) g_line.outcome = "interrupted";
    line_end();
    for (uint32_t slot = 0; slot < SOS_SLOTS; ++slot) {
        stop_speech(&g_slots[slot], SK_SPEECH_INTERRUPTED);
        if (g_slots[slot].voice) audio_stop(g_slots[slot].voice);
        g_slots[slot].voice = 0;
    }
}
