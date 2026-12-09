#include "objectives.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
static SRWLOCK g_lock = SRWLOCK_INIT;
#define LOCK() AcquireSRWLockExclusive(&g_lock)
#define UNLOCK() ReleaseSRWLockExclusive(&g_lock)
#else
#include <pthread.h>
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
#define LOCK() pthread_mutex_lock(&g_lock)
#define UNLOCK() pthread_mutex_unlock(&g_lock)
#endif

#define HAND_NONE (-5)
#define LIST_END (-4)
#define MEMBER_ABSENT (-1)

enum { RUNE_SHRINK = 13, RUNE_FIREBOLT = 21,
       SCROLL = 220, FIRST_RUNECASTER = 105, RUNECASTERS = 5, RUNECASTER_BYTES = 0x91,
       CHISEL = 123, DRAIN_CYLINDER = 127, DAISY_CHAIN = 129, CLOVER = 140, RUINS_BRONZE_KEY = 155,
       IVORY_KEY = 158, THROGGI_KEY = 163,
       KEY_HALF_FIRST = 170, KEY_HALF_SECOND = 171, FLINT = 177, SEWER_STATUE = 236,
       ORB_MERCURY = 178, ORB_NEPTUNE = 185, ORB_PLUTO = 186, ALTAR_ORBS = 9, SILVER_ANKH = 232 };
#define LEARNED_RUNES_VA 0x69C188u
#define RUNECASTERS_VA 0x69C804u
#define CLOVER_COUNT_VA 0x69C6DCu

#define ALTAR_STACK_VA 0x69C2D8u
#define ALTAR_COUNT_VA 0x69C6D8u
#define ENDING_VA 0x69CAF7u

static int missing_orb(int index, const uint8_t* has) {
    const int guardian = index == ob_index_of("tower1.gatekeeper");
    if (!guardian && index != ob_index_of("tower4.orbs") && index != ob_index_of("tower4.portal")) return 0;
    for (int i = 0; i < ALTAR_ORBS; i++)
        if (!has[ORB_MERCURY + i] && (!guardian || (i != 2 && i != 8))) return ORB_MERCURY + i;
    return 0;
}

static int orb_source(int type) {
    static const char* const sources[ALTAR_ORBS] = {
        "ice.helion_orb", "mines.aquila_orb", "tower4.khull", "temple.azrael", "palace.marif",
        "ruins.afri_orb", "pits.saffrini_orb", "faerie.yoth_orb", "tower4.khull",
    };
    return type >= ORB_MERCURY && type <= ORB_PLUTO ? ob_index_of(sources[type - ORB_MERCURY]) : -1;
}

static int read_word(const uint8_t* p) {
    return (int16_t)(uint16_t)(p[0] | p[1] << 8);
}

static int word_at(const nav_memory_t* m, uint32_t va, int* out) {
    const uint8_t* p = m->map(m->user, va, 2);
    if (!p) return 0;
    *out = read_word(p);
    return 1;
}

/* An item's word as the game reads it: its index times 0x2F from the table, wrapping like the 32-bit address does. */
static int item_word(const nav_memory_t* m, int item, uint32_t offset, int* out) {
    return word_at(m, OB_ITEMS_VA + (uint32_t)((int32_t)item * OB_ITEM_BYTES) + offset, out);
}

static int is_type(const nav_memory_t* m, int item, int type) {
    int t;
    return item_word(m, item, 0, &t) && (int16_t)t == (int16_t)type;
}

/* 0x417D8D: a key held as a bit of a keyring. */
static int on_keyring(const nav_memory_t* m, int item, int type) {
    int t, mask, bits;
    if (!item_word(m, item, 0, &t) || t != OB_KEYRING_TYPE || type < OB_KEY_FIRST || type > OB_KEY_LAST) return 0;
    const int low = type < OB_KEY_HIGH;
    if (!word_at(m, (low ? OB_KEY_MASKS_LOW_VA : OB_KEY_MASKS_HIGH_VA) + (uint32_t)type * 2u, &mask) ||
        !item_word(m, item, low ? 0x2Bu : 0x2Du, &bits))
        return 0;
    return (mask & bits & 0xFFFF) != 0;
}

static int matches(const nav_memory_t* m, int item, int type, int scroll) {
    int id;
    return is_type(m, item, type) && (scroll < 0 || (item_word(m, item, 4, &id) && (id & 0x7FFF) == scroll));
}

static int party_has(const nav_memory_t* m, int type, int scroll) {
    int hand, item;
    if (!m || !m->map || !word_at(m, OB_HAND_VA, &hand) || !word_at(m, OB_BACKPACK_VA, &item)) return -1;
    if (hand != HAND_NONE && (matches(m, hand, type, scroll) || (scroll < 0 && on_keyring(m, hand, type)))) return 1;
    for (int steps = 0; item != LIST_END; steps++) {
        if (steps >= 2000) return -1; /* the game would never come back: not a list play makes */
        if (matches(m, item, type, scroll) || (scroll < 0 && on_keyring(m, item, type))) return 1;
        if (!item_word(m, item, OB_ITEM_NEXT, &item)) return -1;
    }
    for (int i = 0; i < OB_MEMBERS; i++) {
        const uint32_t member = OB_PARTY_VA + (uint32_t)i * OB_MEMBER_BYTES;
        int present, slot;
        if (!word_at(m, member, &present)) return -1;
        if (present == MEMBER_ABSENT) continue;
        static const uint32_t k_slots[] = { 0x63, 0x65, 0x33, 0x35, 0x37, 0x39 };
        for (int k = 0; k < (int)(sizeof k_slots / sizeof k_slots[0]); k++) {
            if (!word_at(m, member + k_slots[k], &slot)) return -1;
            if (matches(m, slot, type, scroll)) return 1;
        }
    }
    return 0;
}

int ob_party_has(const nav_memory_t* m, int type) { return party_has(m, type, -1); }

static const struct {
    int mana;
    int scroll[3];
} k_runes[RUNE_FIREBOLT + 1] = {
    [RUNE_SHRINK] = { 4, { 14, 41, 63 } },
    [RUNE_FIREBOLT] = { 1, { 4, 65, -1 } },
};

/* 0x476C0A scales the base mana cost by the inscribed metarunes. */
static int rune_cost(int mana, int inscription) {
    const int weight = ((inscription & 0x8000) ? 6 : 0) + ((inscription & 0x4000) ? 8 : 0) +
                       ((inscription & 0x2000) ? 10 : 0) + ((inscription & 0x1000) ? 5 : 0) + ((inscription & 0x0800) ? 6 : 0);
    return weight ? (mana * weight + 3) / 4 : mana;
}

static ob_spell_t read_spell(const nav_memory_t* m, const uint8_t* has, int spell) {
    ob_spell_t out = { 0 };
    int learned;
    if (!word_at(m, LEARNED_RUNES_VA + (uint32_t)spell * 2u, &learned)) return out;
    out.known = 1;
    out.learned = learned != 0;
    if (!out.learned) {
        for (int i = 0; i < 3; i++)
            if (k_runes[spell].scroll[i] >= 0 && party_has(m, SCROLL, k_runes[spell].scroll[i]) == 1)
                out.has_scroll = 1;
    }
    for (int i = 0; i < RUNECASTERS; i++) {
        if (!has[FIRST_RUNECASTER + i]) continue;
        const uint32_t base = RUNECASTERS_VA + (uint32_t)i * RUNECASTER_BYTES;
        int mana;
        if (!word_at(m, base + 2, &mana)) return (ob_spell_t){ 0 };
        out.has_caster = 1;
        out.charged |= mana >= k_runes[spell].mana;
        for (int slot = 0; slot < 8; slot++) {
            int rune;
            if (!word_at(m, base + 0x5F + (uint32_t)slot * 2u, &rune)) return (ob_spell_t){ 0 };
            if ((rune & 0x1FF) == spell && mana >= rune_cost(k_runes[spell].mana, rune)) out.ready = 1;
        }
    }
    return out;
}

ob_spell_t ob_read_firebolt(const nav_memory_t* m, const uint8_t* has) { return read_spell(m, has, RUNE_FIREBOLT); }

static int wanted_item(const nav_memory_t* m, int index, int type, const int* wanted, int count, int spell) {
    if (spell) {
        int scroll;
        if (type != SCROLL || !item_word(m, index, 4, &scroll)) return 0;
        const int id = scroll & 0x7FFF;
        for (int i = 0; i < 3; i++)
            if (k_runes[spell].scroll[i] >= 0 && id == k_runes[spell].scroll[i]) return 1;
        return 0;
    }
    for (int i = 0; i < count; i++)
        if (type == wanted[i] || (type == OB_KEYRING_TYPE && on_keyring(m, index, wanted[i]))) return 1;
    return 0;
}

/* The cell's floor list holds the item: its record's cell is not taken on trust. */
static int on_cell(const nav_memory_t* m, uint32_t cell, int item) {
    int at;
    if (!word_at(m, cell + OB_CELL_ITEMS, &at)) return 0;
    for (int steps = 0; at >= 0 && at < OB_ITEMS_MAX && steps < OB_ITEMS_MAX; steps++) {
        if (at == item) return 1;
        if (!item_word(m, at, OB_ITEM_NEXT, &at)) return 0;
    }
    return 0;
}

static void add_live(ob_live_t* out, int x, int y) {
    for (int i = 0; i < out->count; i++)
        if (out->x[i] == x && out->y[i] == y) return;
    if (out->count >= OB_PLACES_MAX) return;
    out->x[out->count] = (int8_t)x;
    out->y[out->count] = (int8_t)y;
    out->count++;
}

