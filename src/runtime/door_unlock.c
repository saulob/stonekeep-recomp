#include "door_unlock.h"

#include <stdio.h>

#include "door_policy.h"
#include "dos32.h"
#include "recomp_types.h"

static const uint8_t k_wall_bit[4] = { 0x08, 0x02, 0x04, 0x01 };
static const uint8_t k_door_bit[4] = { 0x80, 0x20, 0x40, 0x10 };
static const char k_directions[] = "NWSE";

static void (*g_log)(const char* line);

void sk_door_set_log(void (*log)(const char* line)) { g_log = log; }

static int16_t word(uint32_t va) { return *(const int16_t*)dos32_mem(va); }
static uint32_t dword(uint32_t va) { return *(const uint32_t*)dos32_mem(va); }

typedef struct {
    int floor, x, y, direction;
    door_verdict_t verdict;
} door_event_t;

static void report(const door_event_t* e, const door_ask_t* a, int key) {
    static door_event_t last = { -1, -1, -1, -1, DOOR_ORIGINAL };
    if (!g_log || (e->floor == last.floor && e->x == last.x && e->y == last.y && e->direction == last.direction &&
                   e->verdict == last.verdict))
        return;
    last = *e;
    char line[256];
    snprintf(line, sizeof line, "doors: level %d (%d, %d) facing %c, code %d, lock word %d, key word %d: %s", e->floor, e->x,
             e->y, e->direction >= 0 && e->direction < 4 ? k_directions[e->direction] : '?', a->code, a->lock_word, key,
             door_verdict_text(e->verdict));
    g_log(line);
}

void sk_door_authorize(void) {
    door_ask_t ask = { door_unlock_enabled(), (int)(g_eax & 0xFFFFu), 0, 0, 0, 0 };
    if (!ask.enabled || ask.answer) return;
    door_event_t e = { word(SK_FLOOR_VA), word(SK_DOOR_X_VA), word(SK_DOOR_Y_VA), word(SK_DOOR_DIR_VA), DOOR_PROTECTED_CONTEXT };
    const int width = word(SK_MAP_WIDTH_VA), height = word(SK_MAP_HEIGHT_VA);
    int key = 0;
    if (e.x >= 0 && e.y >= 0 && e.x < width && e.y < height && e.direction >= 0 && e.direction < 4) {
        const uint32_t cell = dword(SK_GRID_POINTER_VA) +
                              (uint32_t)(word(SK_ROW_OFFSETS_VA + 2u * (uint32_t)e.y) + e.x) * SK_CELL_BYTES;
        const uint8_t walls = *dos32_mem(cell + SK_CELL_WALLS);
        ask.code = word(cell + SK_CELL_CODE);
        ask.lock_word = word(cell + SK_CELL_LOCK);
        key = word(cell + SK_CELL_KEY);
        ask.closed_door_ahead = (walls & k_door_bit[e.direction]) && (walls & k_wall_bit[e.direction]);
        ask.own_callback = ask.code >= 0 && dword(SK_DOOR_CALLBACK_VA) == dword(SK_CELL_CALLBACKS_VA + 4u * (uint32_t)ask.code);
    }
    e.verdict = door_decide(&ask);
    door_count(e.verdict);
    report(&e, &ask, key);
    if (e.verdict == DOOR_UNLOCKED) g_eax = (g_eax & 0xFFFF0000u) | 1u;
}
