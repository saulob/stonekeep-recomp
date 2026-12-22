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
static char g_scope[200];

static void check(int ok, const char* what) {
    ++g_checks;
    if (ok) return;
    ++g_failed;
    fprintf(stderr, "FAIL: %s [%s]\n", what, g_scope);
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

/* Host roots whose names the ANSI code page cannot hold. The host side of each check (making the folder, reading what the guest
 * wrote, removing) goes through the platform's own wide calls, not through dos32.c. */
#ifdef _WIN32
static int host_text(const char* utf8, wchar_t* out) { return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, out, 1024) > 0; }
static int host_make_dir(const char* path) { wchar_t w[1024]; return host_text(path, w) && CreateDirectoryW(w, NULL); }
static int host_remove_dir(const char* path) { wchar_t w[1024]; return host_text(path, w) && RemoveDirectoryW(w); }
static int host_remove_file(const char* path) { wchar_t w[1024]; return host_text(path, w) && DeleteFileW(w); }
static long host_read_file(const char* path, void* data, long capacity) {
    wchar_t w[1024];
    DWORD got = 0;
    HANDLE file;
    if (!host_text(path, w)) return -1;
    file = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return -1;
    if (!ReadFile(file, data, (DWORD)capacity, &got, NULL)) got = (DWORD)-1;
    CloseHandle(file);
    return (long)got;
}
static int host_write_file(const char* path, const void* data, long size) {
    wchar_t w[1024];
    DWORD put = 0;
    HANDLE file;
    if (!host_text(path, w)) return 0;
    file = CreateFileW(w, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    WriteFile(file, data, (DWORD)size, &put, NULL);
    CloseHandle(file);
    return (long)put == size;
}
#else
static int host_make_dir(const char* path) { return mkdir(path, 0777) == 0; }
static int host_remove_dir(const char* path) { return rmdir(path) == 0; }
static int host_remove_file(const char* path) { return unlink(path) == 0; }
static long host_read_file(const char* path, void* data, long capacity) {
    const int file = open(path, O_RDONLY);
    long got;
    if (file < 0) return -1;
    got = (long)read(file, data, (size_t)capacity);
    close(file);
    return got;
}
static int host_write_file(const char* path, const void* data, long size) {
    const int file = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    long put;
    if (file < 0) return 0;
    put = (long)write(file, data, (size_t)size);
    close(file);
    return put == size;
}
#endif

static char g_error[200];
static void note_error(const char* operation, const char* name, int error) { snprintf(g_error, sizeof g_error, "%s %s %d", operation, name, error); }

/* The C library's fopen("wb"): open for writing, create when there is none, close, open again (0x408CEE, tests/test_save_crash.py). */
static void test_what_an_open_for_writing_counts(void) {
    char expected[200], folder[700];
    unsigned errors = dos32_file_errors();
    snprintf(folder, sizeof folder, "%s/folder", C->root);
    host_remove_dir(folder);
    dos32_on_file_error = note_error;
    strcpy((char*)g_low + 0x1000, "\\fopen.dat");
    for (int mode = 0x3D01; mode <= 0x3D02; mode++) {
        const regs_t missing = dos((uint32_t)mode, 0, 0, 0x1000);
        check((missing.flags & CF) && (missing.eax & 0xFFFF) == 2, "the file is not there yet");
        const regs_t created = dos(0x3C80, 0, 0, 0x1000);
        check(!(created.flags & CF) && !(dos(0x3E00, created.eax & 0xFFFF, 0, 0).flags & CF), "it is created and closed");
        const regs_t opened = dos((uint32_t)mode, 0, 0, 0x1000);
        check(!(opened.flags & CF) && dos(0x4000, opened.eax & 0xFFFF, 100, 0x2000).eax == 100, "opened again and written");
        check(!(dos(0x3E00, opened.eax & 0xFFFF, 0, 0).flags & CF), "and closed");
        check(!(dos(0x4100, 0, 0, 0x1000).flags & CF), "and deleted");
        check(dos32_file_errors() == errors && !g_error[0], "a file made the C library's way counts nothing");
    }

    strcpy((char*)g_low + 0x1000, "\\folder");
    check(!(dos(0x3900, 0, 0, 0x1000).flags & CF), "a folder is made");
    check((dos(0x3D01, 0, 0, 0x1000).flags & CF) && dos32_file_errors() == ++errors, "one that is there and cannot be written is a failure");
    check(!strncmp(g_error, "open for writing folder ", 24), "and is named");
    check(host_remove_dir(folder), "the folder is removed");

    strcpy((char*)g_low + 0x1000, "\\missing\\test.dat");
    check((dos(0x3D01, 0, 0, 0x1000).flags & CF) && dos32_file_errors() == errors, "in a folder that is not there it is only missing");
    check((dos(0x3C80, 0, 0, 0x1000).flags & CF) && dos32_file_errors() == ++errors, "and cannot be created, which is a failure");
    snprintf(expected, sizeof expected, "create test.dat %d", ENOENT);
    check(!strcmp(g_error, expected), "with its name and reason");

    const uint32_t file = create();
    g_take = 40;
    dos(0x4000, file, 100, 0x2000);
    snprintf(expected, sizeof expected, "write test.dat %d", ENOSPC);
    check(!strcmp(g_error, expected) && dos32_file_errors() == ++errors, "a short write is named");
    g_fail_close = 1;
    dos(0x3E00, file, 0, 0);
    snprintf(expected, sizeof expected, "close test.dat %d", EIO);
    check(!strcmp(g_error, expected) && dos32_file_errors() == ++errors, "and so is a close");
    dos32_on_file_error = NULL;
}

static dos32_config g_host_config;
static char g_base[600];

static void put(uint32_t at, const char* text) { strcpy((char*)g_low + at, text); }

static regs_t dos_two(uint32_t eax, const char* from, const char* to) {
    regs_t r;
    memset(&r, 0, sizeof r);
    put(0x1000, from);
    put(0x1400, to);
    r.eax = eax; r.edx = 0x1000; r.edi = 0x1400;
    int21(&r);
    return r;
}

static int make_file(const char* guest, const char* data) {
    put(0x1000, guest);
    const regs_t created = dos(0x3C00, 0, 0, 0x1000);
    if (created.flags & CF) return 0;
    const uint32_t file = created.eax & 0xFFFF;
    const size_t size = strlen(data);
    memcpy(g_low + 0x2000, data, size);
    const regs_t written = dos(0x4000, file, (uint32_t)size, 0x2000);
    const regs_t closed = dos(0x3E00, file, 0, 0);
    return !(written.flags & CF) && written.eax == size && !(closed.flags & CF);
}

static int read_guest_file(const char* guest, char* out, size_t capacity) {
    put(0x1000, guest);
    const regs_t opened = dos(0x3D00, 0, 0, 0x1000);
    if (opened.flags & CF) return -1;
    const uint32_t file = opened.eax & 0xFFFF;
    const regs_t got = dos(0x3F00, file, (uint32_t)capacity - 1, 0x3000);
    dos(0x3E00, file, 0, 0);
    if (got.flags & CF) return -1;
    memcpy(out, g_low + 0x3000, got.eax);
    out[got.eax] = 0;
    return (int)got.eax;
}

static int search(const char* pattern, char names[8][16]) {
    int n = 0;
    put(0x1000, pattern);
    regs_t r = dos(0x4E00, 0, 0, 0x1000);
    while (!(r.flags & CF) && n < 8) {
        memcpy(names[n], g_low + 0x3800 + 0x1E, 13);
        names[n++][13] = 0;
        r = dos(0x4F00, 0, 0, 0);
    }
    return n;
}

static int has_name(char names[8][16], int count, const char* name) {
    for (int i = 0; i < count; i++) if (!strcmp(names[i], name)) return 1;
    return 0;
}

static void use_root(const char* root) {
    memset(&g_host_config, 0, sizeof g_host_config);
    g_host_config.root = root;
    C = &g_host_config;
    dos(0x1A00, 0, 0, 0x3800);
}

static void host_path_of(char* out, size_t size, const char* root, const char* file) { snprintf(out, size, "%s/%s", root, file); }

static void test_a_root(const char* name) {
    char root[700], at[800], text[64], names[8][16];
    snprintf(g_scope, sizeof g_scope, "root %s", name);
    host_path_of(root, sizeof root, g_base, name);
    check(host_make_dir(root), "the folder is made by the host");
    use_root(root);
    const unsigned errors = dos32_file_errors();

    check(make_file("\\SAVE.DAT", "slot one"), "the guest creates, writes and closes a file");
    host_path_of(at, sizeof at, root, "SAVE.DAT");
    check(host_read_file(at, text, sizeof text) == 8 && !memcmp(text, "slot one", 8), "the host finds what the guest wrote");
    check(read_guest_file("\\SAVE.DAT", text, sizeof text) == 8 && !strcmp(text, "slot one"), "the guest reads it back");
    put(0x1000, "\\SAVE.DAT");
    regs_t r = dos(0x4300, 0, 0, 0x1000);
    check(!(r.flags & CF) && (r.ecx & 0xFFFF) == 0x20, "a file has the attribute of a file");
    put(0x1000, "\\SUB");
    r = dos(0x3900, 0, 0, 0x1000);
    check(!(r.flags & CF), "a folder is made");
    r = dos(0x4300, 0, 0, 0x1000);
    check(!(r.flags & CF) && (r.ecx & 0xFFFF) == 0x10, "and has the attribute of a folder");
    put(0x1000, "\\MISSING.DAT");
    r = dos(0x4300, 0, 0, 0x1000);
    check(r.flags & CF, "a file that is not there has no attributes");

    check(make_file("\\A.DAT", "aaaa") && make_file("\\B.DAT", "bbbb"), "two more files");
    host_path_of(at, sizeof at, root, "\xD0\x96.DAT");
    check(host_write_file(at, "host", 4), "the host adds a file with a name the guest does not know");
    int count = search("\\*.DAT", names);
    check(count == 4 && has_name(names, count, "A.DAT") && has_name(names, count, "B.DAT") && has_name(names, count, "SAVE.DAT")
              && has_name(names, count, "\xD0\x96.DAT"), "the search finds every file, with the host's name intact");
    count = search("\\*.*", names);
    check(count == 4, "*.* finds the files and not the folder");
    count = search("\\*.BAK", names);
    check(count == 0, "a pattern with no match finds nothing");

    r = dos_two(0x5600, "\\SAVE.DAT", "\\SAVE.BAK");
    check(!(r.flags & CF), "a file is renamed");
    host_path_of(at, sizeof at, root, "SAVE.DAT");
    check(host_read_file(at, text, sizeof text) < 0, "the old name is gone");
    host_path_of(at, sizeof at, root, "SAVE.BAK");
    check(host_read_file(at, text, sizeof text) == 8 && !memcmp(text, "slot one", 8), "the new name holds the content");
    r = dos_two(0x5600, "\\B.DAT", "\\A.DAT");
    check(!(r.flags & CF), "a rename over an existing file is made");
    check(read_guest_file("\\A.DAT", text, sizeof text) == 4 && !strcmp(text, "bbbb"), "the target has the new content");
    check(read_guest_file("\\B.DAT", text, sizeof text) < 0, "and the source is gone");
    const unsigned before_missing = dos32_file_errors();
    r = dos_two(0x5600, "\\NONE.DAT", "\\OTHER.DAT");
    check((r.flags & CF) && dos32_file_errors() == before_missing + 1, "the rename of a missing file fails and counts once");

    put(0x1000, "\\A.DAT");
    r = dos(0x4100, 0, 0, 0x1000);
    check(!(r.flags & CF), "a file is deleted");
    r = dos(0x4100, 0, 0, 0x1000);
    check((r.flags & CF) && (r.eax & 0xFFFF) == 2, "deleting it again says it is not there");
    put(0x1000, "\\SAVE.BAK");
    r = dos(0x4100, 0, 0, 0x1000);
    check(!(r.flags & CF), "the renamed file is deleted");
    check(dos32_file_errors() == errors + 1, "nothing else counts as a failure of the host");

    count = search("\\SUB\\*.*", names);
    check(count == 0, "a search that ends leaves its folder free to be removed");
    host_path_of(at, sizeof at, root, "\xD0\x96.DAT");
    check(host_remove_file(at), "the host's file is removed by the host");
    host_path_of(at, sizeof at, root, "SUB");
    check(host_remove_dir(at), "the folder the guest made is there");
    check(host_remove_dir(root), "the root holds nothing else");
}

static void test_a_root_the_host_cannot_name(void) {
    char root[700], at[800], text[16];
    snprintf(g_scope, sizeof g_scope, "invalid UTF-8");
    host_path_of(root, sizeof root, g_base, "bad\xFF\xFE name");
#ifdef _WIN32
    use_root(root);
    const unsigned errors = dos32_file_errors();
    put(0x1000, "\\SAVE.DAT");
    check((dos(0x3C00, 0, 0, 0x1000).flags & CF) && dos32_file_errors() == errors + 1, "a file cannot be made and counts");
    check(dos(0x3D00, 0, 0, 0x1000).flags & CF, "nor opened");
    check(dos(0x3900, 0, 0, 0x1000).flags & CF, "nor a folder made");
    check(dos(0x4100, 0, 0, 0x1000).flags & CF, "nor deleted");
    check(dos(0x4300, 0, 0, 0x1000).flags & CF, "nor its attributes read");
    put(0x1000, "\\*.DAT");
    check(dos(0x4E00, 0, 0, 0x1000).flags & CF, "nor searched");
    check(dos_two(0x5600, "\\A.DAT", "\\B.DAT").flags & CF, "nor renamed");
    host_path_of(at, sizeof at, g_base, "SAVE.DAT");
    check(host_read_file(at, text, sizeof text) < 0, "and nothing is made beside it");
#else
    (void)at; (void)text;
    test_a_root("bad\xFF\xFE name");
#endif
}

static void test_paths_that_do_not_fit(void) {
    char path[2400];
    snprintf(g_scope, sizeof g_scope, "long paths");
    memset(path, 'a', sizeof path - 1);
    path[sizeof path - 1] = 0;
    check(host_open(path, _O_RDONLY | _O_BINARY, 0) < 0, "a path past every limit is refused");
    check(host_mkdir(path) != 0 && host_unlink(path) != 0, "as are its folder and its removal");
    check(host_rename(path, path) != 0 && host_fopen(path, "rb") == NULL, "and its rename and its stream");
#ifdef _WIN32
    {
        wchar_t wide[HOST_WIDE_MAX];
        char back[2400];
        size_t at = 0;
        memset(path, 0, sizeof path);
        for (int i = 0; at + 3 <= 598; i++) at += (size_t)sprintf(path + at, "%s", i % 2 ? "\xD0\x96" : "\xE6\xB5\x8B");
        check(host_wide(path, wide) && WideCharToMultiByte(CP_UTF8, 0, wide, -1, back, sizeof back, NULL, NULL) > 0 && !strcmp(path, back),
              "a path near the buffer of the guest converts without loss");
    }
#endif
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
    test_what_an_open_for_writing_counts();

    strcpy((char*)g_low + 0x1000, "\\test.dat");
    r = dos(0x4100, 0, 0, 0x1000);
    check(!(r.flags & CF), "the test file is deleted");

    snprintf(g_base, sizeof g_base, "%s", argv[1]);
    static const char* const names[] = {
        "plain", "with several  spaces",
        "Jo\xC3\xA3o C\xC3\xB3" "digo a\xC3\xA7\xC3\xA3o",
        "K\xC3\xB6nig Stra\xC3\x9F" "e \xC3\xBC\xC3\x84",
        "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 \xD0\xB8\xD0\xB3\xD1\x80\xD0\xB0",
        "\xE6\xB5\x8B\xE8\xAF\x95 \xE6\xB8\xB8\xE6\x88\x8F",
        "mixed \xC3\xBCn\xC3\xAF \xE6\xB5\x8B \xD0\x96 \xF0\x9F\x98\x80",
    };
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) test_a_root(names[i]);
    test_a_root_the_host_cannot_name();
    test_paths_that_do_not_fit();
    g_scope[0] = 0;
    if (g_failed) return 1;
    printf("dos32 files: all %d checks passed\n", g_checks);
    return 0;
}
