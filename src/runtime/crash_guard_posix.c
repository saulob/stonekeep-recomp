/* Linux: the counterpart of crash_guard.c. A fatal signal writes the same CRASH REPORT block (core/crash_report.h) to the
 * log and to stonekeep_NNN.crash.txt; Linux has no minidump, so the report is text only. Everything here runs inside a
 * signal handler: static buffers, read/write/open, no allocation. An alarm ends the process if the report hangs. */
#define _GNU_SOURCE
#include "crash_guard.h"

#include "core/crash_report.h"
#include "core/log_c.h"
#include "dos32.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#define REPORT_TIMEOUT_S 20

static SkCrashHooks hooks;
static struct timespec start_time;
static volatile sig_atomic_t reporting;
static volatile pid_t owner_thread;
static char line[4096], report_text[16384], context_text[8192], original_text[256], location[300], session[64];
static char maps[256 * 1024];
static size_t maps_used;
static char alt_stack[64 * 1024];

static const int k_fatal_signals[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT};

typedef struct {
    char *data;
    size_t size, used;
} Text;

static void text_init(Text *text, char *buffer, size_t size) {
    text->data = buffer;
    text->size = size;
    text->used = 0;
    if (size) buffer[0] = 0;
}

static void text_char(Text *text, char c) {
    if (text->used + 1 >= text->size) return;
    text->data[text->used++] = c;
    text->data[text->used] = 0;
}

static void text_str(Text *text, const char *s) {
    while (s && *s) text_char(text, *s++);
}

static void text_mem(Text *text, const char *s, size_t n) {
    for (size_t i = 0; i < n; ++i) text_char(text, s[i]);
}

static void text_hex(Text *text, uint64_t value) {
    char digits[16];
    int n = 0;
    do {
        digits[n++] = "0123456789abcdef"[value & 15];
        value >>= 4;
    } while (value && n < 16);
    text_str(text, "0x");
    while (n) text_char(text, digits[--n]);
}

static void text_dec(Text *text, uint64_t value) {
    char digits[20];
    int n = 0;
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    while (n) text_char(text, digits[--n]);
}

const char *sk_crash_code_name(uint32_t code) {
    switch (code) {
    case 0x40000015u: return "abort";
    case 0xE06D7363u: return "unhandled C++ exception";
    case SK_CRASH_FATAL_STOP: return "fatal stop";
    default: return "exception";
    }
}

static uint64_t uptime_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)(now.tv_sec - start_time.tv_sec) * 1000u + (uint64_t)((now.tv_nsec - start_time.tv_nsec) / 1000000);
}

static void load_maps(void) {
    maps_used = 0;
    const int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    for (;;) {
        const ssize_t got = read(fd, maps + maps_used, sizeof maps - 1 - maps_used);
        if (got <= 0) break;
        maps_used += (size_t)got;
        if (maps_used + 1 >= sizeof maps) break;
    }
    close(fd);
    maps[maps_used] = 0;
}

static uint64_t parse_hex(const char **p) {
    uint64_t value = 0;
    for (;;) {
        const char c = **p;
        const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (digit < 0) return value;
        value = value * 16 + (uint64_t)digit;
        ++*p;
    }
}

typedef struct {
    uint64_t start, end, offset;
    char perms[5];
    const char *name;
    size_t name_len;
} Mapping;

/* /proc/self/maps: "start-end perms offset dev inode   path". */
static int find_mapping(uintptr_t address, Mapping *out) {
    const char *p = maps;
    while (*p) {
        const char *row = p;
        while (*p && *p != '\n') ++p;
        const char *row_end = p;
        if (*p) ++p;
        const char *q = row;
        Mapping m;
        memset(&m, 0, sizeof m);
        m.start = parse_hex(&q);
        if (*q++ != '-') continue;
        m.end = parse_hex(&q);
        if (address < m.start || address >= m.end) continue;
        if (*q == ' ') ++q;
        for (int i = 0; i < 4 && q < row_end; ++i) m.perms[i] = *q++;
        if (*q == ' ') ++q;
        m.offset = parse_hex(&q);
        for (int field = 0; field < 2 && q < row_end; ++field) {
            while (q < row_end && *q == ' ') ++q;
            while (q < row_end && *q != ' ') ++q;
        }
        while (q < row_end && *q == ' ') ++q;
        m.name = q;
        m.name_len = (size_t)(row_end - q);
        *out = m;
        return 1;
    }
    return 0;
}

