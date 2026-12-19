/*
 * present_win.c - the window on Windows (pcrecomp's present_win.c, its own-window half): borderless fullscreen, the
 * keys and the mouse mapped to frame pixels, the hotkeys, and GDI when Direct3D (present_d3d.c) can't draw. The F10
 * menu is the title's overlay: while it is open the keys and the mouse are its, never the game's.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windowsx.h>
#include <stdio.h>
#include <string.h>

#include "../../common/sk_display.h"
#include "../../common/sk_monitors.h"
#include "../hotkeys.h"
#include "pointer_follow.h"
#include "present_int.h"

static HWND s_wnd;
static present_frame s_frame = { NULL, 320, 200, 32, 0, NULL, 4, 3, NULL, 0, 0, NULL };
static present_rect s_dst; /* where the picture is drawn in the client area */
static int s_cw, s_ch;
static WINDOWPLACEMENT s_placed; /* the window before fullscreen */
static int s_have_placed;
static int s_buttons, s_pad_buttons, s_enter_taken;
static volatile int s_closing;
static sk_pointer_t s_pointer;
static POINT s_last;          /* the OS pointer's last handled client point */
static ULONGLONG s_sent_at;   /* when the game was last sent its pointer */
static int s_watching_leave;
static LARGE_INTEGER s_qpc_hz, s_last_tick;

present_hooks present_title;

void* present_window(void) { return s_wnd; }
void present_client(int* w, int* h) { *w = s_cw; *h = s_ch; }

void present_dpi_aware(void) {
    typedef BOOL(WINAPI * ctx_fn)(HANDLE);
    static int done;
    if (done++) return;
    ctx_fn set = (ctx_fn)(void (*)(void))GetProcAddress(GetModuleHandleA("user32.dll"), "SetProcessDpiAwarenessContext");
    if (!set || !set((HANDLE)(intptr_t)-4)) /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 */
        SetProcessDPIAware();
}

unsigned present_dpi(void) {
    typedef UINT(WINAPI * dpi_fn)(HWND);
    static dpi_fn get;
    static int tried;
    if (!tried) {
        get = (dpi_fn)(void (*)(void))GetProcAddress(GetModuleHandleA("user32.dll"), "GetDpiForWindow");
        tried = 1;
    }
    UINT dpi = get && s_wnd ? get(s_wnd) : 0;
    if (!dpi) {
        HDC dc = GetDC(NULL);
        dpi = dc ? (UINT)GetDeviceCaps(dc, LOGPIXELSY) : 96;
        if (dc) ReleaseDC(NULL, dc);
    }
    return dpi ? dpi : 96;
}

int present_refresh_rate(void) {
    MONITORINFOEXA mi;
    DEVMODEA dm;
    memset(&mi, 0, sizeof mi);
    mi.cbSize = sizeof mi;
    memset(&dm, 0, sizeof dm);
    dm.dmSize = sizeof dm;
    if (!s_wnd || !GetMonitorInfoA(MonitorFromWindow(s_wnd, MONITOR_DEFAULTTONEAREST), (MONITORINFO*)&mi)) return 0;
    if (!EnumDisplaySettingsA(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) || dm.dmDisplayFrequency <= 1) return 0;
    return (int)dm.dmDisplayFrequency;
}

static int menu_open(void) { return present_title.overlay_open && present_title.overlay_open(); }

static void layout(void) {
    present_fit(s_cw, s_ch, &s_frame, g_present.integer && !present_frame_enhanced(&s_frame), g_present.stretch, &s_dst);
    sk_pointer_untrack(&s_pointer);
}

void present_relayout(void) { layout(); }

static int buttons(void) { return s_buttons | s_pad_buttons; }

int present_visual_pointer(double* x, double* y) {
    *x = s_pointer.x;
    *y = s_pointer.y;
    return s_pointer.anchored;
}

