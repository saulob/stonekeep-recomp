#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include <errno.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

/* Calls until the one that fails; 0: none does. */
static int g_write_fails, g_close_fails, g_failed;

static int host_write(int file, const void* data, unsigned size) {
    if (g_write_fails && !--g_write_fails) { g_failed = 1; errno = ENOSPC; return -1; }
#ifdef _WIN32
    return _write(file, data, size);
#else
    return (int)write(file, data, size);
#endif
}

static int host_close(int file) {
#ifdef _WIN32
    const int done = _close(file);
#else
    const int done = close(file);
#endif
    if (g_close_fails && !--g_close_fails) { g_failed = 1; errno = EIO; return -1; }
    return done;
}

#ifdef _WIN32
#define _write host_write
#define _close host_close
#else
#define write host_write
#define close host_close
#endif
#include "dos32.c"
#include "dos32_host.h"

void dos_host_fail(int write_number, int close_number) {
    g_write_fails = write_number;
    g_close_fails = close_number;
    g_failed = 0;
}
int dos_host_failed(void) { return g_failed; }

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