static int list_contains(const nav_memory_t* m, int item, const uint8_t* wanted) {
    for (int steps = 0; item >= 0 && item < OB_ITEMS_MAX && steps < OB_ITEMS_MAX; steps++) {
        if (wanted[item]) return 1;
        if (!item_word(m, item, OB_ITEM_NEXT, &item)) break;
    }
    return 0;
}

static void find_containers(const nav_memory_t* m, const uint8_t* grid, int width, int height,
                            const uint8_t* objects, int object_count, const uint8_t* wanted, ob_live_t* out) {
    uint8_t seen[OB_OBJECTS_MAX] = { 0 };
    for (int i = 0; i < width * height && out->count < OB_PLACES_MAX; i++) {
        int object = read_word(grid + i * NAV_CELL_BYTES + OB_CELL_OBJECTS);
        while (object >= 0 && object < object_count && !seen[object]) {
            seen[object] = 1;
            const uint8_t* record = objects + object * OB_OBJECT_BYTES;
            if (read_word(record) < 0) break;
            if (list_contains(m, read_word(record + OB_OBJECT_ITEMS), wanted)) {
                add_live(out, i % width, i / width);
                break;
            }
            object = read_word(record + OB_OBJECT_NEXT);
        }
    }
    out->container = out->count != 0;
}

/* The living creatures that carry one of the wanted items, where they stand now. */
static void add_carriers(const nav_memory_t* m, const nav_snapshot_t* nav, const uint8_t* wanted, ob_live_t* out) {
    for (int a = 0; a < OB_CREATURES; a++) {
        const uint32_t base = OB_CREATURES_VA + (uint32_t)a * OB_CREATURE_BYTES;
        int health, x, y, item;
        if (!word_at(m, base + 0x46, &health) || !word_at(m, base + 0x12, &x) || !word_at(m, base + 0x10, &y) ||
            !word_at(m, base + OB_CREATURE_ITEMS, &item))
            return;
        if (health <= 0 || x < 0 || y < 0 || x >= nav->width || y >= nav->height) continue;
        if (list_contains(m, item, wanted)) add_live(out, x, y);
    }
}

static void locate_items(const nav_memory_t* m, const nav_snapshot_t* nav, const int* wanted, int count, int spell,
                         ob_live_t* out) {
    int present = 0;
    if ((!count && !spell) || !m || !m->map) return;
    uint32_t grid_va = 0;
    const uint8_t* pointer = m->map(m->user, NAV_GRID_POINTER_VA, 4);
    if (pointer) grid_va = (uint32_t)pointer[0] | (uint32_t)pointer[1] << 8 | (uint32_t)pointer[2] << 16 | (uint32_t)pointer[3] << 24;
    const uint8_t* grid = grid_va ? m->map(m->user, grid_va, (uint32_t)(nav->width * nav->height * NAV_CELL_BYTES)) : NULL;
    if (!grid) return;
    uint8_t matches_item[OB_ITEMS_MAX] = { 0 };
    for (int i = 0; i < OB_ITEMS_MAX; i++) {
        int type, x, y;
        if (!item_word(m, i, 0, &type)) return;
        if (!wanted_item(m, i, type, wanted, count, spell)) continue;
        present = 1;
        matches_item[i] = 1;
        if (!item_word(m, i, OB_ITEM_X, &x) || !item_word(m, i, OB_ITEM_Y, &y)) return;
        if (x < 0 || y < 0 || x >= nav->width || y >= nav->height) continue;
        if (on_cell(m, grid_va + (uint32_t)((y * nav->width + x) * NAV_CELL_BYTES), i)) add_live(out, x, y);
    }
    if (!out->count && present) {
        const uint8_t* objects = m->map(m->user, OB_OBJECTS_VA, OB_OBJECTS_MAX * OB_OBJECT_BYTES);
        if (objects) find_containers(m, grid, nav->width, nav->height, objects, OB_OBJECTS_MAX, matches_item, out);
        if (!out->count) {
            add_carriers(m, nav, matches_item, out);
            out->carried = out->count > 0;
        }
    }
    out->state = out->count ? OB_LIVE_ON_FLOOR : present ? OB_LIVE_OFF_CELLS : OB_LIVE_ABSENT;
}

static int objective_items(const ob_facts_t* f, int index, int* wanted) {
    const ob_objective_t* o = ob_at(index);
    int count = 0;
    if (!o) return count;
    if (index == ob_index_of("mines2.temple") && !f->has[THROGGI_KEY]) wanted[count++] = THROGGI_KEY;
    if (index == ob_index_of("ruins2.mines") && !f->has[SEWER_STATUE]) wanted[count++] = SEWER_STATUE;
    const int finished = ob_done(index, f);
    for (int t = 0; t < 2; t++) {
        const ob_test_t* test = &o->done[t];
        if (test->kind != OB_TEST_HAS_ANY && test->kind != OB_TEST_HAS_ALL && test->kind != OB_TEST_LIES) continue;
        for (int k = 0; k < OB_TYPES_PER_TEST && test->value[k] && count < OB_TYPES_PER_TEST; k++)
            if (test->value[k] > 0 && test->value[k] < OB_TYPES && !(test->kind == OB_TEST_LIES ? finished : f->has[test->value[k]]))
                wanted[count++] = test->value[k];
    }
    return count;
}

void ob_locate(const nav_memory_t* m, const nav_snapshot_t* nav, const ob_facts_t* f, int index, ob_live_t* out) {
    const ob_objective_t* o = ob_at(index);
    int wanted[OB_TYPES_PER_TEST];
    memset(out, 0, sizeof *out);
    out->objective = index;
    out->level = nav ? nav->level : -1;
    out->map_serial = nav ? nav->map_serial : 0;
    if (!o || !nav || !nav->valid || o->level != nav->level) return;
    const int count = objective_items(f, index, wanted);
    locate_items(m, nav, wanted, count, 0, out);
}

enum { CREATURE_TYPES = 50, CREATURE_TYPE_BYTES = 0x52 };

typedef struct {
    int instance, shared;
} mms_sizes_t;

static int read_mms_sizes(const nav_memory_t* m, const ob_files_t* files, int level, int type, mms_sizes_t* sizes) {
    if (sizes->instance >= 0) return 1;
    const uint8_t* def = m->map(m->user, 0x4F0E26u + (uint32_t)type * CREATURE_TYPE_BYTES, 10);
    if (!def || !def[0] || !memchr(def, 0, 9)) return 0;
    char name[16];
    int drained = 1;
    if (level == 3 && !word_at(m, 0x69C712u, &drained)) return 0;
    const char* prefix = level == 3 && !drained && type != 0 ? "W" : "";
    if (def[9]) {
        const uint8_t* variant = m->map(m->user, 0x4E5F59u + (uint32_t)def[9] * 23u + (uint32_t)level, 1);
        if (!variant || *variant > 99) return 0;
        snprintf(name, sizeof name, "%s%s.S%02u", prefix, (const char*)def, (unsigned)*variant);
    } else {
        snprintf(name, sizeof name, "%s%s.MMS", prefix, (const char*)def);
    }
    uint8_t header[7];
    if (!files->read_mms(files->user, level, name, header) || header[0] != 0x2A || header[1] != 8 || header[4] != 8) return 0;
    const int instance = read_word(header + 2);
    const int shared = read_word(header + 5);
    if (instance < 0 || shared < 0) return 0;
    *sizes = (mms_sizes_t){ instance, shared };
    return 1;
}

typedef struct {
    int type;              /* only this creature type carries */
    const uint8_t* shared; /* its script words common to the type, NULL when the floor saves none */
    int shared_words;
} saved_type_t;

/* 0x44D731 writes the exchange table, type state, then all 96 actor slots. */
static int saved_carrier(const nav_memory_t* m, const ob_files_t* files, int level, const uint8_t* p, const uint8_t* end,
                         int width, int height, const uint8_t* wanted, saved_type_t* only, int8_t* found_x, int8_t* found_y) {
    const uint8_t* shared = NULL;
    int shared_words = 0;
    if (only) only->shared = NULL;
    if (!files->read_mms || end - p < 2) return 0;
    const int exchanges = read_word(p);
    p += 2;
    if (exchanges != 25 || end - p < exchanges * 6) return 0;
    p += exchanges * 6;
    mms_sizes_t sizes[CREATURE_TYPES];
    for (int type = 0; type < CREATURE_TYPES; type++) {
        sizes[type].instance = -1;
        if (end - p < 4) return 0;
        const int active = read_word(p) > 0 || (type >= 13 && type <= 19);
        p += 4;
        if (!active || type == 12) continue;
        if (!read_mms_sizes(m, files, level, type, &sizes[type]) || end - p < sizes[type].shared * 2) return 0;
        if (only && type == only->type) {
            shared = p;
            shared_words = sizes[type].shared;
        }
        p += sizes[type].shared * 2;
    }
    int x = -1, y = -1;
    for (int i = 0; i < OB_CREATURES; i++) {
        if (end - p < OB_CREATURE_BYTES) return 0;
        const int type = read_word(p);
        if (type != -1) {
            if (type < 0 || type >= CREATURE_TYPES || !read_mms_sizes(m, files, level, type, &sizes[type])) return 0;
            const int cx = read_word(p + 0x12), cy = read_word(p + 0x10);
            if (x < 0 && (!only || type == only->type) && read_word(p + 0x46) > 0 && cx >= 0 && cx < width && cy >= 0 &&
                cy < height && list_contains(m, read_word(p + OB_CREATURE_ITEMS), wanted)) {
                x = cx;
                y = cy;
            }
        }
        p += OB_CREATURE_BYTES;
        if (type == -1) continue;
        if (end - p < sizes[type].instance * 2) return 0;
        p += sizes[type].instance * 2;
    }
    if (p != end) return 0;
    if (only) {
        only->shared = shared;
        only->shared_words = shared_words;
    }
    if (x < 0) return 0;
    *found_x = (int8_t)x;
    *found_y = (int8_t)y;
    return 1;
}

