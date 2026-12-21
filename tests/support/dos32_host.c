#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include "dos32.c"
#include "dos32_host.h"

const recomp_dispatch_entry_t recomp_dispatch_table[1] = {{0, 0}};
const uint32_t recomp_dispatch_count = 0;

static uint8_t g_low[0x4000];
static dos32_config g_config;

void dos_host_start(const char* root) {
    memset(&g_config, 0, sizeof g_config);
    g_config.root = root;
    C = &g_config;
    M = g_low;
    for (int i = 0; i < NFILES; i++) fh[i] = -1;
}

int dos_host_call(uint32_t eax, uint32_t ebx, uint32_t ecx, uint32_t edx, uint32_t edi, uint32_t* result) {
    regs_t r;
    memset(&r, 0, sizeof r);
    r.rm = 1;
    r.eax = eax; r.ebx = ebx; r.ecx = ecx; r.edx = edx; r.edi = edi;
    int21(&r);
    *result = r.eax;
    return (r.flags & CF) != 0;
}

void dos_host_poke(uint32_t address, const void* bytes, size_t size) { memcpy(g_low + address, bytes, size); }
void dos_host_peek(uint32_t address, void* out, size_t size) { memcpy(out, g_low + address, size); }
unsigned dos_host_file_errors(void) { return dos32_file_errors(); }
