#ifndef STONEKEEP_CRASH_REPORT_H
#define STONEKEEP_CRASH_REPORT_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* A fatal fault writes one CRASH REPORT block: to this session's log and to stonekeep_NNN.crash.txt beside it (the header
 * below, then the host's context: paths, settings, the guest's registers and routine, the combat state), and a minidump
 * stonekeep_NNN.dmp. Adapted from Odin Sphere's crash_report.h. */
#define CRASH_REPORT_RULE "============================================================\n"
enum { CRASH_REPORT_MAX_PARAMETERS = 15 };

typedef struct {
    const char *event;      /* "Windows unhandled exception", "Linux fatal signal" */
    const char *reason;     /* why the port stopped itself (abort(), a pure call), or NULL */
    const char *version;
    const char *game_build; /* NULL before the build is known */
    uint64_t uptime_ms;
    int signal;             /* POSIX; 0 for a Windows exception */
    int signal_code;
    uint32_t code;          /* Windows exception code */
    uint32_t flags;
    uint64_t address;       /* the faulting instruction */
    const char *location;   /* address as module+offset or guest offset; NULL when unknown */
    uint32_t parameter_count;
    uint64_t parameters[CRASH_REPORT_MAX_PARAMETERS];
    int has_referenced_address;
    uint64_t referenced_address;
    uint64_t thread_id;
    uint64_t process_id;
    const char *session;    /* stonekeep_007, NULL before the log exists */
    const char *original;   /* the original game build: id and executable hash, NULL when not known yet */
    const char *context;    /* lines the host adds after the header (paths, settings, guest state), or NULL */
} CrashReport;

/* "ACCESS_VIOLATION" for 0xC0000005; NULL outside the table. */
const char *crash_exception_name(uint32_t code);
const char *crash_signal_name(int signal);

/* The minidump path for a session log: its path with .dmp, "_N" before it from attempt 2 (a second dump of one session);
 * 0 when it does not fit. */
int crash_dump_path(char *out, size_t size, const char *log_path, int attempt);

/* Writes the opening of the block; NUL-terminated when size is not 0. Returns the characters written. */
size_t crash_report_format(const CrashReport *report, char *out, size_t size);

#ifdef __cplusplus
}
#endif
#endif