enum { SAVE_LIMIT = 256 * 1024 };

typedef struct {
    int width, height, object_count;
    const uint8_t *grid, *objects, *actors, *end;
} saved_floor_t;

static int read_saved_floor(const ob_files_t* files, int level, uint8_t* data, saved_floor_t* out) {
    enum { HEADER = 11, TABLES = 0x12C0 + 2 + 0x16C8 };
    char name[32];
    snprintf(name, sizeof name, "%s.SAV", ob_floor_file(level));
    const uint32_t size = files->read(files->user, name, data, SAVE_LIMIT);
    if (size < HEADER || size > SAVE_LIMIT || memcmp(data, "\002\0001.05", 7)) return 0;
    const int height = read_word(data + 7), width = read_word(data + 9);
    if (width < 1 || height < 1 || width > NAV_SIDE_MAX || height > NAV_SIDE_MAX) return 0;
    const uint32_t objects = HEADER + (uint32_t)(width * height * NAV_CELL_BYTES) + TABLES;
    if (size < objects + 2) return 0;
    const int count = read_word(data + objects);
    if (count < 0 || count > OB_OBJECTS_MAX || size < objects + 2 + (uint32_t)count * OB_OBJECT_BYTES) return 0;
    *out = (saved_floor_t){ width, height, count, data + HEADER, data + objects + 2,
                            data + objects + 2 + (uint32_t)count * OB_OBJECT_BYTES, data + size };
    return 1;
}

static int floor_with_items(const nav_memory_t* m, const ob_files_t* files, const ob_facts_t* f, const int* wanted,
                            int count, int spell, int8_t* found_x, int8_t* found_y, uint8_t* carried) {
    if (carried) *carried = 0;
    if (!files || !files->read || (!count && !spell)) return 0;
    uint8_t matches_item[OB_ITEMS_MAX] = { 0 };
    int found = 0;
    for (int i = 0; i < OB_ITEMS_MAX; i++) {
        int type;
        if (!item_word(m, i, 0, &type)) return 0;
        matches_item[i] = (uint8_t)wanted_item(m, i, type, wanted, count, spell);
        found |= matches_item[i];
    }
    if (!found) return 0;
    uint8_t data[SAVE_LIMIT];
    for (int level = 1; level < NAV_LEVELS; level++) {
        saved_floor_t floor;
        if (level == f->level || !(f->visited & (1u << level)) || !read_saved_floor(files, level, data, &floor)) continue;
        for (int i = 0; i < OB_ITEMS_MAX; i++) {
            int x, y;
            if (!matches_item[i] || !item_word(m, i, OB_ITEM_X, &x) || !item_word(m, i, OB_ITEM_Y, &y) ||
                x < 0 || y < 0 || x >= floor.width || y >= floor.height) continue;
            int at = read_word(floor.grid + (y * floor.width + x) * NAV_CELL_BYTES + OB_CELL_ITEMS);
            for (int steps = 0; at >= 0 && at < OB_ITEMS_MAX && steps < OB_ITEMS_MAX; steps++) {
                if (at == i) {
                    *found_x = (int8_t)x;
                    *found_y = (int8_t)y;
                    return level;
                }
                if (!item_word(m, at, OB_ITEM_NEXT, &at)) break;
            }
        }
        ob_live_t saved = { 0 };
        find_containers(m, floor.grid, floor.width, floor.height, floor.objects, floor.object_count, matches_item, &saved);
        if (saved.count) {
            *found_x = saved.x[0];
            *found_y = saved.y[0];
            return level;
        }
        if (saved_carrier(m, files, level, floor.actors, floor.end, floor.width, floor.height, matches_item, NULL,
                          found_x, found_y)) {
            if (carried) *carried = 1;
            return level;
        }
    }
    return 0;
}

uint32_t ob_visited_floors(const ob_files_t* files) {
    uint32_t bits = 0;
    char name[32];
    if (!files || !files->exists) return 0;
    for (int level = 1; level < NAV_LEVELS; level++) {
        snprintf(name, sizeof name, "%s.SAV", ob_floor_file(level));
        if (files->exists(files->user, name)) bits |= 1u << level;
    }
    return bits;
}

int ob_change_is_play(int from, int to, int x, int y, uint32_t visited_before, uint32_t visited_after) {
    if (from < 0 || from >= NAV_LEVELS || from == to || !ob_floor_change_proven(from, to, x, y)) return 0;
    const uint32_t expected = visited_before | 1u << from;
    return (visited_after & ~expected) == 0 && (visited_before & ~visited_after) == 0;
}

void ob_source_reset(ob_source_t* s) {
    memset(s, 0, sizeof *s);
    ob_tracker_reset(&s->track);
    s->visited_cells = -1;
    s->left = -1;
    s->live.objective = -1;
}

/* Play saves only the floor it leaves and removes none. */
static int files_by_play(const ob_source_t* s, uint32_t visited) {
    const uint32_t allowed = s->visited | (s->left >= 0 && s->left < 32 ? 1u << s->left : 0u);
    return (visited & ~allowed) == 0 && (s->visited & ~visited) == 0;
}

static int locate_scroll(const nav_memory_t* m, const nav_snapshot_t* nav, const ob_files_t* files, const ob_facts_t* f,
                         ob_spell_goal_t* goal, int spell, int check_saved) {
    ob_live_t found = { .level = nav->level, .map_serial = nav->map_serial };
    if (goal->spell.known && !goal->spell.learned && !goal->spell.has_scroll) {
        locate_items(m, nav, NULL, 0, spell, &found);
        if (found.state == OB_LIVE_OFF_CELLS && check_saved)
            found.saved_floor = floor_with_items(m, files, f, NULL, 0, spell, &found.saved_x, &found.saved_y, NULL);
        else if (!found.count && !check_saved) {
            found.saved_floor = goal->scroll.saved_floor;
            found.saved_x = goal->scroll.saved_x;
            found.saved_y = goal->scroll.saved_y;
        }
    }
    const int changed = memcmp(&found, &goal->scroll, sizeof found) != 0;
    goal->scroll = found;
    return changed;
}

static int locate_caster(const nav_memory_t* m, const nav_snapshot_t* nav, const ob_files_t* files, const ob_facts_t* f,
                         ob_source_t* s, int check_saved) {
    int wanted[RUNECASTERS], held = 0;
    for (int i = 0; i < RUNECASTERS; i++) {
        wanted[i] = FIRST_RUNECASTER + i;
        held |= f->has[FIRST_RUNECASTER + i];
    }
    ob_live_t found = { 0 };
    if (!held && s->shrink.spell.known && s->shrink.spell.learned) {
        found = (ob_live_t){ .objective = ob_index_of("ruins2.runecaster"), .level = nav->level, .map_serial = nav->map_serial };
        locate_items(m, nav, wanted, RUNECASTERS, 0, &found);
        if (found.state == OB_LIVE_OFF_CELLS && check_saved)
            found.saved_floor = floor_with_items(m, files, f, wanted, RUNECASTERS, 0, &found.saved_x, &found.saved_y, NULL);
        else if (!found.count && !check_saved) {
            found.saved_floor = s->caster.saved_floor;
            found.saved_x = s->caster.saved_x;
            found.saved_y = s->caster.saved_y;
        }
    }
    const int changed = memcmp(&found, &s->caster, sizeof found) != 0;
    s->caster = found;
    return changed;
}

static int smith_part(const ob_smith_t* smith, const uint8_t* has) {
    if (has[FLINT] || (has[KEY_HALF_FIRST] && !(smith->halves & 1)) ||
        (has[KEY_HALF_SECOND] && !(smith->halves & 2))) return 0;
    if (!smith->flint && !smith->halves) return has[CHISEL] ? FLINT : CHISEL;
    return !(smith->halves & 1) ? KEY_HALF_FIRST : !(smith->halves & 2) ? KEY_HALF_SECOND : 0;
}

static int has_silver_symbol(const uint8_t* has) {
    return has[SILVER_ANKH] || has[SILVER_ANKH + 1] || has[SILVER_ANKH + 2] || has[SILVER_ANKH + 3];
}

/* The dwarves' script marks each accepted key half in words shared by their type, not by one dwarf. */
enum { SMITH_TYPE = 29, SMITH_LEVEL = 10, SMITH_HALF_WORD = 0x46, SMITH_SHARED_POINTER = 0x2F };

static uint8_t smith_halves(const uint8_t* words) {
    return (uint8_t)((read_word(words) == -1 ? 1 : 0) | (read_word(words + 2) == -1 ? 2 : 0));
}

static void read_smith(const nav_memory_t* m, ob_smith_t* smith) {
    int present = 0;
    for (int i = 0; i < OB_CREATURES; i++) {
        const uint32_t base = OB_CREATURES_VA + (uint32_t)i * OB_CREATURE_BYTES;
        int type, item;
        if (!word_at(m, base, &type)) return;
        if (type != SMITH_TYPE) continue;
        present = 1;
        if (!word_at(m, base + OB_CREATURE_ITEMS, &item)) continue;
        for (int steps = 0; item >= 0 && item < OB_ITEMS_MAX && steps < OB_ITEMS_MAX; steps++) {
            if (is_type(m, item, FLINT)) smith->flint = 1;
            if (!item_word(m, item, OB_ITEM_NEXT, &item)) break;
        }
    }
    const uint8_t* p = present ? m->map(m->user, 0x4F0E26u + SMITH_TYPE * CREATURE_TYPE_BYTES + SMITH_SHARED_POINTER, 4) : NULL;
    if (!p) return;
    const uint32_t va = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
    const uint8_t* words = va && va <= UINT32_MAX - (SMITH_HALF_WORD + 2) * 2u ?
                           m->map(m->user, va + SMITH_HALF_WORD * 2u, 4) : NULL;
    if (words) smith->halves = smith_halves(words);
}

