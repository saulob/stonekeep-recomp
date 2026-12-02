#include "recomp_types.h"
#include "dos32.h"
#include "sprite_code.h"
#include "sprite_host.h"

#include <stdio.h>

static uint32_t g_image_end;
static uint32_t g_guest_size;
static int g_reported;

static void sprite_call(void) {
    sk_sprite_regs regs = {g_eax, g_ebx, g_edx, g_esi, g_edi};
    uint32_t fault = 0;
    int status = sk_sprite_execute(dos32_mem(0), g_guest_size, g_edx, &regs, &fault);
    if (status != SK_SPRITE_OK && !g_reported) {
        g_reported = 1;
        fprintf(stderr, "stonekeep: sprite code fault %d at 0x%08X (called from 0x%08X)\n", status, fault,
                g_cur_func);
    }
    g_eax = regs.eax;
    g_ebx = regs.ebx;
    g_edx = regs.edx;
    g_esp += 4;
}

dos32_resolve_fn sk_sprite_resolve(uint32_t va) {
    if (va < g_image_end) return NULL;
    return sk_sprite_is_code(dos32_mem(0), g_guest_size, va) ? sprite_call : NULL;
}

void sk_sprite_configure(uint32_t image_end, uint32_t guest_size) {
    g_image_end = image_end;
    g_guest_size = guest_size;
}
