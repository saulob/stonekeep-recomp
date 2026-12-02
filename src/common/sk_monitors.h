/* The monitors the Monitor setting numbers: the primary first, then the system's order (Trespasser's jpt_monitors). */
#ifndef SK_MONITORS_H
#define SK_MONITORS_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SK_MAX_MONITORS 16

typedef struct {
    HMONITOR handle;
    RECT bounds, work;
    int primary;
    char device[32];
    char name[128];
} sk_monitor_t;

int sk_list_monitors(sk_monitor_t* out, int cap);
/* The monitor a 1-based setting names, the primary one when it names none. 0 when no monitor is found. */
int sk_find_monitor(int setting, sk_monitor_t* out);

#ifdef __cplusplus
}
#endif

#endif