static void read_saved_smith(const nav_memory_t* m, const ob_files_t* files, ob_smith_t* smith) {
    if (!files || !files->read) return;
    uint8_t flint[OB_ITEMS_MAX] = { 0 };
    for (int i = 0; i < OB_ITEMS_MAX; i++) {
        int type;
        if (!item_word(m, i, 0, &type)) return;
        flint[i] = type == FLINT;
    }
    uint8_t data[SAVE_LIMIT];
    saved_floor_t floor;
    if (!read_saved_floor(files, SMITH_LEVEL, data, &floor)) return;
    saved_type_t dwarves = { .type = SMITH_TYPE };
    int8_t x, y;
    if (saved_carrier(m, files, SMITH_LEVEL, floor.actors, floor.end, floor.width, floor.height, flint, &dwarves, &x, &y))
        smith->flint = 1;
    if (dwarves.shared && dwarves.shared_words >= SMITH_HALF_WORD + 2)
        smith->halves = smith_halves(dwarves.shared + SMITH_HALF_WORD * 2);
}

static void locate(ob_source_t* s, const nav_snapshot_t* nav, const nav_memory_t* m, const ob_files_t* files,
                   const ob_facts_t* f, int check_saved) {
    ob_live_t live;
    const int current = s->track.current;
    const int wanted = current == ob_index_of("final.altar") && s->altar.next && !f->has[s->altar.next] ?
                       s->altar.next : missing_orb(current, f->has);
    const int source = orb_source(wanted);
    const int target = source >= 0 ? source : current;
    int wanted_types[OB_TYPES_PER_TEST];
    const int count = source >= 0 ? 1 : objective_items(f, target, wanted_types);
    if (source >= 0) wanted_types[0] = wanted;
    live = (ob_live_t){ .objective = target, .level = nav->level, .map_serial = nav->map_serial };
    locate_items(m, nav, wanted_types, count, 0, &live);
    if (check_saved || (live.state == OB_LIVE_OFF_CELLS && s->live.count))
        s->saved_item_floor = live.state == OB_LIVE_OFF_CELLS ?
                              floor_with_items(m, files, f, wanted_types, count, 0, &s->saved_item_x, &s->saved_item_y,
                                               &s->saved_item_carried) : 0;
    if (!live.count && s->saved_item_floor) {
        live.saved_floor = s->saved_item_floor;
        live.carried = s->saved_item_carried;
        live.saved_x = s->saved_item_x;
        live.saved_y = s->saved_item_y;
    }
    ob_faerie_t faerie;
    memset(&faerie, 0, sizeof faerie);
    if (nav->level == 11 && target == ob_index_of("faerie.yoth_orb") && !(live.count && !live.carried)) {
        int clovers = 0;
        faerie.reveal_troll = word_at(m, CLOVER_COUNT_VA, &clovers) ? clovers > 0 : f->has[CLOVER];
        if (!faerie.reveal_troll) {
            const int chain = DAISY_CHAIN, clover = CLOVER;
            locate_items(m, nav, &clover, 1, 0, &faerie.clover);
            if (!f->has[DAISY_CHAIN]) locate_items(m, nav, &chain, 1, 0, &faerie.chain);
        }
    }
    s->since_locate = 0;
    s->stats.locates++;
    const int shrink = locate_scroll(m, nav, files, f, &s->shrink, RUNE_SHRINK, check_saved);
    const int caster = locate_caster(m, nav, files, f, s, check_saved);
    ob_live_t part = { .level = nav->level, .map_serial = nav->map_serial };
    if (current == ob_index_of("clanhall.smith_key")) {
        const int wanted_part = smith_part(&s->smith, f->has);
        locate_items(m, nav, &wanted_part, wanted_part != 0, 0, &part);
        if (check_saved && part.state == OB_LIVE_OFF_CELLS)
            part.saved_floor = floor_with_items(m, files, f, &wanted_part, 1, 0, &part.saved_x, &part.saved_y, NULL);
        else if (!check_saved && !part.count) part = s->smith.part;
    }
    const int part_changed = memcmp(&part, &s->smith.part, sizeof part) != 0;
    s->smith.part = part;
    ob_live_t afri_key = { 0 };
    if (nav->level == 1 && target == ob_index_of("ruins.afri_orb") && !f->has[RUINS_BRONZE_KEY]) {
        const int key = RUINS_BRONZE_KEY;
        locate_items(m, nav, &key, 1, 0, &afri_key);
    }
    const int key_changed = memcmp(&afri_key, &s->afri_key, sizeof afri_key) != 0;
    s->afri_key = afri_key;
    ob_live_t symbols = { 0 };
    if (nav->level == 20 && !nav->cage_reset && !has_silver_symbol(f->has) &&
        !f->flag[OB_FLAG_CAGE_RESOLVED] && current >= ob_index_of("tower4.arm") && current <= ob_index_of("tower4.capture")) {
        const int wanted_symbols[] = { SILVER_ANKH, SILVER_ANKH + 1, SILVER_ANKH + 2, SILVER_ANKH + 3 };
        locate_items(m, nav, wanted_symbols, 4, 0, &symbols);
    }
    const int symbols_changed = memcmp(&symbols, &s->cage_symbols, sizeof symbols) != 0;
    s->cage_symbols = symbols;
    if (!shrink && !caster && !part_changed && !key_changed && !symbols_changed && !memcmp(&live, &s->live, sizeof live) &&
        !memcmp(&faerie, &s->faerie, sizeof faerie)) return;
    s->live = live;
    s->faerie = faerie;
    s->live_serial++;
    s->stats.moves++;
}

static int count_visited(const nav_snapshot_t* nav) {
    int n = 0;
    for (int i = 0; i < nav->width * nav->height; i++) n += (nav->cells[i].flags & NAV_CELL_VISITED) != 0;
    return n;
}

static uint8_t g_needed[OB_TYPES];
static int g_needed_ready;

static int read_facts(const nav_snapshot_t* nav, const nav_memory_t* m, uint32_t visited, ob_facts_t* f) {
    if (!g_needed_ready) {
        for (int t = 0; t < OB_TYPES; t++) g_needed[t] = (uint8_t)ob_type_needed(t);
        for (int i = 0; i < RUNECASTERS; i++) g_needed[FIRST_RUNECASTER + i] = 1;
        g_needed[DRAIN_CYLINDER] = g_needed[THROGGI_KEY] = 1;
        g_needed[CHISEL] = g_needed[FLINT] = g_needed[KEY_HALF_FIRST] = g_needed[KEY_HALF_SECOND] = 1;
        g_needed_ready = 1;
    }
    memset(f, 0, sizeof *f);
    f->level = nav->level;
    f->visited = visited;
    for (int t = 1; t < OB_TYPES; t++) {
        if (!g_needed[t]) continue;
        const int held = ob_party_has(m, t);
        if (held < 0) return 0;
        f->has[t] = (uint8_t)held;
    }
    int journal;
    if (!word_at(m, OB_JOURNAL_VA, &journal)) return 0;
    f->flag[OB_FLAG_JOURNAL] = journal != 0;
    f->flag[OB_FLAG_PALACE_SYMBOLS] = (uint8_t)gt_palace_symbol_done(nav);
    f->flag[OB_FLAG_GATEKEEPER] = (uint8_t)gt_palace_gatekeeper_done(nav);
    int drained;
    if (word_at(m, 0x69C712u, &drained)) f->flag[OB_FLAG_SEWERS_DRAINED] = drained == 1;
    for (int i = 0; (nav->level == 2 || nav->level == 7 || nav->level == 17) && i < OB_MEMBERS; i++) {
        int type;
        if (word_at(m, OB_PARTY_VA + (uint32_t)i * OB_MEMBER_BYTES, &type)) {
            if (type == 10) f->flag[OB_FLAG_DOMBUR] = 1;
            if (type == 8) f->flag[OB_FLAG_FARLI] = 1;
        }
    }
    if (nav->level == 20) {
        const nav_cell_t* center = nav_cell(nav, 5, 10);
        const nav_cell_t* latch = nav_cell(nav, 2, 2);
        if (center && center->code == 516 && latch) {
            f->flag[OB_FLAG_CAGE_ARMED] = center->auxiliary == 3 || latch->lock == 1;
            f->flag[OB_FLAG_CAGE_RESOLVED] = center->lock == 1 ||
                                           (!nav->cage_reset && latch->lock == 1 && center->auxiliary == 0);
        }
    }
    return 1;
}

static ob_altar_t read_altar(const nav_memory_t* m, const ob_facts_t* f) {
    ob_altar_t out = { 0 };
    int count;
    if (f->level != 22 || !word_at(m, ALTAR_COUNT_VA, &count) || count < 0) return out;
    const uint8_t* ending = m->map(m->user, ENDING_VA, 1);
    if (!ending) return out;
    out.known = 1;
    out.placed = (uint8_t)(count > ALTAR_ORBS ? ALTAR_ORBS + 1 : count);
    out.next = ORB_MERCURY;
    for (int i = 0; i < count && i < ALTAR_ORBS; i++) {
        int type;
        if (!word_at(m, ALTAR_STACK_VA + 2u * (uint32_t)i, &type)) return (ob_altar_t){ 0 };
        if (i == 7 && type == ORB_PLUTO) out.next = ORB_PLUTO;
        if (type != out.next) break;
        out.correct++;
        out.next = i == 7 && type == ORB_PLUTO ? ORB_NEPTUNE : (uint8_t)(ORB_MERCURY + i + 1);
    }
    if (out.correct == 7 && !f->has[ORB_NEPTUNE] && f->has[ORB_PLUTO]) out.next = ORB_PLUTO;
    if (out.correct == ALTAR_ORBS) out.next = 0;
    out.victory = count == ALTAR_ORBS && out.correct == ALTAR_ORBS && *ending == 1;
    return out;
}

