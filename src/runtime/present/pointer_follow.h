/* The game pointer and the OS pointer kept in step. The game pointer is the reference: the OS pointer is put on it when
 * it comes over the picture and whenever the two part (Mouse Sensitivity, the pad, the game's own moves). No platform
 * calls: the presenter moves the OS pointer. Client points are the window's pixels; frame points the game picture's. */
#ifndef SK_POINTER_FOLLOW_H
#define SK_POINTER_FOLLOW_H

#ifdef __cplusplus
extern "C" {
#endif

/* The game's cursor state is read again this long after the last pointer the game was sent. */
#define SK_POINTER_SETTLE_MS 100

typedef struct {
    int left, top, right, bottom;      /* the picture, client pixels */
    int w, h;                          /* the picture, frame pixels */
    double min_x, min_y, max_x, max_y; /* where the game pointer may be, frame pixels */
} sk_pointer_view_t;

/* The game's own pointer and the limits it holds it to (inclusive), frame pixels. */
typedef struct {
    int x, y, min_x, max_x, min_y, max_y;
} sk_game_pointer_t;

enum { SK_EDGE_LEFT = 1, SK_EDGE_RIGHT = 2, SK_EDGE_TOP = 4, SK_EDGE_BOTTOM = 8 };

typedef struct {
    int anchored;  /* (x, y) is known */
    int tracked;   /* in step: the next OS move is measured from (ex, ey) */
    int released;  /* relative mode: the edges (SK_EDGE_*) the pointer was let out through */
    double ex, ey; /* where the OS pointer was left, frame pixels, not held to the picture */
    double x, y;   /* the game pointer, frame pixels */
} sk_pointer_t;

void sk_pointer_view(sk_pointer_view_t* v, int left, int top, int right, int bottom, int w, int h);
/* Takes the game's limits into the view and its pointer when none is known yet or `settled`: it moves it itself too. */
void sk_pointer_game(sk_pointer_t* p, sk_pointer_view_t* v, const sk_game_pointer_t* g, int settled);
/* The OS pointer is at client (cx, cy); `percent` of its move reaches the game pointer. 1: put the OS pointer at
 * (*wx, *wy). Coming over the picture moves the OS pointer, not the game pointer. */
int sk_pointer_move(sk_pointer_t* p, const sk_pointer_view_t* v, int cx, int cy, int percent, int* wx, int* wy);
/* A touch or pen point: the game pointer goes there. */
void sk_pointer_absolute(sk_pointer_t* p, const sk_pointer_view_t* v, int cx, int cy);
/* The OS pointer could not be moved and is still at (cx, cy). */
void sk_pointer_anchor(sk_pointer_t* p, const sk_pointer_view_t* v, int cx, int cy);
/* The client point of the game pointer. */
void sk_pointer_client(const sk_pointer_t* p, const sk_pointer_view_t* v, int* cx, int* cy);
/* The pad's move, frame pixels. */
void sk_pointer_nudge(sk_pointer_t* p, const sk_pointer_view_t* v, double dx, double dy);
/* Relative mode: 1 when the pointer at (cx, cy), which last moved (dx, dy), may be captured. */
int sk_pointer_engage(sk_pointer_t* p, const sk_pointer_view_t* v, int cx, int cy, double dx, double dy);
/* Relative mode: a captured move in client pixels. 1: it pushed past an edge, so let the OS pointer go. */
int sk_pointer_relative(sk_pointer_t* p, const sk_pointer_view_t* v, double dx, double dy, int percent);
/* The OS pointer left, or something else had it: the next move over the picture syncs again. */
void sk_pointer_untrack(sk_pointer_t* p);
/* The picture changed size. */
void sk_pointer_reset(sk_pointer_t* p);
/* 1 when client point (cx, cy) is on a bar, off the picture. */
int sk_pointer_on_bars(const sk_pointer_view_t* v, int cx, int cy);
/* 1 when a button press at (cx, cy) is the game's: not a first press on a bar. A drag already held, or a captured pointer,
 * goes on wherever it is. */
int sk_pointer_press_accepted(const sk_pointer_view_t* v, int cx, int cy, int buttons_held, int captured);
/* 1 when the system's own pointer shows: over the title's menus, or while another window has the focus. A focused
 * game draws its own pointer, over the bars as over the picture. */
int sk_pointer_system_cursor(int focused, int menu_open);

#ifdef __cplusplus
}
#endif

#endif
