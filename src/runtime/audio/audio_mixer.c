#include "audio_mixer.h"
#include "audio_limiter.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define WRITE_LEAD_MS 10

/* Voices are resampled with a Lanczos-windowed sinc: linear interpolation leaves the source's spectrum repeated above its
 * Nyquist frequency, which an 8-bit 22 kHz recording played at 48 kHz makes plainly audible. */
enum { SINC_LOBES = 24, SINC_TAPS = 2 * SINC_LOBES, SINC_PHASES = 512 };
static float g_kernel[SINC_PHASES + 1][SINC_TAPS];
static int g_kernel_ready;

static void build_kernel(void) {
    const double pi = 3.14159265358979323846;
    for (int phase = 0; phase <= SINC_PHASES; phase++) {
        const double fraction = (double)phase / SINC_PHASES;
        double sum = 0;
        for (int tap = 0; tap < SINC_TAPS; tap++) {
            const double x = (double)(tap - (SINC_LOBES - 1)) - fraction;
            const double window = fabs(x) >= SINC_LOBES ? 0.0 : x == 0.0 ? 1.0 : sin(pi * x / SINC_LOBES) / (pi * x / SINC_LOBES);
            g_kernel[phase][tap] = (float)((x == 0.0 ? 1.0 : sin(pi * x) / (pi * x)) * window);
            sum += g_kernel[phase][tap];
        }
        for (int tap = 0; tap < SINC_TAPS; tap++) g_kernel[phase][tap] = (float)(g_kernel[phase][tap] / sum);
    }
    g_kernel_ready = 1;
}

typedef struct {
    uint8_t* bytes;
    uint32_t size;
    int refs;
    void (*release)(void* context);
    void* context;
} audio_block_t;

struct audio_voice {
    audio_mixer_t* mixer;
    audio_voice_t* next;
    audio_format_t format;
    audio_block_t* block;
    audio_block_t* next_queued; /* the voice goes on with it when the block ends */
    double position;            /* in frames */
    uint32_t frequency;
    int playing, loops;         /* loops: repeats left after the current pass, -1 for ever */
    int finished;
    float history[SINC_TAPS][2]; /* the frames before the current block: what a windowed filter looks back at across a chain */
    int history_frames;
    float gain, spatial_left, spatial_right;
};

struct audio_generator {
    audio_mixer_t* mixer;
    audio_generator_t* next;
    audio_generator_fn fn;
    void* user;
    float gain;
};

struct audio_stream {
    audio_mixer_t* mixer;
    audio_stream_t* next;
    audio_format_t format;
    uint8_t* ring;
    uint32_t capacity, head, queued; /* bytes; head and queued are multiples of the block */
    double fraction;                 /* position between the head frame and the next, in frames */
    uint64_t played;
    float gain;
    int paused;
};

struct audio_mixer {
    uint32_t rate;
    audio_lock_ops_t ops;
    float master;
    audio_voice_t* voices;
    audio_stream_t* streams;
    audio_generator_t* generators;
    unsigned count, stream_count;
    audio_mixer_stats_t stats;
    audio_limiter_t limiter;
    float* limit_scratch;
    uint32_t limit_capacity;
};

static void lock(audio_mixer_t* m) {
    if (m->ops.lock) m->ops.lock(m->ops.context);
}

static void unlock(audio_mixer_t* m) {
    if (m->ops.unlock) m->ops.unlock(m->ops.context);
}

int audio_format_valid(const audio_format_t* f) {
    return f && f->rate >= 1 && (f->channels == 1 || f->channels == 2) && (f->bits == 8 || f->bits == 16);
}

uint32_t audio_format_block(const audio_format_t* f) { return (uint32_t)f->channels * (f->bits / 8u); }

audio_mixer_t* audio_mixer_create(uint32_t output_rate, const audio_lock_ops_t* ops) {
    audio_mixer_t* m;
    if (!output_rate) return NULL;
    m = (audio_mixer_t*)calloc(1, sizeof *m);
    if (!m) return NULL;
    m->rate = output_rate;
    m->master = 1.0f;
    audio_limiter_init(&m->limiter);
    if (ops) m->ops = *ops;
    return m;
}

static void block_release(audio_block_t* b) {
    if (--b->refs > 0) return;
    if (b->release) b->release(b->context);
    else free(b->bytes);
    free(b);
}

