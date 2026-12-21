/* The text a printf format of the game's makes with its 32-bit arguments, read from the guest's memory. */
#ifndef SK_GUEST_FORMAT_H
#define SK_GUEST_FORMAT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint8_t (*sk_guest_byte_fn)(uint32_t va);

/* `format` is a guest string and its arguments follow at `args`: %s %d %i %u %x %X %c %%, with flags, width, precision and
 * the h and l prefixes skipped. Single line, printable, always terminated. Returns its length. */
int sk_guest_format(char* out, int size, uint32_t format, uint32_t args, sk_guest_byte_fn byte);

#ifdef __cplusplus
}
#endif

#endif
