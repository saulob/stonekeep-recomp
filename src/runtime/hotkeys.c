#include "hotkeys.h"

#include <stdio.h>

typedef struct {
    sk_key_action_t action;
    unsigned vk;
    int alt;  /* needs Alt held; an entry without it fires with or without Alt */
    int once; /* the first press only: neither release nor auto-repeat */
    const char* label;
} hotkey_t;

/* The one list of hotkeys: the key policy and the F10 menu's labels both read it. */
static const hotkey_t k_hotkeys[] = {
    {SK_KEY_MAP, SK_VK_F1, 0, 1, "F1"},
    {SK_KEY_FULLSCREEN, SK_VK_F11, 0, 1, "F11"},
    {SK_KEY_FULLSCREEN, SK_VK_RETURN, 1, 1, "Alt+Enter"},
    /* F10 alone is Windows' menu-bar key: its key-up must never reach DefWindowProc either. */
    {SK_KEY_MENU, SK_VK_F10, 0, 1, "F10"},
    {SK_KEY_FRAME_COUNTER, SK_VK_F6, 0, 1, "F6"},
    {SK_KEY_SCENE_CAPTURE, SK_VK_F8, 1, 1, "Alt+F8"},
    {SK_KEY_VIVID, SK_VK_F9, 0, 1, "F9"},
    {SK_KEY_NEXT_FILTER, SK_VK_F12, 0, 1, "F12"},
    {SK_KEY_SYSTEM, SK_VK_F4, 1, 0, "Alt+F4"},
};

sk_key_action_t sk_key_policy(unsigned msg, unsigned vk, int repeat, int alt) {
    const int down = msg == SK_MSG_KEYDOWN || msg == SK_MSG_SYSKEYDOWN;
    if (msg != SK_MSG_KEYDOWN && msg != SK_MSG_KEYUP && msg != SK_MSG_SYSKEYDOWN && msg != SK_MSG_SYSKEYUP)
        return SK_KEY_TO_GAME;
    for (unsigned i = 0; i < sizeof k_hotkeys / sizeof k_hotkeys[0]; ++i) {
        const hotkey_t* h = &k_hotkeys[i];
        if (h->vk != vk || (h->alt && !alt)) continue;
        if (!h->once) return h->action;
        return down && !repeat ? h->action : SK_KEY_DROP;
    }
    return SK_KEY_TO_GAME;
}

int sk_hotkey_label(sk_key_action_t action, char* out, int size) {
    int n = 0;
    if (size <= 0) return 0;
    out[0] = 0;
    for (unsigned i = 0; i < sizeof k_hotkeys / sizeof k_hotkeys[0]; ++i) {
        const hotkey_t* h = &k_hotkeys[i];
        if (h->action != action) continue;
        const char* sep = n ? ", " : "";
        const int wrote = snprintf(out + n, (size_t)(size - n), "%s%s", sep, h->label);
        if (wrote < 0 || wrote >= size - n) {
            out[n] = 0;
            break;
        }
        n += wrote;
    }
    return n;
}

int sk_key_passes_menu(sk_key_action_t action) {
    return action == SK_KEY_FULLSCREEN || action == SK_KEY_SYSTEM || action == SK_KEY_FRAME_COUNTER;
}

int sk_key_is_synthetic(unsigned vk, unsigned scancode) {
    enum { VK_GAMEPAD_FIRST = 0xC3, VK_GAMEPAD_LAST = 0xDA };
    return scancode == 0 || (vk >= VK_GAMEPAD_FIRST && vk <= VK_GAMEPAD_LAST);
}