void audio_mixer_destroy(audio_mixer_t* m) {
    audio_voice_t* v;
    if (!m) return;
    for (v = m->voices; v;) {
        audio_voice_t* next = v->next;
        if (v->next_queued) block_release(v->next_queued);
        block_release(v->block);
        free(v);
        v = next;
    }
    while (m->generators) {
        audio_generator_t* next = m->generators->next;
        free(m->generators);
        m->generators = next;
    }
    while (m->streams) {
        audio_stream_t* next = m->streams->next;
        free(m->streams->ring);
        free(m->streams);
        m->streams = next;
    }
    free(m);
}

uint32_t audio_mixer_rate(const audio_mixer_t* m) { return m->rate; }

void audio_mixer_set_rate(audio_mixer_t* m, uint32_t rate) {
    if (!rate) return;
    lock(m);
    m->rate = rate;
    unlock(m);
}

void audio_mixer_set_master_gain(audio_mixer_t* m, float gain) {
    lock(m);
    m->master = gain < 0.0f ? 0.0f : gain;
    unlock(m);
}

unsigned audio_mixer_voice_count(const audio_mixer_t* m) { return m->count; }
unsigned audio_mixer_stream_count(const audio_mixer_t* m) { return m->stream_count; }

static audio_voice_t* voice_new(audio_mixer_t* m, const audio_format_t* f, audio_block_t* block) {
    audio_voice_t* v = (audio_voice_t*)calloc(1, sizeof *v);
    if (!v) return NULL;
    v->mixer = m;
    v->format = *f;
    v->block = block;
    v->gain = v->spatial_left = v->spatial_right = 1.0f;
    lock(m);
    v->next = m->voices;
    m->voices = v;
    m->count++;
    unlock(m);
    return v;
}

static audio_voice_t* voice_make(audio_mixer_t* m, const audio_format_t* f, uint32_t bytes, const audio_memory_t* memory,
                                 int silence) {
    audio_block_t* block;
    audio_voice_t* v;
    uint32_t align;
    if (!m || !audio_format_valid(f)) return NULL;
    align = audio_format_block(f);
    if (!bytes || bytes % align) return NULL;
    if (memory && !memory->bytes) return NULL;
    block = (audio_block_t*)calloc(1, sizeof *block);
    if (!block) return NULL;
    if (memory) {
        block->bytes = memory->bytes;
    } else {
        block->bytes = (uint8_t*)malloc(bytes);
        if (!block->bytes) {
            free(block);
            return NULL;
        }
    }
    if (silence) memset(block->bytes, f->bits == 8 ? 0x80 : 0, bytes);
    block->size = bytes;
    block->refs = 1;
    v = voice_new(m, f, block);
    if (!v) {
        if (!memory) block_release(block);
        else free(block);
        return NULL;
    }
    if (memory) {
        block->release = memory->release;
        block->context = memory->context;
    }
    return v;
}

audio_voice_t* audio_voice_create_in(audio_mixer_t* m, const audio_format_t* f, uint32_t bytes,
                                     const audio_memory_t* memory) {
    return voice_make(m, f, bytes, memory, 1);
}

audio_voice_t* audio_voice_attach(audio_mixer_t* m, const audio_format_t* f, uint32_t bytes, const audio_memory_t* memory) {
    return memory ? voice_make(m, f, bytes, memory, 0) : NULL;
}

void audio_voice_pause(audio_voice_t* v, int paused) {
    lock(v->mixer);
    if (!v->finished) v->playing = !paused;
    unlock(v->mixer);
}

audio_voice_t* audio_voice_create(audio_mixer_t* m, const audio_format_t* f, uint32_t bytes) {
    return audio_voice_create_in(m, f, bytes, NULL);
}

audio_voice_t* audio_voice_duplicate(audio_mixer_t* m, const audio_voice_t* source) {
    audio_voice_t* v;
    if (!m || !source) return NULL;
    lock(m);
    source->block->refs++;
    unlock(m);
    v = voice_new(m, &source->format, source->block);
    if (!v) block_release(source->block);
    else {
        v->frequency = source->frequency;
        v->gain = source->gain;
    }
    return v;
}

