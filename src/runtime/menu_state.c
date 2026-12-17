#include "menu_state.h"

#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#include "dos32.h"
#include "recomp_types.h"

static atomic_int g_menus_up;
static atomic_int g_saved_slot = -1;

void sk_menu_session(void (*lifted)(void));
void sk_menu_rows_drawn(void);
void sk_menu_save_result(void);

void sk_menu_session(void (*lifted)(void)) {
    sk_menu_reset_rows();
    atomic_fetch_add(&g_menus_up, 1);
    lifted();
    atomic_fetch_sub(&g_menus_up, 1);
}

int sk_game_menu_open(void) { return atomic_load(&g_menus_up) > 0; }

static int word(uint32_t address) { return *(const int16_t*)dos32_mem(address); }

/* 0x408EFF allocates three controls per row. Copy their live text on the guest thread before the menu frees it. */
void sk_menu_rows_drawn(void) {
    sk_menu_rows rows = {0};
    rows.first = word(0x6388BE);
    rows.selected = word(0x6388C0);
    rows.editing = word(0x5CA4B8) == 0 && word(0x6388C6) == 10;
    if (rows.first < 0 || rows.first > 17) return;
    for (uint32_t i = 0; i < 3; ++i) {
        uint32_t address;
        const uint32_t control = 0x5CA2A8u + i * 0x42u;
        memcpy(&address, dos32_mem(control + 16), sizeof address);
        const int capacity = word(control + 20);
        if (address < 0x1000 || address > 0x06000000u - 256) return;
        if ((int)i == rows.selected) rows.caret = word(control + 10);
        if (!sk_menu_copy_name(rows.names[i], (const char*)dos32_mem(address), capacity)) return;
    }
    sk_menu_stage_rows(&rows);
}

void sk_menu_save_result(void) {
    const int first = word(0x6388BE), row = word(0x6388C0);
    if ((g_eax & 0xffffu) && first >= 0 && first <= 17 && row >= 0 && row < 3)
        atomic_store(&g_saved_slot, first + row);
}

int sk_menu_take_saved_slot(void) { return atomic_exchange(&g_saved_slot, -1); }
