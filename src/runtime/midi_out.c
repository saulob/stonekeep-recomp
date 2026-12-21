#include "midi_out.h"

#include <string.h>

#include "audio/sk_opl.h"
#include "audio/sk_synth.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#endif

/* What the song last set on each channel, kept for every route so a change of synthesizer resumes mid-song: everything
 * the song plays, and the part the FM driver receives. */
typedef struct {
    uint8_t controller[16][120];
    uint32_t controller_seen[16][4];
    uint8_t program[16];
    uint16_t bend[16];
    unsigned program_seen, bend_seen;
} channel_state;

static sk_midi_sink g_recorder;
static void* g_recorder_user;
static int g_gain = 127;
static channel_state g_all, g_fm;
static int g_opl;
static int k_fm_track = 1, k_other_track = 0;

#ifdef _WIN32
static HMIDIOUT g_device;
static SRWLOCK g_lock = SRWLOCK_INIT;
#define LOCK() AcquireSRWLockExclusive(&g_lock)
#define UNLOCK() ReleaseSRWLockExclusive(&g_lock)
#else
#include <pthread.h>
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
#define LOCK() pthread_mutex_lock(&g_lock)
#define UNLOCK() pthread_mutex_unlock(&g_lock)
#endif

int sk_midi_message_length(uint8_t status) {
    switch (status & 0xF0) {
    case 0xC0:
    case 0xD0:
        return 2;
    case 0x80:
    case 0x90:
    case 0xA0:
    case 0xB0:
    case 0xE0:
        return 3;
    default:
        break;
    }
    switch (status) {
    case 0xF1:
    case 0xF3:
        return 2;
    case 0xF2:
        return 3;
    default:
        return 1;
    }
}

int sk_midi_parse(const uint8_t* data, size_t size, sk_midi_sink sink, void* user) {
    int count = 0;
    uint8_t running = 0;
    size_t at = 0;
    while (at < size) {
        uint8_t status = data[at];
        if (status == 0xF0) {
            size_t end = at;
            while (end < size && data[end] != 0xF7) ++end;
            end = end < size ? end + 1 : size;
            sink(data + at, (int)(end - at), user);
            ++count;
            at = end;
            running = 0;
            continue;
        }
        if (status & 0x80) {
            running = status < 0xF0 ? status : 0;
            ++at;
        } else if (!running) {
            ++at;
            continue;
        } else {
            status = running;
        }
        uint8_t message[3] = {status, 0, 0};
        int length = sk_midi_message_length(status);
        int body = length - 1;
        if (at + (size_t)body > size) break;
        memcpy(message + 1, data + at, (size_t)body);
        at += (size_t)body;
        sink(message, length, user);
        ++count;
    }
    return count;
}

static int seen(const channel_state* s, int channel, int number) {
    return (int)(s->controller_seen[channel][number >> 5] >> (number & 31) & 1u);
}

static void remember(channel_state* s, const uint8_t* m, int length) {
    const int channel = m[0] & 15;
    switch (m[0] & 0xF0) {
    case 0xB0:
        if (length == 3 && m[1] < 120) {
            s->controller[channel][m[1]] = m[2];
            s->controller_seen[channel][m[1] >> 5] |= 1u << (m[1] & 31);
        }
        break;
    case 0xC0:
        if (length >= 2) {
            s->program[channel] = m[1];
            s->program_seen |= 1u << channel;
        }
        break;
    case 0xE0:
        if (length == 3) {
            s->bend[channel] = (uint16_t)(m[1] | m[2] << 7);
            s->bend_seen |= 1u << channel;
        }
        break;
    default: break;
    }
}

/* Controllers the HMI sequencer acts on itself (loops, branches, track and channel locks): the driver never sees them. */
static int sequencer_controller(const uint8_t* m, int length) {
    return length == 3 && (m[0] & 0xF0) == 0xB0 && (m[1] == 103 || m[1] == 104 || (m[1] >= 108 && m[1] <= 121));
}

static void deliver(const uint8_t* message, int length, int fm) {
    uint8_t scaled[3] = {0, 0, 0};
    if (length == 3 && (message[0] & 0xF0) == 0xB0 && message[1] == 7) {
        scaled[0] = message[0];
        scaled[1] = 7;
        scaled[2] = (uint8_t)(message[2] * g_gain / 127);
        message = scaled;
    }
    if (g_recorder) g_recorder(message, length, g_recorder_user);
    if (g_opl) {
        if (fm && message[0] < 0xF0 && !sequencer_controller(message, length)) sk_opl_message(message, length);
        return;
    }
    if (sk_synth_active()) {
        sk_synth_message(message, length);
        return;
    }
#ifdef _WIN32
    if (g_device && length <= 3) {
        DWORD packed = message[0] | (length > 1 ? (DWORD)message[1] << 8 : 0) | (length > 2 ? (DWORD)message[2] << 16 : 0);
        midiOutShortMsg(g_device, packed);
    } else if (g_device && message[0] == 0xF0) {
        MIDIHDR header;
        memset(&header, 0, sizeof header);
        header.lpData = (LPSTR)message;
        header.dwBufferLength = (DWORD)length;
        if (midiOutPrepareHeader(g_device, &header, sizeof header) == MMSYSERR_NOERROR) {
            midiOutLongMsg(g_device, &header, sizeof header);
            midiOutUnprepareHeader(g_device, &header, sizeof header);
        }
    }
#endif
}

