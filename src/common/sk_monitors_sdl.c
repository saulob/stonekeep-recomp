/* The monitors on Linux, from SDL's displays: the primary first, then SDL's order. SDL's video must be up. */
#include "sk_monitors.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include "sk_display.h"

static void to_rect(const SDL_Rect* r, sk_monitor_rect* out) {
    out->left = r->x;
    out->top = r->y;
    out->right = r->x + r->w;
    out->bottom = r->y + r->h;
}

int sk_list_monitors(sk_monitor_t* out, int cap) {
    int count = 0, listed = 0;
    if (!SDL_WasInit(SDL_INIT_VIDEO)) return 0;
    SDL_DisplayID* ids = SDL_GetDisplays(&count);
    const SDL_DisplayID primary = SDL_GetPrimaryDisplay();
    for (int pass = 0; ids && pass < 2; pass++) {
        for (int i = 0; i < count && listed < cap; i++) {
            if ((ids[i] == primary) != (pass == 0)) continue;
            SDL_Rect bounds, usable;
            if (!SDL_GetDisplayBounds(ids[i], &bounds)) continue;
            if (!SDL_GetDisplayUsableBounds(ids[i], &usable)) usable = bounds;
            sk_monitor_t* m = &out[listed++];
            memset(m, 0, sizeof *m);
            m->handle = ids[i];
            to_rect(&bounds, &m->bounds);
            to_rect(&usable, &m->work);
            m->primary = ids[i] == primary;
            snprintf(m->device, sizeof m->device, "display %u", (unsigned)ids[i]);
            const char* name = SDL_GetDisplayName(ids[i]);
            snprintf(m->name, sizeof m->name, "%s", name && name[0] ? name : m->device);
        }
    }
    SDL_free(ids);
    return listed;
}

int sk_find_monitor(int setting, sk_monitor_t* out) {
    sk_monitor_t all[SK_MAX_MONITORS];
    const int count = sk_list_monitors(all, SK_MAX_MONITORS);
    if (count <= 0) return 0;
    *out = all[sk_monitor_index(setting, count)];
    return 1;
}
