#include "gamepad.h"

#include <math.h>
#include <string.h>

#ifdef _MSC_VER
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif

const sk_pad_action_info_t sk_pad_actions[SK_PAD_ACT_COUNT] = {
    { "pad_left_click", "Left mouse button", SK_PAD_X, 1, 0 },
    { "pad_right_click", "Right mouse button", SK_PAD_A, 2, 0 },
    { "pad_skip", "Space (skip speech and movies)", SK_PAD_NONE, 0, SK_SC_SPACE },
    { "pad_escape", "Esc (game menu)", SK_PAD_START, 0, SK_SC_ESCAPE },
    { "pad_enter", "Enter (pause speech)", SK_PAD_NONE, 0, SK_SC_ENTER },
};

const char* const sk_pad_control_keys[SK_PAD_CONTROL_COUNT] = {
    "none", "a", "b", "x", "y", "lb", "rb", "lt", "rt", "back", "start", "ls", "rs",
};

const char* const sk_pad_control_names[SK_PAD_CONTROL_COUNT] = {
    "Not bound", "A", "B", "X", "Y", "LB", "RB", "LT", "RT", "View (Back)", "Menu (Start)", "Left stick click",
    "Right stick click",
};

static const unsigned k_control_bits[SK_PAD_CONTROL_COUNT] = {
    0, SK_PAD_BIT_A, SK_PAD_BIT_B, SK_PAD_BIT_X, SK_PAD_BIT_Y, SK_PAD_BIT_LB, SK_PAD_BIT_RB, 0, 0,
    SK_PAD_BIT_BACK, SK_PAD_BIT_START, SK_PAD_BIT_LS, SK_PAD_BIT_RS,
};

static const int k_arrows[4] = { SK_SC_UP, SK_SC_DOWN, SK_SC_LEFT, SK_SC_RIGHT };

/* A stick direction presses at half its travel and lets go under 30%, so a stick held near the edge does not
 * chatter; the dominant axis wins, as one arrow key at a time steps or turns on the grid. */
#define STICK_PRESS 0.5f
#define STICK_RELEASE 0.3f
#define STICK_SWITCH 0.2f

int sk_pad_control_from_key(const char* key) {
    for (int i = 0; key && i < SK_PAD_CONTROL_COUNT; i++)
        if (!strcasecmp(key, sk_pad_control_keys[i])) return i;
    return -1;
}

void sk_pad_config_defaults(sk_pad_config_t* c) {
    memset(c, 0, sizeof *c);
    c->enabled = 1;
    c->stick_deadzone = 0.24f;
    c->trigger_threshold = 0.30f;
    c->cursor_speed = 1.0f;
    for (int i = 0; i < SK_PAD_ACT_COUNT; i++) c->bind[i] = sk_pad_actions[i].default_control;
}

void sk_pad_radial(float x, float y, float deadzone, float* out_x, float* out_y) {
    const float m = sqrtf(x * x + y * y);
    if (m <= deadzone || m <= 0.0f || deadzone >= 1.0f) {
        *out_x = *out_y = 0.0f;
        return;
    }
    const float scaled = (fminf(m, 1.0f) - deadzone) / (1.0f - deadzone);
    *out_x = x / m * scaled;
    *out_y = y / m * scaled;
}

double sk_pad_cursor_speed(float magnitude, float speed) {
    /* pcrecomp's pad pointer: 0.5 + 4.5 m^2 pixels a 8 ms tick, as a rate */
    return (0.5 + 4.5 * (double)magnitude * magnitude) * 125.0 * speed;
}

static int trigger(int held, float value, float threshold) {
    return held ? value >= threshold * (2.0f / 3.0f) : value > threshold;
}

