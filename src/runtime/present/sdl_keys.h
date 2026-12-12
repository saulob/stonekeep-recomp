/* SDL scancodes (USB HID usages) as the presenter's Windows code paths know keys: set-1 make codes for the game, virtual
 * key codes for the hotkeys, the F10 menu and the map. No SDL headers: the tests read the tables on any system. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* The set-1 make code (0xE0 in bits 8-15 for an extended key); 0 for a key the PC keyboard does not have. */
int sk_sdl_set1(int scancode);
/* The Windows virtual key a US layout gives the same key (VK_CONTROL, VK_SHIFT, VK_MENU for either side); 0 when none. */
unsigned sk_sdl_vk(int scancode);

#ifdef __cplusplus
}
#endif