/* The picture as the pointer sees it now, the game's limits and its own cursor moves taken in. */
static sk_pointer_view_t pointer_view(void) {
    sk_pointer_view_t v;
    sk_game_pointer_t g;
    sk_pointer_view(&v, s_dst.left, s_dst.top, s_dst.right, s_dst.bottom, s_frame.w, s_frame.h);
    if (present_title.game_pointer && present_title.game_pointer(&g))
        sk_pointer_game(&s_pointer, &v, &g, GetTickCount64() - s_sent_at >= SK_POINTER_SETTLE_MS);
    return v;
}

static POINT cursor_point(HWND h, LPARAM fallback) {
    POINT p;
    if (GetCursorPos(&p) && ScreenToClient(h, &p)) return p;
    p.x = GET_X_LPARAM(fallback);
    p.y = GET_Y_LPARAM(fallback);
    return p;
}

/* 1 when the OS pointer was put on the game pointer. */
static int move_pointer(HWND h, POINT at) {
    const sk_pointer_view_t v = pointer_view();
    const int percent = present_title.pointer_percent ? present_title.pointer_percent() : 100;
    int wx, wy;
    s_last = at;
    if (!sk_pointer_move(&s_pointer, &v, at.x, at.y, percent, &wx, &wy)) return 0;
    POINT to = { wx, wy };
    if (!ClientToScreen(h, &to) || !SetCursorPos(to.x, to.y)) {
        sk_pointer_anchor(&s_pointer, &v, at.x, at.y);
        return 0;
    }
    s_last.x = wx;
    s_last.y = wy;
    return 1;
}

static void touch_pointer(POINT at) {
    const sk_pointer_view_t v = pointer_view();
    sk_pointer_absolute(&s_pointer, &v, at.x, at.y);
}

/* A mouse message synthesized from touch or pen: its point is where the player pointed. */
static int from_touch(void) { return (GetMessageExtraInfo() & 0xFFFFFF00) == 0xFF515700; }

static void watch_leave(HWND h) {
    TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, h, 0 };
    if (!s_watching_leave) s_watching_leave = TrackMouseEvent(&t) != 0;
}

static int press_accepted(POINT p) {
    sk_pointer_view_t v;
    sk_pointer_view(&v, s_dst.left, s_dst.top, s_dst.right, s_dst.bottom, s_frame.w, s_frame.h);
    return sk_pointer_press_accepted(&v, p.x, p.y, s_buttons, 0);
}

static void send_mouse(void) {
    s_sent_at = GetTickCount64();
    if (present_title.mouse) present_title.mouse((int)s_pointer.x, (int)s_pointer.y, buttons());
}

void present_release_input(void) {
    if (s_buttons || s_pad_buttons) {
        s_buttons = s_pad_buttons = 0;
        ReleaseCapture();
        send_mouse();
    }
    sk_pointer_untrack(&s_pointer);
    present_release_held();
}

void present_pad_pointer(double dx, double dy) {
    const sk_pointer_view_t v = pointer_view();
    sk_pointer_nudge(&s_pointer, &v, dx, dy);
    send_mouse();
}

void present_pad_buttons(int b) {
    if (b == s_pad_buttons) return;
    s_pad_buttons = b;
    send_mouse();
}

/* ---- the window's place -------------------------------------------------- */

static void monitor_area(RECT* work, RECT* full) {
    sk_monitor_t m;
    MONITORINFO mi;
    memset(&mi, 0, sizeof mi);
    mi.cbSize = sizeof mi;
    if (s_wnd && GetMonitorInfoA(MonitorFromWindow(s_wnd, MONITOR_DEFAULTTONEAREST), &mi)) {
        *work = mi.rcWork;
        *full = mi.rcMonitor;
    } else if (sk_find_monitor(g_present.monitor, &m)) {
        *work = m.work;
        *full = m.bounds;
    } else {
        SystemParametersInfoA(SPI_GETWORKAREA, 0, work, 0);
        *full = *work;
    }
}

