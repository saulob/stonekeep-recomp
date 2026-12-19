/*
 * present - Stonekeep's window: the guest picture scaled on the GPU, the player's keys, mouse and pad handed back.
 * Derived from pcrecomp's runtime/present (Gunman Chronicles' Direct3D 11 presenter by way of Theme Park's, MIT),
 * without its Win32 settings menu and controller.ini: the settings live in settings.ini (core/settings.h), the
 * F10 menu and the frame counter are Dear ImGui over the scaled picture (overlay_panel.cpp).
 *
 * The picture is drawn with Direct3D 11 (WARP when there is no GPU), else GDI. GDI draws no overlay: the frame
 * counter then goes to the title bar and F10 has no menu.
 */
#pragma once
#include <stdint.h>

#include "pointer_follow.h"

#ifdef __cplusplus
extern "C" {
#endif

/* settings.h kFilters' order. */
enum { PRESENT_NEAREST, PRESENT_BILINEAR, PRESENT_SHARP, PRESENT_FILTERS };

typedef struct {
    int filter;     /* PRESENT_* */
    int integer;    /* whole multiples of the picture's pixels */
    int vivid;
    int fullscreen; /* borderless, on the window's monitor */
    int vsync;
    int stretch;    /* the picture fills the window instead of keeping its shape */
    int gdi;        /* 1: no Direct3D */
    int monitor;    /* 1-based; the primary when it names none */
    int video_enhance; /* movies: the decoded frame through the enhanced passes (present_video.c) */
    int renderer;      /* 1: the dungeon picture is composed from its sprites on the GPU (present_scene.c) */
    int render_size;   /* present_scene_sizes' index: the resolution it is composed at */
    int window_w, window_h;               /* the client size Windowed opens at; 0: auto */
    int place_x, place_y, place_w, place_h; /* the window's last place; 0 size: none */
    char graphics_card[144];              /* sk_gpu label; empty: the first usable adapter */
} present_settings;
extern present_settings g_present;

/* A picture, as the game left it. */
typedef struct {
    const void* px;         /* the top row first */
    int w, h;
    int bpp;                /* 8, 16 (5-6-5) or 32 (0x00RRGGBB) */
    int pitch;              /* bytes from one row to the next; 0: w * bpp / 8 */
    const uint32_t* pal;    /* bpp 8: 256 colors, 0x00RRGGBB */
    int aspect_w, aspect_h; /* its shape on the monitor it was made for; 0: square pixels */
    const uint32_t* video_px; /* a movie's decoded frame (0x00RRGGBB), before the player widened it; else NULL */
    int video_w, video_h;
    const void* scene;      /* a present_scene_input: the picture as its parts, or NULL */
} present_frame;

/* The frame is drawn from its decoded movie frame: the enhanced movie passes are on and Direct3D draws. */
int present_frame_enhanced(const present_frame* f);

/* Hotkeys the title acts on (hotkeys.h). */
enum { PRESENT_ACTION_MENU = 1, PRESENT_ACTION_FRAME_COUNTER, PRESENT_ACTION_SCENE_CAPTURE, PRESENT_ACTION_MAP };
/* What overlay_pointer reports. */
enum { PRESENT_POINTER_MOVE, PRESENT_POINTER_LEFT, PRESENT_POINTER_RIGHT, PRESENT_POINTER_WHEEL_UP, PRESENT_POINTER_WHEEL_DOWN,
       PRESENT_POINTER_LEFT_UP };

/* What the title tells the presenter. A hook left NULL is not called. */
typedef struct {
    const char* name;
    int  (*frame)(present_frame* f);            /* the newest picture; 0 while there is none */
    void (*key)(int sc, int down);              /* a set-1 make code, 0xE0 in bits 8-15 for an extended key */
    void (*mouse)(int x, int y, int buttons);   /* in frame pixels, held to the picture; 1 left, 2 right, 4 middle */
    void (*tick)(double seconds);               /* once a frame on the window's thread, the time since the last */
    void (*action)(int action);                 /* PRESENT_ACTION_* */
    void (*changed)(void);                      /* g_present changed: a hotkey, the window's place */
    void (*presented)(void);                    /* a frame reached the screen */
    const char* (*note)(void);                  /* a few words for the title bar now, or NULL */

    /* The overlay over the scaled picture, at the window's own pixels. */
    void (*overlay)(void* device, void* context, void* target, int width, int height);
    void (*overlay_release)(void);
    int  (*overlay_open)(void);                         /* a panel is open: keys and mouse are its */
    void (*overlay_key)(unsigned vk, int down, int repeat);
    void (*overlay_pointer)(int event, int x, int y);   /* client pixels; PRESENT_POINTER_* */
    int  (*map_available)(void);                        /* F1 is the map's, not the game's */
    int  (*pointer_percent)(void);                      /* the game pointer's speed, percent of the mouse's; 100 when NULL */
    int  (*game_pointer)(sk_game_pointer_t* g);         /* 0 while the game does not follow the mouse */
} present_hooks;

extern present_hooks present_title;

void present_dpi_aware(void);
/* The title's own window, on this thread, until it closes. */
void present_run(void);
/* Close it, from any thread (the game ended). */
void present_close(void);

void* present_window(void);
void present_client(int* w, int* h);
/* The window's monitor's DPI (96 is 100%). */
unsigned present_dpi(void);
/* The refresh rate of the window's monitor, 0 when unknown. */
int present_refresh_rate(void);
void present_set_fullscreen(int on);
/* g_present changed outside the presenter (the menu): the picture's place again. */
void present_relayout(void);
/* Every key and mouse button the game holds, let go (the menu opened, the focus went). */
void present_release_input(void);
/* The pad as the mouse: a move in frame pixels, and the buttons it holds (1 left, 2 right). */
void present_pad_pointer(double dx, double dy);
void present_pad_buttons(int buttons);
/* Key messages dropped as not the keyboard's (sk_key_is_synthetic), counted. */
int present_synthetic_keys(void);
/* The pad's keys go through the presenter so the focus loss lets them go. */
void present_key(int sc, int down);

/* The pad: XInput beside SDL's other gamepads on Windows, the one last used; SDL's gamepads on Linux, the first one connected.
 * Only while the window is in front: otherwise 0. Sticks -1..1 with y down, triggers 0..1, buttons in XInput's bits by
 * position (south is A), `family` (sk_pad_family_t) whose names they carry. */
enum { PRESENT_PAD_UP = 1, PRESENT_PAD_DOWN = 2, PRESENT_PAD_LEFT = 4, PRESENT_PAD_RIGHT = 8,
       PRESENT_PAD_START = 0x10, PRESENT_PAD_BACK = 0x20, PRESENT_PAD_LSTICK = 0x40, PRESENT_PAD_RSTICK = 0x80,
       PRESENT_PAD_LB = 0x100, PRESENT_PAD_RB = 0x200, PRESENT_PAD_A = 0x1000, PRESENT_PAD_B = 0x2000,
       PRESENT_PAD_X = 0x4000, PRESENT_PAD_Y = 0x8000 };
typedef struct { float lx, ly, rx, ry, lt, rt; unsigned buttons; int family; } present_pad;
int present_pad_read(present_pad* p);

#ifndef _WIN32
/* The SDL_GPUTextureFormat of the window's swap chain, which the overlay draws into. */
int present_gpu_format(void);
#endif

/* What the last Direct3D draw actually used: the render target the Enhanced scene was composed in (0 x 0 when the framebuffer
 * was drawn instead), the filter, and the picture's area inside the client. */
typedef struct { int scene_w, scene_h, filter, area_w, area_h, area_x, area_y; } present_effective;
present_effective present_get_effective(void);

/* Where the picture goes in a client area of cw x ch. */
typedef struct { int left, top, right, bottom; } present_rect;
void present_fit(int cw, int ch, const present_frame* f, int integer, int stretch, present_rect* r);
/* A client point in frame pixels, held to the picture: in the bars it is the picture's edge. */
void present_to_frame(const present_rect* dst, int frame_w, int frame_h, int x, int y, int* fx, int* fy);
/* Where the pointer is now in frame pixels to the fraction, for drawing the cursor between the game's own pixels; the
 * game's position is that point rounded down. 0 while the pointer has not been placed. */
int present_visual_pointer(double* x, double* y);

#ifdef __cplusplus
}
#endif