/* "stonekeep+0x1234" or "libSDL3.so.0+0x...", from /proc/self/maps: no loader lock. */
static void describe(Text *text, uintptr_t address) {
    Mapping m;
    if (!find_mapping(address, &m) || !m.name_len || m.name[0] != '/') {
        text_str(text, "no module");
        return;
    }
    const char *base = m.name;
    for (size_t i = 0; i < m.name_len; ++i)
        if (m.name[i] == '/') base = m.name + i + 1;
    text_mem(text, base, m.name_len - (size_t)(base - m.name));
    text_char(text, '+');
    text_hex(text, address - m.start + m.offset);
}

static void describe_memory(Text *text, uintptr_t address) {
    Mapping m;
    if (!find_mapping(address, &m)) {
        text_str(text, "unmapped memory");
        return;
    }
    text_str(text, "mapped memory, ");
    text_str(text, m.perms);
    text_str(text, ", region ");
    text_hex(text, m.start);
    text_char(text, '+');
    text_hex(text, m.end - m.start);
}

static int code_address(uintptr_t address) {
    Mapping m;
    return address >= 0x10000 && find_mapping(address, &m) && m.perms[2] == 'x';
}

static int read_word(uintptr_t address, uint64_t *word) {
    Mapping m;
    if (!find_mapping(address, &m) || m.perms[0] != 'r' || address + sizeof *word > m.end) return 0;
    memcpy(word, (const void *)address, sizeof *word);
    return 1;
}

static void put_registers(Text *text, const ucontext_t *uc) {
    if (!uc) return;
#if defined(__x86_64__)
    const greg_t *g = uc->uc_mcontext.gregs;
    const struct { const char *name; greg_t value; } regs[] = {
        {"rax", g[REG_RAX]}, {"rbx", g[REG_RBX]}, {"rcx", g[REG_RCX]}, {"rdx", g[REG_RDX]}, {"rsi", g[REG_RSI]},
        {"rdi", g[REG_RDI]}, {"rbp", g[REG_RBP]}, {"rsp", g[REG_RSP]}, {"r8", g[REG_R8]},   {"r9", g[REG_R9]},
        {"r10", g[REG_R10]}, {"r11", g[REG_R11]}, {"r12", g[REG_R12]}, {"r13", g[REG_R13]}, {"r14", g[REG_R14]},
        {"r15", g[REG_R15]}, {"rip", g[REG_RIP]}};
    text_str(text, "Native registers:");
    for (size_t i = 0; i < sizeof regs / sizeof *regs; ++i) {
        text_char(text, ' ');
        text_str(text, regs[i].name);
        text_char(text, '=');
        text_hex(text, (uint64_t)regs[i].value);
    }
    text_char(text, '\n');
#endif
}

static uintptr_t context_ip(const ucontext_t *uc) {
#if defined(__x86_64__)
    return uc ? (uintptr_t)uc->uc_mcontext.gregs[REG_RIP] : 0;
#else
    (void)uc;
    return 0;
#endif
}

static uintptr_t context_sp(const ucontext_t *uc) {
#if defined(__x86_64__)
    return uc ? (uintptr_t)uc->uc_mcontext.gregs[REG_RSP] : 0;
#else
    (void)uc;
    return 0;
#endif
}

