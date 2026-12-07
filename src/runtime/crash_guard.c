#include "crash_guard.h"

#include "core/crash_report.h"
#include "core/log_c.h"

#include <windows.h>
#include <dbghelp.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>

#define DETAIL_TIMEOUT_MS 20000
#define DUMP_TIMEOUT_MS 60000
#define FILTER_CHECK_MS 1000

enum {
    CODE_ACCESS_VIOLATION = 0xC0000005u,
    CODE_IN_PAGE_ERROR = 0xC0000006u,
    CODE_INVALID_HANDLE = 0xC0000008u,
    CODE_ILLEGAL_INSTRUCTION = 0xC000001Du,
    CODE_ARRAY_BOUNDS = 0xC000008Cu,
    CODE_INT_DIVIDE_BY_ZERO = 0xC0000094u,
    CODE_INT_OVERFLOW = 0xC0000095u,
    CODE_PRIV_INSTRUCTION = 0xC0000096u,
    CODE_STACK_OVERFLOW = 0xC00000FDu,
    CODE_HEAP_CORRUPTION = 0xC0000374u,
    CODE_STACK_CHECK = 0xC0000409u,
    CODE_DATATYPE_MISALIGNMENT = 0x80000002u,
};

typedef BOOL(WINAPI *WriteDump)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION,
                                PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);

static SkCrashHooks hooks;
static ULONGLONG start_tick;
static uintptr_t exe_base, exe_end;
static WriteDump write_minidump;
static HANDLE watchdog, begin_event, detail_done, dump_done;
static volatile LONG reporting;
static volatile DWORD owner_thread, exit_override;
static volatile LONG overflow;
static const char *volatile request_note;
static EXCEPTION_POINTERS *volatile request;
static char line[4096], watchdog_line[512], dump_line[512], filter_line[700];
static char report_text[16384], context_text[8192], original_text[256];
static char exe_name[260];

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
    case CODE_ACCESS_VIOLATION: return "access violation";
    case CODE_IN_PAGE_ERROR: return "in-page error";
    case CODE_INVALID_HANDLE: return "invalid handle";
    case CODE_ILLEGAL_INSTRUCTION: return "illegal instruction";
    case CODE_ARRAY_BOUNDS: return "array bounds exceeded";
    case CODE_INT_DIVIDE_BY_ZERO: return "integer divide by zero";
    case CODE_INT_OVERFLOW: return "integer overflow";
    case CODE_PRIV_INSTRUCTION: return "privileged instruction";
    case CODE_STACK_OVERFLOW: return "stack overflow";
    case CODE_HEAP_CORRUPTION: return "heap corruption";
    case CODE_STACK_CHECK: return "stack check failure";
    case CODE_DATATYPE_MISALIGNMENT: return "datatype misalignment";
    case 0x40000015u: return "abort";
    case 0xE06D7363u: return "unhandled C++ exception";
    case SK_CRASH_FATAL_STOP: return "fatal stop";
    default: return "exception";
    }
}

static int fatal_code(uint32_t code) {
    switch (code) {
    case CODE_ACCESS_VIOLATION:
    case CODE_IN_PAGE_ERROR:
    case CODE_ILLEGAL_INSTRUCTION:
    case CODE_PRIV_INSTRUCTION:
    case CODE_INT_DIVIDE_BY_ZERO:
    case CODE_INT_OVERFLOW:
    case CODE_ARRAY_BOUNDS:
    case CODE_DATATYPE_MISALIGNMENT:
    case CODE_STACK_OVERFLOW:
    case CODE_HEAP_CORRUPTION:
    case CODE_STACK_CHECK:
    case CODE_INVALID_HANDLE:
        return 1;
    default:
        return 0;
    }
}

