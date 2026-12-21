#include "inventory_hook.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "dos32.h"
#include "recomp_types.h"

#ifdef _WIN32
#include <windows.h>
static SRWLOCK g_lock = SRWLOCK_INIT;
#define LOCK() AcquireSRWLockExclusive(&g_lock)
#define UNLOCK() ReleaseSRWLockExclusive(&g_lock)
#else
#include <pthread.h>
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
#define LOCK() pthread_mutex_lock(&g_lock)
#define UNLOCK() pthread_mutex_unlock(&g_lock)
#endif

#define GUEST_FIRST 0x1000u
#define GUEST_END (0x04000000u - 0x10000u)
#define CLICK_PENDING_OFFSET 0x10u /* [ebp-0x10] of 0x4380E3: a key's click, cleared at the top of each loop */

void sk_inventory_screen(void (*lifted)(void));
void sk_inventory_loop(void);
void sk_inventory_lesson(void (*lifted)(void));
void sub_0042C14D(void); /* a cell's field: the lesson's script keeps its one-time mark there */

static atomic_int g_active, g_engaged, g_busy, g_result;
static atomic_uint g_visit;
static void (*g_log)(const char* line);

/* Shared with the presenter under the lock. */
static inv_lesson_t g_lesson;
static int g_lesson_over;
static inv_snapshot_t g_published;
static uint32_t g_serial;
static inv_queue_t g_submitted;
static int g_submitted_new;

/* The game thread's own. */
static inv_snapshot_t g_read;
static inv_queue_t g_queue;

void sk_inventory_set_log(void (*log)(const char* line)) { g_log = log; }

static const uint8_t* guest(void* user, uint32_t va, uint32_t size) {
    (void)user;
    if (va < GUEST_FIRST || size == 0 || (uint64_t)va + size > GUEST_END) return NULL;
    return dos32_mem(va);
}

static void put_word(uint32_t va, int value) { *(int16_t*)dos32_mem(va) = (int16_t)value; }

/* Calls a lifted function on the game thread as the original code would, its registers restored afterwards. */
static uint32_t guest_call(void (*function)(void), uint32_t ax, uint32_t dx, uint32_t bx, uint32_t cx, const uint32_t* args, int count) {
    const uint32_t kept[8] = { g_eax, g_ebx, g_ecx, g_edx, g_esi, g_edi, g_ebp, g_esp }, caller = g_cur_func;
    g_eax = ax, g_edx = dx, g_ebx = bx, g_ecx = cx;
    for (int i = count - 1; i >= -1; --i) {
        g_esp -= 4;
        MEM32(g_esp) = i >= 0 ? args[i] : RECOMP_RETADDR;
    }
    function();
    const uint32_t result = g_eax;
    g_eax = kept[0], g_ebx = kept[1], g_ecx = kept[2], g_edx = kept[3];
    g_esi = kept[4], g_edi = kept[5], g_ebp = kept[6], g_esp = kept[7];
    g_cur_func = caller;
    return result;
}

#define LESSON_FIELD 4
#define LESSON_CELL_Y 0x10
#define LESSON_CELL_X 3

static int lesson_marked(void) { return (guest_call(sub_0042C14D, LESSON_FIELD, LESSON_CELL_Y, LESSON_CELL_X, 0, NULL, 0) & 0xFFFFu) != 0; }

void sk_inventory_lesson(void (*lifted)(void)) {
    const int first = !lesson_marked();
    lifted();
    if (!first || !lesson_marked()) return;
    LOCK();
    inv_lesson_started(&g_lesson);
    UNLOCK();
    if (g_log) g_log("inventory: the first lesson started");
}

int sk_inventory_lesson_screen(void) {
    LOCK();
    const int up = g_lesson.state == INV_LESSON_SCREEN;
    UNLOCK();
    return up;
}

int sk_inventory_lesson_over(void) {
    LOCK();
    const int over = g_lesson_over;
    g_lesson_over = 0;
    UNLOCK();
    return over;
}

void sk_inventory_lesson_reset(void) {
    LOCK();
    inv_lesson_reset(&g_lesson);
    UNLOCK();
}

static void reset_exchange(void) {
    LOCK();
    memset(&g_submitted, 0, sizeof g_submitted);
    g_submitted_new = 0;
    g_published.valid = 0;
    g_serial = 0;
    UNLOCK();
    memset(&g_queue, 0, sizeof g_queue);
    atomic_store(&g_busy, 0);
}

void sk_inventory_screen(void (*lifted)(void)) {
    reset_exchange();
    atomic_fetch_add(&g_visit, 1);
    LOCK();
    inv_lesson_screen_opened(&g_lesson);
    UNLOCK();
    atomic_store(&g_active, 1);
    lifted();
    atomic_store(&g_active, 0);
    LOCK();
    if (inv_lesson_screen_closed(&g_lesson)) g_lesson_over = 1;
    UNLOCK();
    reset_exchange();
}

void sk_inventory_loop(void) {
    if (!atomic_load(&g_active)) return;
    const nav_memory_t memory = { guest, NULL };
    inv_read(&memory, &g_read);
    LOCK();
    g_published = g_read;
    g_serial++;
    if (g_submitted_new) {
        g_queue = g_submitted;
        g_submitted_new = 0;
    }
    UNLOCK();
    if (!atomic_load(&g_engaged)) {
        memset(&g_queue, 0, sizeof g_queue);
        atomic_store(&g_busy, 0);
        return;
    }
    inv_click_t click;
    const int pending = inv_queue_pending(&g_queue);
    const int exchange = g_queue.op.kind != INV_OP_NONE;
    const int clicked = inv_queue_next(&g_queue, &g_read, &click);
    if (exchange && g_queue.op.kind == INV_OP_NONE) {
        atomic_store(&g_result, g_queue.result);
        if (g_log) {
            char line[64];
            snprintf(line, sizeof line, "inventory: exchange ended (result %d)", g_queue.result);
            g_log(line);
        }
    }
    if (clicked) {
        if (click.scroll >= 0) put_word(INV_BACKPACK_SCROLL_VA, click.scroll);
        put_word(INV_CLICK_CODE_VA, click.code);
        g_eax = (g_eax & 0xFFFF0000u) | 1u;
    } else {
        if (pending && !exchange && g_log) g_log("inventory: a queued action no longer fits the inventory and was dropped");
        g_eax &= 0xFFFF0000u;
        put_word(g_ebp - CLICK_PENDING_OFFSET, 0);
    }
    atomic_store(&g_busy, inv_queue_pending(&g_queue));
}

int sk_inventory_screen_active(uint32_t* visit) {
    if (visit) *visit = atomic_load(&g_visit);
    return atomic_load(&g_active);
}

void sk_inventory_engage(int on) { atomic_store(&g_engaged, on != 0); }

uint32_t sk_inventory_acquire(inv_snapshot_t* out) {
    LOCK();
    const uint32_t serial = g_published.valid ? g_serial : 0;
    if (serial) *out = g_published;
    UNLOCK();
    if (!serial) out->valid = 0;
    return serial;
}

void sk_inventory_submit(const inv_queue_t* q) {
    LOCK();
    g_submitted = *q;
    g_submitted_new = 1;
    UNLOCK();
    atomic_store(&g_busy, inv_queue_pending(q));
}

int sk_inventory_result(void) { return atomic_exchange(&g_result, INV_RESULT_NONE); }

int sk_inventory_busy(void) { return atomic_load(&g_busy); }