static void emit(const uint8_t* message, int length, void* user) {
    const int fm = user ? *(const int*)user : 1;
    remember(&g_all, message, length);
    if (fm) remember(&g_fm, message, length);
    deliver(message, length, fm);
}

static void send_controller(int channel, int number, int value) {
    const uint8_t message[3] = {(uint8_t)(0xB0 | channel), (uint8_t)number, (uint8_t)value};
    deliver(message, 3, 1);
}

static void replay_controller(const channel_state* s, int channel, int number) {
    if (seen(s, channel, number)) send_controller(channel, number, s->controller[channel][number]);
}

/* The FM driver reads volume, pan, bend range, program and bend; a General MIDI synthesizer gets every controller, bank
 * select first and the last registered parameter with its data. Sustain is left off so nothing is held. */
static void replay(const channel_state* s) {
    for (int channel = 0; channel < 16; ++channel) {
        if (g_opl) {
            replay_controller(s, channel, 7);
            replay_controller(s, channel, 10);
            replay_controller(s, channel, 102);
        } else {
            replay_controller(s, channel, 0);
            replay_controller(s, channel, 32);
            for (int number = 1; number < 120; ++number) {
                if (number == 6 || number == 32 || number == 38 || number == 64 || (number >= 96 && number <= 101)) continue;
                replay_controller(s, channel, number);
            }
            if (seen(s, channel, 101) && seen(s, channel, 100)) {
                replay_controller(s, channel, 101);
                replay_controller(s, channel, 100);
                replay_controller(s, channel, 6);
                replay_controller(s, channel, 38);
            }
        }
        if (s->program_seen >> channel & 1u) {
            const uint8_t message[2] = {(uint8_t)(0xC0 | channel), s->program[channel]};
            deliver(message, 2, 1);
        }
        if (s->bend_seen >> channel & 1u) {
            const uint8_t message[3] = {(uint8_t)(0xE0 | channel), (uint8_t)(s->bend[channel] & 0x7F), (uint8_t)(s->bend[channel] >> 7)};
            deliver(message, 3, 1);
        }
    }
}

static void release_route(void) {
    if (g_opl) {
        sk_opl_silence();
        return;
    }
    for (int channel = 0; channel < 16; ++channel) {
        send_controller(channel, 64, 0);
        send_controller(channel, 123, 0);
    }
}

void sk_midi_use_opl(int on) {
    LOCK();
    on = on != 0;
    if (on != g_opl) {
        release_route();
        g_opl = on;
        replay(on ? &g_fm : &g_all);
    }
    UNLOCK();
}

int sk_midi_using_opl(void) {
    LOCK();
    const int on = g_opl;
    UNLOCK();
    return on;
}

void sk_midi_reset_state(void) {
    LOCK();
    memset(&g_all, 0, sizeof g_all);
    memset(&g_fm, 0, sizeof g_fm);
    UNLOCK();
}

int sk_midi_open_device(void) {
#ifdef _WIN32
    if (g_device) return 1;
    return midiOutOpen(&g_device, MIDI_MAPPER, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR;
#else
    return 0;
#endif
}

void sk_midi_set_recorder(sk_midi_sink recorder, void* user) {
    g_recorder = recorder;
    g_recorder_user = user;
}

void sk_midi_set_volume(int gain127) {
    LOCK();
    g_gain = gain127 < 0 ? 0 : gain127 > 127 ? 127 : gain127;
    for (int channel = 0; channel < 16; ++channel) replay_controller(g_opl ? &g_fm : &g_all, channel, 7);
    UNLOCK();
}

void sk_midi_send(const uint8_t* data, size_t size) {
    LOCK();
    sk_midi_parse(data, size, emit, 0);
    UNLOCK();
}

void sk_midi_send_track(const uint8_t* data, size_t size, int fm) {
    LOCK();
    sk_midi_parse(data, size, emit, fm ? &k_fm_track : &k_other_track);
    UNLOCK();
}

void sk_midi_close(void) {
#ifdef _WIN32
    if (!g_device) return;
    for (int channel = 0; channel < 16; ++channel) {
        midiOutShortMsg(g_device, 0xB0u | (unsigned)channel | (123u << 8));
    }
    midiOutReset(g_device);
    midiOutClose(g_device);
    g_device = 0;
#endif
}
