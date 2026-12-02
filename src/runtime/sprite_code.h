#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t eax, ebx, edx, esi, edi;
} sk_sprite_regs;

enum {
    SK_SPRITE_OK = 0,
    SK_SPRITE_BAD_OPCODE = -1,
    SK_SPRITE_OUT_OF_RANGE = -2,
    SK_SPRITE_RUNAWAY = -3,
};

/* Called for every pixel store of an executed routine: the source address and pixel it loaded, the value stored after
 * the lookup, the destination address and how many pixels (1, 2 or 4) the store covers. NULL: no tracing. */
typedef void (*sk_sprite_store_trace)(uint32_t source, uint8_t pixel, uint8_t stored, uint32_t dest, int count);
void sk_sprite_set_trace(sk_sprite_store_trace trace);

int sk_sprite_patch_image(uint8_t* image, uint32_t base, uint32_t size);

int sk_sprite_execute(uint8_t* guest, uint32_t guest_size, uint32_t pc, sk_sprite_regs* regs,
                      uint32_t* fault_pc);

int sk_sprite_is_code(const uint8_t* guest, uint32_t guest_size, uint32_t va);

#ifdef __cplusplus
}
#endif
