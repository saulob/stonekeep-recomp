#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* The game's menu screen function (0x45D0DE) runs between these: set while any menu or submenu is up. */
int sk_game_menu_open(void);

#ifdef __cplusplus
}
#endif
