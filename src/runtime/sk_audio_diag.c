#include "sk_audio_diag.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

enum { MAX_BYTES = 256 * 1024 * 1024 };

static FILE* g_log;
static FILE* g_blocks;
static uint64_t g_bytes;
static uint32_t g_sequence;

int sk_audio_diag_active(void) { return g_log != NULL; }

int sk_audio_diag_open(const char* folder) {
    char path[1024];
    if (g_log || !folder || !*folder) return g_log != NULL;
    snprintf(path, sizeof path, "%s/sos_events.log", folder);
    g_log = fopen(path, "w");
    snprintf(path, sizeof path, "%s/blocks.bin", folder);
    g_blocks = fopen(path, "wb");
    if (!g_log || !g_blocks) {
        sk_audio_diag_close();
        return 0;
    }
    setvbuf(g_blocks, NULL, _IOFBF, 1 << 20);
    fwrite("SKBLK001", 1, 8, g_blocks);
    return 1;
}

void sk_audio_diag_close(void) {
    if (g_log) fclose(g_log);
    if (g_blocks) fclose(g_blocks);
    g_log = g_blocks = NULL;
}

void sk_audio_diag_event(const char* fmt, ...) {
    va_list args;
    if (!g_log) return;
    va_start(args, fmt);
    vfprintf(g_log, fmt, args);
    va_end(args);
    fputc('\n', g_log);
}

void sk_audio_diag_hex(const char* label, const uint8_t* bytes, uint32_t length) {
    if (!g_log) return;
    fprintf(g_log, "%s:", label);
    for (uint32_t i = 0; i < length; ++i) fprintf(g_log, "%s%02x", i % 16 ? " " : "\n  ", bytes[i]);
    fputc('\n', g_log);
}

void sk_audio_diag_block(int slot, int kind, uint32_t guest, const uint8_t* data, uint32_t length) {
    uint32_t header[5];
    if (!g_blocks || g_bytes + length > MAX_BYTES) return;
    header[0] = ++g_sequence;
    header[1] = (uint32_t)slot;
    header[2] = (uint32_t)kind;
    header[3] = guest;
    header[4] = length;
    fwrite(header, 4, 5, g_blocks);
    fwrite(data, 1, length, g_blocks);
    g_bytes += length;
    fprintf(g_log, "block %u slot %d kind %d guest 0x%08X length %u\n", header[0], slot, kind, guest, length);
}
