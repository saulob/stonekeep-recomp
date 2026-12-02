#include "host_calls.h"

#include "dos32.h"
#include "sprite_host.h"

enum { MAX_HOST_CALLS = 32 };

static struct {
    uint32_t va;
    dos32_resolve_fn fn;
} g_calls[MAX_HOST_CALLS];
static int g_count;

void sk_host_call_register(uint32_t va, void (*fn)(void)) {
    for (int i = 0; i < g_count; ++i) {
        if (g_calls[i].va == va) {
            g_calls[i].fn = fn;
            return;
        }
    }
    if (g_count < MAX_HOST_CALLS) {
        g_calls[g_count].va = va;
        g_calls[g_count].fn = fn;
        ++g_count;
    }
}

static dos32_resolve_fn resolve(uint32_t va) {
    for (int i = 0; i < g_count; ++i) {
        if (g_calls[i].va == va) return g_calls[i].fn;
    }
    return sk_sprite_resolve(va);
}

void sk_host_calls_install(uint32_t image_end, uint32_t guest_size) {
    sk_sprite_configure(image_end, guest_size);
    dos32_resolve_hook = resolve;
}