int ob_source_update(ob_source_t* s, const nav_snapshot_t* nav, const nav_memory_t* m, const ob_files_t* files, ob_why_t* why) {
    if (!nav || !nav->valid) return 0;
    int quiet = 0, floor = 0, read = 0;
    if (nav->map_serial != s->map_serial) {
        const uint32_t visited = ob_visited_floors(files);
        const int same = s->have && nav->rewritten && nav->level == s->level;
        s->stats.file_checks++;
        if (same ? !files_by_play(s, visited) : !s->have || !ob_change_is_play(s->level, nav->level, nav->x, nav->y, s->visited, visited))
            quiet = 1;
        s->left = quiet ? -1 : same ? s->left : s->level;
        floor = read = 1;
        s->visited = visited;
        s->since_files = 0;
        s->map_serial = nav->map_serial;
        s->visited_cells = -1;
        s->level = nav->level;
    }
    if (nav->cells_serial != s->cells_serial) {
        const int count = count_visited(nav);
        /* Play never clears a visited mark: fewer of them on the same floor means a save of it was loaded. */
        if (s->visited_cells >= 0 && count < s->visited_cells) quiet = read = 1;
        s->visited_cells = count;
        s->cells_serial = nav->cells_serial;
    }
    if (++s->since_files >= OB_FILES_INTERVAL || (quiet && !floor)) {
        const uint32_t visited = ob_visited_floors(files);
        s->stats.file_checks++;
        s->since_files = 0;
        if (visited != s->visited && !files_by_play(s, visited)) quiet = read = 1;
        if (quiet) s->left = -1;
        s->visited = visited;
    }
    if (++s->since_read >= OB_READ_INTERVAL) read = 1;
    if (nav->level == 20 || nav->level == 22) read = 1;
    s->x = nav->x;
    s->y = nav->y;
    s->track.ready &= !quiet;
    if (!read) return 0;
    ob_facts_t f;
    if (!read_facts(nav, m, s->visited, &f)) return 0;
    const ob_altar_t altar = read_altar(m, &f);
    f.flag[OB_FLAG_VICTORY] = altar.victory;
    s->since_read = 0;
    s->stats.reads++;
    /* A floor-local flag can disappear from the snapshot on a normal transition. */
    for (int k = 1; k < OB_FLAG_COUNT; k++)
        if (k != OB_FLAG_DOMBUR && k != OB_FLAG_FARLI && s->have && s->flag[k] && !f.flag[k] &&
            (!floor || k == OB_FLAG_JOURNAL || k == OB_FLAG_VICTORY || k == OB_FLAG_SEWERS_DRAINED)) s->track.ready = 0;
    const int first = !s->have, load = !s->track.ready && s->have;
    s->have = 1;
    if (load) s->stats.loads++;
    const int changed = ob_track(&s->track, &f, !s->track.ready);
    if (s->pinned) s->track.current = s->pinned - 1;
    const ob_spell_t firebolt = ob_read_firebolt(m, f.has);
    const int target = s->track.current;
    const ob_objective_t* objective = ob_at(target);
    const int marif = target == ob_index_of("palace.marif") || missing_orb(target, f.has) == 182 ||
                      (nav->level == 9 && objective && objective->stage == 8);
    const ob_spell_t shrink = marif ? read_spell(m, f.has, RUNE_SHRINK) : (ob_spell_t){ 0 };
    const uint8_t previous_flint = s->smith.flint, previous_halves = s->smith.halves;
    if (load) s->smith.flint = s->smith.halves = 0;
    if (nav->level == SMITH_LEVEL) read_smith(m, &s->smith);
    else if ((first || floor || load) && (f.visited & (1u << SMITH_LEVEL))) read_saved_smith(m, files, &s->smith);
    const int items = memcmp(f.has, s->has, sizeof f.has) != 0 || memcmp(f.flag, s->flag, sizeof f.flag) != 0 ||
                      previous_flint != s->smith.flint || previous_halves != s->smith.halves ||
                      memcmp(&firebolt, &s->firebolt, sizeof firebolt) != 0 || memcmp(&altar, &s->altar, sizeof altar) != 0 ||
                      memcmp(&shrink, &s->shrink.spell, sizeof shrink) != 0;
    s->firebolt = firebolt;
    s->shrink.spell = shrink;
    s->altar = altar;
    memcpy(s->has, f.has, sizeof s->has);
    memcpy(s->flag, f.flag, sizeof s->flag);
    if (items) s->live_serial++;
    const int check_saved = changed || floor || items || load;
    if (check_saved || ++s->since_locate >= OB_LOCATE_READS) locate(s, nav, m, files, &f, check_saved);
    if (!changed) return 0;
    s->stats.changes++;
    if (why) *why = first ? OB_WHY_START : load ? OB_WHY_LOAD : floor ? OB_WHY_FLOOR : OB_WHY_PLAY;
    return 1;
}

void ob_view_from(const ob_source_t* s, ob_view_t* out) {
    const ob_tracker_t* t = &s->track;
    memset(out, 0, sizeof *out);
    out->ready = t->ready;
    out->serial = t->serial;
    out->notice_serial = t->notice_serial;
    out->level = s->level;
    out->current = t->current;
    out->notice[0] = t->notice[0];
    out->notice[1] = t->notice[1];
    out->completed = t->completed;
    out->recent_count = t->recent_count;
    memcpy(out->recent, t->recent, sizeof out->recent);
    out->pending_count = ob_pending(t, out->pending, OB_PENDING);
    out->live = s->live;
    out->afri_key = s->afri_key;
    out->cage_symbols = s->cage_symbols;
    out->caster = s->caster;
    out->live_serial = s->live_serial;
    memcpy(out->has, s->has, sizeof out->has);
    out->dombur = s->flag[OB_FLAG_DOMBUR];
    out->farli = s->flag[OB_FLAG_FARLI];
    out->firebolt = s->firebolt;
    out->shrink = s->shrink;
    out->faerie = s->faerie;
    out->smith = s->smith;
    out->altar = s->altar;
}

static ob_view_t g_published;

void ob_publish(const ob_view_t* v) {
    LOCK();
    g_published = *v;
    UNLOCK();
}

void ob_acquire(ob_view_t* out) {
    LOCK();
    *out = g_published;
    UNLOCK();
}

void ob_aim_reset(ob_aim_t* a) {
    memset(a, 0, sizeof *a);
    a->current = -2;
    a->goal.via = -1;
    a->goal.marker_x = a->goal.marker_y = -1;
}

static int same_goal(const ob_goal_t* a, const ob_goal_t* b) {
    return a->kind == b->kind && a->reason == b->reason && a->via == b->via && a->live == b->live && a->how == b->how &&
           a->action == b->action && a->item == b->item &&
           a->marker_x == b->marker_x && a->marker_y == b->marker_y && a->goals.count == b->goals.count;
}

static void act(ob_goal_t* g, const gt_plan_t* p) {
    g->kind = OB_GOAL_ACTION;
    g->action = p->action;
    g->item = p->item;
    if (p->action == GT_ACTION_TAKE_ITEM)
        g->how = p->source == GT_SOURCE_CHEST ? OB_HOW_CONTAINER : p->source == GT_SOURCE_FLOOR ? OB_HOW_FLOOR : OB_HOW_CARRIED;
    g->reason = OB_REASON_NONE;
    g->goals = p->goals;
    g->marker_x = p->marker_x;
    g->marker_y = p->marker_y;
}

static int unreachable(ob_aim_t* a, const nav_snapshot_t* s, const route_goals_t* goals) {
    return goals->count && !route_find_goals(s, s->x, s->y, goals, a->work.doors, &a->work.scratch, &a->work.route);
}

static int prepare_target(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s) {
    gt_plan_t p;
    if ((a->goal.goals.count && gt_plan(&a->work, s, &a->goal.goals, v->has, &p)) ||
        (a->goal.via >= 0 && (a->goal.kind == OB_GOAL_UNKNOWN || unreachable(a, s, &a->goal.goals)) &&
         gt_plan_floor(&a->work, s, a->goal.via, v->has, &p))) {
        act(&a->goal, &p);
        return 1;
    }
    return 0;
}

static int prepare_return(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s, int level) {
    if (prepare_target(a, v, s)) return 1;
    if (s->level != 16 || level == s->level ||
        (a->goal.goals.count && !unreachable(a, s, &a->goal.goals))) return 0;
    const int mirror = a->goal.via == 7 ? 14 : a->goal.via == 14 ? 7 : -1;
    gt_plan_t p;
    const int next = mirror >= 0 ? ob_next_floor(mirror, level) : -1;
    if (mirror >= 0 && (mirror == level || (next >= 0 && next != s->level)) &&
        gt_plan_floor(&a->work, s, mirror, v->has, &p)) {
        act(&a->goal, &p);
        return 1;
    }
    return 0;
}

static void prepare_recovery(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s) {
    if (v->live.saved_floor) prepare_return(a, v, s, v->live.saved_floor);
    else if (!prepare_target(a, v, s) && a->goal.kind == OB_GOAL_HERE && a->goal.how == OB_HOW_CONTAINER) {
        a->goal.kind = OB_GOAL_ACTION;
        a->goal.action = GT_ACTION_RECOVER_STORED_ITEM;
    }
}

static int stand_for_action(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s, int x, int y, int facing,
                            gt_action_t action) {
    gt_plan_t p = { .action = action, .marker_x = x, .marker_y = y };
    route_goals_add(&p.goals, s, x, y, facing);
    if (!p.goals.count) return 0;
    gt_plan_t prerequisite;
    if (gt_plan(&a->work, s, &p.goals, v->has, &prerequisite)) act(&a->goal, &prerequisite);
    else if (!unreachable(a, s, &p.goals)) act(&a->goal, &p);
    else return 0;
    return 1;
}

