/* Display arithmetic shared by the runtime, the launcher and the tests (from Trespasser's jpt_display). No Windows
 * calls. */
#ifndef SK_DISPLAY_H
#define SK_DISPLAY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int width, height;
} sk_size_t;

typedef struct {
    int left, top, right, bottom;
} sk_rect_t;

typedef struct {
    const char* key;
    int width, height; /* 0x0 for auto */
} sk_window_size_t;

#define SK_WINDOW_SIZE_COUNT 9
extern const sk_window_size_t sk_window_sizes[SK_WINDOW_SIZE_COUNT];
/* Index of the key; 0 (auto) when unknown. */
int sk_window_size_index(const char* key);

/* Where content of content_w x content_h is shown in a client area: letterboxed (centred, shape kept) or stretched. */
sk_rect_t sk_present_rect(int client_w, int client_h, int content_w, int content_h, int stretch);

/* A client size that fits the work area with its frame, keeping its shape; unchanged when it already fits. */
sk_size_t sk_fit_window(sk_size_t client, int frame_w, int frame_h, int work_w, int work_h);

/* 0-based index of the 1-based monitor setting among `count` monitors listed primary first; 0 when out of range. */
int sk_monitor_index(int setting, int count);

/* "1920x1080": 1 when both numbers are in 320..16384 x 200..16384. */
int sk_parse_size(const char* text, int* width, int* height);

/* The part of the guest framebuffer that is the picture, and the shape it had on the monitor it was made for. */
typedef struct {
    int x, y, w, h;
    int aspect_w, aspect_h;
} sk_frame_view_t;

/* VESA 0x101 is only set by the movie player, which draws its 432x320 frames widened to 576x320 at (32,15) of the
 * 640x480 screen; everything else is the whole framebuffer on a 4:3 monitor. */
#define SK_MOVIE_MODE 0x101
sk_frame_view_t sk_frame_view(int frame_w, int frame_h, int video_mode);

/* The movie player decodes 432x320 and draws it widened to 576 columns by nearest neighbour (output column x shows source
 * column x - x / 4): the decoded frame, taken back from the widened one exactly. `widened` is the 576x320 picture in
 * 32-bit pixels; `out` receives 432x320. */
#define SK_MOVIE_SRC_W 432
#define SK_MOVIE_SRC_H 320
void sk_movie_unwiden(const uint32_t* widened, int widened_stride, uint32_t* out);

#ifdef __cplusplus
}
#endif

#endif
