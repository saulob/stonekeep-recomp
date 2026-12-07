/* The session log for code that cannot call C++ or take a lock: the crash reporter. */
#ifndef STONEKEEP_LOG_C_H
#define STONEKEEP_LOG_C_H

#ifdef __cplusplus
extern "C" {
#endif

/* Appends to the session log with the operating system's own calls, bypassing stdio; 0 before the log exists.
 * Safe from an exception handler. */
int sk_log_write_direct(const char *text);
/* The session log's path, "" before it exists. */
const char *sk_log_session_path(void);
/* A crash was reported: the log is kept whatever the Detailed logging setting says. */
void sk_log_mark_crash(void);
int sk_log_crash_marked(void);
void sk_log_flush(void);

#ifdef __cplusplus
}
#endif
#endif