/* "stonekeep.exe+0x1234" or "module+0x...", from a VirtualQuery: no loader lock. */
static void describe(Text *text, uintptr_t address) {
    MEMORY_BASIC_INFORMATION info;
    if (VirtualQuery((LPCVOID)address, &info, sizeof(info)) && info.Type == MEM_IMAGE) {
        const int ours = address - exe_base < exe_end - exe_base;
        text_str(text, ours ? exe_name : "module");
        text_str(text, "+");
        text_hex(text, address - (ours ? exe_base : (uintptr_t)info.AllocationBase));
    } else {
        text_str(text, "no module");
    }
}

static void describe_memory(Text *text, uintptr_t address) {
    MEMORY_BASIC_INFORMATION info;
    if (!VirtualQuery((LPCVOID)address, &info, sizeof(info))) {
        text_str(text, "unknown memory");
        return;
    }
    text_str(text, info.State == MEM_COMMIT ? "committed" : info.State == MEM_RESERVE ? "reserved" : "free");
    text_str(text, " memory, protection ");
    text_hex(text, info.Protect);
    text_str(text, ", region ");
    text_hex(text, (uintptr_t)info.BaseAddress);
    text_char(text, '+');
    text_hex(text, info.RegionSize);
}

static int code_address(uintptr_t address) {
    MEMORY_BASIC_INFORMATION info;
    return address >= 0x10000 && VirtualQuery((LPCVOID)address, &info, sizeof(info)) && info.State == MEM_COMMIT &&
           (info.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
}

static int read_word(uintptr_t address, uint64_t *word) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), (LPCVOID)address, word, sizeof(*word), &got) && got == sizeof(*word);
}

static void put_registers(Text *text, const CONTEXT *c) {
    const struct { const char *name; DWORD64 value; } regs[] = {
        {"rax", c->Rax}, {"rbx", c->Rbx}, {"rcx", c->Rcx}, {"rdx", c->Rdx}, {"rsi", c->Rsi}, {"rdi", c->Rdi},
        {"rbp", c->Rbp}, {"rsp", c->Rsp}, {"r8", c->R8},   {"r9", c->R9},   {"r10", c->R10}, {"r11", c->R11},
        {"r12", c->R12}, {"r13", c->R13}, {"r14", c->R14}, {"r15", c->R15}};
    text_str(text, "Native registers:");
    for (size_t i = 0; i < sizeof(regs) / sizeof(*regs); ++i) {
        text_char(text, ' ');
        text_str(text, regs[i].name);
        text_char(text, '=');
        text_hex(text, regs[i].value);
    }
    text_char(text, '\n');
}