/* The window for a client of cw x ch, centered on the work area, shrunk to fit it with its frame. */
static RECT centered(int cw, int ch, const RECT* wa) {
    RECT frame = { 0, 0, 0, 0 };
    AdjustWindowRect(&frame, WS_OVERLAPPEDWINDOW, FALSE);
    const int fw = frame.right - frame.left, fh = frame.bottom - frame.top;
    sk_size_t client = { cw, ch };
    client = sk_fit_window(client, fw, fh, wa->right - wa->left, wa->bottom - wa->top);
    RECT r = { 0, 0, client.width + fw, client.height + fh };
    OffsetRect(&r, wa->left + (wa->right - wa->left - r.right) / 2, wa->top + (wa->bottom - wa->top - r.bottom) / 2);
    return r;
}

/* Where the window opens: the Window size on the chosen monitor; with Auto its last place there, else 4:3 at 85% of
 * the work area's height. */
static RECT first_place(void) {
    RECT wa, full, r;
    monitor_area(&wa, &full);
    if (g_present.window_w > 0 && g_present.window_h > 0) return centered(g_present.window_w, g_present.window_h, &wa);
    if (g_present.place_w >= 160 && g_present.place_h >= 120) {
        RECT inter;
        SetRect(&r, g_present.place_x, g_present.place_y, g_present.place_x + g_present.place_w,
                g_present.place_y + g_present.place_h);
        if (IntersectRect(&inter, &r, &wa) && inter.right - inter.left >= 160 && inter.bottom - inter.top >= 120)
            return r;
    }
    const int h = (wa.bottom - wa.top) * 85 / 100;
    return centered(h * 4 / 3, h, &wa);
}

static void remember_place(void) {
    RECT r;
    if (!s_wnd || g_present.fullscreen || IsIconic(s_wnd) || IsZoomed(s_wnd) || !GetWindowRect(s_wnd, &r)) return;
    if (g_present.place_x == r.left && g_present.place_y == r.top && g_present.place_w == r.right - r.left &&
        g_present.place_h == r.bottom - r.top)
        return;
    g_present.place_x = r.left;
    g_present.place_y = r.top;
    g_present.place_w = r.right - r.left;
    g_present.place_h = r.bottom - r.top;
    if (present_title.changed) present_title.changed();
}

