#include "door_policy.h"

#include <stdatomic.h>

/* Every door side of every floor whose cell has one of these codes refuses only on its lock word, without side effects
 * (tools/unicorn/sk_doors.py); tests/test_unicorn.py proves the list against SK.EXE. */
static const short k_lock_codes[] = { 2,   3,   88,  98,  99,  100, 101, 102, 103, 104, 106, 107, 128, 129, 147, 148,
                                      149, 150, 151, 170, 191, 250, 274, 275, 285, 286, 364, 373, 374, 375, 392, 488 };

#define LOCK_CODES ((int)(sizeof k_lock_codes / sizeof k_lock_codes[0]))
#define LOCKED_WORD (-1)

int door_lock_code(int code) {
    for (int i = 0; i < LOCK_CODES; i++)
        if (k_lock_codes[i] == code) return 1;
    return 0;
}

int door_lock_code_count(void) { return LOCK_CODES; }
int door_lock_code_at(int index) { return index >= 0 && index < LOCK_CODES ? k_lock_codes[index] : -1; }

door_verdict_t door_decide(const door_ask_t* a) {
    if (!a->enabled || a->answer) return DOOR_ORIGINAL;
    if (!a->closed_door_ahead || !a->own_callback) return DOOR_PROTECTED_CONTEXT;
    if (!door_lock_code(a->code)) return DOOR_PROTECTED_SCRIPT;
    return a->lock_word == LOCKED_WORD ? DOOR_UNLOCKED : DOOR_PROTECTED_STATE;
}

const char* door_verdict_text(door_verdict_t v) {
    switch (v) {
    case DOOR_ORIGINAL: return "original answer";
    case DOOR_UNLOCKED: return "unlocked";
    case DOOR_PROTECTED_SCRIPT: return "protected: the cell's script refuses it (story or scripted door)";
    case DOOR_PROTECTED_STATE: return "protected: refused although its lock word is open";
    case DOOR_PROTECTED_CONTEXT: return "protected: not the party's own closed door";
    default: return "?";
    }
}

static atomic_int g_enabled;
static atomic_uint g_counts[DOOR_VERDICT_COUNT];

void door_unlock_set(int on) { atomic_store(&g_enabled, on != 0); }
int door_unlock_enabled(void) { return atomic_load(&g_enabled); }

void door_count(door_verdict_t v) {
    if (v >= 0 && v < DOOR_VERDICT_COUNT) atomic_fetch_add(&g_counts[v], 1u);
}

door_stats_t door_stats(void) {
    door_stats_t s = { 0 };
    for (int v = 0; v < DOOR_VERDICT_COUNT; v++) {
        const unsigned n = atomic_load(&g_counts[v]);
        if (v == DOOR_UNLOCKED) s.unlocked = n;
        else if (v != DOOR_ORIGINAL) s.protected_[v] = n;
        if (v != DOOR_ORIGINAL) s.asked += n;
    }
    return s;
}
