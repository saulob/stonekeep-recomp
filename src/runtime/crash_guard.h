/* What happens to a fault nothing recovers (crash_guard.c on Windows, crash_guard_posix.c on Linux, text report only).
 * Windows, adapted from Alienation's crash_guard. The crashing thread writes
 * a one-line report from static memory first; the full report (core/crash_report.h, the host's context, registers, the
 * code addresses on the stack), stonekeep_NNN.crash.txt and a minidump (stonekeep_NNN.dmp) follow under a watchdog, so a
 * lock held elsewhere cannot hide the crash. The process ends with the exception code.
 *
 * dos32 installs a vectored handler of its own that reports a guest fault to stderr and ends the process. It calls
 * dos32_on_fault first (third_party/pcrecomp/PATCHES.md), which is sk_crash_guard_on_fault: one handler, one report. */
#ifndef STONEKEEP_CRASH_GUARD_H
#define STONEKEEP_CRASH_GUARD_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SK_CRASH_FATAL_STOP 0xE0000023u

typedef struct {
    const char *version;  /* the port's version */
    const char *build;    /* the port's build, or NULL */
    /* "Original game: ..." for the report (edition and executable hash); NULL until the game is known. */
    const char *(*original)(void);
    /* Lines the host adds to the report: effective paths, relevant settings, the guest's registers and routine, the
     * combat context. Called on the crashing thread; returns the characters written. */
    size_t (*context)(char *out, size_t size);
} SkCrashHooks;

/* Installs the unhandled-exception filter, the abort handlers and the crash thread. The log must exist. */
void sk_crash_guard_install(const SkCrashHooks *hooks);

/* dos32_on_fault: a fatal hardware exception on any thread. Does not return when it reports. */
void sk_crash_guard_on_fault(void *exception_pointers);

/* Ends the process after reporting a failure that is not a hardware exception (abort(), std::terminate): `code` names it in
 * the report and the process ends with `exit_code`. */
__attribute__((noreturn)) void sk_crash_guard_report_here(const char *what, uint32_t code, uint32_t exit_code);

/* Puts the filter back when a library replaced it; 1 when it had been replaced. */
int sk_crash_guard_verify(void);

/* The name of an exception code: "access violation". */
const char *sk_crash_code_name(uint32_t code);

#ifdef __cplusplus
}
#endif
#endif