void present_set_fullscreen(int on) {
    if (!s_wnd) {
        g_present.fullscreen = on;
        return;
    }
    DWORD st = (DWORD)GetWindowLongA(s_wnd, GWL_STYLE);
    if (on) { /* on the window's own monitor */
        MONITORINFO mi;
        memset(&mi, 0, sizeof mi);
        mi.cbSize = sizeof mi;
        if (st & WS_OVERLAPPEDWINDOW) {
            remember_place();
            s_placed.length = sizeof s_placed;
            s_have_placed = GetWindowPlacement(s_wnd, &s_placed);
        }
        GetMonitorInfoA(MonitorFromWindow(s_wnd, MONITOR_DEFAULTTONEAREST), &mi);
        SetWindowLongA(s_wnd, GWL_STYLE, (LONG)(st & ~WS_OVERLAPPEDWINDOW));
        SetWindowPos(s_wnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    } else if (!(st & WS_OVERLAPPEDWINDOW)) {
        SetWindowLongA(s_wnd, GWL_STYLE, (LONG)(st | WS_OVERLAPPEDWINDOW));
        if (s_have_placed) {
            SetWindowPlacement(s_wnd, &s_placed);
        } else {
            RECT r = first_place();
            SetWindowPos(s_wnd, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOOWNERZORDER);
        }
        SetWindowPos(s_wnd, NULL, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
    g_present.fullscreen = on;
}

/* ---- drawing ------------------------------------------------------------- */

static void caption(void) {
    static char shown[256];
    char t[256];
    const char* name = present_title.name ? present_title.name : "";
    const char* note = present_title.note ? present_title.note() : NULL;
    if (note && *note) snprintf(t, sizeof t, "%s | %s", name, note);
    else snprintf(t, sizeof t, "%s", name);
    if (strcmp(t, shown)) {
        SetWindowTextA(s_wnd, t);
        strcpy(shown, t);
    }
}

/* GDI has nearest and a smoothing stretch only; the other filters and the overlay need Direct3D. */
static void gdi_draw(void) {
    const uint32_t* px = present_xrgb(&s_frame);
    if (!px) return;
    HDC dc = GetDC(s_wnd);
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = s_frame.w;
    bi.bmiHeader.biHeight = -s_frame.h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    RECT bars[4] = { { 0, 0, s_cw, s_dst.top }, { 0, s_dst.bottom, s_cw, s_ch },
                     { 0, s_dst.top, s_dst.left, s_dst.bottom }, { s_dst.right, s_dst.top, s_cw, s_dst.bottom } };
    for (int i = 0; i < 4; i++) FillRect(dc, &bars[i], (HBRUSH)GetStockObject(BLACK_BRUSH));
    SetStretchBltMode(dc, g_present.filter == PRESENT_BILINEAR ? HALFTONE : COLORONCOLOR);
    SetBrushOrgEx(dc, 0, 0, NULL); /* as HALFTONE requires */
    StretchDIBits(dc, s_dst.left, s_dst.top, s_dst.right - s_dst.left, s_dst.bottom - s_dst.top, 0, 0, s_frame.w,
                  s_frame.h, px, &bi, DIB_RGB_COLORS, SRCCOPY);
    ReleaseDC(s_wnd, dc);
}

static void draw(void) {
    if (!s_frame.px || s_cw <= 0 || s_ch <= 0) return;
    if (g_present.gdi ||
        !present_d3d_draw(s_wnd, &s_frame, &s_dst, s_cw, s_ch, g_present.filter, g_present.vivid, g_present.vsync)) {
        if (!g_present.gdi) {
            g_present.gdi = 1;
            /* GDI output does not show while a flip-model swap chain is attached to the window. */
            present_d3d_release();
        }
        gdi_draw();
        if (present_title.presented) present_title.presented();
        Sleep(16);
        return;
    }
    if (present_title.presented) present_title.presented();
    if (!g_present.vsync) Sleep(1);
}

/* ---- the keys -------------------------------------------------------------- */

static void changed(void) {
    if (present_title.changed) present_title.changed();
}

static void act(sk_key_action_t action) {
    switch (action) {
    case SK_KEY_FULLSCREEN: present_set_fullscreen(!g_present.fullscreen); changed(); break;
    case SK_KEY_VIVID: g_present.vivid ^= 1; changed(); break;
    case SK_KEY_NEXT_FILTER: g_present.filter = (g_present.filter + 1) % PRESENT_FILTERS; changed(); break;
    case SK_KEY_FRAME_COUNTER: if (present_title.action) present_title.action(PRESENT_ACTION_FRAME_COUNTER); break;
    case SK_KEY_SCENE_CAPTURE: if (present_title.action) present_title.action(PRESENT_ACTION_SCENE_CAPTURE); break;
    case SK_KEY_MENU:
        present_release_input(); /* nothing the game holds stays held under the menu */
        if (present_title.action) present_title.action(PRESENT_ACTION_MENU);
        break;
    case SK_KEY_MAP:
        present_release_input();
        if (present_title.action) present_title.action(PRESENT_ACTION_MAP);
        break;
    default: break;
    }
}

static void key(LPARAM lp, int down) {
    present_key(((lp >> 16) & 0xFF) | ((lp & (1 << 24)) ? 0xE000 : 0), down);
}

static uint8_t s_menu_keys[256]; /* went down under the menu: their release is the menu's too */
static int s_synthetic_keys;

int present_synthetic_keys(void) { return s_synthetic_keys; }

/* 1 when the message was the presenter's or the menu's; 0 hands it to the game. */
static int our_key(UINT m, WPARAM vk, LPARAM lp) {
    if (sk_key_is_synthetic((unsigned)vk, (unsigned)((lp >> 16) & 0xFF))) {
        s_synthetic_keys++;
        return 1;
    }
    const int down = m == WM_KEYDOWN || m == WM_SYSKEYDOWN, repeat = (lp & (1 << 30)) != 0 && down;
    sk_key_action_t action = sk_key_policy(m, (unsigned)vk, repeat, (lp & (1 << 29)) != 0);
    if (action == SK_KEY_MAP && !(present_title.map_available && present_title.map_available())) action = SK_KEY_TO_GAME;
    if ((menu_open() || (!down && s_menu_keys[vk & 0xFF])) && !sk_key_passes_menu(action)) {
        s_menu_keys[vk & 0xFF] = (uint8_t)down;
        if (present_title.overlay_key) present_title.overlay_key((unsigned)vk, down, repeat);
        return 1;
    }
    if (action == SK_KEY_TO_GAME || action == SK_KEY_SYSTEM) return 0;
    act(action);
    return 1;
}

/* ---- our own window -------------------------------------------------------- */

static LRESULT CALLBACK own_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_SIZE: s_cw = LOWORD(lp); s_ch = HIWORD(lp); layout(); return 0;
    case WM_ERASEBKGND: {
        RECT client;
        GetClientRect(h, &client);
        FillRect((HDC)wp, &client, (HBRUSH)GetStockObject(BLACK_BRUSH));
        return 1;
    }
    case WM_PAINT: ValidateRect(h, NULL); return 0;
    case WM_EXITSIZEMOVE: remember_place(); break;
    case WM_SYSKEYDOWN:
        if (wp == VK_F4 && (lp & (1 << 29))) break; /* Alt+F4 closes the window */
        /* fall through: Alt is a game key */
    case WM_KEYDOWN:
        if (our_key(m, wp, lp)) {
            s_enter_taken |= wp == VK_RETURN;
            return 0;
        }
        key(lp, 1); /* repeats too: a held key types again, as on a PC keyboard */
        return 0;
    case WM_SYSKEYUP:
    case WM_KEYUP:
        if (wp == VK_RETURN && s_enter_taken) {
            s_enter_taken = 0;
            return 0;
        }
        if (our_key(m, wp, lp)) return 0;
        key(lp, 0);
        return 0;
    case WM_SYSCHAR:
        if (wp != ' ') return 0; /* no beep for Alt and a game key; Alt+Space is the window menu */
        break;
    case WM_MOUSEMOVE: {
        watch_leave(h);
        if (menu_open()) {
            sk_pointer_untrack(&s_pointer);
            if (present_title.overlay_pointer) present_title.overlay_pointer(PRESENT_POINTER_MOVE, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;
        }
        if (from_touch()) {
            touch_pointer(cursor_point(h, lp));
            send_mouse();
        } else if (GetForegroundWindow() != h) {
            sk_pointer_untrack(&s_pointer);
        } else {
            const POINT at = cursor_point(h, lp);
            const int was_tracked = s_pointer.tracked;
            if (was_tracked && at.x == s_last.x && at.y == s_last.y) return 0; /* nothing moved */
            move_pointer(h, at);
            if (was_tracked || s_pointer.tracked) send_mouse(); /* over the bars the game keeps its pointer */
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        s_watching_leave = 0;
        if (s_pointer.tracked && !menu_open() && GetForegroundWindow() == h) {
            RECT client;
            POINT at;
            GetClientRect(h, &client);
            if (GetCursorPos(&at) && ScreenToClient(h, &at) && !PtInRect(&client, at)) {
                const int pulled_back = move_pointer(h, at);
                send_mouse();
                if (pulled_back) return 0;
            }
        }
        sk_pointer_untrack(&s_pointer);
        return 0;
    case WM_MOVE: sk_pointer_untrack(&s_pointer); break;
    case WM_ACTIVATE: /* Alt+Tab, the Windows key: nothing stays held */
        if (LOWORD(wp) == WA_INACTIVE) present_release_input();
        sk_pointer_untrack(&s_pointer);
        break;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
    case WM_MBUTTONUP: {
        const int down = m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN || m == WM_MBUTTONDOWN;
        if (menu_open()) {
            const int event = m == WM_LBUTTONDOWN ? PRESENT_POINTER_LEFT : m == WM_RBUTTONDOWN ? PRESENT_POINTER_RIGHT
                            : m == WM_LBUTTONUP   ? PRESENT_POINTER_LEFT_UP : -1;
            if (event >= 0 && present_title.overlay_pointer) present_title.overlay_pointer(event, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;
        }
        const int b = (wp & MK_LBUTTON ? 1 : 0) | (wp & MK_RBUTTON ? 2 : 0) | (wp & MK_MBUTTON ? 4 : 0);
        const POINT pressed = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (down && !press_accepted(pressed)) return 0; /* a press on the bars is not the game's */
        if (b && !s_buttons) SetCapture(h);              /* held while a button is, so a drag */
        else if (!b) ReleaseCapture();                   /* that leaves the picture still ends */
        s_buttons = b;
        if (from_touch()) touch_pointer(pressed);
        else move_pointer(h, cursor_point(h, lp));
        send_mouse();
        return 0;
    }
    case WM_MOUSEWHEEL:
        if (menu_open()) {
            POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ScreenToClient(h, &p);
            if (present_title.overlay_pointer)
                present_title.overlay_pointer(GET_WHEEL_DELTA_WPARAM(wp) > 0 ? PRESENT_POINTER_WHEEL_UP : PRESENT_POINTER_WHEEL_DOWN, p.x,
                                              p.y);
            return 0;
        }
        break;
    case WM_SETCURSOR: /* the focused game draws its own pointer, bars included */
        if (LOWORD(lp) == HTCLIENT) {
            SetCursor(sk_pointer_system_cursor(GetForegroundWindow() == h, menu_open()) ? LoadCursor(NULL, IDC_ARROW) : NULL);
            return TRUE;
        }
        break;
    case WM_CLOSE: remember_place(); break;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static void render(void) {
    present_frame f;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (present_title.tick) {
        const double dt = s_last_tick.QuadPart ? (double)(now.QuadPart - s_last_tick.QuadPart) / s_qpc_hz.QuadPart : 0.0;
        present_title.tick(dt > 0.25 ? 0.25 : dt);
    }
    s_last_tick = now;
    if (present_title.frame && present_title.frame(&f)) {
        int moved = f.w != s_frame.w || f.h != s_frame.h || f.aspect_w != s_frame.aspect_w || f.aspect_h != s_frame.aspect_h;
        s_frame = f;
        if (moved) {
            layout();
            sk_pointer_reset(&s_pointer);
        }
    }
    if (!menu_open()) (void)pointer_view();
    caption();
    draw();
}

void present_run(void) {
    present_dpi_aware();
    QueryPerformanceFrequency(&s_qpc_hz);
    HINSTANCE hi = GetModuleHandleA(NULL);
    WNDCLASSA wc = { CS_HREDRAW | CS_VREDRAW, own_proc, 0, 0, hi, NULL, LoadCursor(NULL, IDC_ARROW),
                     (HBRUSH)GetStockObject(BLACK_BRUSH), NULL, "stonekeep_present" };
    wc.hIcon = LoadIconA(hi, MAKEINTRESOURCEA(1)); /* the program's own (stonekeep.rc) */
    if (!wc.hIcon) wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    RegisterClassA(&wc);
    RECT r = first_place();
    s_wnd = CreateWindowA(wc.lpszClassName, present_title.name ? present_title.name : "", WS_OVERLAPPEDWINDOW, r.left,
                          r.top, r.right - r.left, r.bottom - r.top, NULL, NULL, hi, NULL);
    if (!s_wnd) {
        fprintf(stderr, "[present] no window (%lu)\n", GetLastError());
        return;
    }
    ShowWindow(s_wnd, SW_SHOW);
    if (g_present.fullscreen) present_set_fullscreen(1);
    while (!s_closing) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) goto done;
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (IsIconic(s_wnd)) {
            Sleep(50);
            continue;
        }
        render();
    }
    remember_place(); /* present_close: the game ended first */
    DestroyWindow(s_wnd);
done:
    if (present_title.overlay_release) present_title.overlay_release();
    present_d3d_release();
    s_wnd = NULL;
}

void present_close(void) {
    s_closing = 1;
    if (s_wnd) PostMessageA(s_wnd, WM_CLOSE, 0, 0);
}