void audio_voice_destroy(audio_voice_t* voice) {
    audio_mixer_t* m;
    audio_voice_t** at;
    if (!voice) return;
    m = voice->mixer;
    lock(m);
    for (at = &m->voices; *at && *at != voice; at = &(*at)->next) {
    }
    if (*at) {
        *at = voice->next;
        m->count--;
    }
    unlock(m);
    if (voice->next_queued) block_release(voice->next_queued);
    block_release(voice->block);
    free(voice);
}

uint8_t* audio_voice_data(audio_voice_t* v) { return v->block->bytes; }
uint32_t audio_voice_size(const audio_voice_t* v) { return v->block->size; }
audio_format_t audio_voice_format(const audio_voice_t* v) { return v->format; }

void audio_voice_play(audio_voice_t* v, int looping) { audio_voice_play_loops(v, looping ? -1 : 0); }

void audio_voice_play_loops(audio_voice_t* v, int loops) {
    lock(v->mixer);
    v->playing = 1;
    v->finished = 0;
    v->loops = loops < 0 ? -1 : loops;
    unlock(v->mixer);
}

void audio_voice_set_loops(audio_voice_t* v, int loops) {
    lock(v->mixer);
    v->loops = loops < 0 ? -1 : loops;
    unlock(v->mixer);
}

int audio_voice_finished(audio_voice_t* v) {
    int finished;
    lock(v->mixer);
    finished = v->finished;
    unlock(v->mixer);
    return finished;
}

int audio_voice_queue(audio_voice_t* v, const audio_memory_t* memory, uint32_t bytes) {
    audio_block_t* block;
    uint32_t align = audio_format_block(&v->format);
    int queued = 0;
    if (!memory || !memory->bytes || !bytes || bytes % align) return 0;
    block = (audio_block_t*)calloc(1, sizeof *block);
    if (!block) return 0;
    block->bytes = memory->bytes;
    block->size = bytes;
    block->refs = 1;
    block->release = memory->release;
    block->context = memory->context;
    lock(v->mixer);
    if (!v->next_queued && !v->finished) {
        v->next_queued = block;
        queued = 1;
    }
    unlock(v->mixer);
    if (!queued) free(block);
    return queued;
}

int audio_voice_queued(audio_voice_t* v) {
    int queued;
    lock(v->mixer);
    queued = v->next_queued != NULL;
    unlock(v->mixer);
    return queued;
}

void audio_voice_stop(audio_voice_t* v) {
    lock(v->mixer);
    v->playing = 0;
    unlock(v->mixer);
}

unsigned audio_voice_status(audio_voice_t* v) {
    unsigned s;
    lock(v->mixer);
    s = v->playing ? (AUDIO_STATUS_PLAYING | (v->loops ? AUDIO_STATUS_LOOPING : 0u)) : 0u;
    unlock(v->mixer);
    return s;
}

static uint32_t effective_rate(const audio_voice_t* v) { return v->frequency ? v->frequency : v->format.rate; }

void audio_voice_positions(audio_voice_t* v, uint32_t* play, uint32_t* write) {
    uint32_t block = audio_format_block(&v->format), p, w;
    lock(v->mixer);
    p = (uint32_t)v->position * block;
    w = p;
    if (v->playing) {
        uint32_t lead = (uint32_t)((uint64_t)effective_rate(v) * WRITE_LEAD_MS / 1000u) * block;
        w = (p + lead) % v->block->size;
    }
    unlock(v->mixer);
    if (play) *play = p;
    if (write) *write = w;
}

int audio_voice_set_position(audio_voice_t* v, uint32_t byte_offset) {
    uint32_t block = audio_format_block(&v->format);
    if (byte_offset >= v->block->size) return 0;
    lock(v->mixer);
    v->position = byte_offset / block;
    unlock(v->mixer);
    return 1;
}

void audio_voice_set_gain(audio_voice_t* v, float gain) {
    lock(v->mixer);
    v->gain = gain;
    unlock(v->mixer);
}

void audio_voice_set_frequency(audio_voice_t* v, uint32_t hz) {
    lock(v->mixer);
    v->frequency = hz;
    unlock(v->mixer);
}

uint32_t audio_voice_frequency(audio_voice_t* v) { return effective_rate(v); }

void audio_voice_set_spatial(audio_voice_t* v, float left, float right) {
    lock(v->mixer);
    v->spatial_left = left;
    v->spatial_right = right;
    unlock(v->mixer);
}

