/* Runs lifted functions on a guest image for the differential check against Unicorn. The whole 32-bit guest
 * space is only reserved, so touching a page the case did not provide faults just as it does on the other side. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "recomp_types.h"
#include "lifted_table.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#define PAGE_BYTES 4096u
#define GUEST_BYTES ((uint64_t)1 << 32)
#define EFLAGS_COMPARED 0x8C5u

uint32_t g_eax, g_ecx, g_edx, g_esp, g_ebx, g_esi, g_edi, g_ebp, g_cur_func;
uint16_t g_seg_cs, g_seg_ds, g_seg_es, g_seg_fs, g_seg_gs, g_seg_ss;
uint32_t g_es_base, g_cs_base, g_ds_base, g_ss_base, g_fs_base, g_gs_base;
double g_st[8];
int g_fp_top;
uint16_t g_fpu_cw = 0x37F;
ptrdiff_t g_mem_base;
uint32_t g_icall_trace[ICALL_TRACE_SIZE], g_icall_from[ICALL_TRACE_SIZE], g_icall_trace_idx, g_icall_count;

recomp_func_t recomp_lookup(uint32_t va) {
    for (size_t i = 0; i < sizeof(lifted_table) / sizeof(lifted_table[0]); i++)
        if (lifted_table[i].address == va) return lifted_table[i].func;
    return 0;
}

recomp_func_t recomp_lookup_manual(uint32_t va) {
    (void)va;
    return 0;
}

recomp_func_t recomp_lookup_import(uint32_t va) {
    fprintf(stderr, "unlifted target 0x%08X\n", va);
    exit(3);
}

/* Every selector the compared functions can load is flat. */
void recomp_set_seg(int sreg, uint32_t selector) {
    uint16_t value = (uint16_t)selector;
    if (sreg == 0) g_seg_es = value;
    else if (sreg == 3) g_seg_ds = value;
    else if (sreg == 4) g_seg_fs = value;
    else if (sreg == 5) g_seg_gs = value;
}

static void fail(const char *message) {
    fprintf(stderr, "%s\n", message);
    exit(2);
}

static void get(FILE *f, void *p, size_t n) {
    if (fread(p, 1, n, f) != n) fail("short input");
}

static uint32_t get32(FILE *f) {
    uint32_t v;
    get(f, &v, 4);
    return v;
}

static void put32(FILE *f, uint32_t v) {
    if (fwrite(&v, 4, 1, f) != 1) fail("cannot write output");
}

static uint8_t *reserve_guest(void) {
#ifdef _WIN32
    return (uint8_t *)VirtualAlloc(NULL, GUEST_BYTES, MEM_RESERVE, PAGE_NOACCESS);
#else
    void *p = mmap(NULL, GUEST_BYTES, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    return p == MAP_FAILED ? NULL : (uint8_t *)p;
#endif
}

static void commit_page(uint8_t *at) {
#ifdef _WIN32
    if (!VirtualAlloc(at, PAGE_BYTES, MEM_COMMIT, PAGE_READWRITE)) fail("cannot commit a guest page");
#else
    if (mprotect(at, PAGE_BYTES, PROT_READ | PROT_WRITE)) fail("cannot commit a guest page");
#endif
}

int main(int argc, char **argv) {
    if (argc != 3) fail("usage: lifted_host <cases> <results>");
    FILE *in = fopen(argv[1], "rb"), *out = fopen(argv[2], "wb");
    if (!in || !out) fail("cannot open the case files");
    uint8_t *guest = reserve_guest();
    if (!guest) fail("cannot reserve the guest space");
    g_mem_base = (ptrdiff_t)guest;

    uint32_t pages = get32(in);
    uint32_t *address = (uint32_t *)malloc(pages * sizeof(*address));
    uint8_t *pristine = (uint8_t *)malloc((size_t)pages * PAGE_BYTES);
    if (!address || !pristine) fail("out of memory");
    for (uint32_t i = 0; i < pages; i++) {
        address[i] = get32(in);
        get(in, pristine + (size_t)i * PAGE_BYTES, PAGE_BYTES);
        commit_page(guest + address[i]);
        memcpy(guest + address[i], pristine + (size_t)i * PAGE_BYTES, PAGE_BYTES);
    }

    uint32_t cases = get32(in);
    uint8_t *before = (uint8_t *)malloc((size_t)pages * PAGE_BYTES);
    if (!before) fail("out of memory");
    for (uint32_t c = 0; c < cases; c++) {
        uint32_t function = get32(in), registers[8], pokes;
        for (int r = 0; r < 8; r++) registers[r] = get32(in);
        pokes = get32(in);
        for (uint32_t p = 0; p < pokes; p++) {
            uint32_t at = get32(in), length = get32(in);
            get(in, guest + at, length);
        }
        for (uint32_t i = 0; i < pages; i++) memcpy(before + (size_t)i * PAGE_BYTES, guest + address[i], PAGE_BYTES);

        g_eax = registers[0], g_ebx = registers[1], g_ecx = registers[2], g_edx = registers[3];
        g_esi = registers[4], g_edi = registers[5], g_ebp = registers[6], g_esp = registers[7];
        g_flag_k = FK_NONE, g_flag_a = g_flag_b = g_flag_cf = 0;
        g_esp -= 4;
        MEM32(g_esp) = RECOMP_RETADDR;
        recomp_func_t entry = recomp_lookup(function);
        if (!entry) fail("the case names a function outside the build");
        entry();

        const uint32_t after[8] = {g_eax, g_ebx, g_ecx, g_edx, g_esi, g_edi, g_ebp, g_esp};
        for (int r = 0; r < 8; r++) put32(out, after[r]);
        put32(out, recomp_eflags(g_flag_k, g_flag_a, g_flag_b, g_flag_cf, 1) & EFLAGS_COMPARED);
        for (uint32_t i = 0; i < pages; i++) {
            const uint8_t *now = guest + address[i], *old = before + (size_t)i * PAGE_BYTES;
            if (!memcmp(now, old, PAGE_BYTES)) continue;
            for (uint32_t k = 0; k < PAGE_BYTES; k++) {
                if (now[k] == old[k]) continue;
                put32(out, address[i] + k);
                put32(out, now[k]);
            }
        }
        put32(out, 0xFFFFFFFFu);
        for (uint32_t i = 0; i < pages; i++) memcpy(guest + address[i], pristine + (size_t)i * PAGE_BYTES, PAGE_BYTES);
    }
    return fclose(out) ? 2 : 0;
}
