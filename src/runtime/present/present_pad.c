/*
 * present_pad.c - an Xbox controller through XInput (pcrecomp's pad.c, its reader). XInput is loaded at run time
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

#include "present.h"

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

int present_pad_read(present_pad* p) {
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
    if (!get || !present_window() || GetForegroundWindow() != (HWND)present_window()) return 0;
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
    return 1;
}
