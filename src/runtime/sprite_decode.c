#include "sprite_decode.h"

#include <string.h>

long sk_sprite_decode(const uint8_t* stream, size_t available, int w, int h, uint16_t* texels) {
    if (w <= 0 || h <= 0) return -1;
    return sk_sprite_decode_prefix(stream, available, w, h, (size_t)w * (size_t)h, texels);
}

long sk_sprite_decode_prefix(const uint8_t* stream, size_t available, int w, int h, size_t pixels, uint16_t* texels) {
    if (w <= 0 || h <= 0) return -1;
    const size_t whole = (size_t)w * (size_t)h, total = pixels < whole ? pixels : whole;
    size_t at = 0, pixel = 0;
    memset(texels, 0, whole * sizeof *texels);
    while (pixel < total) {
        if (at >= available) return -1;
        const uint8_t head = stream[at++];
        size_t length = head & 0x7F;
        if (length == 0) continue;
        if (length > total - pixel) length = total - pixel;
        if (!(head & 0x80)) {
            if (at + length > available) return -1;
            for (size_t i = 0; i < length; ++i) texels[pixel + i] = (uint16_t)(stream[at + i] | SK_TEXEL_OPAQUE);
            at += length;
        }
        pixel += length;
    }
    return (long)at;
}