static int prepare_farli(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s) {
    const nav_cell_t* cell = s->level == 2 ? nav_cell(s, 23, 7) : NULL;
    if (v->farli || !cell || cell->code != 2 || cell->auxiliary != IVORY_KEY) return 0;
    if (cell->lock == -1 && !(a->work.doors && a->work.doors->unlock)) {
        if (v->has[IVORY_KEY]) {
            if (!stand_for_action(a, v, s, 23, 7, NAV_WEST, GT_ACTION_USE_KEY)) return 0;
            if (a->goal.action == GT_ACTION_USE_KEY) a->goal.item = IVORY_KEY;
            return 1;
        }
        gt_plan_t key = { .action = GT_ACTION_TAKE_ITEM, .item = IVORY_KEY };
        if (!gt_item_source(s->level, IVORY_KEY, &key.marker_x, &key.marker_y, &key.source)) return 0;
        route_goals_beside(&key.goals, s, key.marker_x, key.marker_y);
        if (!key.goals.count) return 0;
        gt_plan_t prerequisite;
        if (gt_plan(&a->work, s, &key.goals, v->has, &prerequisite)) act(&a->goal, &prerequisite);
        else if (!unreachable(a, s, &key.goals)) act(&a->goal, &key);
        else return 0;
        return 1;
    }
    return stand_for_action(a, v, s, 23, 7, NAV_WEST, GT_ACTION_RECRUIT_FARLI);
}

static int prepare_cylinders(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s) {
    if (v->current != ob_index_of("sewers.cylinders")) return 0;
    if (s->level == 2) {
        const nav_cell_t* north = nav_cell(s, 19, 19);
        const nav_cell_t* south = nav_cell(s, 19, 22);
        if (s->sewer_switches == 3) {
            return stand_for_action(a, v, s, 19, 19, NAV_WEST, GT_ACTION_DRAIN_SEWERS) ||
                   stand_for_action(a, v, s, 19, 22, NAV_WEST, GT_ACTION_DRAIN_SEWERS);
        }
        if (!v->has[DRAIN_CYLINDER]) {
            if (v->live.saved_floor != 3) return 0;
            if (v->live.saved_x == 3 && v->live.saved_y == 16)
                return stand_for_action(a, v, s, 25, 4, NAV_NORTH, GT_ACTION_WARP);
            if (v->live.saved_x == 14 && v->live.saved_y == 30)
                return stand_for_action(a, v, s, 17, 10, NAV_EAST, GT_ACTION_WARP);
            return 0;
        }
        return (north && north->code == 140 && !(s->sewer_switches & 1u) &&
                stand_for_action(a, v, s, 19, 19, NAV_WEST, GT_ACTION_INSTALL_CYLINDER)) ||
               (south && south->code == 141 && !(s->sewer_switches & 2u) &&
                stand_for_action(a, v, s, 19, 22, NAV_WEST, GT_ACTION_INSTALL_CYLINDER));
    }
    if (!v->has[DRAIN_CYLINDER] && !(s->level == 3 && v->live.state == OB_LIVE_ABSENT)) return 0;
    ob_goal_floor(2, s, &a->goal);
    prepare_target(a, v, s);
    return 1;
}

static int prepare_afri(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s) {
    if (s->level != 1 || v->has[RUINS_BRONZE_KEY] || !unreachable(a, s, &a->goal.goals)) return 0;
    const ob_live_t* key = &v->afri_key;
    gt_plan_t p = { .action = GT_ACTION_TAKE_BRONZE_KEY, .item = RUINS_BRONZE_KEY };
    for (int i = 0; i < key->count; i++)
        if (key->x[i] != 22 || key->y[i] != 8) route_goals_beside(&p.goals, s, key->x[i], key->y[i]);
    if (p.goals.count && !unreachable(a, s, &p.goals)) {
        const int stand = a->work.route.goal;
        nav_neighbour(p.goals.x[stand], p.goals.y[stand], p.goals.facing[stand], &p.marker_x, &p.marker_y);
        act(&a->goal, &p);
        return 1;
    }
    return stand_for_action(a, v, s, 23, 10, NAV_EAST, GT_ACTION_RELEASE_KITCHEN_ANTS);
}

static int prepare_early_exit(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s) {
    if (v->current == ob_index_of("ruins2.mines")) {
        const nav_cell_t* pedestal = s->level == 2 ? nav_cell(s, 23, 24) : NULL;
        if (pedestal && pedestal->code == 142 && pedestal->lock == 1) return 0;
        if (!v->has[SEWER_STATUE]) {
            if (!a->goal.live) ob_goal(ob_index_of("sewers.statue"), s, NULL, &a->goal);
            prepare_target(a, v, s);
            return 1;
        }
        if (pedestal && pedestal->code == 142 && pedestal->lock == 0 &&
            stand_for_action(a, v, s, 23, 24, NAV_NORTH, GT_ACTION_PLACE_SEWER_STATUE)) return 1;
        const nav_cell_t* door = s->level == 2 ? nav_cell(s, 23, 19) : NULL;
        if (door && door->code == 147 && door->lock == -1 && !(a->work.doors && a->work.doors->unlock)) {
            if (v->farli && stand_for_action(a, v, s, 23, 19, NAV_SOUTH, GT_ACTION_FARLI_DOOR)) return 1;
            if (prepare_farli(a, v, s)) return 1;
        }
        if (pedestal && pedestal->code == 142 && pedestal->lock == 0) {
            ob_goal_floor(3, s, &a->goal);
            prepare_target(a, v, s);
            return 1;
        }
        if (s->level == 3 && stand_for_action(a, v, s, 28, 21, NAV_SOUTH, GT_ACTION_WARP)) return 1;
    } else if (v->current == ob_index_of("mines2.temple")) {
        const nav_cell_t* door = s->level == 5 ? nav_cell(s, 2, 10) : NULL;
        if (door && door->code == 191 && door->lock == -1 && door->auxiliary == THROGGI_KEY &&
            !(a->work.doors && a->work.doors->unlock)) {
            if (v->has[THROGGI_KEY])
                return stand_for_action(a, v, s, 2, 10, NAV_WEST, GT_ACTION_USE_THROGGI_KEY);
            ob_goal_floor(4, s, &a->goal);
            prepare_target(a, v, s);
            return 1;
        }
        if (s->level == 4 && !v->has[THROGGI_KEY] && !(a->work.doors && a->work.doors->unlock)) {
            gt_plan_t p = { .action = GT_ACTION_TAKE_THROGGI_KEY, .marker_x = 18, .marker_y = 28 };
            route_goals_beside(&p.goals, s, 18, 28);
            act(&a->goal, &p);
            prepare_target(a, v, s);
            return 1;
        }
    } else if (v->current == ob_index_of("throggi.descend") && s->level == 7 && !v->dombur) {
        const nav_cell_t* door = nav_cell(s, 5, 30);
        if (!door || door->code != 231 || door->lock == 2) return 0;
        if (s->dombur_gate) return stand_for_action(a, v, s, 13, 7, NAV_WEST, GT_ACTION_RESCUE_DOMBUR);
        return stand_for_action(a, v, s, 13, 14, NAV_WEST, GT_ACTION_OPEN_DOMBUR_GATE);
    }
    return 0;
}

static int prepare_azrael(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s) {
    const nav_cell_t* statue = nav_cell(s, 18, 4);
    if (s->level != 7 || !statue || statue->code != 230 || v->live.saved_floor ||
        (a->goal.live && a->goal.how != OB_HOW_CARRIED)) return 0;
    ob_goal(ob_index_of("temple.azrael"), s, NULL, &a->goal);
    if (prepare_target(a, v, s)) return 1;
    a->goal.kind = OB_GOAL_ACTION;
    a->goal.action = GT_ACTION_TAKE_RED_EYE;
    return 1;
}

static int prepare_smith(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s) {
    if (v->current != ob_index_of("clanhall.smith_key") || (a->goal.live && a->goal.how == OB_HOW_FLOOR)) return 0;
    const int part = smith_part(&v->smith, v->has);
    const ob_live_t* location = &v->smith.part;
    if (part && location->saved_floor) {
        ob_goal_floor(location->saved_floor, s, &a->goal);
        prepare_return(a, v, s, location->saved_floor);
        return 1;
    }
    if (part && location->count && !(s->level == 10 && location->carried && part == CHISEL)) {
        gt_plan_t target = { .action = part == CHISEL ? GT_ACTION_TAKE_CHISEL : part == FLINT ? GT_ACTION_TAKE_FLINT : GT_ACTION_GET_KEY_HALF,
                             .marker_x = location->x[0], .marker_y = location->y[0], .item = part };
        for (int i = 0; i < location->count; i++) route_goals_beside(&target.goals, s, location->x[i], location->y[i]);
        act(&a->goal, &target);
        prepare_target(a, v, s);
        return 1;
    }
    const int level = part == FLINT || part == KEY_HALF_SECOND ? 9 : part == KEY_HALF_FIRST ? 8 : 10;
    if (s->level != level) {
        ob_goal_floor(level, s, &a->goal);
        prepare_return(a, v, s, level);
        return 1;
    }
    if (part == FLINT) {
        const nav_cell_t* rock = nav_cell(s, 28, 12);
        if (rock && !rock->lock && stand_for_action(a, v, s, 27, 12, NAV_EAST, GT_ACTION_CHISEL_FLINT)) return 1;
        ob_goal_floor(10, s, &a->goal);
        prepare_target(a, v, s);
        return 1;
    }
    if (part == KEY_HALF_FIRST || part == KEY_HALF_SECOND) {
        gt_plan_t target = { .action = GT_ACTION_GET_KEY_HALF, .item = part, .marker_x = part == KEY_HALF_FIRST ? 27 : 25,
                             .marker_y = part == KEY_HALF_FIRST ? 27 : 24 };
        route_goals_beside(&target.goals, s, target.marker_x, target.marker_y);
        act(&a->goal, &target);
        prepare_target(a, v, s);
        return 1;
    }
    if (prepare_target(a, v, s)) return 1;
    if (!a->goal.goals.count) return 0;
    a->goal.kind = OB_GOAL_ACTION;
    a->goal.action = v->has[FLINT] ? GT_ACTION_TRADE_FLINT : v->smith.halves == 3 ? GT_ACTION_GET_REPAIRED_KEY :
                     part == CHISEL ? GT_ACTION_ASK_CHISEL : GT_ACTION_OFFER_KEY_HALF;
    return 1;
}

