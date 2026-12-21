#include "item_picture.h"

#include <stdlib.h>
#include <string.h>

#include "sprite_decode.h"

static unsigned u16(const uint8_t* p) { return (unsigned)p[0] | (unsigned)p[1] << 8; }
static uint32_t u32(const uint8_t* p) { return (uint32_t)u16(p) | (uint32_t)u16(p + 2) << 16; }

/* Flag bits LSB first: 0 copies a byte, 1 a match of (w & 15) + 3 bytes from w >> 4 back, which may overlap. */
long sk_lz_unpack(const uint8_t* src, size_t n, uint8_t* out, size_t cap) {
    size_t i = 0, o = 0;
    while (i < n) {
        const unsigned flags = src[i++];
        for (int bit = 0; bit < 8 && i < n; ++bit) {
            if (!(flags >> bit & 1)) {
                if (o >= cap) return -1;
                out[o++] = src[i++];
                continue;
            }
            if (i + 2 > n) return -1;
            const unsigned w = u16(src + i);
            const size_t length = (w & 15u) + 3u, distance = w >> 4;
            i += 2;
            if (!distance || distance > o || o + length > cap) return -1;
            for (size_t k = 0; k < length; ++k, ++o) out[o] = out[o - distance];
        }
    }
    return (long)o;
}

int sk_poj_picture(const uint8_t* file, size_t size, int frame, int* w, int* h, uint16_t* texels, size_t max) {
    if (!file || size < 2 || frame < 0) return 0;
    const unsigned head = u16(file);
    const int count = (int)(head & 0x7FFFu);
    if (!(head & 0x8000u) || frame >= count || 2u + 6u * (size_t)count > size) return 0;
    const uint32_t at = u32(file + 2 + 6 * frame);
    if (at > size || size - at < 20) return 0;
    const uint8_t* f = file + at;
    const int fw = (int)u16(f + 2), fh = (int)u16(f + 4);
    const uint32_t unpacked = u32(f + 12), packed = u32(f + 16);
    const int raw = (unpacked & 0x80000000u) != 0;
    const size_t length = raw ? (unpacked & 0x7FFFFFFFu) : packed, plain = unpacked & 0x7FFFFFFFu;
    if (fw <= 0 || fh <= 0 || fw > SK_PICTURE_MAX_SIDE || fh > SK_PICTURE_MAX_SIDE || (size_t)fw * (size_t)fh > max ||
        length > size - at - 20 || plain > SK_PICTURE_MAX_UNPACKED)
        return 0;
    const uint8_t* stream = f + 20;
    uint8_t* buffer = NULL;
    long available = (long)length;
    if (!raw) {
        buffer = (uint8_t*)malloc(plain ? plain : 1);
        if (!buffer) return 0;
        available = sk_lz_unpack(stream, length, buffer, plain);
        stream = buffer;
    }
    const int ok = available >= 0 && sk_sprite_decode(stream, (size_t)available, fw, fh, texels) >= 0;
    free(buffer);
    if (!ok) return 0;
    *w = fw;
    *h = fh;
    return 1;
}