/* Code addresses among the first stack words: the native call stack, best effort, without unwinding. */
static void put_stack_code(Text *text, uintptr_t rsp) {
    int found = 0;
    text_str(text, "Native call stack (code addresses on the stack):\n");
    for (int i = 0; i < 128 && found < 16; ++i) {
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

static const char *access_name(ULONG_PTR kind) { return kind == 1 ? "write" : kind == 8 ? "execute" : "read"; }

static void put_fault(Text *text, const EXCEPTION_RECORD *record) {
    text_str(text, sk_crash_code_name(record->ExceptionCode));
    text_str(text, " (");
    text_hex(text, record->ExceptionCode);
    text_str(text, ")");
    if ((record->ExceptionCode == CODE_ACCESS_VIOLATION || record->ExceptionCode == CODE_IN_PAGE_ERROR) && record->NumberParameters >= 2) {
        text_char(text, ' ');
        text_str(text, access_name(record->ExceptionInformation[0]));
        text_str(text, " at ");
        text_hex(text, record->ExceptionInformation[1]);
    }
    text_str(text, ", flags ");
    text_hex(text, record->ExceptionFlags);
}

static void write_text(const Text *text) { sk_log_write_direct(text->data); }

static void write_emergency_line(const EXCEPTION_POINTERS *info, const char *note, DWORD thread) {
    const CONTEXT *c = info->ContextRecord;
    Text text;
    text_init(&text, line, sizeof(line));
    text_str(&text, "CRASH: ");
    put_fault(&text, info->ExceptionRecord);
    if (note) {
        text_str(&text, " [");
        text_str(&text, note);
        text_char(&text, ']');
    }
    text_str(&text, "\n  rip ");
    text_hex(&text, c->Rip);
    text_str(&text, " = ");
    describe(&text, (uintptr_t)c->Rip);
    if ((info->ExceptionRecord->ExceptionCode == CODE_ACCESS_VIOLATION || info->ExceptionRecord->ExceptionCode == CODE_IN_PAGE_ERROR) &&
        info->ExceptionRecord->NumberParameters >= 2) {
        text_str(&text, "\n  fault address ");
        text_hex(&text, info->ExceptionRecord->ExceptionInformation[1]);
        text_str(&text, ": ");
        describe_memory(&text, (uintptr_t)info->ExceptionRecord->ExceptionInformation[1]);
    }
    text_str(&text, "\n  thread ");
    text_dec(&text, thread);
    text_str(&text, ", ");
    text_dec(&text, (GetTickCount64() - start_tick) / 1000);
    text_str(&text, " s after start\n");
    write_text(&text);
}

static void write_exit_line(DWORD code) {
    Text text;
    text_init(&text, line, sizeof(line));
    text_str(&text, "CRASH: the process ends with exit code ");
    text_hex(&text, code);
    text_char(&text, '\n');
    write_text(&text);
}

/* The report block, from the exception: the header of core/crash_report.h, then the host's context, the native
 * registers and the code addresses on the stack. It goes to the log and to stonekeep_NNN.crash.txt. */
static void write_report(const EXCEPTION_POINTERS *info, const char *note) {
    const EXCEPTION_RECORD *record = info->ExceptionRecord;
    Text text;
    CrashReport report;
    memset(&report, 0, sizeof report);
    report.event = "Windows unhandled exception";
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
    report.uptime_ms = GetTickCount64() - start_tick;
    report.code = record->ExceptionCode;
    report.flags = record->ExceptionFlags;
    report.address = (uint64_t)(uintptr_t)record->ExceptionAddress;
    static char location[300];
    Text where;
    text_init(&where, location, sizeof location);
    describe(&where, (uintptr_t)info->ContextRecord->Rip);
    report.location = location;
    report.parameter_count = record->NumberParameters;
    for (DWORD i = 0; i < record->NumberParameters && i < CRASH_REPORT_MAX_PARAMETERS; ++i) report.parameters[i] = record->ExceptionInformation[i];
    report.thread_id = owner_thread;
    report.process_id = GetCurrentProcessId();
    static char session[64];
    const char *path = sk_log_session_path();
    const char *slash = strrchr(path, '\\');
    const char *dot = strrchr(path, '.');
    if (dot && dot > (slash ? slash : path)) {
        snprintf(session, sizeof session, "%.*s", (int)(dot - (slash ? slash + 1 : path)), slash ? slash + 1 : path);
        report.session = session;
    }
    context_text[0] = 0;
    if (hooks.context) hooks.context(context_text, sizeof context_text);
    report.context = context_text;
    text_init(&text, report_text, sizeof report_text);
    report.uptime_ms = GetTickCount64() - start_tick;
    const size_t head = crash_report_format(&report, report_text, sizeof report_text);
    text.used = head;
    put_registers(&text, info->ContextRecord);
    put_stack_code(&text, (uintptr_t)info->ContextRecord->Rsp);
    text_str(&text, CRASH_REPORT_RULE);
    write_text(&text);
    /* the same block beside the log, for a bug report */
    if (path[0]) {
        static char crash_path[4300];
        snprintf(crash_path, sizeof crash_path, "%.*s.crash.txt", (int)(dot ? (size_t)(dot - path) : strlen(path)), path);
        HANDLE file = CreateFileA(crash_path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(file, text.data, (DWORD)text.used, &written, NULL);
            CloseHandle(file);
        }
    }
}

static void write_dump(void) {
    static char path[4300];
    Text text;
    text_init(&text, dump_line, sizeof(dump_line));
    if (!write_minidump || !sk_log_session_path()[0]) {
        text_str(&text, "  minidump: not written (no dbghelp or no log)\n");
        write_text(&text);
        return;
    }
    HANDLE file = INVALID_HANDLE_VALUE;
    for (int attempt = 1; attempt < 20 && file == INVALID_HANDLE_VALUE; ++attempt) {
        if (!crash_dump_path(path, sizeof(path), sk_log_session_path(), attempt)) break;
        file = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_EXISTS) break;
    }
    if (file == INVALID_HANDLE_VALUE) {
        text_str(&text, "  minidump: not written (the file could not be created)\n");
        write_text(&text);
        return;
    }
    static char comment[1024];
    Text note;
    text_init(&note, comment, sizeof(comment));
    text_str(&note, "Stonekeep Recompiled crash dump: ");
    text_str(&note, exe_name);
    text_str(&note, " process ");
    text_dec(&note, GetCurrentProcessId());
    text_str(&note, ", exception ");
    text_hex(&note, request ? request->ExceptionRecord->ExceptionCode : 0);
    text_str(&note, ", log ");
    text_str(&note, sk_log_session_path());
    MINIDUMP_USER_STREAM stream = {CommentStreamA, (ULONG)note.used + 1, comment};
    MINIDUMP_USER_STREAM_INFORMATION streams = {1, &stream};
    MINIDUMP_EXCEPTION_INFORMATION exception = {owner_thread, request, FALSE};
    const MINIDUMP_TYPE type = (MINIDUMP_TYPE)(MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules | MiniDumpWithProcessThreadData |
                                               MiniDumpWithFullMemoryInfo);
    const BOOL ok = write_minidump(GetCurrentProcess(), GetCurrentProcessId(), file, type, &exception, &streams, NULL);
    const DWORD error = ok ? 0 : GetLastError();
    CloseHandle(file);
    const char *name = strrchr(path, '\\');
    text_str(&text, "minidump: ");
    text_str(&text, name ? name + 1 : path);
    if (ok) {
        text_str(&text, " (next to this log)\n");
    } else {
        text_str(&text, " failed, error ");
        text_hex(&text, error);
        text_char(&text, '\n');
        DeleteFileA(path);
    }
    write_text(&text);
}

static __attribute__((noreturn)) void end_process(DWORD code) {
    write_exit_line(code);
    sk_log_flush();
    TerminateProcess(GetCurrentProcess(), code);
    for (;;) Sleep(INFINITE);
}

static DWORD request_code(void) { return exit_override ? exit_override : request ? request->ExceptionRecord->ExceptionCode : 0; }

static DWORD WINAPI watchdog_main(LPVOID unused) {
    (void)unused;
    for (;;) {
        if (WaitForSingleObject(begin_event, FILTER_CHECK_MS) == WAIT_TIMEOUT) {
            sk_crash_guard_verify();
            continue;
        }
        if (overflow) {
            write_emergency_line(request, request_note, owner_thread);
            write_report(request, request_note);
        }
        const int detail_finished = overflow || WaitForSingleObject(detail_done, DETAIL_TIMEOUT_MS) == WAIT_OBJECT_0;
        if (!detail_finished) {
            Text text;
            text_init(&text, watchdog_line, sizeof(watchdog_line));
            text_str(&text, "CRASH: the detailed report did not finish in 20 s; the lines above are what was recorded\n");
            write_text(&text);
        }
        write_dump();
        SetEvent(dump_done);
        if (!detail_finished || overflow) end_process(request_code());
        Sleep(INFINITE);
    }
}

static __attribute__((noreturn)) void report_exception(EXCEPTION_POINTERS *info, const char *note) {
    const DWORD self = GetCurrentThreadId();
    const DWORD code = info->ExceptionRecord->ExceptionCode;
    if (InterlockedCompareExchange(&reporting, 1, 0)) {
        if (owner_thread == self) {
            Text text;
            text_init(&text, line, sizeof(line));
            text_str(&text, "CRASH: a second fault on the crashing thread while it was reported, ");
            put_fault(&text, info->ExceptionRecord);
            text_str(&text, ", rip ");
            text_hex(&text, info->ContextRecord->Rip);
            text_char(&text, '\n');
            write_text(&text);
            if (watchdog) SetEvent(detail_done);
            else end_process(request_code());
            WaitForSingleObject(dump_done, DUMP_TIMEOUT_MS);
            end_process(request_code());
        }
        for (;;) Sleep(INFINITE);
    }
    owner_thread = self;
    request = info;
    request_note = note;
    sk_log_mark_crash();
    if (code == CODE_STACK_OVERFLOW && watchdog) {
        /* Almost no stack is left: the crash thread writes everything. */
        overflow = 1;
        SetEvent(begin_event);
        for (;;) Sleep(INFINITE);
    }
    write_emergency_line(info, note, self);
    if (watchdog) SetEvent(begin_event);
    write_report(info, note);
    if (watchdog) {
        SetEvent(detail_done);
        WaitForSingleObject(dump_done, DUMP_TIMEOUT_MS);
    }
    end_process(request_code());
}

void sk_crash_guard_report_here(const char *what, uint32_t code, uint32_t exit_code) {
    CONTEXT context;
    EXCEPTION_RECORD record;
    EXCEPTION_POINTERS pointers = {&record, &context};
    memset(&record, 0, sizeof(record));
    RtlCaptureContext(&context);
    record.ExceptionCode = code;
    record.ExceptionAddress = (PVOID)(uintptr_t)context.Rip;
    exit_override = exit_code;
    report_exception(&pointers, what);
}

void sk_crash_guard_on_fault(void *exception_pointers) {
    EXCEPTION_POINTERS *info = (EXCEPTION_POINTERS *)exception_pointers;
    if (!info || !fatal_code(info->ExceptionRecord->ExceptionCode) || IsDebuggerPresent()) return;
    report_exception(info, NULL);
}

static LONG WINAPI unhandled(EXCEPTION_POINTERS *info) { report_exception(info, "no handler took this exception"); }

int sk_crash_guard_verify(void) {
    const LPTOP_LEVEL_EXCEPTION_FILTER previous = SetUnhandledExceptionFilter(unhandled);
    if (previous == unhandled) return 0;
    Text text;
    text_init(&text, filter_line, sizeof(filter_line));
    text_str(&text, "Crash diagnostics: the unhandled-exception filter had been replaced");
    if (previous) {
        text_str(&text, " by ");
        describe(&text, (uintptr_t)previous);
    }
    text_str(&text, "; restored\n");
    write_text(&text);
    return 1;
}

static void on_abort(int signal_number) {
    (void)signal_number;
    sk_crash_guard_report_here("abort() was called", 0x40000015u, 3);
}

void sk_crash_guard_install(const SkCrashHooks *installed) {
    if (installed) hooks = *installed;
    start_tick = GetTickCount64();
    const HMODULE exe = GetModuleHandleW(NULL);
    const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)((const char *)exe + ((const IMAGE_DOS_HEADER *)exe)->e_lfanew);
    exe_base = (uintptr_t)exe;
    exe_end = exe_base + nt->OptionalHeader.SizeOfImage;
    char exe_path[MAX_PATH];
    if (GetModuleFileNameA(NULL, exe_path, sizeof(exe_path))) {
        const char *name = strrchr(exe_path, '\\');
        snprintf(exe_name, sizeof(exe_name), "%s", name ? name + 1 : exe_path);
    }
    const HMODULE dbghelp = LoadLibraryExW(L"dbghelp.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    write_minidump = dbghelp ? (WriteDump)(void *)GetProcAddress(dbghelp, "MiniDumpWriteDump") : NULL;
    begin_event = CreateEventW(NULL, FALSE, FALSE, NULL);
    detail_done = CreateEventW(NULL, TRUE, FALSE, NULL);
    dump_done = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (begin_event && detail_done && dump_done)
        watchdog = CreateThread(NULL, 256 * 1024, watchdog_main, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    SetUnhandledExceptionFilter(unhandled);
    signal(SIGABRT, on_abort);
    sk_log_write_direct("Crash diagnostics: report, crash.txt and minidump next to this log\n");
}
