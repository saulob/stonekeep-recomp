#include "menu_state.h"

#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#include "dos32.h"
#include "recomp_types.h"

static atomic_int g_menus_up;
static atomic_int g_saved_slot = -1;
static int (*g_begin)(int slot);
static int (*g_finish)(int slot, int written);

void sk_menu_session(void (*lifted)(void));
void sk_menu_slot_click(void (*lifted)(void));
void sk_menu_save_slot(void (*lifted)(void));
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

void sk_menu_set_slot_guard(int (*begin)(int slot), int (*finish)(int slot, int written)) {
    g_begin = begin;
    g_finish = finish;
}

static void push(uint32_t value) {
    g_esp -= 4;
    memcpy(dos32_mem(g_esp), &value, sizeof value);
}

/* The game's own "Unable to save game." prompt, as 0x430B84 shows it. Not dos32_call: it waits for a key, which needs IRQs. */
static void tell_save_failed(void) {
    const uint32_t esp = g_esp;
    push(0x4E11E6);
    push(0);
    push(RECOMP_RETADDR);
    recomp_lookup(0x41B000)();
    g_esp = esp;
}

void sk_menu_save_slot(void (*lifted)(void)) {
    const int slot = word(0x6388BE) + word(0x6388C0);
    if (!g_begin || !g_finish) {
        lifted();
        return;
    }
    const int begun = g_begin(slot);
    int written = 0, saved = 0;
    if (begun) {
        lifted();
        written = (g_eax & 0xffffu) != 0;
        saved = g_finish(slot, written);
    } else {
        g_esp += 4;
    }
    if (!saved) {
        memset(dos32_mem(0x4E4344), 0xFF, 4); /* 0x40A014 empties the slot named here after a failed save */
        if (!begun || written) tell_save_failed();
    }
    g_eax = saved != 0;
}

/* A click read in the same tick as the Enter that saved reaches 0x408219 with the screen already closing (0x10) and no
 * active field, which it would follow as a pointer. Answer its own "no field hit", as the hover code 0x409753 skips it. */
void sk_menu_slot_click(void (*lifted)(void)) {
    const int state = word(0x6388C6);
    uint32_t active;
    memcpy(&active, dos32_mem(0x5CA418), sizeof active);
    if (word(0x69C64C) == 7 && state != 10 && state != 11 && !active) {
        g_eax = 0;
        g_esp += 4;
        return;
    }
    lifted();
}

int sk_menu_take_saved_slot(void) { return atomic_exchange(&g_saved_slot, -1); }