int audio_voice_lock(audio_voice_t* v, uint32_t offset, uint32_t bytes, uint8_t** p1, uint32_t* n1, uint8_t** p2,
                     uint32_t* n2) {
    uint32_t size = v->block->size, first;
    if (offset >= size || bytes > size) return 0;
    first = bytes <= size - offset ? bytes : size - offset;
    *p1 = v->block->bytes + offset;
    *n1 = first;
    *p2 = first < bytes ? v->block->bytes : NULL;
    *n2 = bytes - first;
    return 1;
}

static float block_sample(const audio_block_t* block, const audio_format_t* format, uint32_t frame, int channel) {
    const uint8_t* b = block->bytes;
    uint32_t index = frame * format->channels + (format->channels == 2 ? (uint32_t)channel : 0u);
    if (format->bits == 8) return ((float)b[index] - 128.0f) * (1.0f / 128.0f);
    return (float)(int16_t)(b[index * 2] | (b[index * 2 + 1] << 8)) * (1.0f / 32768.0f);
}

/* The sample `index` frames from the start of the voice's current block, however far outside it. */
static float voice_sample(const audio_voice_t* v, int64_t index, uint32_t total, int channel) {
    if (index < 0) {
        const int back = (int)-index;
        if (back <= v->history_frames) return v->history[v->history_frames - back][channel];
        return block_sample(v->block, &v->format, v->loops && total >= (uint32_t)back ? total - (uint32_t)back : 0, channel);
    }
    if (index < (int64_t)total) return block_sample(v->block, &v->format, (uint32_t)index, channel);
    if (v->next_queued) {
        const uint32_t next_total = v->next_queued->size / audio_format_block(&v->format);
        const uint32_t at = (uint32_t)(index - total);
        return block_sample(v->next_queued, &v->format, at < next_total ? at : next_total - 1, channel);
    }
    if (v->loops) return block_sample(v->block, &v->format, (uint32_t)((index - total) % total), channel);
    return block_sample(v->block, &v->format, total - 1, channel);
}

static void keep_history(audio_voice_t* v, uint32_t total) {
    const int frames = total < (uint32_t)SINC_TAPS ? (int)total : SINC_TAPS;
    for (int i = 0; i < frames; i++)
        for (int c = 0; c < 2; c++) v->history[i][c] = block_sample(v->block, &v->format, total - (uint32_t)frames + (uint32_t)i, c);
    v->history_frames = frames;
}

static void mix_voice(audio_voice_t* v, float master, uint32_t out_rate, float* out, uint32_t frames) {
    uint32_t total = v->block->size / audio_format_block(&v->format);
    const double step = (double)effective_rate(v) / out_rate;
    const float gl = master * v->gain * v->spatial_left;
    const float gr = master * v->gain * v->spatial_right;
    double pos = v->position;
    if (!g_kernel_ready) build_kernel();
    for (uint32_t n = 0; n < frames; n++) {
        const int64_t i = (int64_t)pos;
        const double frac = pos - (double)i;
        float l, r;
        if (step > 1.0 || frac == 0.0) {
            l = voice_sample(v, i, total, 0);
            r = voice_sample(v, i, total, 1);
            if (frac > 0.0) {
                l += (voice_sample(v, i + 1, total, 0) - l) * (float)frac;
                r += (voice_sample(v, i + 1, total, 1) - r) * (float)frac;
            }
        } else {
            const float* kernel = g_kernel[(int)(frac * SINC_PHASES + 0.5)];
            l = r = 0.0f;
            for (int tap = 0; tap < SINC_TAPS; tap++) {
                const int64_t at = i + tap - (SINC_LOBES - 1);
                l += kernel[tap] * voice_sample(v, at, total, 0);
                r += kernel[tap] * voice_sample(v, at, total, 1);
            }
        }
        out[2 * n] += l * gl;
        out[2 * n + 1] += r * gr;
        pos += step;
        if (pos >= total) {
            if (v->next_queued) {
                pos -= total;
                keep_history(v, total);
                block_release(v->block);
                v->block = v->next_queued;
                v->next_queued = NULL;
                total = v->block->size / audio_format_block(&v->format);
                if (pos >= total) pos = 0.0;
            } else if (v->loops) {
                if (v->loops > 0) v->loops--;
                while (pos >= total) pos -= total;
            } else {
                v->playing = 0;
                v->finished = 1;
                pos = 0.0;
                break;
            }
        }
    }
    v->position = pos;
}

