#include "enemy_health.h"

#include <stdatomic.h>
#include <string.h>

static atomic_int g_enabled;

void sk_enemy_health_set(int on) { atomic_store(&g_enabled, on != 0); }
int sk_enemy_health_enabled(void) { return atomic_load(&g_enabled); }

/* SKELETON SLIME ANT SKULL SPIKER ELEMENTL ZOMBIE LTHDWARF SHARGA ICEWITCH LANDSNAK SZOMBIE SHAMAN TROLL CHNDWARF WASP
 * SSKEL PLTDWARF SSKULL TOADSTOL FUNGI_M L3SNAKE ICESHARG. GUARD, the elves, Thera, the fae, the kings, the queen and the
 * dragon are left out: whether they fight depends on the story. */
#define HOSTILE_TYPES                                                                                                    \
    ((1ull << 0) | (1ull << 1) | (1ull << 2) | (1ull << 3) | (1ull << 4) | (1ull << 5) | (1ull << 6) | (1ull << 7) |     \
     (1ull << 8) | (1ull << 9) | (1ull << 11) | (1ull << 20) | (1ull << 23) | (1ull << 28) | (1ull << 29) |              \
     (1ull << 31) | (1ull << 32) | (1ull << 33) | (1ull << 34) | (1ull << 36) | (1ull << 41) | (1ull << 42) | (1ull << 44))

int eh_type_hostile(int type) { return type >= 0 && type < 64 && ((HOSTILE_TYPES >> type) & 1ull) != 0; }

int eh_state_dying(int state) { return state == -0x30 || state == -0x2F; }

static int16_t word(const uint8_t* p) {
    int16_t v;
    memcpy(&v, p, sizeof v);
    return v;
}

static const uint8_t* at(const nav_memory_t* m, uint32_t va, uint32_t size) { return m->map(m->user, va, size); }

static void name_of(const nav_memory_t* m, int type, char* out) {
    const uint8_t* t = at(m, EH_TYPES_VA + (uint32_t)type * EH_TYPE_SIZE, EH_TYPE_NAME);
    int n = 0;
    out[0] = 0;
    if (!t) return;
    for (; n < EH_TYPE_NAME && t[n] >= 0x20 && t[n] < 0x7F; ++n) out[n] = (char)((n && t[n] >= 'A' && t[n] <= 'Z') ? t[n] + 32 : t[n]);
    out[n] = 0;
}

static int class_health(const nav_memory_t* m, int index) {
    if (index < 0 || index >= EH_CLASS_COUNT) return -1;
    const uint8_t* c = at(m, EH_CLASSES_VA + (uint32_t)index * EH_CLASS_SIZE, EH_CLASS_SIZE);
    return c && word(c + 2) > 0 ? word(c + 2) : -1;
}

/* A wall or a closed door between the party and the cell it faces. */
static int blocked(const nav_snapshot_t* s) {
    const nav_cell_t* here = nav_cell(s, s->x, s->y);
    if (!here) return 1;
    const nav_edge_t edge = nav_edge(here->walls, s->direction);
    return edge == NAV_EDGE_WALL || edge == NAV_EDGE_DOOR_CLOSED;
}

void eh_read(const nav_memory_t* memory, const nav_snapshot_t* s, eh_view_t* out) {
    int ax = 0, ay = 0;
    out->count = 0;
    if (!memory || !memory->map || !s || !s->valid || !nav_neighbour(s->x, s->y, s->direction, &ax, &ay)) return;
    const int open_ahead = !blocked(s) && nav_cell(s, ax, ay) != NULL;
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < EH_ACTOR_COUNT && out->count < EH_MAX; ++i) {
            /* Each read is used before the next: a reader may hand back one reused buffer. */
            const uint8_t* a = at(memory, EH_ACTORS_VA + (uint32_t)i * EH_ACTOR_SIZE, EH_ACTOR_SIZE);
            if (!a) return;
            const int type = word(a + EH_ACTOR_TYPE), x = word(a + EH_ACTOR_X), y = word(a + EH_ACTOR_Y);
            const int health = word(a + EH_ACTOR_HEALTH), state = word(a + EH_ACTOR_STATE), klass = word(a + EH_ACTOR_CLASS);
            const int here = x == s->x && y == s->y, ahead = open_ahead && x == ax && y == ay;
            if (pass == 0 ? !here : !ahead) continue;
            if (!eh_type_hostile(type) || health <= 0 || eh_state_dying(state)) continue;
            eh_enemy_t* e = &out->enemy[out->count++];
            e->actor = i;
            e->type = type;
            e->x = x;
            e->y = y;
            e->health = health;
            e->ahead = pass;
            const int max = class_health(memory, klass);
            e->max_health = max > 0 && health <= max ? max : -1;
            name_of(memory, type, e->name);
        }
    }
}
