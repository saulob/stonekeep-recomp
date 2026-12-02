#include "sk_display.h"

#include <stdio.h>
#include <string.h>

#define MAX_TARGET 16384

const sk_window_size_t sk_window_sizes[SK_WINDOW_SIZE_COUNT] = {
    { "auto", 0, 0 },          { "640x480", 640, 480 },     { "800x600", 800, 600 },
    { "1024x768", 1024, 768 }, { "1280x960", 1280, 960 },   { "1600x1200", 1600, 1200 },
    { "1920x1080", 1920, 1080 }, { "2560x1440", 2560, 1440 }, { "3840x2160", 3840, 2160 },
};

int sk_window_size_index(const char* key) {
    for (int i = 0; key && i < SK_WINDOW_SIZE_COUNT; i++)
        if (!strcmp(key, sk_window_sizes[i].key)) return i;
    return 0;
}

sk_rect_t sk_present_rect(int client_w, int client_h, int content_w, int content_h, int stretch) {
    sk_rect_t r = { 0, 0, client_w, client_h };
    long long vw = client_w, vh = client_h;
    if (stretch || client_w <= 0 || client_h <= 0 || content_w <= 0 || content_h <= 0) return r;
    vh = ((long long)client_w * content_h + content_w / 2) / content_w;
    if (vh > client_h) {
        vh = client_h;
        vw = ((long long)client_h * content_w + content_h / 2) / content_h;
    }
    if (vh >= client_h - 1) vh = client_h;
    if (vw >= client_w - 1) vw = client_w;
    r.left = (int)((client_w - vw) / 2);
    r.top = (int)((client_h - vh) / 2);
    r.right = r.left + (int)vw;
    r.bottom = r.top + (int)vh;
    return r;
}

sk_size_t sk_fit_window(sk_size_t client, int frame_w, int frame_h, int work_w, int work_h) {
    long long fit_w = (long long)work_w - frame_w, fit_h = (long long)work_h - frame_h;
    if (client.width <= 0 || client.height <= 0 || fit_w <= 0 || fit_h <= 0) return client;
    if (client.width <= fit_w && client.height <= fit_h) return client;
    if (fit_w * client.height < fit_h * client.width) {
        client.height = (int)((fit_w * client.height + client.width / 2) / client.width);
        client.width = (int)fit_w;
    } else {
        client.width = (int)((fit_h * client.width + client.height / 2) / client.height);
        client.height = (int)fit_h;
    }
    return client;
}

int sk_monitor_index(int setting, int count) {
    if (count <= 0 || setting < 1 || setting > count) return 0;
    return setting - 1;
}

int sk_parse_size(const char* text, int* width, int* height) {
    int w = 0, h = 0;
    char extra;
    if (!text || sscanf(text, "%dx%d%c", &w, &h, &extra) != 2) return 0;
    if (w < 320 || h < 200 || w > MAX_TARGET || h > MAX_TARGET) return 0;
    *width = w;
    *height = h;
    return 1;
}

sk_frame_view_t sk_frame_view(int frame_w, int frame_h, int video_mode) {
    sk_frame_view_t v = { 0, 0, frame_w, frame_h, 4, 3 };
    if (video_mode == SK_MOVIE_MODE && frame_w == 640 && frame_h == 480) {
        v.x = 32;
        v.y = 15;
        v.w = 576;
        v.h = 320;
        v.aspect_w = 576;
        v.aspect_h = 320;
    }
    return v;
}

void sk_movie_unwiden(const uint32_t* widened, int widened_stride, uint32_t* out) {
    for (int y = 0; y < SK_MOVIE_SRC_H; y++) {
        const uint32_t* row = widened + (size_t)y * (size_t)widened_stride;
        for (int c = 0; c < SK_MOVIE_SRC_W; c++) out[(size_t)y * SK_MOVIE_SRC_W + (size_t)c] = row[c + c / 3];
    }
}
