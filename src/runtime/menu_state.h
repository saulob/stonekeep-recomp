#pragma once

#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The game's menu screen function (0x45D0DE) runs between these: set while any menu or submenu is up. */
int sk_game_menu_open(void);

typedef struct {
    int first, selected, editing, caret;
    char names[3][257];
} sk_menu_rows;

/* The edit routine replaces the initial 256-byte buffer with a string-sized allocation. */
static inline int sk_menu_copy_name(char out[257], const char* text, int capacity) {
    if (!text || capacity < 1 || capacity > 256) return 0;
    memcpy(out, text, (size_t)capacity);
    out[capacity] = 0;
    return 1;
}

void sk_menu_reset_rows(void);
void sk_menu_stage_rows(const sk_menu_rows* rows);
int sk_menu_begin_present(void);
void sk_menu_end_present(void);
int sk_menu_take_saved_slot(void);

#ifdef __cplusplus
}
#endif
