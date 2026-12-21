#include "settings_menu.h"

#include <stdio.h>
#include <string.h>

#include "../common/sk_options.h"
#include "hotkeys.h"

#define VK_RETURN_ 0x0Du
#define VK_ESCAPE_ 0x1Bu
#define VK_LEFT_ 0x25u
#define VK_UP_ 0x26u
#define VK_RIGHT_ 0x27u
#define VK_DOWN_ 0x28u
#define VK_F10_ 0x79u

static const char* const k_off_on[2] = { "Off", "On" };

static sm_translate_fn g_translate;

void sm_set_translate(sm_translate_fn translate) { g_translate = translate; }

static const char* tr(const char* english) { return g_translate && english ? g_translate(english) : english; }

void sm_open(sm_state_t* s) {
    s->open = 1;
    if (s->cursor < 0 || s->cursor >= SM_ITEM_COUNT) s->cursor = SM_DISPLAY_MODE;
}

void sm_close(sm_state_t* s) { s->open = 0; }

const char* sm_help(void) { return tr("Up/Down choose, Left/Right or Enter change, Esc or F10 close."); }

static int wrap(int value, int direction, int count) { return ((value + direction) % count + count) % count; }

int sm_step(sm_values_t* v, int item, int direction) {
    switch (item) {
    case SM_DISPLAY_MODE: v->fullscreen ^= 1; return 1;
    case SM_PRESENTATION: v->stretch ^= 1; return 1;
    case SM_VSYNC: v->vsync ^= 1; return 1;
    case SM_RENDERER: v->renderer = wrap(v->renderer, direction, SK_COUNT_OF(sk_renderers)); return 1;
    case SM_RENDER_RESOLUTION:
        v->render_resolution = wrap(v->render_resolution, direction, SK_COUNT_OF(sk_render_resolutions));
        return 1;
    case SM_FILTER: v->filter = wrap(v->filter, direction, SK_COUNT_OF(sk_filters)); return 1;
    case SM_INTEGER: v->integer ^= 1; return 1;
    case SM_VIVID: v->vivid ^= 1; return 1;
    case SM_VIDEO: v->video ^= 1; return 1;
    case SM_FPS_TITLE: v->fps_title ^= 1; return 1;
    case SM_RESOLUTION_TITLE: v->resolution_title ^= 1; return 1;
    case SM_FRAME_COUNTER: v->frame_counter ^= 1; return 1;
    case SM_SKIP_DIALOGUE: v->skip_dialogue ^= 1; return 1;
    case SM_VIDEO_SUBTITLES: v->video_subtitles ^= 1; return 1;
    case SM_ORIGINAL_FM: v->original_fm ^= 1; return 1;
    case SM_MODERN_INVENTORY: v->modern_inventory ^= 1; return 1;
    case SM_ITEM_HIGHLIGHT: v->item_highlight ^= 1; return 1;
    case SM_COMPASS: v->compass ^= 1; return 1;
    case SM_MINIMAP: v->minimap ^= 1; return 1;
    case SM_REVEAL_MAP: v->reveal_map ^= 1; return 1;
    case SM_WAYPOINTS: v->waypoints ^= 1; return 1;
    case SM_WAYPOINT_ROUTE: v->waypoint_route ^= 1; return 1;
    case SM_OBJECTIVE_TEXT: v->objective_text ^= 1; return 1;
    case SM_SHOW_ENEMY_HEALTH: v->show_enemy_health ^= 1; return 1;
    case SM_INFINITE_HEALTH: v->infinite_health ^= 1; return 1;
    case SM_INFINITE_ALLY_HEALTH: v->infinite_ally_health ^= 1; return 1;
    case SM_UNLOCK_DOORS: v->unlock_doors ^= 1; return 1;
    case SM_UNARMED_DAMAGE: v->unarmed_damage ^= 1; return 1;
    case SM_NO_CLIP: v->no_clip ^= 1; return 1;
    case SM_DAMAGE_MULTIPLIER:
        v->damage_multiplier = wrap(v->damage_multiplier, direction, SK_COUNT_OF(sk_damage_multipliers));
        return 1;
    default: return 0;
    }
}

static void section(sm_row_t* rows, int* n, int max, const char* text) {
    if (*n >= max) return;
    memset(&rows[*n], 0, sizeof rows[*n]);
    rows[*n].kind = SM_ROW_SECTION;
    rows[*n].item = -1;
    snprintf(rows[*n].text, sizeof rows[*n].text, "%s", tr(text));
    ++*n;
}

