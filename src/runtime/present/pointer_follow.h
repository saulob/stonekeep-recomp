/* The game pointer's speed (Mouse Sensitivity): the OS pointer is absolute in frame pixels, so the setting scales its
 * moves, never its position. At 100% the game's pointer is the OS pointer, as before the setting existed. No Windows. */
#ifndef SK_POINTER_FOLLOW_H
#define SK_POINTER_FOLLOW_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int anchored;   /* the game pointer (x, y) is known */
    int tracked;    /* the OS pointer's last point (ex, ey) is the one to measure the next move from */
    double ex, ey;  /* the OS pointer, frame pixels */
    double x, y;    /* the game pointer, frame pixels */
} sk_pointer_t;

/* The OS pointer is at (ex, ey) in frame pixels held to the picture; `percent` of its moves reach the game pointer, which
 * stays in 0..w and 0..h. An OS pointer at an edge puts the game pointer on it, so the whole picture stays reachable. */
void sk_pointer_follow(sk_pointer_t* p, double ex, double ey, int percent, int w, int h);
/* The OS pointer moved while the game did not follow (a menu, another window): the next move is measured from where it is. */
void sk_pointer_untrack(sk_pointer_t* p);
/* The game pointer was put elsewhere (the pad's cursor). */
void sk_pointer_put(sk_pointer_t* p, double x, double y);
/* The picture changed size: the next move places the pointer from the OS pointer again. */
void sk_pointer_reset(sk_pointer_t* p);

#ifdef __cplusplus
}
#endif

#endif
