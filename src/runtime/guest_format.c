#include "guest_format.h"

#include <stdio.h>
#include <string.h>

enum { FORMAT_MAX = 400, STRING_MAX = 120 };

static uint32_t cell(sk_guest_byte_fn byte, uint32_t va) {
    return (uint32_t)byte(va) | (uint32_t)byte(va + 1) << 8 | (uint32_t)byte(va + 2) << 16 | (uint32_t)byte(va + 3) << 24;
}

static void put(char* out, int size, int* n, char c) {
    if (*n + 1 >= size) return;
    out[(*n)++] = c >= 32 && c < 127 ? c : ' ';
}

static void put_text(char* out, int size, int* n, const char* text) {
    for (; *text; ++text) put(out, size, n, *text);
}

static void put_guest_string(char* out, int size, int* n, uint32_t va, sk_guest_byte_fn byte) {
    if (!va) {
        put_text(out, size, n, "(null)");
        return;
    }
    for (int i = 0; i < STRING_MAX; ++i) {
        const char c = (char)byte(va + (uint32_t)i);
        if (!c) return;
        put(out, size, n, c);
    }
}

int sk_guest_format(char* out, int size, uint32_t format, uint32_t args, sk_guest_byte_fn byte) {
    int n = 0;
    if (size <= 0) return 0;
    for (uint32_t i = 0; i < FORMAT_MAX; ++i) {
        const char c = (char)byte(format + i);
        if (!c) break;
        if (c != '%') {
            put(out, size, &n, c);
            continue;
        }
        char spec = (char)byte(format + ++i);
        while (spec && strchr("-+ #0123456789.hl", spec)) spec = (char)byte(format + ++i);
        char number[16];
        switch (spec) {
        case '%': put(out, size, &n, '%'); break;
        case 's': put_guest_string(out, size, &n, cell(byte, args), byte); args += 4; break;
        case 'c': put(out, size, &n, (char)cell(byte, args)); args += 4; break;
        case 'd':
        case 'i': snprintf(number, sizeof number, "%d", (int)cell(byte, args)); put_text(out, size, &n, number); args += 4; break;
        case 'u': snprintf(number, sizeof number, "%u", cell(byte, args)); put_text(out, size, &n, number); args += 4; break;
        case 'x': snprintf(number, sizeof number, "%x", cell(byte, args)); put_text(out, size, &n, number); args += 4; break;
        case 'X': snprintf(number, sizeof number, "%X", cell(byte, args)); put_text(out, size, &n, number); args += 4; break;
        default: return (out[n] = 0, n);
        }
    }
    out[n] = 0;
    return n;
}