static void item(const sm_state_t* s, sm_row_t* rows, int* n, int max, int which, const char* text, const char* value,
                 int lit) {
    if (*n >= max) return;
    memset(&rows[*n], 0, sizeof rows[*n]);
    rows[*n].kind = SM_ROW_ITEM;
    rows[*n].item = which;
    rows[*n].enabled = 1;
    rows[*n].selected = s->cursor == which;
    rows[*n].lit = lit;
    snprintf(rows[*n].text, sizeof rows[*n].text, "%s", tr(text));
    snprintf(rows[*n].value, sizeof rows[*n].value, "%s", value ? tr(value) : "");
    ++*n;
}

/* The row's name followed by the hotkey that does the same, as in "Filter (F12)". */
static void item_key(const sm_state_t* s, sm_row_t* rows, int* n, int max, int which, const char* text,
                     const char* value, int lit, sk_key_action_t action) {
    char key[SM_TEXT_MAX / 2];
    char name[SM_TEXT_MAX];
    sk_hotkey_label(action, key, sizeof key);
    snprintf(name, sizeof name, key[0] ? "%s (%s)" : "%s", tr(text), key);
    item(s, rows, n, max, which, name, value, lit);
}

static const char* label(const sk_choice_t* choices, int count, int index) {
    return choices[index >= 0 && index < count ? index : 0].label;
}

int sm_rows(const sm_state_t* s, const sm_values_t* v, sm_row_t* rows, int max) {
    int n = 0;
    section(rows, &n, max, "Display");
    item_key(s, rows, &n, max, SM_DISPLAY_MODE, "Display mode", sk_display_modes[v->fullscreen ? 1 : 0].label, 0,
             SK_KEY_FULLSCREEN);
    item(s, rows, &n, max, SM_PRESENTATION, "Presentation", sk_presentations[v->stretch ? 1 : 0].label, 0);
    item(s, rows, &n, max, SM_VSYNC, "VSync", k_off_on[v->vsync != 0], v->vsync != 0);
    section(rows, &n, max, "Graphics");
    item(s, rows, &n, max, SM_RENDERER, "Renderer", label(sk_renderers, SK_COUNT_OF(sk_renderers), v->renderer),
         v->renderer != 0);
    item(s, rows, &n, max, SM_RENDER_RESOLUTION, "Render resolution",
         label(sk_render_resolutions, SK_COUNT_OF(sk_render_resolutions), v->render_resolution), 0);
    item_key(s, rows, &n, max, SM_FILTER, "Filter", label(sk_filters, SK_COUNT_OF(sk_filters), v->filter), 0,
             SK_KEY_NEXT_FILTER);
    item(s, rows, &n, max, SM_INTEGER, "Integer scaling", k_off_on[v->integer != 0], v->integer != 0);
    item_key(s, rows, &n, max, SM_VIVID, "Vivid color", k_off_on[v->vivid != 0], v->vivid != 0, SK_KEY_VIVID);
    item(s, rows, &n, max, SM_VIDEO, "Video enhancements", k_off_on[v->video != 0], v->video != 0);
    section(rows, &n, max, "Gameplay");
    item(s, rows, &n, max, SM_FPS_TITLE, "Frame rate in title", k_off_on[v->fps_title != 0], v->fps_title != 0);
    item(s, rows, &n, max, SM_RESOLUTION_TITLE, "Render resolution in title", k_off_on[v->resolution_title != 0],
         v->resolution_title != 0);
    item_key(s, rows, &n, max, SM_FRAME_COUNTER, "Frame counter", k_off_on[v->frame_counter != 0], v->frame_counter != 0,
             SK_KEY_FRAME_COUNTER);
    item(s, rows, &n, max, SM_SKIP_DIALOGUE, "Skip Dialogue", k_off_on[v->skip_dialogue != 0], v->skip_dialogue != 0);
    item(s, rows, &n, max, SM_VIDEO_SUBTITLES, "Video Subtitles", k_off_on[v->video_subtitles != 0], v->video_subtitles != 0);
    item(s, rows, &n, max, SM_ORIGINAL_FM, "Original FM (OPL3)", k_off_on[v->original_fm != 0], v->original_fm != 0);
    item(s, rows, &n, max, SM_MODERN_INVENTORY, "Modern Inventory", k_off_on[v->modern_inventory != 0], v->modern_inventory != 0);
    item(s, rows, &n, max, SM_ITEM_HIGHLIGHT, "Item Highlight", k_off_on[v->item_highlight != 0], v->item_highlight != 0);
    item(s, rows, &n, max, SM_COMPASS, "Enable Compass", k_off_on[v->compass != 0], v->compass != 0);
    item(s, rows, &n, max, SM_MINIMAP, "Enable Minimap", k_off_on[v->minimap != 0], v->minimap != 0);
    item(s, rows, &n, max, SM_REVEAL_MAP, "Reveal Full Map", k_off_on[v->reveal_map != 0], v->reveal_map != 0);
    item(s, rows, &n, max, SM_WAYPOINTS, "Enable Waypoints", k_off_on[v->waypoints != 0], v->waypoints != 0);
    item(s, rows, &n, max, SM_WAYPOINT_ROUTE, "Show Waypoint Route", k_off_on[v->waypoint_route != 0], v->waypoint_route != 0);
    item(s, rows, &n, max, SM_OBJECTIVE_TEXT, "Show Objective Text", k_off_on[v->objective_text != 0], v->objective_text != 0);
    item(s, rows, &n, max, SM_SHOW_ENEMY_HEALTH, "Show Enemy Health", k_off_on[v->show_enemy_health != 0],
         v->show_enemy_health != 0);
    section(rows, &n, max, "Cheats");
    item(s, rows, &n, max, SM_INFINITE_HEALTH, "Infinite Health", k_off_on[v->infinite_health != 0],
         v->infinite_health != 0);
    item(s, rows, &n, max, SM_INFINITE_ALLY_HEALTH, "Infinite Ally Health", k_off_on[v->infinite_ally_health != 0],
         v->infinite_ally_health != 0);
    item(s, rows, &n, max, SM_UNLOCK_DOORS, "Unlock All Doors", k_off_on[v->unlock_doors != 0], v->unlock_doors != 0);
    item(s, rows, &n, max, SM_UNARMED_DAMAGE, "Unarmed Damage", k_off_on[v->unarmed_damage != 0], v->unarmed_damage != 0);
    item(s, rows, &n, max, SM_DAMAGE_MULTIPLIER, "Damage Multiplier",
         label(sk_damage_multipliers, SK_COUNT_OF(sk_damage_multipliers), v->damage_multiplier), v->damage_multiplier > 0);
    item(s, rows, &n, max, SM_NO_CLIP, "No Clip", k_off_on[v->no_clip != 0], v->no_clip != 0);
    item(s, rows, &n, max, SM_CLOSE, "Close", "", 0);
    return n;
}

