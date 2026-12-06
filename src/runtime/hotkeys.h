/* The runtime's hotkeys, ahead of the game's keyboard (Trespasser's key_policy). Every other key is the game's. */
#ifndef SK_HOTKEYS_H
#define SK_HOTKEYS_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SK_KEY_TO_GAME,
    SK_KEY_DROP,          /* the hotkey's release or auto-repeat: neither the game's nor Windows' */
    SK_KEY_SYSTEM,        /* Alt+F4: Windows closes the window */
    SK_KEY_FULLSCREEN,    /* F11, Alt+Enter */
    SK_KEY_MENU,          /* F10 */
    SK_KEY_FRAME_COUNTER, /* F6 */
    SK_KEY_VIVID,         /* F9 */
    SK_KEY_NEXT_FILTER,   /* F12 */
    SK_KEY_SCENE_CAPTURE, /* Alt+F8 */
    SK_KEY_MAP            /* F1: the waypoint map, which SK.EXE's key handler (0x422581) leaves unused */
} sk_key_action_t;

enum { SK_MSG_KEYDOWN = 0x100, SK_MSG_KEYUP = 0x101, SK_MSG_SYSKEYDOWN = 0x104, SK_MSG_SYSKEYUP = 0x105 };
enum { SK_VK_RETURN = 0x0D, SK_VK_F1 = 0x70, SK_VK_F4 = 0x73, SK_VK_F6 = 0x75, SK_VK_F8 = 0x77, SK_VK_F9 = 0x78, SK_VK_F10 = 0x79,
       SK_VK_F11 = 0x7A, SK_VK_F12 = 0x7B };

sk_key_action_t sk_key_policy(unsigned msg, unsigned vk, int repeat, int alt);

/* The keys that trigger `action` as the F10 menu shows them: "F11, Alt+Enter". Returns the length; empty for an
 * action with no key. */
int sk_hotkey_label(sk_key_action_t action, char* out, int size);

/* Windows' own key messages for an Xbox controller (VK_GAMEPAD_*) and any key message without a scan code: no
 * keyboard key, yet the game would read them as a press (E0 00), which ends a movie. */
int sk_key_is_synthetic(unsigned vk, unsigned scancode);

/* With the F10 menu open every key is the menu's, except these. */
int sk_key_passes_menu(sk_key_action_t action);

#ifdef __cplusplus
}
#endif

#endif
