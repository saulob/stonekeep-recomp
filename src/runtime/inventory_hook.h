/* The original inventory screen (0x4380E3) on the game thread: tools/run_lift.py overrides its entry (sk_inventory_screen)
 * and hooks the call that reads the pointer in its loop (sk_inventory_loop, 0x438356). The loop publishes the inventory
 * read there and, while the Modern Inventory panel is up, makes the panel's clicks and keeps the screen's own away. */
#ifndef SK_INVENTORY_HOOK_H
#define SK_INVENTORY_HOOK_H

#include <stdint.h>

#include "inventory.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The screen is up; `visit` counts its openings. */
int sk_inventory_screen_active(uint32_t* visit);
/* The campaign's first lesson (inv_lesson_t): the script that starts it is overridden (sk_inventory_lesson, 0x43F862) and
 * the screen it opens by itself stays classic. `over` is 1 once, when that screen ends; `reset` forgets a lesson whose
 * screen never came. */
int sk_inventory_lesson_screen(void);
int sk_inventory_lesson_over(void);
void sk_inventory_lesson_reset(void);
/* The panel owns the screen's input. */
void sk_inventory_engage(int on);
/* The last snapshot the screen's loop read; returns its serial (0 when none was published this visit). */
uint32_t sk_inventory_acquire(inv_snapshot_t* out);
/* Replaces whatever was still queued. */
void sk_inventory_submit(const inv_queue_t* q);
int sk_inventory_busy(void);
/* How the last exchange ended (inv_result), once; INV_RESULT_NONE when there is no news. */
int sk_inventory_result(void);
void sk_inventory_set_log(void (*log)(const char* line));

#ifdef __cplusplus
}
#endif

#endif