int sm_key(sm_state_t* s, sm_values_t* v, unsigned vk, int down, int repeat) {
    vk &= 0xFFu;
    if (!down || !s->open) return SM_NOTHING;
    switch (vk) {
    case VK_UP_: s->cursor = wrap(s->cursor, -1, SM_ITEM_COUNT); return SM_NOTHING;
    case VK_DOWN_: s->cursor = wrap(s->cursor, 1, SM_ITEM_COUNT); return SM_NOTHING;
    case VK_LEFT_: return sm_step(v, s->cursor, -1) ? SM_CHANGED : SM_NOTHING;
    case VK_RIGHT_: return sm_step(v, s->cursor, 1) ? SM_CHANGED : SM_NOTHING;
    case VK_RETURN_:
        if (repeat) return SM_NOTHING;
        if (s->cursor == SM_CLOSE) {
            sm_close(s);
            return SM_CLOSED;
        }
        return sm_step(v, s->cursor, 1) ? SM_CHANGED : SM_NOTHING;
    case VK_ESCAPE_:
    case VK_F10_:
        if (repeat) return SM_NOTHING;
        sm_close(s);
        return SM_CLOSED;
    default: return SM_NOTHING;
    }
}

int sm_click(sm_state_t* s, sm_values_t* v, int which) {
    if (!s->open || which < 0 || which >= SM_ITEM_COUNT) return SM_NOTHING;
    s->cursor = which;
    if (which == SM_CLOSE) {
        sm_close(s);
        return SM_CLOSED;
    }
    return sm_step(v, which, 1) ? SM_CHANGED : SM_NOTHING;
}