/* ---- streams ---------------------------------------------------------------------------------------------------- */

audio_stream_t* audio_stream_open(audio_mixer_t* m, const audio_format_t* f, uint32_t capacity_ms) {
    audio_stream_t* s;
    uint32_t block, frames;
    if (!m || !audio_format_valid(f) || !capacity_ms) return NULL;
    block = audio_format_block(f);
    frames = (uint32_t)((uint64_t)f->rate * capacity_ms / 1000u);
    if (!frames) frames = 1;
    s = (audio_stream_t*)calloc(1, sizeof *s);
    if (!s) return NULL;
    s->ring = (uint8_t*)malloc((size_t)frames * block);
    if (!s->ring) {
        free(s);
        return NULL;
    }
    s->mixer = m;
    s->format = *f;
    s->capacity = frames * block;
    s->gain = 1.0f;
    s->paused = 1;
    lock(m);
    s->next = m->streams;
    m->streams = s;
    m->stream_count++;
    unlock(m);
    return s;
}

uint32_t audio_stream_push(audio_stream_t* s, const void* pcm, uint32_t bytes) {
    const uint8_t* src = (const uint8_t*)pcm;
    uint32_t block, room, take, tail, at;
    if (!s || !pcm) return 0;
    block = audio_format_block(&s->format);
    lock(s->mixer);
    room = s->capacity - s->queued;
    take = bytes < room ? bytes : room;
    take -= take % block;
    at = (s->head + s->queued) % s->capacity;
    tail = s->capacity - at;
    if (take <= tail) {
        memcpy(s->ring + at, src, take);
    } else {
        memcpy(s->ring + at, src, tail);
        memcpy(s->ring, src + tail, take - tail);
    }
    s->queued += take;
    unlock(s->mixer);
    return take;
}

uint32_t audio_stream_queued(audio_stream_t* s) {
    uint32_t queued;
    lock(s->mixer);
    queued = s->queued;
    unlock(s->mixer);
    return queued;
}

uint64_t audio_stream_played_frames(audio_stream_t* s) {
    uint64_t played;
    lock(s->mixer);
    played = s->played;
    unlock(s->mixer);
    return played;
}

void audio_stream_set_gain(audio_stream_t* s, float gain) {
    lock(s->mixer);
    s->gain = gain < 0.0f ? 0.0f : gain;
    unlock(s->mixer);
}

void audio_stream_pause(audio_stream_t* s, int paused) {
    lock(s->mixer);
    s->paused = paused != 0;
    unlock(s->mixer);
}

int audio_stream_paused(audio_stream_t* s) {
    int paused;
    lock(s->mixer);
    paused = s->paused;
    unlock(s->mixer);
    return paused;
}

void audio_stream_flush(audio_stream_t* s) {
    lock(s->mixer);
    s->head = 0;
    s->queued = 0;
    s->fraction = 0.0;
    unlock(s->mixer);
}

void audio_stream_close(audio_stream_t* s) {
    audio_mixer_t* m;
    audio_stream_t** at;
    if (!s) return;
    m = s->mixer;
    lock(m);
    for (at = &m->streams; *at && *at != s; at = &(*at)->next) {
    }
    if (*at) {
        *at = s->next;
        m->stream_count--;
    }
    unlock(m);
    free(s->ring);
    free(s);
}

static float ring_sample(const audio_stream_t* s, uint32_t byte_offset, int channel) {
    const uint32_t width = s->format.bits / 8u;
    uint32_t at = (s->head + byte_offset + (s->format.channels == 2 ? (uint32_t)channel * width : 0u)) % s->capacity;
    if (s->format.bits == 8) return ((float)s->ring[at] - 128.0f) * (1.0f / 128.0f);
    return (float)(int16_t)(s->ring[at] | (s->ring[(at + 1) % s->capacity] << 8)) * (1.0f / 32768.0f);
}