static int prepare_cage(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s) {
    if (s->level != 20) return 0;
    const nav_cell_t* center = nav_cell(s, 5, 10);
    if (!center || center->code != 516) return 0;
    if (s->cage_reset) {
        return stand_for_action(a, v, s, s->x, s->y, -1, GT_ACTION_WAIT_CAGE_RESET);
    }
    const int arm = v->current == ob_index_of("tower4.arm");
    const int confront = v->current == ob_index_of("tower4.khull");
    if (!arm && !confront && v->current != ob_index_of("tower4.capture")) return 0;
    const int need_arm = arm || (center->auxiliary < 3 && center->lock != 1);

    if (confront && a->goal.live && a->goal.how == OB_HOW_FLOOR) {
        if (!prepare_target(a, v, s)) {
            a->goal.kind = OB_GOAL_ACTION;
            a->goal.action = GT_ACTION_TAKE_KHULL_ORBS;
        }
        return 1;
    }
    if (confront && center->lock == 1) return 0;
    if (confront && !need_arm) {
        gt_plan_t talk = { .action = GT_ACTION_FACE_SHADOWKING, .marker_x = 5, .marker_y = 10 };
        route_goals_add(&talk.goals, s, 5, 9, NAV_SOUTH);
        act(&a->goal, &talk);
        prepare_target(a, v, s);
        return 1;
    }
    if (v->cage_symbols.count && !has_silver_symbol(v->has)) {
        gt_plan_t take = { .action = GT_ACTION_RECOVER_CAGE_SYMBOLS,
                           .marker_x = v->cage_symbols.x[0], .marker_y = v->cage_symbols.y[0] };
        for (int i = 0; i < v->cage_symbols.count; i++)
            route_goals_beside(&take.goals, s, v->cage_symbols.x[i], v->cage_symbols.y[i]);
        if (take.goals.count) {
            act(&a->goal, &take);
            prepare_target(a, v, s);
            return 1;
        }
    }

    static const int8_t sides[][3] = { { 6, 10, NAV_WEST }, { 5, 11, NAV_NORTH }, { 4, 10, NAV_EAST }, { 5, 9, NAV_SOUTH } };
    int side = 0;
    while (side < 4 && (s->silver_pedestals & (1u << side))) side++;
    if (side == 4) side = 3;

    const int x = sides[side][0], y = sides[side][1], facing = sides[side][2];
    const gt_action_t action = need_arm ? GT_ACTION_ARM_CAGE : s->khull_ready ? GT_ACTION_CAPTURE_SHADOWKING : GT_ACTION_FACE_SHADOWKING;
    gt_plan_t p = { .action = action, .marker_x = x, .marker_y = y };
    route_goals_add(&p.goals, s, x, y, facing);
    act(&a->goal, &p);
    prepare_target(a, v, s);
    return 1;
}

static int prepare_faerie(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s);

static int prepare_shrink(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s) {
    const ob_spell_t* spell = &v->shrink.spell;
    if (!spell->known || spell->ready) return 0;
    if (spell->has_scroll) return stand_for_action(a, v, s, s->x, s->y, -1, GT_ACTION_LEARN_SHRINK);
    int return_floor = s->level;
    if (!spell->learned) {
        const ob_live_t* live = &v->shrink.scroll;
        if (live->level == s->level && live->map_serial == s->map_serial && live->count) {
            gt_plan_t scroll = { .action = GT_ACTION_LEARN_SHRINK, .marker_x = live->x[0], .marker_y = live->y[0] };
            for (int i = 0; i < live->count; i++)
                route_goals_beside(&scroll.goals, s, live->x[i], live->y[i]);
            act(&a->goal, &scroll);
        } else if (live->saved_floor) {
            return_floor = live->saved_floor;
            ob_goal_floor(return_floor, s, &a->goal);
        } else if (s->level == 9) {
            gt_plan_t scroll = { .action = GT_ACTION_LEARN_SHRINK, .marker_x = 17, .marker_y = 17 };
            route_goals_beside(&scroll.goals, s, scroll.marker_x, scroll.marker_y);
            act(&a->goal, &scroll);
        } else {
            return_floor = 9;
            ob_goal_floor(return_floor, s, &a->goal);
        }
    } else if (!spell->has_caster) {
        return_floor = v->caster.saved_floor ? v->caster.saved_floor : v->caster.count ? s->level : 2;
        ob_goal(ob_index_of("ruins2.runecaster"), s, &v->caster, &a->goal);
    } else if (!spell->charged) {
        if (s->level == 2 && stand_for_action(a, v, s, 11, 14, -1, GT_ACTION_CHARGE_RUNECASTER)) return 1;
        if (s->level == 9 &&
            (stand_for_action(a, v, s, 27, 15, -1, GT_ACTION_CHARGE_RUNECASTER) ||
             stand_for_action(a, v, s, 15, 32, -1, GT_ACTION_CHARGE_RUNECASTER))) return 1;
        if (s->level == 21 && stand_for_action(a, v, s, 2, 2, -1, GT_ACTION_CHARGE_RUNECASTER)) return 1;
        return_floor = 9;
        ob_goal_floor(return_floor, s, &a->goal);
    } else {
        return stand_for_action(a, v, s, s->x, s->y, -1, GT_ACTION_INSCRIBE_SHRINK);
    }
    prepare_return(a, v, s, return_floor);
    return 1;
}

static int recover_local_orb(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s, int item) {
    if (!v->live.count || v->live.level != s->level || v->live.map_serial != s->map_serial) return 0;
    gt_plan_t p = { .action = GT_ACTION_FIND_ORB, .item = item, .marker_x = v->live.x[0], .marker_y = v->live.y[0] };
    for (int i = 0; i < v->live.count; i++) route_goals_beside(&p.goals, s, v->live.x[i], v->live.y[i]);
    if (!p.goals.count) return 0;
    gt_plan_t prerequisite;
    if (gt_plan(&a->work, s, &p.goals, v->has, &prerequisite)) act(&a->goal, &prerequisite);
    else if (!unreachable(a, s, &p.goals)) act(&a->goal, &p);
    else return 0;
    return 1;
}

static int prepare_final(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s) {
    if (v->current == ob_index_of("final.altar")) {
        if (s->level != 22 || !v->altar.known || !a->goal.goals.count) return 0;
        if (v->altar.placed > v->altar.correct) a->goal.action = GT_ACTION_TAKE_BACK_ORB;
        else if (v->altar.next) {
            if (!v->has[v->altar.next] && recover_local_orb(a, v, s, v->altar.next)) return 1;
            a->goal.action = v->has[v->altar.next] ? GT_ACTION_PLACE_ORB : GT_ACTION_FIND_ORB;
        }
        else return 0;
        a->goal.kind = OB_GOAL_ACTION;
        a->goal.item = v->altar.next;
        return 1;
    }
    const int type = missing_orb(v->current, v->has);
    const int source = orb_source(type);
    if (source < 0) return 0;
    ob_goal(source, s, &v->live, &a->goal);
    if (v->live.saved_floor || (a->goal.live && (v->live.container || ob_at(source)->level != s->level))) {
        prepare_recovery(a, v, s);
        return 1;
    }
    if (source == ob_index_of("temple.azrael") && prepare_azrael(a, v, s)) return 1;
    if (source == ob_index_of("ruins.afri_orb") && prepare_afri(a, v, s)) return 1;
    const int dropped = a->goal.live && a->goal.how == OB_HOW_FLOOR;
    gt_plan_t p;
    if (!dropped && source == ob_index_of("palace.marif") && prepare_shrink(a, v, s)) return 1;
    if (!dropped && s->level == 11 && source == ob_index_of("faerie.yoth_orb") && prepare_faerie(a, v, s)) return 1;
    if (!dropped && s->level == 16 && source == ob_index_of("palace.marif") &&
        gt_plan_palace(&a->work, s, v->has, gt_palace_symbol_done(s) ? GT_PALACE_MARIF : GT_PALACE_SYMBOLS, v->firebolt.ready, &p)) {
        act(&a->goal, &p);
        return 1;
    }
    if (source == ob_index_of("pits.saffrini_orb") && s->level == 13 && gt_plan_pits(&a->work, s, 14, v->has, &p)) {
        act(&a->goal, &p);
        return 1;
    }
    if (prepare_return(a, v, s, ob_at(source)->level)) return 1;
    a->goal.kind = OB_GOAL_ACTION;
    a->goal.action = GT_ACTION_FIND_ORB;
    a->goal.item = type;
    return 1;
}

