/* present.c - the presenter's portable half: where the picture goes in the window, and its pixels as 32-bit rows. */
#include <stdlib.h>
#include <string.h>

#include "../../common/sk_display.h"
#include "present_int.h"

present_settings g_present = { PRESENT_NEAREST, 0, 0, 0, 1, 0, 0, 1, 1, 0, 1, 0, 0, 0, 0, 0, 0, "" };

int present_frame_enhanced(const present_frame* f) {
    return f->video_px && f->video_w > 0 && f->video_h > 0 && g_present.video_enhance && !g_present.gdi;
}

/* Centered, at its own shape: a 320x200 picture at 4:3, as its monitor showed it, or stretched to the window.
 * Integer: the largest whole multiple of its pixels that fits (square pixels), and a picture larger than the window
 * is shrunk to fit rather than cut off. */
void present_fit(int cw, int ch, const present_frame* f, int integer, int stretch, present_rect* r) {
    int w = f->w > 0 ? f->w : 1, h = f->h > 0 ? f->h : 1;
    int k = cw / w < ch / h ? cw / w : ch / h;
    if (integer && k >= 1) {
        r->left = (cw - w * k) / 2;
        r->top = (ch - h * k) / 2;
        r->right = r->left + w * k;
        r->bottom = r->top + h * k;
        return;
    }
    sk_rect_t fit = sk_present_rect(cw, ch, f->aspect_w > 0 ? f->aspect_w : w, f->aspect_w > 0 ? f->aspect_h : h,
                                    stretch);
    r->left = fit.left;
    r->top = fit.top;
    r->right = fit.right;
    r->bottom = fit.bottom;
}

void present_to_frame(const present_rect* dst, int frame_w, int frame_h, int x, int y, int* fx, int* fy) {
    const int dw = dst->right - dst->left, dh = dst->bottom - dst->top;
    long long px = 0, py = 0;
    if (dw > 0 && dh > 0) {
        px = (long long)(x - dst->left) * frame_w / dw;
        py = (long long)(y - dst->top) * frame_h / dh;
    }
    *fx = (int)(px < 0 ? 0 : px >= frame_w ? frame_w - 1 : px);
    *fy = (int)(py < 0 ? 0 : py >= frame_h ? frame_h - 1 : py);
}

void present_to_frame_exact(const present_rect* dst, int frame_w, int frame_h, int x, int y, double* fx, double* fy) {
    const int dw = dst->right - dst->left, dh = dst->bottom - dst->top;
    double px = 0, py = 0;
    if (dw > 0 && dh > 0) {
        px = (double)(x - dst->left) * frame_w / dw;
        py = (double)(y - dst->top) * frame_h / dh;
    }
    *fx = px < 0 ? 0 : px >= frame_w ? frame_w - 1e-3 : px;
    *fy = py < 0 ? 0 : py >= frame_h ? frame_h - 1e-3 : py;
}

const uint32_t* present_xrgb(const present_frame* f) {
    static uint32_t* buf;
    static size_t cap;
    int pitch = f->pitch ? f->pitch : f->w * f->bpp / 8;
    if (f->bpp == 32 && pitch == f->w * 4) return (const uint32_t*)f->px;
    if (cap < (size_t)f->w * f->h) {
        free(buf);
        cap = (size_t)f->w * f->h;
        if (!(buf = malloc(cap * 4))) {
            cap = 0;
            return NULL;
        }
    }
    for (int y = 0; y < f->h; y++) {
        const uint8_t* s = (const uint8_t*)f->px + (size_t)y * pitch;
        uint32_t* d = buf + (size_t)y * f->w;
        if (f->bpp == 8) {
            for (int x = 0; x < f->w; x++) d[x] = f->pal[s[x]] & 0xFFFFFF;
        } else if (f->bpp == 16) {
            const uint16_t* p = (const uint16_t*)s;
            for (int x = 0; x < f->w; x++) { /* 5-6-5, each widened by repeating its top bits */
                uint32_t v = p[x], r = v >> 11, g = (v >> 5) & 63, b = v & 31;
                d[x] = ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
            }
        } else {
            memcpy(d, s, (size_t)f->w * 4);
        }
    }
    return buf;
}

static uint8_t s_held[512];

void present_key(int sc, int down) {
    s_held[(sc & 0xFF) | (sc >> 8 ? 0x100 : 0)] = (uint8_t)down;
    if (present_title.key) present_title.key(sc, down);
}

void present_release_held(void) {
    for (int i = 0; i < 512; i++)
        if (s_held[i]) present_key((i & 0xFF) | (i & 0x100 ? 0xE000 : 0), 0);
}
