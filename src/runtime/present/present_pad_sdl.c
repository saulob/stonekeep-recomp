/* present_pad_sdl.c - the controller through SDL3's gamepad API (Linux): present_pad.c's reader with the same contract.
 * The first gamepad connected is the one, asked once a second while there is none; without the window in front, or
 * unplugged, it reads as released. Buttons are positional: south is XInput's A, as on the Steam Deck. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include "present.h"

static float axis(SDL_Gamepad* pad, SDL_GamepadAxis which) {
    const float v = (float)SDL_GetGamepadAxis(pad, which) / 32767.0f;
    return v < -1.0f ? -1.0f : v > 1.0f ? 1.0f : v;
}

int present_pad_read(present_pad* p) {
    static const struct {
        SDL_GamepadButton button;
        unsigned bit;
    } k_buttons[] = {
        { SDL_GAMEPAD_BUTTON_DPAD_UP, PRESENT_PAD_UP },          { SDL_GAMEPAD_BUTTON_DPAD_DOWN, PRESENT_PAD_DOWN },
        { SDL_GAMEPAD_BUTTON_DPAD_LEFT, PRESENT_PAD_LEFT },      { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, PRESENT_PAD_RIGHT },
        { SDL_GAMEPAD_BUTTON_START, PRESENT_PAD_START },         { SDL_GAMEPAD_BUTTON_BACK, PRESENT_PAD_BACK },
        { SDL_GAMEPAD_BUTTON_LEFT_STICK, PRESENT_PAD_LSTICK },   { SDL_GAMEPAD_BUTTON_RIGHT_STICK, PRESENT_PAD_RSTICK },
        { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, PRESENT_PAD_LB },    { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, PRESENT_PAD_RB },
        { SDL_GAMEPAD_BUTTON_SOUTH, PRESENT_PAD_A },             { SDL_GAMEPAD_BUTTON_EAST, PRESENT_PAD_B },
        { SDL_GAMEPAD_BUTTON_WEST, PRESENT_PAD_X },              { SDL_GAMEPAD_BUTTON_NORTH, PRESENT_PAD_Y },
    };
    static int tried;
    static SDL_Gamepad* pad;
    static Uint64 next_scan;
    memset(p, 0, sizeof *p);
    if (!tried) {
        tried = 1;
        if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) fprintf(stderr, "[pad] SDL gamepad unavailable: %s\n", SDL_GetError());
    }
    SDL_Window* window = (SDL_Window*)present_window();
    if (!SDL_WasInit(SDL_INIT_GAMEPAD) || !window || !(SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS)) return 0;
    if (pad && !SDL_GamepadConnected(pad)) {
        fprintf(stderr, "[pad] controller disconnected\n");
        SDL_CloseGamepad(pad);
        pad = NULL;
    }
    if (!pad) {
        if (SDL_GetTicks() < next_scan) return 0;
        next_scan = SDL_GetTicks() + 1000;
        int count = 0;
        SDL_JoystickID* ids = SDL_GetGamepads(&count);
        for (int i = 0; ids && i < count && !pad; i++) pad = SDL_OpenGamepad(ids[i]);
        SDL_free(ids);
        if (!pad) return 0;
        const char* name = SDL_GetGamepadName(pad);
        fprintf(stderr, "[pad] controller connected: %s\n", name ? name : "unnamed");
    }
    p->lx = axis(pad, SDL_GAMEPAD_AXIS_LEFTX);
    p->ly = axis(pad, SDL_GAMEPAD_AXIS_LEFTY);
    p->rx = axis(pad, SDL_GAMEPAD_AXIS_RIGHTX);
    p->ry = axis(pad, SDL_GAMEPAD_AXIS_RIGHTY);
    p->lt = axis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
    p->rt = axis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
    for (size_t i = 0; i < sizeof k_buttons / sizeof k_buttons[0]; i++)
        if (SDL_GetGamepadButton(pad, k_buttons[i].button)) p->buttons |= k_buttons[i].bit;
    return 1;
}
