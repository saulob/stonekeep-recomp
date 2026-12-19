/* The choices of settings.ini the launcher and the game's F10 menu both offer, in one list each. */
#ifndef SK_OPTIONS_H
#define SK_OPTIONS_H

typedef struct {
    const char* key;
    const char* label;
} sk_choice_t;

#define SK_COUNT_OF(a) ((int)(sizeof(a) / sizeof((a)[0])))

static const sk_choice_t sk_display_modes[] = { { "windowed", "Windowed" }, { "borderless", "Borderless Fullscreen" } };
static const sk_choice_t sk_presentations[] = { { "letterbox", "Letterbox" }, { "stretch", "Stretch" } };
/* The presenter's own scalers, in present.h's order. */
static const sk_choice_t sk_filters[] = {
    { "nearest", "Nearest Neighbor" }, { "bilinear", "Bilinear" }, { "sharp", "Sharp" } };
/* The dungeon picture: the framebuffer the game draws, or its sprites composed on the GPU (present_scene.c). */
static const sk_choice_t sk_renderers[] = { { "original", "Original" }, { "enhanced", "Enhanced" } };
/* present_scene_sizes' keys, in its order; the 16:9 names are the monitor height the 4:3 picture is composed for. */
static const sk_choice_t sk_render_resolutions[] = {
    { "640x480", "640 x 480" },   { "800x600", "800 x 600" },     { "1024x768", "1024 x 768" },
    { "1280x960", "1280 x 960" }, { "1600x1200", "1600 x 1200" }, { "1920x1080", "1920 x 1080 (4:3 picture)" },
    { "2560x1440", "2560 x 1440 (4:3 picture)" },                 { "3840x2160", "3840 x 2160 (4:3 picture)" } };
static const sk_choice_t sk_fps_limits[] = { { "unlimited", "Unlimited" }, { "30", "30" },   { "60", "60" },
                                             { "90", "90" },               { "120", "120" }, { "144", "144" },
                                             { "165", "165" },             { "240", "240" }, { "monitor", "Match monitor" } };

/* Drake's damage to enemies: the factor, as the key reads it. */
static const sk_choice_t sk_damage_multipliers[] = { { "1", "1x" },  { "2", "2x" },   { "4", "4x" },
                                                     { "6", "6x" },  { "10", "10x" }, { "100", "100x" } };
/* The key held to show Item Highlight; it still reaches the game. */
static const sk_choice_t sk_highlight_keys[] = { { "alt", "Alt" }, { "ctrl", "Ctrl" }, { "shift", "Shift" },
                                                 { "none", "Not bound" } };

#endif