/* Code addresses among the first stack words: the native call stack, best effort, without unwinding. */
static void put_stack_code(Text *text, uintptr_t rsp) {
    int found = 0;
    text_str(text, "Native call stack (code addresses on the stack):\n");
    for (int i = 0; rsp && i < 128 && found < 16; ++i) {
        uint64_t word;
        if (!read_word(rsp + (uintptr_t)i * 8, &word)) break;
        if (!code_address((uintptr_t)word)) continue;
        text_str(text, "  rsp+");
        text_hex(text, (uint64_t)i * 8);
        text_str(text, " = ");
        describe(text, (uintptr_t)word);
        text_char(text, '\n');
        ++found;
    }
    if (!found) text_str(text, "  none\n");
}

static int has_fault_address(int sig) { return sig == SIGSEGV || sig == SIGBUS; }

static void write_text(const Text *text) { sk_log_write_direct(text->data); }

static void write_emergency_line(int sig, const siginfo_t *si, const ucontext_t *uc, const char *note, uint32_t code) {
    Text text;
    text_init(&text, line, sizeof line);
    text_str(&text, "CRASH: ");
    if (sig) {
        text_str(&text, crash_signal_name(sig) ? crash_signal_name(sig) : "signal");
        text_str(&text, " (signal ");
        text_dec(&text, (uint64_t)sig);
        text_str(&text, ", code ");
        text_dec(&text, si ? (uint64_t)(uint32_t)si->si_code : 0);
        text_char(&text, ')');
    } else {
        text_str(&text, sk_crash_code_name(code));
        text_str(&text, " (");
        text_hex(&text, code);
        text_char(&text, ')');
    }
    if (note) {
        text_str(&text, " [");
        text_str(&text, note);
        text_char(&text, ']');
    }
    text_str(&text, "\n  rip ");
    text_hex(&text, context_ip(uc));
    text_str(&text, " = ");
    describe(&text, context_ip(uc));
    if (si && has_fault_address(sig)) {
        text_str(&text, "\n  fault address ");
        text_hex(&text, (uintptr_t)si->si_addr);
        text_str(&text, ": ");
        describe_memory(&text, (uintptr_t)si->si_addr);
    }
    text_str(&text, "\n  thread ");
    text_dec(&text, (uint64_t)owner_thread);
    text_str(&text, ", ");
    text_dec(&text, uptime_ms() / 1000);
    text_str(&text, " s after start\n");
    write_text(&text);
}

