/*
 * present_pad.c - Windows' controllers: an Xbox one through XInput (pcrecomp's pad.c, its reader), and one XInput does not
 * know, a PlayStation one, through SDL (present_pad_sdl.c); with both connected, the one last used. XInput is loaded at run time
 * (xinput1_4, else 9_1_0), so a machine without it simply has no pad. The first controller connected of the four is
 * the one, and an empty index is asked once a second only, as XInput enumerates devices to answer it. Unplugged, or
 * with the window not in front, the pad reads as released, so nothing stays held.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdio.h>
#include <string.h>

#include "../gamepad.h"
#include "present_int.h"

typedef struct {
    WORD wButtons;
    BYTE bLeftTrigger, bRightTrigger;
    SHORT sThumbLX, sThumbLY, sThumbRX, sThumbRY;
} XPAD;
typedef struct {
    DWORD dwPacketNumber;
    XPAD Gamepad;
} XSTATE;
typedef DWORD(WINAPI* get_state_fn)(DWORD, XSTATE*);

static int xinput_pad(present_pad* p) {
    static get_state_fn get;
    static int tried, user = -1;
    static DWORD next_scan;
    XSTATE st;
    memset(p, 0, sizeof *p);
    if (!tried) {
        HMODULE x = LoadLibraryA("xinput1_4.dll");
        if (!x) x = LoadLibraryA("xinput9_1_0.dll");
        if (x) get = (get_state_fn)(void (*)(void))GetProcAddress(x, "XInputGetState");
        tried = 1;
    }
    if (!get) return 0;
    if (user >= 0 && get((DWORD)user, &st) != ERROR_SUCCESS) {
        fprintf(stderr, "[pad] controller %d disconnected\n", user + 1);
        user = -1;
    }
    if (user < 0) {
        if ((int)(GetTickCount() - next_scan) < 0) return 0;
        next_scan = GetTickCount() + 1000;
        for (int u = 0; u < 4 && user < 0; u++)
            if (get((DWORD)u, &st) == ERROR_SUCCESS) user = u;
        if (user < 0) return 0;
        fprintf(stderr, "[pad] controller %d connected\n", user + 1);
    }
    const XPAD* g = &st.Gamepad;
    p->lx = g->sThumbLX / 32767.0f;
    p->ly = -g->sThumbLY / 32767.0f;
    p->rx = g->sThumbRX / 32767.0f;
    p->ry = -g->sThumbRY / 32767.0f;
    p->lt = g->bLeftTrigger / 255.0f;
    p->rt = g->bRightTrigger / 255.0f;
    p->buttons = g->wButtons; /* the same bits as PRESENT_PAD_* */
    p->family = SK_PAD_FAMILY_XBOX;
    return 1;
}

static int in_use(const present_pad* p) {
    const float k = 0.5f;
    return p->buttons || p->lt > k || p->rt > k || p->lx > k || p->lx < -k || p->ly > k || p->ly < -k || p->rx > k || p->rx < -k ||
           p->ry > k || p->ry < -k;
}

/* A PlayStation controller that a tool also shows as an Xbox one moves both: its own wins. */
int present_pad_read(present_pad* p) {
    static int sdl;
    present_pad x, s;
    memset(p, 0, sizeof *p);
    if (!present_window() || GetForegroundWindow() != (HWND)present_window()) return 0;
    const int have_x = xinput_pad(&x), have_s = present_sdl_pad(&s);
    if (have_s && (!have_x || in_use(&s))) sdl = 1;
    else if (!have_s || in_use(&x)) sdl = 0;
    if (!have_x && !have_s) return 0;
    *p = sdl ? s : x;
    return 1;
}
