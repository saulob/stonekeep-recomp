#include "midi_out.h"

#include <string.h>

#include "audio/sk_synth.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#endif

static sk_midi_sink g_recorder;
static void* g_recorder_user;
static int g_gain = 127;
static uint8_t g_channel_volume[16];
static unsigned g_volume_seen;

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

static void emit(const uint8_t* message, int length, void* user) {
    (void)user;
    uint8_t scaled[3] = {0, 0, 0};
    if (length == 3 && (message[0] & 0xF0) == 0xB0 && message[1] == 7) {
        g_channel_volume[message[0] & 15] = message[2];
        g_volume_seen |= 1u << (message[0] & 15);
        scaled[0] = message[0];
        scaled[1] = 7;
        scaled[2] = (uint8_t)(message[2] * g_gain / 127);
        message = scaled;
    }
    if (g_recorder) g_recorder(message, length, g_recorder_user);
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
    for (int channel = 0; channel < 16; ++channel) {
        if (!(g_volume_seen >> channel & 1u)) continue;
        uint8_t message[3] = {(uint8_t)(0xB0 | channel), 7, g_channel_volume[channel]};
        emit(message, 3, 0);
    }
    UNLOCK();
}

void sk_midi_send(const uint8_t* data, size_t size) {
    LOCK();
    sk_midi_parse(data, size, emit, 0);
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