static void write_crash_file(const char *path, const char *dot, const Text *text) {
    static char crash_path[4300];
    const size_t stem = dot ? (size_t)(dot - path) : strlen(path);
    if (stem + sizeof ".crash.txt" > sizeof crash_path) return;
    memcpy(crash_path, path, stem);
    memcpy(crash_path + stem, ".crash.txt", sizeof ".crash.txt");
    const int fd = open(crash_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;
    size_t done = 0;
    while (done < text->used) {
        const ssize_t n = write(fd, text->data + done, text->used - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        done += (size_t)n;
    }
    close(fd);
}

static void write_report(int sig, const siginfo_t *si, const ucontext_t *uc, const char *note, uint32_t code) {
    CrashReport report;
    memset(&report, 0, sizeof report);
    report.event = "Linux fatal signal";
    report.reason = note;
    report.version = hooks.version;
    report.game_build = hooks.build;
    if (hooks.original) {
        const char *original = hooks.original();
        if (original) {
            snprintf(original_text, sizeof original_text, "%s", original);
            report.original = original_text;
        }
    }
    report.signal = sig;
    report.signal_code = si ? si->si_code : 0;
    report.code = sig ? 0 : code;
    report.address = context_ip(uc);
    Text where;
    text_init(&where, location, sizeof location);
    describe(&where, context_ip(uc));
    report.location = location;
    if (si && has_fault_address(sig)) {
        report.has_referenced_address = 1;
        report.referenced_address = (uint64_t)(uintptr_t)si->si_addr;
    }
    report.thread_id = (uint64_t)owner_thread;
    report.process_id = (uint64_t)getpid();
    const char *path = sk_log_session_path();
    const char *slash = strrchr(path, '/');
    const char *dot = strrchr(path, '.');
    if (dot && dot > (slash ? slash : path)) {
        snprintf(session, sizeof session, "%.*s", (int)(dot - (slash ? slash + 1 : path)), slash ? slash + 1 : path);
        report.session = session;
    }
    context_text[0] = 0;
    if (hooks.context) hooks.context(context_text, sizeof context_text);
    report.context = context_text;
    report.uptime_ms = uptime_ms();
    Text text;
    text_init(&text, report_text, sizeof report_text);
    text.used = crash_report_format(&report, report_text, sizeof report_text);
    put_registers(&text, uc);
    put_stack_code(&text, context_sp(uc));
    text_str(&text, CRASH_REPORT_RULE);
    write_text(&text);
    if (path[0]) write_crash_file(path, dot, &text);
}

static __attribute__((noreturn)) void end_process(int exit_code) {
    Text text;
    text_init(&text, line, sizeof line);
    text_str(&text, "CRASH: the process ends with exit code ");
    text_dec(&text, (uint64_t)exit_code);
    text_char(&text, '\n');
    write_text(&text);
    sk_log_flush();
    _exit(exit_code);
}

static __attribute__((noreturn)) void report(int sig, siginfo_t *si, ucontext_t *uc, const char *note, uint32_t code,
                                             int exit_code) {
    const pid_t self = (pid_t)syscall(SYS_gettid);
    if (__sync_lock_test_and_set(&reporting, 1)) {
        if (owner_thread == self) end_process(exit_code);
        for (;;) pause();
    }
    owner_thread = self;
    alarm(REPORT_TIMEOUT_S);
    sk_log_mark_crash();
    load_maps();
    write_emergency_line(sig, si, uc, note, code);
    write_report(sig, si, uc, note, code);
    end_process(exit_code);
}

void sk_crash_guard_report_here(const char *what, uint32_t code, uint32_t exit_code) {
    static ucontext_t context;
    getcontext(&context);
    report(0, NULL, &context, what, code, (int)exit_code);
}

void sk_crash_guard_on_fault(void *exception_pointers) {
    const dos32_posix_fault *fault = (const dos32_posix_fault *)exception_pointers;
    if (!fault) return;
    report(fault->signal, (siginfo_t *)fault->info, (ucontext_t *)fault->context, NULL, 0, 128 + fault->signal);
}

static void on_signal(int sig, siginfo_t *si, void *uc) {
    report(sig, si, (ucontext_t *)uc, sig == SIGABRT ? "abort() was called" : NULL, 0, 128 + sig);
}

static void install_handler(int sig) {
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_signal;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    sigaction(sig, &sa, NULL);
}

/* dos32 replaces the fault handlers on the guest thread and calls back here; a library that reset one to the default
 * would end the process without a report. */
int sk_crash_guard_verify(void) {
    int restored = 0;
    for (size_t i = 0; i < sizeof k_fatal_signals / sizeof *k_fatal_signals; ++i) {
        struct sigaction current;
        if (sigaction(k_fatal_signals[i], NULL, &current) == 0 && !(current.sa_flags & SA_SIGINFO) &&
            current.sa_handler == SIG_DFL) {
            install_handler(k_fatal_signals[i]);
            restored = 1;
        }
    }
    if (restored) sk_log_write_direct("Crash diagnostics: a fatal-signal handler had been reset; restored\n");
    return restored;
}

void sk_crash_guard_install(const SkCrashHooks *installed) {
    if (installed) hooks = *installed;
    clock_gettime(CLOCK_MONOTONIC, &start_time);
    stack_t ss;
    memset(&ss, 0, sizeof ss);
    ss.ss_sp = alt_stack;
    ss.ss_size = sizeof alt_stack;
    sigaltstack(&ss, NULL);
    for (size_t i = 0; i < sizeof k_fatal_signals / sizeof *k_fatal_signals; ++i) install_handler(k_fatal_signals[i]);
    sk_log_write_direct("Crash diagnostics: report and crash.txt next to this log (no minidump on Linux)\n");
}
