/* item_picture.h - an item's picture as the game draws it: frame `OBJTYPE +0x0F` of `<code>.POJ` (0x46DFB0), unpacked by the
 * game's LZSS (0x4A0F20) into the blitter's run stream. No guest, no files. */
#ifndef SK_ITEM_PICTURE_H
#define SK_ITEM_PICTURE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SK_PICTURE_MAX_SIDE 400
#define SK_PICTURE_MAX_UNPACKED (1u << 20)

/* Unpacks `n` bytes into at most `cap`: the bytes written, or -1 when the data is cut short or would not fit. */
long sk_lz_unpack(const uint8_t* src, size_t n, uint8_t* out, size_t cap);

/* Frame `frame` of a POJ file as texels (palette index | SK_TEXEL_OPAQUE), `w`*`h` of them in `texels` (room for `max`).
 * 0 when the frame is missing or does not decode whole. */
int sk_poj_picture(const uint8_t* file, size_t size, int frame, int* w, int* h, uint16_t* texels, size_t max);

#ifdef __cplusplus
}
#endif

#endif