static void mix_stream(audio_stream_t* s, float master, uint32_t out_rate, float* out, uint32_t frames) {
    const uint32_t block = audio_format_block(&s->format);
    const double step = (double)s->format.rate / out_rate;
    const float g = master * s->gain;
    for (uint32_t n = 0; n < frames && s->queued >= block; n++) {
        float l = ring_sample(s, 0, 0), r = ring_sample(s, 0, 1);
        if (s->fraction > 0.0 && s->queued >= 2 * block) {
            l += (ring_sample(s, block, 0) - l) * (float)s->fraction;
            r += (ring_sample(s, block, 1) - r) * (float)s->fraction;
        }
        out[2 * n] += l * g;
        out[2 * n + 1] += r * g;
        s->fraction += step;
        while (s->fraction >= 1.0 && s->queued >= block) {
            s->fraction -= 1.0;
            s->head = (s->head + block) % s->capacity;
            s->queued -= block;
            s->played++;
        }
        if (s->queued < block) s->fraction = 0.0;
    }
}

audio_generator_t* audio_generator_add(audio_mixer_t* m, audio_generator_fn fn, void* user, float gain) {
    audio_generator_t* g;
    if (!m || !fn) return NULL;
    g = (audio_generator_t*)calloc(1, sizeof *g);
    if (!g) return NULL;
    g->mixer = m;
    g->fn = fn;
    g->user = user;
    g->gain = gain < 0.0f ? 0.0f : gain;
    lock(m);
    g->next = m->generators;
    m->generators = g;
    unlock(m);
    return g;
}

void audio_generator_set_gain(audio_generator_t* g, float gain) {
    lock(g->mixer);
    g->gain = gain < 0.0f ? 0.0f : gain;
    unlock(g->mixer);
}

void audio_generator_remove(audio_generator_t* g) {
    audio_mixer_t* m;
    audio_generator_t** at;
    if (!g) return;
    m = g->mixer;
    lock(m);
    for (at = &m->generators; *at && *at != g; at = &(*at)->next) {
    }
    if (*at) *at = g->next;
    unlock(m);
    free(g);
}

audio_mixer_stats_t audio_mixer_stats(audio_mixer_t* m) {
    audio_mixer_stats_t stats;
    lock(m);
    stats = m->stats;
    unlock(m);
    return stats;
}

enum { GENERATOR_CHUNK = 1024 };

static void mix_generator(audio_generator_t* g, float master, float* out, uint32_t frames) {
    float chunk[GENERATOR_CHUNK * 2];
    for (uint32_t done = 0; done < frames;) {
        uint32_t n = frames - done < GENERATOR_CHUNK ? frames - done : GENERATOR_CHUNK;
        memset(chunk, 0, (size_t)n * 2 * sizeof *chunk);
        g->fn(chunk, n, g->user);
        for (uint32_t i = 0; i < n * 2; i++) out[done * 2 + i] += chunk[i] * g->gain * master;
        done += n;
    }
}

void audio_mixer_mix(audio_mixer_t* m, float* out, uint32_t frames) {
    audio_voice_t* v;
    audio_stream_t* s;
    audio_generator_t* g;
    memset(out, 0, (size_t)frames * 2 * sizeof *out);
    lock(m);
    for (v = m->voices; v; v = v->next)
        if (v->playing) mix_voice(v, m->master, m->rate, out, frames);
    for (s = m->streams; s; s = s->next)
        if (!s->paused) mix_stream(s, m->master, m->rate, out, frames);
    for (g = m->generators; g; g = g->next) mix_generator(g, m->master, out, frames);
    if (frames > m->limit_capacity) {
        float* grown = (float*)realloc(m->limit_scratch, (size_t)frames * sizeof *grown);
        if (grown) {
            m->limit_scratch = grown;
            m->limit_capacity = frames;
        }
    }
    if (frames <= m->limit_capacity) {
        const float peak = audio_limiter_process(&m->limiter, out, frames, m->rate, m->limit_scratch);
        if (peak > m->stats.peak) m->stats.peak = peak;
    }
    for (uint32_t i = 0; i < frames * 2; i++) {
        if (out[i] > 1.0f) {
            out[i] = 1.0f;
            m->stats.clipped_samples++;
        } else if (out[i] < -1.0f) {
            out[i] = -1.0f;
            m->stats.clipped_samples++;
        }
    }
    m->stats.limited_frames = m->limiter.limited_frames;
    m->stats.lowest_gain = m->limiter.lowest_gain;
    m->stats.mixed_frames += frames;
    unlock(m);
}