static int stick_direction(int current, float x, float y) {
    const float along[4] = { -y, y, -x, x };
    int best = 0;
    for (int i = 1; i < 4; i++)
        if (along[i] > along[best]) best = i;
    if (current) {
        const float kept = along[current - 1];
        if (kept < STICK_RELEASE) current = 0;
        else if (best != current - 1 && along[best] >= STICK_PRESS && along[best] > kept + STICK_SWITCH) current = 0;
        else return current;
    }
    return along[best] >= STICK_PRESS ? best + 1 : 0;
}

static void emit(sk_pad_output_t* out, int scancode, int down) {
    if (out->key_count < SK_PAD_MAX_KEYS) {
        out->key[out->key_count].scancode = scancode;
        out->key[out->key_count].down = down;
        out->key_count++;
    }
}

static int control_held(const sk_pad_state_t* s, const sk_pad_input_t* in, int control) {
    if (control == SK_PAD_B && s->b_consumed) return 0;
    if (control == SK_PAD_LT) return s->lt;
    if (control == SK_PAD_RT) return s->rt;
    return control > 0 && control < SK_PAD_CONTROL_COUNT && (in->buttons & k_control_bits[control]) != 0;
}

void sk_pad_update(sk_pad_state_t* s, const sk_pad_config_t* c, const sk_pad_input_t* in, double seconds,
                   int frame_w, sk_pad_output_t* out) {
    int arrows = 0, actions = 0, buttons = 0;
    memset(out, 0, sizeof *out);
    if (in && c->enabled) {
        float mx, my, cx, cy;
        s->lt = trigger(s->lt, in->lt, c->trigger_threshold);
        s->rt = trigger(s->rt, in->rt, c->trigger_threshold);
        sk_pad_radial(in->lx, in->ly, c->stick_deadzone, &mx, &my);
        if (in->menu) s->stick_locked = 1;
        else if (mx == 0.0f && my == 0.0f) s->stick_locked = 0;
        s->stick_dir = s->stick_locked ? 0 : stick_direction(s->stick_dir, mx, my);
        if (s->stick_dir) arrows |= 1 << (s->stick_dir - 1);
        const int b_down = (in->buttons & SK_PAD_BIT_B) != 0;
        if (!b_down) s->b_consumed = 0;
        else if (in->movie && !s->b_prev) s->b_consumed = 1;
        s->b_prev = b_down;
        arrows |= in->buttons & (SK_PAD_BIT_UP | SK_PAD_BIT_DOWN | SK_PAD_BIT_LEFT | SK_PAD_BIT_RIGHT);
        for (int i = 0; i < SK_PAD_ACT_COUNT; i++) {
            if (!control_held(s, in, c->bind[i])) continue;
            actions |= 1 << i;
            buttons |= sk_pad_actions[i].mouse_button;
        }
        if (s->b_consumed && in->movie) actions |= 1 << SK_PAD_ACT_ESCAPE;
        sk_pad_radial(in->rx, in->ry, c->stick_deadzone, &cx, &cy);
        if (in->menu && mx * mx + my * my > cx * cx + cy * cy) {
            cx = mx;
            cy = my;
        }
        const float m = sqrtf(cx * cx + cy * cy);
        if (m > 0.0f && seconds > 0.0) {
            const double step = sk_pad_cursor_speed(m, c->cursor_speed) * seconds * (frame_w > 0 ? frame_w : 320) / 320.0;
            out->dx = cx / m * step;
            out->dy = cy / m * step;
        }
    } else {
        s->lt = s->rt = 0;
        s->stick_dir = 0;
        s->stick_locked = s->b_consumed = s->b_prev = 0;
    }
    for (int i = 0; i < 4; i++)
        if (((s->arrows ^ arrows) >> i) & 1) emit(out, k_arrows[i], (arrows >> i) & 1);
    for (int i = 0; i < SK_PAD_ACT_COUNT; i++)
        if (sk_pad_actions[i].scancode && (((s->actions ^ actions) >> i) & 1)) emit(out, sk_pad_actions[i].scancode, (actions >> i) & 1);
    s->arrows = arrows;
    s->actions = actions;
    s->mouse_buttons = buttons;
    out->mouse_buttons = buttons;
}