static int prepare_faerie(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s) {
    const ob_faerie_t* f = &v->faerie;
    if (f->reveal_troll || v->has[CLOVER]) return 0;
    const ob_live_t* target = &f->chain;
    int action = GT_ACTION_TAKE_DAISY_CHAIN;
    if (f->clover.count && !f->clover.carried) {
        target = &f->clover;
        action = GT_ACTION_TAKE_CLOVER;
    } else if (v->has[DAISY_CHAIN]) {
        target = &f->clover;
        action = GT_ACTION_TRADE_FOR_CLOVER;
    } else if (f->chain.carried && f->clover.carried && f->chain.x[0] == f->clover.x[0] && f->chain.y[0] == f->clover.y[0]) {
        target = &f->clover;
        action = GT_ACTION_TAKE_CLOVER;
    }
    gt_plan_t p = { .action = action, .item = target == &f->chain ? DAISY_CHAIN : CLOVER };
    for (int i = 0; i < target->count; i++) route_goals_beside(&p.goals, s, target->x[i], target->y[i]);
    if (p.goals.count && !unreachable(a, s, &p.goals)) {
        const int i = a->work.route.goal;
        nav_neighbour(p.goals.x[i], p.goals.y[i], p.goals.facing[i], &p.marker_x, &p.marker_y);
        act(&a->goal, &p);
        return 1;
    }
    if (target->count || !gt_plan_faerie(&a->work, s, v->has, &p)) return 0;
    act(&a->goal, &p);
    return 1;
}

/* Optional while the party is beside the shelf: the Palace tower door also opens to a mirror shard. */
static int prepare_firebolt(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s, const ob_objective_t* objective) {
    const ob_spell_t* f = &v->firebolt;
    if (!f->known || f->ready || !f->has_caster || !objective || objective->stage != 2 || s->level != 2) return 0;

    gt_plan_t target = { .marker_x = s->x, .marker_y = s->y };
    if (!f->learned && !f->has_scroll) {
        target.action = GT_ACTION_FIND_FIREBOLT;
        target.marker_x = 11;
        target.marker_y = 18;
        route_goals_beside(&target.goals, s, 11, 18);
    } else if (!f->learned) {
        target.action = GT_ACTION_READ_FIREBOLT;
        route_goals_add(&target.goals, s, s->x, s->y, -1);
    } else if (!f->charged) {
        target.action = GT_ACTION_CHARGE_RUNECASTER;
        target.marker_x = 11;
        target.marker_y = 14;
        route_goals_add(&target.goals, s, 11, 14, -1);
    } else {
        target.action = GT_ACTION_INSCRIBE_FIREBOLT;
        route_goals_add(&target.goals, s, s->x, s->y, -1);
    }
    gt_plan_t prerequisite;
    act(&a->goal, gt_plan(&a->work, s, &target.goals, v->has, &prerequisite) ? &prerequisite : &target);
    return 1;
}

/* The places, or the stairways, have no route: the first proven action towards them. An objective entered only by a warp
 * from another floor is reached through that floor: its stairways first, then the warp. */
static void plan(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s) {
    gt_plan_t p;
    const ob_objective_t* objective = ob_at(v->current);
    if (v->current == ob_index_of("sewers.cylinders") && !s->sewer_switches && !v->has[DRAIN_CYLINDER] &&
        prepare_farli(a, v, s)) return;
    if (prepare_cylinders(a, v, s)) return;
    const int skip_key = v->current == ob_index_of("mines2.temple") && a->work.doors && a->work.doors->unlock;
    if (skip_key) ob_goal(v->current, s, NULL, &a->goal);
    /* The smith holds the key until the trade is done: the parts come first, not a trip to take it. */
    const int smith_holds = v->current == ob_index_of("clanhall.smith_key") && v->live.carried;
    if (!skip_key && !smith_holds && v->live.objective == v->current && (v->live.saved_floor ||
        (a->goal.live && (v->live.container || (objective && objective->level != s->level))))) {
        prepare_recovery(a, v, s);
        return;
    }
    if (prepare_cage(a, v, s)) return;
    if (prepare_early_exit(a, v, s)) return;
    if (prepare_smith(a, v, s)) return;
    if (v->current == ob_index_of("ruins.afri_orb") && prepare_afri(a, v, s)) return;
    if (v->current == ob_index_of("clanhall.smith_key") && a->goal.kind == OB_GOAL_HERE &&
        a->goal.how == OB_HOW_CARRIED) {
        if (!prepare_target(a, v, s)) {
            a->goal.kind = OB_GOAL_ACTION;
            a->goal.action = GT_ACTION_TALK_TO_SMITH;
        }
        return;
    }
    if (v->current == ob_index_of("temple.azrael") && prepare_azrael(a, v, s)) return;
    if (prepare_final(a, v, s)) return;
    if (prepare_firebolt(a, v, s, objective)) return;
    const int palace_symbols = v->current == ob_index_of("palace.symbols");
    const int palace_marif = v->current == ob_index_of("palace.marif") && !(a->goal.live && a->goal.how == OB_HOW_FLOOR);
    if ((palace_marif || (objective && objective->stage == 8 && s->level == 9 && !v->shrink.spell.learned)) &&
        prepare_shrink(a, v, s)) return;
    if ((palace_symbols || palace_marif || v->current == ob_index_of("palace.towers") || v->current == ob_index_of("tower1.gatekeeper")) &&
        gt_plan_palace(&a->work, s, v->has, palace_symbols ? GT_PALACE_SYMBOLS : palace_marif ? GT_PALACE_MARIF :
                       s->level == 17 ? GT_PALACE_GATEKEEPER : GT_PALACE_TOWER, v->firebolt.ready, &p)) {
        act(&a->goal, &p);
        return;
    }
    const int dropped = a->goal.kind == OB_GOAL_HERE && a->goal.live && a->goal.how == OB_HOW_FLOOR;
    if (objective && objective->level == 11 && s->level == 11 && !dropped && prepare_faerie(a, v, s)) return;
    if (objective && (s->level == 13 || s->level == 14) && (objective->level == 14 || objective->level == 16)) {
        if ((a->goal.kind != OB_GOAL_HERE || unreachable(a, s, &a->goal.goals)) &&
            gt_plan_pits(&a->work, s, objective->level, v->has, &p))
            act(&a->goal, &p);
        return;
    }
    const int entry = ob_entry(v->current);
    if (a->goal.kind == OB_GOAL_UNKNOWN && a->goal.via >= 0) {
        if (gt_plan_floor(&a->work, s, a->goal.via, v->has, &p)) act(&a->goal, &p);
        return;
    }
    if (a->goal.kind == OB_GOAL_STAIRS && entry == s->level) {
        if (gt_plan_floor(&a->work, s, ob_at(v->current)->level, v->has, &p)) act(&a->goal, &p);
        return;
    }
    if (a->goal.kind == OB_GOAL_HERE) {
        if (gt_plan(&a->work, s, &a->goal.goals, v->has, &p)) {
            act(&a->goal, &p);
            return;
        }
        if (entry < 0 || !unreachable(a, s, &a->goal.goals)) return;
        ob_goal_floor(entry, s, &a->goal);
    }
    if (a->goal.kind == OB_GOAL_STAIRS && unreachable(a, s, &a->goal.goals) &&
        (gt_plan(&a->work, s, &a->goal.goals, v->has, &p) || gt_plan_floor(&a->work, s, a->goal.via, v->has, &p)))
        act(&a->goal, &p);
}

/* With the floodgates shut, each stairway down from the lower ruins enters its own sewer wing; the statue's is at (23, 16). */
static void enter_statue_wing(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s) {
    const int wanted = v->current == ob_index_of("sewers.statue") ||
                       (v->current == ob_index_of("ruins2.mines") && !v->has[SEWER_STATUE]);
    if (!wanted) return;
    if (s->level == 2 && a->goal.kind == OB_GOAL_STAIRS && a->goal.via == 3) {
        stand_for_action(a, v, s, 23, 16, NAV_NORTH, GT_ACTION_WARP);
    } else if (s->level == 3 && a->goal.kind == OB_GOAL_HERE && unreachable(a, s, &a->goal.goals)) {
        ob_goal_floor(2, s, &a->goal);
        prepare_target(a, v, s);
    }
}

int ob_aim(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s, wp_state_t* w) {
    if (!s || !s->valid) return 0;
    const int first = v->serial != a->serial || s->map_serial != a->map_serial || v->current != a->current;
    const int facing = s->level == 13 && !s->turning ? s->direction : -1;
    if (!first && s->cells_serial == a->cells_serial && v->live_serial == a->live_serial && s->x == a->x && s->y == a->y &&
        facing == a->facing && a->unlock == w->doors.unlock && !memcmp(&v->firebolt, &a->firebolt, sizeof a->firebolt) &&
        !memcmp(v->has, a->has, sizeof a->has))
        return 0;
    const ob_goal_t before = a->goal;
    a->serial = v->serial;
    a->map_serial = s->map_serial;
    a->cells_serial = s->cells_serial;
    a->live_serial = v->live_serial;
    a->current = v->current;
    a->x = s->x;
    a->y = s->y;
    a->facing = facing;
    a->unlock = w->doors.unlock;
    a->firebolt = v->firebolt;
    memcpy(a->has, v->has, sizeof a->has);
    ob_goal(v->current, s, &v->live, &a->goal);
    a->work.doors = &w->doors;
    plan(a, v, s);
    enter_statue_wing(a, v, s);
    /* No spell cast by the player reaches the barrier: without Farli there is nothing to ask of the player. */
    if (a->goal.action == GT_ACTION_ASK_FARLI_BARRIER && !v->farli) {
        a->goal.kind = OB_GOAL_UNKNOWN;
        a->goal.action = GT_ACTION_NONE;
        a->goal.goals.count = 0;
    }
    a->work.doors = NULL;
    if (a->goal.goals.count) wp_aim(w, s, &a->goal.goals, a->goal.marker_x, a->goal.marker_y);
    else wp_clear(w);
    return first || !same_goal(&before, &a->goal);
}
