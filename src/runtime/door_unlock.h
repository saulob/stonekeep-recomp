/* Unlock All Doors in the guest: the lifted door routine 0x41CE8B calls sk_door_authorize right after the party cell's
 * callback answered whether the door may open (0x41CEC2, AX). The callback has run with every effect it has; only a refusal
 * door_decide calls DOOR_UNLOCKED becomes a yes, and the routine then opens the door as it does with the key. */
#ifndef SK_DOOR_UNLOCK_H
#define SK_DOOR_UNLOCK_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    SK_DOOR_X_VA = 0x69C41A, /* words the routine copies from the party before asking */
    SK_DOOR_Y_VA = 0x69C41C,
    SK_DOOR_DIR_VA = 0x69C402,
    SK_DOOR_CALLBACK_VA = 0x699DF4, /* dword: the party cell's callback */
    SK_CELL_CALLBACKS_VA = 0x4EF16A,
    SK_ROW_OFFSETS_VA = 0x699DF8,   /* words: cell index of each row's first cell */
    SK_GRID_POINTER_VA = 0x4ECD0D,
    SK_MAP_WIDTH_VA = 0x69C4F4,
    SK_MAP_HEIGHT_VA = 0x69C4F2,
    SK_FLOOR_VA = 0x69C6A0,
    SK_CELL_BYTES = 21,
    SK_CELL_WALLS = 2,
    SK_CELL_CODE = 7,
    SK_CELL_LOCK = 9,
    SK_CELL_KEY = 0x0B
};

/* Called with one line for each door refusal the cheat looked at (not for repeats of the same one). */
void sk_door_set_log(void (*log)(const char* line));

/* The hook at 0x41CEC2 (tools/run_lift.py CALL_HOOKS). */
void sk_door_authorize(void);

#ifdef __cplusplus
}
#endif

#endif
