#include "menu_state.h"

#include <stdatomic.h>

static atomic_int g_menus_up;

void sk_menu_session(void (*lifted)(void));

void sk_menu_session(void (*lifted)(void)) {
    atomic_fetch_add(&g_menus_up, 1);
    lifted();
    atomic_fetch_sub(&g_menus_up, 1);
}

int sk_game_menu_open(void) { return atomic_load(&g_menus_up) > 0; }
