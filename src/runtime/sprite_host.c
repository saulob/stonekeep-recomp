#include "recomp_types.h"
#include "dos32.h"
#include "sprite_code.h"
#include "gfx_trace.h"
#include "sprite_host.h"

#include <stdio.h>

static uint32_t g_image_end;
static uint32_t g_guest_size;
static int g_reported;

void sk_runtime_log(const char* message);

/* The generated sprite code also draws what the scene recorder does not follow; the log names each routine once. */
static void note_unfollowed_run(void) {
    enum { SEEN = 16 };
    static uint32_t seen[SEEN];
    static int count;
    if (gfx_inside_draw_sprite() || count == SEEN) return;
    for (int i = 0; i < count; ++i)
        if (seen[i] == g_cur_func) return;
    seen[count++] = g_cur_func;
    char line[128];
    snprintf(line, sizeof line, "gfx: generated sprite code run by 0x%08X outside the traced blit, destination 0x%08X", g_cur_func, g_edx);
    sk_runtime_log(line);
}

static void sprite_call(void) {
    note_unfollowed_run();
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
