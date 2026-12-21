#include "journal_state.h"

#include <stdatomic.h>
#include <stdio.h>

static atomic_int g_depth, g_page;
static atomic_uint g_visit, g_flips;
static void (*g_log)(const char* line);

static void say(const char* text, uint32_t visit, int page) {
    char line[160];
    if (!g_log) return;
    snprintf(line, sizeof line, "journal: %s (page %d, opening %u)", text, page, visit);
    g_log(line);
}

void sk_journal_set_log(void (*log)(const char* line)) { g_log = log; }

void sk_journal_reset(void) {
    atomic_store(&g_depth, 0);
    atomic_store(&g_page, 0);
    atomic_store(&g_visit, 0);
    atomic_store(&g_flips, 0);
}

void sk_journal_enter(int page) {
    if (page < 0 || page >= SK_JOURNAL_PAGES) page = 0;
    if (atomic_fetch_add(&g_depth, 1) != 0) return;
    atomic_store(&g_page, page);
    atomic_store(&g_flips, 0);
    say("the game's own screen opened", atomic_fetch_add(&g_visit, 1) + 1, page);
}

void sk_journal_leave(void) {
    int depth = atomic_load(&g_depth);
    while (depth > 0 && !atomic_compare_exchange_weak(&g_depth, &depth, depth - 1)) {
    }
    if (depth == 1) say("closed", atomic_load(&g_visit), atomic_load(&g_page));
}

int sk_journal_screen_active(uint32_t* visit, int* page) {
    if (visit) *visit = atomic_load(&g_visit);
    if (page) *page = atomic_load(&g_page);
    return atomic_load(&g_depth) > 0;
}

void sk_journal_note_flip(void) {
    if (atomic_load(&g_depth) > 0) atomic_fetch_add(&g_flips, 1);
}

uint32_t sk_journal_flips(void) { return atomic_load(&g_flips); }
