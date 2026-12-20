/* int 21h on real files: seeks backwards, and a write or a close of the host that fails. dos32.c is built into this test, so the two host calls
 * can be replaced. Everything happens in the folder given on the command line, which CTest makes for the test. */
#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <stdio.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

static int g_take = -1;   /* bytes the next write takes; -1: all of them */
static int g_fail_write, g_fail_close;

static int test_write(int file, const void* data, unsigned size) {
    if (g_fail_write) { g_fail_write = 0; errno = ENOSPC; return -1; }
    if (g_take >= 0 && (unsigned)g_take < size) size = (unsigned)g_take;
    g_take = -1;
#ifdef _WIN32
    return _write(file, data, size);
#else
    return (int)write(file, data, size);
#endif
}

static int test_close(int file) {
#ifdef _WIN32
    const int done = _close(file);
#else
    const int done = close(file);
#endif
    if (!g_fail_close) return done;
    g_fail_close = 0;
    errno = EIO;
    return -1;
}

#ifdef _WIN32
#define _write test_write
#define _close test_close
#else
#define write test_write
#define close test_close
#endif
#include "dos32.c"

const recomp_dispatch_entry_t recomp_dispatch_table[1] = {{0, 0}};
const uint32_t recomp_dispatch_count = 0;

static uint8_t g_low[0x4000];
static int g_checks, g_failed;

static void check(int ok, const char* what) {
    ++g_checks;
    if (ok) return;
    ++g_failed;
    fprintf(stderr, "FAIL: %s\n", what);
}

static regs_t dos(uint32_t eax, uint32_t ebx, uint32_t ecx, uint32_t edx) {
    regs_t r;
    memset(&r, 0, sizeof r);
    r.eax = eax; r.ebx = ebx; r.ecx = ecx; r.edx = edx;
    int21(&r);
    return r;
}

static uint32_t create(void) {
    strcpy((char*)g_low + 0x1000, "\\test.dat");
    const regs_t r = dos(0x3C00, 0, 0, 0x1000);
    check(!(r.flags & CF), "the file is created");
    return r.eax & 0xFFFF;
}

enum { FROM_START, FROM_HERE, FROM_END, SEEK_FAILED = -1 };

static int64_t seek(uint32_t file, int32_t offset, int from) {
    const regs_t r = dos(0x4200u | (uint32_t)from, file, (uint32_t)offset >> 16, (uint32_t)offset & 0xFFFF);
    return r.flags & CF ? SEEK_FAILED : (int64_t)((r.edx & 0xFFFF) << 16 | (r.eax & 0xFFFF));
}

static void test_seeks_backwards(void) {
    uint32_t file = create();
    memset(g_low + 0x2000, 1, 0x400);
    memcpy(g_low + 0x2000, "first", 5);
    dos(0x4000, file, 0x400, 0x2000);
    memcpy(g_low + 0x2000, "final", 5);
    dos(0x4000, file, 0x400, 0x2000);
    dos(0x3E00, file, 0, 0);

    /* the calls the journal makes on an existing savegame\\notes.dat (tests/test_journal.py) */
    file = dos(0x3D02, 0, 0, 0x1000).eax & 0xFFFF;
    check(seek(file, 0, FROM_END) == 0x800 && seek(file, 0, FROM_HERE) == 0x800, "the size, from the end");
    check(seek(file, -0x400, FROM_END) == 0x400, "0x400 back from the end");
    regs_t r = dos(0x3F00, file, 0x1000, 0x3000);
    check(!(r.flags & CF) && r.eax == 0x400 && !memcmp(g_low + 0x3000, "final", 5), "the last record is read whole");

    check(seek(file, -0x800, FROM_HERE) == 0, "back from the current place");
    r = dos(0x3F00, file, 0x400, 0x3000);
    check(r.eax == 0x400 && !memcmp(g_low + 0x3000, "first", 5), "the first record");
    check(seek(file, -4, FROM_END) == 0x7FC, "the four bytes of a group file's checksum");
    r = dos(0x3F00, file, 4, 0x3000);
    check(r.eax == 4, "are read");
    check(seek(file, -0x801, FROM_END) == SEEK_FAILED, "before the start is refused");
    check(seek(file, 0x400, FROM_START) == 0x400, "from the start");
    memcpy(g_low + 0x2000, "again", 5);
    check(seek(file, -0x400, FROM_HERE) == 0 && dos(0x4000, file, 5, 0x2000).eax == 5, "a write after one");
    check(seek(file, 0, FROM_END) == 0x800, "lands inside the file and does not grow it");
    dos(0x3E00, file, 0, 0);
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    dos32_config config;
    memset(&config, 0, sizeof config);
    config.root = argv[1];
    C = &config;
    M = g_low;
    for (int i = 0; i < NFILES; i++) fh[i] = -1;

    test_seeks_backwards();

    uint32_t file = create();
    regs_t r = dos(0x4000, file, 100, 0x2000);
    check(!(r.flags & CF) && r.eax == 100, "a whole write");
    r = dos(0x3E00, file, 0, 0);
    check(!(r.flags & CF) && dos32_file_errors() == 0, "a whole write and its close count nothing");

    file = create();
    g_take = 40;
    r = dos(0x4000, file, 100, 0x2000);
    check(!(r.flags & CF) && r.eax == 40 && dos32_file_errors() == 1, "a short write says how much and counts");
    g_fail_write = 1;
    r = dos(0x4000, file, 100, 0x2000);
    check((r.flags & CF) && dos32_file_errors() == 2, "a failed write fails and counts");
    r = dos(0x4000, file, 0, 0x2000);
    check(!(r.flags & CF) && r.eax == 0 && dos32_file_errors() == 2, "a zero-byte write truncates");
    g_fail_close = 1;
    r = dos(0x3E00, file, 0, 0);
    check((r.flags & CF) && dos32_file_errors() == 3, "a failed close fails and counts");
    check(fh[file] == -1, "its handle is free again");

    file = create();
    g_take = 0;
    r = dos(0x4000, file, 100, 0x2000);
    check(!(r.flags & CF) && r.eax == 0 && dos32_file_errors() == 4, "a full disk takes nothing and counts");
    r = dos(0x3E00, file, 0, 0);
    check(!(r.flags & CF) && dos32_file_errors() == 4, "its close is no failure of its own");

    strcpy((char*)g_low + 0x1000, "\\missing\\test.dat");
    r = dos(0x3D00, 0, 0, 0x1000);
    check((r.flags & CF) && dos32_file_errors() == 4, "a file that is not there is no failure");
    r = dos(0x3C00, 0, 0, 0x1000);
    check((r.flags & CF) && dos32_file_errors() == 5, "a file that cannot be made is one");

    strcpy((char*)g_low + 0x1000, "\\test.dat");
    r = dos(0x4100, 0, 0, 0x1000);
    check(!(r.flags & CF), "the test file is deleted");
    if (g_failed) return 1;
    printf("dos32 files: all %d checks passed\n", g_checks);
    return 0;
}
