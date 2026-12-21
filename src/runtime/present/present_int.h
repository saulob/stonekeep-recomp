/* present_int.h - what the presenter's files share (not for the title). */
#pragma once
#include "present.h"

/* The picture as packed 0x00RRGGBB rows (its own pixels when they already are), in a buffer of the presenter's:
 * what GDI and a GPU without 5-6-5 textures are given. NULL if out of memory. */
const uint32_t* present_xrgb(const present_frame* f);

/* Keys as the game was given them, so the window losing the keyboard lets every one go. */
void present_release_held(void);

/* present_pad_sdl.c: SDL's gamepad, whatever window is in front; on Windows only one XInput does not name well. */
int present_sdl_pad(present_pad* p);

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
/* present_d3d.c: scale f into rect r of hw's cw x ch client area, then the title's overlay. 0 if Direct3D can't. */
int present_d3d_draw(HWND hw, const present_frame* f, const present_rect* r, int cw, int ch, int filter, int vivid,
                     int vsync);
void present_d3d_release(void);
int present_d3d_shader_check(void);
#endif
