#include "hotkeys.h"

static sk_key_action_t once(int down, int repeat, sk_key_action_t action) {
    return down && !repeat ? action : SK_KEY_DROP;
}

sk_key_action_t sk_key_policy(unsigned msg, unsigned vk, int repeat, int alt) {
    const int down = msg == SK_MSG_KEYDOWN || msg == SK_MSG_SYSKEYDOWN;
    if (msg != SK_MSG_KEYDOWN && msg != SK_MSG_KEYUP && msg != SK_MSG_SYSKEYDOWN && msg != SK_MSG_SYSKEYUP)
        return SK_KEY_TO_GAME;
    switch (vk) {
    case SK_VK_F1: return once(down, repeat, SK_KEY_MAP);
    case SK_VK_F11: return once(down, repeat, SK_KEY_FULLSCREEN);
    case SK_VK_RETURN: return alt ? once(down, repeat, SK_KEY_FULLSCREEN) : SK_KEY_TO_GAME;
    /* F10 alone is Windows' menu-bar key: its key-up must never reach DefWindowProc either. */
    case SK_VK_F10: return once(down, repeat, SK_KEY_MENU);
    case SK_VK_F6: return once(down, repeat, SK_KEY_FRAME_COUNTER);
    case SK_VK_F8: return alt ? once(down, repeat, SK_KEY_SCENE_CAPTURE) : SK_KEY_TO_GAME;
    case SK_VK_F9: return once(down, repeat, SK_KEY_VIVID);
    case SK_VK_F12: return once(down, repeat, SK_KEY_NEXT_FILTER);
    case SK_VK_F4: return alt ? SK_KEY_SYSTEM : SK_KEY_TO_GAME;
    default: return SK_KEY_TO_GAME;
    }
}

int sk_key_passes_menu(sk_key_action_t action) {
    return action == SK_KEY_FULLSCREEN || action == SK_KEY_SYSTEM || action == SK_KEY_FRAME_COUNTER;
}

int sk_key_is_synthetic(unsigned vk, unsigned scancode) {
    enum { VK_GAMEPAD_FIRST = 0xC3, VK_GAMEPAD_LAST = 0xDA };
    return scancode == 0 || (vk >= VK_GAMEPAD_FIRST && vk <= VK_GAMEPAD_LAST);
}
