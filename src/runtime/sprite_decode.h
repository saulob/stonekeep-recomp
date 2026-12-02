#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { SK_TEXEL_OPAQUE = 0x100 };

/* Decodes the blitter's run stream (a byte with bit 7 set skips that many pixels, otherwise that many pixel bytes
 * follow; runs cross rows) into w*h texels: the palette index, plus SK_TEXEL_OPAQUE where a pixel was drawn.
 * A last run past the end is cut to it. Returns the bytes consumed, or -1 when the stream ends before w*h pixels. */
long sk_sprite_decode(const uint8_t* stream, size_t available, int w, int h, uint16_t* texels);
/* The same for the first `pixels` pixels of a w x h picture only; the rest stay transparent. */
long sk_sprite_decode_prefix(const uint8_t* stream, size_t available, int w, int h, size_t pixels, uint16_t* texels);

#ifdef __cplusplus
}
#endif
