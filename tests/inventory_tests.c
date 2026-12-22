/* Modern Inventory and Item Highlight, headless, over a guest memory of their own: the backpack, stacks, the hand and the
 * party as SK.EXE keeps them, the grid's filters, order and search (never reordering the game's list), the clicks that drive
 * the original screen and their refusals, equipping, using and giving through the doll's clicks without doubling or losing
 * an item, the panel's layout at 100, 150 and 225%, keys, pad and pointer, the item pictures, the floor items Item
 * Highlight outlines by their sprites' visible pixels and marks on the minimap, the prompts of the device in use, the key
 * between the two screens, the campaign's tutorial and its notice, and the F10 rows. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gamepad.h"
#include "inventory.h"
#include "item_outline.h"
#include "item_picture.h"
#include "minimap.h"
#include "sprite_decode.h"
#include "settings_menu.h"

static int g_checks, g_failures;

#define CHECK(cond, ...)                                                                                                \
    do {                                                                                                                \
        g_checks++;                                                                                                     \
        if (!(cond)) {                                                                                                  \
            g_failures++;                                                                                               \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                 \
            printf(__VA_ARGS__);                                                                                        \
            printf("\n");                                                                                               \
        }                                                                                                               \
    } while (0)

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* ---- a guest of its own */

#define GUEST_BASE 0x400000u
#define GUEST_SIZE 0x400000u
#define TYPES_VA 0x700000u
#define GRID_VA 0x720000u
#define MAP_W 16
#define MAP_H 16

static uint8_t* g_guest;

static const uint8_t* guest_map(void* user, uint32_t va, uint32_t size) {
    (void)user;
    if (va < GUEST_BASE || (uint64_t)va + size > (uint64_t)GUEST_BASE + GUEST_SIZE) return NULL;
    return g_guest + (va - GUEST_BASE);
}

static const nav_memory_t k_memory = { guest_map, NULL };

static void put16(uint32_t va, int v) {
    const int16_t w = (int16_t)v;
    memcpy(g_guest + (va - GUEST_BASE), &w, 2);
}

static void put32(uint32_t va, uint32_t v) { memcpy(g_guest + (va - GUEST_BASE), &v, 4); }

static uint32_t item_va(int item) { return INV_ITEMS_VA + (uint32_t)item * INV_ITEM_BYTES; }

static void set_type(int type, int cls, const char* code) {
    const uint32_t record = TYPES_VA + (uint32_t)type * INV_TYPE_BYTES;
    put16(record, cls);
    memset(g_guest + (record + 6 - GUEST_BASE), 0, 9);
    memcpy(g_guest + (record + 6 - GUEST_BASE), code, strlen(code));
}

static void set_item(int item, int type, int stack) {
    put16(item_va(item), type);
    put16(item_va(item) + INV_ITEM_STACK, stack);
    put16(item_va(item) + INV_ITEM_CELL_X, -1);
    put16(item_va(item) + INV_ITEM_CELL_Y, -1);
    put16(item_va(item) + INV_ITEM_NEXT, -1);
}

/* The backpack holds `items` in this order; the game's count follows unless `count` says otherwise. */
static void set_backpack(const int* items, int n, int count) {
    put16(INV_BACKPACK_VA, n ? items[0] : INV_LIST_END);
    for (int i = 0; i < n; ++i) put16(item_va(items[i]) + INV_ITEM_NEXT, i + 1 < n ? items[i + 1] : INV_LIST_END);
    put16(INV_BACKPACK_COUNT_VA, count < 0 ? n : count);
}

enum { SWORD = 0x53, SWORD2 = 0x2F, SPEAR2 = 0x4D, DART = 0x44, DART_BAG = 0x64, HELM = 12, POTION = 60, FOOD = 61, KEY = 160, KEYRING = 175, WAND = 80, ORB = 81,
       SCROLL = 82, ROPE = 90 };

static void reset_guest(void) {
    memset(g_guest, 0, GUEST_SIZE);
    put32(INV_TYPES_POINTER_VA, TYPES_VA);
    set_type(SWORD, INV_CLASS_WEAPON, "SWD1");
    set_type(SWORD2, INV_CLASS_WEAPON, "SWD2");
    set_type(HELM, INV_CLASS_HEAD, "HED1");
    set_type(SPEAR2, INV_CLASS_WEAPON, "SP01");
    set_type(DART, INV_CLASS_MISSILE, "DART");
    set_type(DART_BAG, 0x0010, "BG20");
    set_type(POTION, INV_CLASS_FOOD, "PO01");
    set_type(FOOD, INV_CLASS_FOOD, "FD02");
    set_type(KEY, 0, "KY07");
    set_type(KEYRING, 0, "KYRG");
    set_type(WAND, 0, "RC01");
    set_type(ORB, INV_CLASS_ARTIFACT, "ORB1");
    set_type(SCROLL, INV_CLASS_SCROLL, "SC01");
    set_type(ROPE, 0x8000, "ROPE");
    put16(INV_HAND_VA, INV_HAND_NONE);
    put16(INV_HAND_STATE_VA, INV_HAND_FREE);
    put16(INV_BACKPACK_SCROLL_VA, 0);
    put16(INV_BACKPACK_ROWS_VA, 5);
    for (int m = 0; m < INV_MEMBERS; ++m) {
        const uint32_t member = INV_PARTY_VA + (uint32_t)m * INV_MEMBER_BYTES;
        put16(member, m == 0 ? INV_DRAKE : -1);
        put16(member + 0x63, -1);
        put16(member + 0x65, -1);
        for (uint32_t k = 0x33; k <= 0x39; k += 2) put16(member + k, -1);
    }
    set_backpack(NULL, 0, -1);
}

/* Sword, three potions, a key; Drake holds a second sword and wears a helm. */
static void standard_backpack(void) {
    static const int items[] = { 1, 2, 3 };
    reset_guest();
    set_item(1, SWORD, 1);
    set_item(2, POTION, 3);
    set_item(3, KEY, 1);
    set_item(20, SWORD2, 1);
    set_item(21, HELM, 1);
    put16(INV_PARTY_VA + 0x63, 20);
    put16(INV_PARTY_VA + 0x33, 21);
    set_backpack(items, COUNT(items), -1);
}

static const char* test_name(void* user, int type, const char* code) {
    (void)user;
    (void)code;
    switch (type) {
    case SWORD: return "A dwarf sword";
    case SWORD2: return "A rusty sword";
    case HELM: return "A slightly battered helm";
    case POTION: return "Decanter with a red brew";
    case KEY: return "A very sturdy key";
    case FOOD: return "Bread";
    default: return NULL;
    }
}

/* ---- the doll, as SK.EXE answers its clicks (0x438385, 0x478189, 0x47B14F, 0x47B1E8, 0x47B32A, 0x47B574, 0x47BA07,
 * 0x47BF3A, 0x47B7FE, 0x47BAA9, 0x47C7F5), enough to drive the exchanges against */

static uint32_t member_va(int m) { return INV_PARTY_VA + (uint32_t)m * INV_MEMBER_BYTES; }

static int get16(uint32_t va) {
    int16_t w;
    memcpy(&w, g_guest + (va - GUEST_BASE), 2);
    return w;
}

static const uint32_t k_slot_offset[INV_SLOTS] = { 0x63, 0x65, 0x33, 0x35, 0x37, 0x39 };

static struct {
    int refuse_hands, decline_use, ignore_portraits, spell_after;
    int clicks, codes[128];
} g_fake;

static void set_member(int m, int id, int can_wear) {
    put16(member_va(m), id);
    put16(member_va(m) + INV_MEMBER_CAN_WEAR, can_wear);
    put16(member_va(m) + INV_MEMBER_HAND_OPEN, 0);
    put16(member_va(m) + INV_MEMBER_HAND_OPEN + 2, 0);
    for (int k = 0; k < INV_SLOTS; ++k) put16(member_va(m) + k_slot_offset[k], -100);
}

static void set_spell(int ready) {
    put16(INV_REGION0_VA, ready ? 1 : 0);
    put16(INV_CASTER_VA, 0);
    put16(INV_CASTER_TABLE_VA, 2);
    put16(INV_SPELL_VA + 2u * INV_SPELL_STRIDE, ready ? 5 : -1);
}

/* The standard backpack with a party of two that the doll answers for. */
static void doll_party(void) {
    standard_backpack();
    memset(&g_fake, 0, sizeof g_fake);
    set_member(0, INV_DRAKE, 1);
    set_member(1, 9, 1);
    put16(member_va(0) + 0x63, 20);
    put16(member_va(0) + 0x33, 21);
    put16(INV_DOLL_VA, 1);
    put16(INV_SELECTED_VA, -1);
    set_spell(0);
}

static int backpack(int* out) {
    int n = 0;
    for (int item = get16(INV_BACKPACK_VA); item != INV_LIST_END && n < 64; item = get16(item_va(item) + INV_ITEM_NEXT)) out[n++] = item;
    return n;
}

static void backpack_insert(int at, int item) {
    int items[64];
    int n = backpack(items);
    if (at < 0 || at > n) at = n;
    memmove(items + at + 1, items + at, (size_t)(n - at) * sizeof items[0]);
    items[at] = item;
    set_backpack(items, n + 1, -1);
}

static void backpack_remove(int at) {
    int items[64];
    int n = backpack(items);
    memmove(items + at, items + at + 1, (size_t)(n - at - 1) * sizeof items[0]);
    set_backpack(items, n - 1, -1);
}

static int type_class(int item) { return get16(TYPES_VA + (uint32_t)get16(item_va(item)) * INV_TYPE_BYTES); }

static void hold(int item) {
    put16(INV_HAND_VA, item < 0 ? INV_HAND_NONE : item);
    put16(INV_HAND_STATE_VA, item < 0 ? INV_HAND_FREE : INV_HAND_HOLDING);
}

static int held(void) { return get16(INV_HAND_STATE_VA) == INV_HAND_HOLDING ? get16(INV_HAND_VA) : -1; }

static int spell_casts(void) {
    return get16(INV_REGION0_VA) == 1 && get16(INV_SPELL_VA + (uint32_t)get16(INV_CASTER_TABLE_VA) * INV_SPELL_STRIDE) != -1;
}

static void fake_slot_exchange(uint32_t slot_va) {
    const int was = get16(slot_va);
    put16(slot_va, held() < 0 ? -100 : held());
    hold(was == -100 ? -1 : was);
}

static void fake_hand(int sel, int h) {
    const uint32_t m = member_va(sel), open = m + INV_MEMBER_HAND_OPEN + 2u * (uint32_t)h;
    const int id = get16(m), usable = !(id >= 12 && id <= 14);
    if (held() >= 0) {
        const int type = get16(item_va(held())), now = get16(m + k_slot_offset[h]);
        if (get16(open) == 2 && usable && !g_fake.refuse_hands) {
            if (now >= 0 && inv_joins(get16(item_va(now)), type)) {
                put16(item_va(now) + INV_ITEM_STACK, get16(item_va(now) + INV_ITEM_STACK) + 1);
                hold(-1);
            } else if ((type_class(held()) & INV_CLASS_HAND) && !(type_class(held()) & INV_CLASS_MISSILE)) {
                fake_slot_exchange(m + k_slot_offset[h]);
            }
        }
    } else if (get16(open) == 2 && usable && get16(m + k_slot_offset[h]) != -100) {
        fake_slot_exchange(m + k_slot_offset[h]);
    }
    if (get16(INV_REGION0_VA) == 1) return;
    if (get16(open) != 2) put16(open, get16(open) + 1);
    const uint32_t other = m + INV_MEMBER_HAND_OPEN + 2u * (uint32_t)(1 - h);
    if (get16(other) > 0) put16(other, get16(other) - 1);
}

static void fake_worn(int sel, int code) {
    const uint32_t m = member_va(sel);
    if (spell_casts()) return;
    if (held() >= 0) {
        const int slot = inv_wear_slot(type_class(held()));
        if (slot < 0) {
            if ((type_class(held()) & INV_CLASS_USE) && !g_fake.decline_use) hold(-1);
            return;
        }
        if (get16(m + INV_MEMBER_CAN_WEAR)) fake_slot_exchange(m + k_slot_offset[slot]);
        return;
    }
    for (int k = 0; k < INV_WORN_SLOTS; ++k)
        if (inv_worn_code[k] == code && get16(m + INV_MEMBER_CAN_WEAR) && get16(m + k_slot_offset[INV_SLOT_WORN0 + k]) != -100)
            fake_slot_exchange(m + k_slot_offset[INV_SLOT_WORN0 + k]);
}

static void fake_portrait(int to) {
    const int sel = get16(INV_SELECTED_VA);
    if (g_fake.ignore_portraits || (sel >= 0 && spell_casts())) return;
    if (sel >= 0) {
        int open = 0;
        for (int h = 0; h < 2; ++h) {
            const uint32_t va = member_va(sel) + INV_MEMBER_HAND_OPEN + 2u * (uint32_t)h;
            if (get16(va) > 0) put16(va, get16(va) - 1);
            open |= get16(va) != 0;
        }
        if (open) return;
    }
    put16(INV_SELECTED_VA, to);
}

static void fake_click(const inv_click_t* c) {
    const int sel = get16(INV_SELECTED_VA);
    if (g_fake.clicks < COUNT(g_fake.codes)) g_fake.codes[g_fake.clicks] = c->code;
    g_fake.clicks++;
    if (c->scroll >= 0) put16(INV_BACKPACK_SCROLL_VA, c->scroll);
    const int scroll = get16(INV_BACKPACK_SCROLL_VA), rows = get16(INV_BACKPACK_ROWS_VA);
    int items[64];
    const int n = backpack(items);
    if (c->code >= 1 && c->code <= rows) {
        const int at = scroll + c->code - 1;
        if (held() < 0 && at < n) {
            hold(items[at]);
            backpack_remove(at);
        } else if (held() >= 0) {
            const int item = held();
            hold(-1);
            backpack_insert(at, item);
        }
    } else if (c->code == INV_CODE_SCROLL_DOWN && held() >= 0) {
        const int item = held();
        hold(-1);
        backpack_insert(n, item);
    } else if (c->code >= INV_CODE_PORTRAIT && c->code < INV_CODE_PORTRAIT + INV_MEMBERS) {
        fake_portrait(c->code - INV_CODE_PORTRAIT);
    } else if (sel >= 0 && (c->code == INV_CODE_HAND || c->code == INV_CODE_HAND + 1)) {
        fake_hand(sel, c->code - INV_CODE_HAND);
    } else if (sel >= 0 && c->code >= 112 && c->code <= 115) {
        fake_worn(sel, c->code);
    }
    if (g_fake.spell_after && g_fake.clicks == g_fake.spell_after) set_spell(1);
}

/* Runs the queue the way the screen's loop does: read, one click, the game answers. */
static int run(inv_queue_t* q) {
    inv_snapshot_t s;
    inv_click_t c;
    for (int loop = 0; loop < 100; ++loop) {
        inv_read(&k_memory, &s);
        if (!inv_queue_next(q, &s, &c)) return q->result;
        fake_click(&c);
    }
    return -1;
}

/* Every item once: the backpack, the hand and the party together hold exactly `expect`. */
static int census(const int* expect, int n) {
    int seen[INV_ITEMS_MAX] = { 0 }, items[64], total = 0;
    const int count = backpack(items);
    for (int i = 0; i < count; ++i) seen[items[i]]++, total++;
    if (held() >= 0) seen[held()]++, total++;
    for (int m = 0; m < INV_MEMBERS; ++m) {
        if (get16(member_va(m)) == -1) continue;
        for (int k = 0; k < INV_SLOTS; ++k) {
            const int item = get16(member_va(m) + k_slot_offset[k]);
            if (item >= 0) seen[item]++, total++;
        }
    }
    for (int i = 0; i < n; ++i)
        if (seen[expect[i]] != 1) return 0;
    return total == n;
}

static int clicked(int code) {
    for (int i = 0; i < g_fake.clicks && i < COUNT(g_fake.codes); ++i)
        if (g_fake.codes[i] == code) return 1;
    return 0;
}

static void test_equip(void) {
    static const int all[] = { 1, 2, 3, 20, 21 };
    inv_snapshot_t s;
    inv_queue_t q;
    int items[64];

    doll_party();
    inv_read(&k_memory, &s);
    CHECK(s.selected == -1 && s.doll && !s.spell_ready && !s.hands_locked && s.member[0].can_wear && s.member[1].id == 9,
          "the doll's state is read");
    CHECK(inv_queue_equip(&q, &s, 0, 0, INV_SLOT_HAND1), "a sword goes to the empty hand");
    CHECK(run(&q) == INV_RESULT_DONE, "the hand takes it");
    CHECK(get16(member_va(0) + 0x65) == 1 && held() < 0 && census(all, COUNT(all)), "in hand, nothing doubled or lost");
    CHECK(clicked(INV_CODE_PORTRAIT) && clicked(INV_CODE_HAND + 1), "through the portrait and the hand");
    CHECK(get16(member_va(0) + INV_MEMBER_HAND_OPEN + 2) == 2, "the hand was opened before it was given anything");

    doll_party();
    inv_read(&k_memory, &s);
    CHECK(inv_queue_equip(&q, &s, 0, 0, INV_SLOT_HAND0) && run(&q) == INV_RESULT_DONE, "a sword replaces the one in hand");
    CHECK(get16(member_va(0) + 0x63) == 1 && census(all, COUNT(all)), "the new sword in hand");
    CHECK(backpack(items) == 3 && items[2] == 20, "the old one at the end of the backpack");

    doll_party();
    set_item(4, HELM, 1);
    {
        static const int helms[] = { 1, 4, 2, 3 };
        static const int all_helms[] = { 1, 2, 3, 4, 20, 21 };
        set_backpack(helms, COUNT(helms), -1);
        inv_read(&k_memory, &s);
        CHECK(inv_queue_equip(&q, &s, 1, 0, INV_SLOT_WORN0) && run(&q) == INV_RESULT_DONE, "a helm is worn");
        CHECK(get16(member_va(0) + 0x33) == 4 && census(all_helms, COUNT(all_helms)), "on the head, the old helm kept");
        CHECK(backpack(items) == 4 && items[3] == 21, "the old helm at the end");
    }
}

static void test_unequip_and_give(void) {
    static const int all[] = { 1, 2, 3, 20, 21 };
    inv_snapshot_t s;
    inv_queue_t q;
    int items[64];

    doll_party();
    inv_read(&k_memory, &s);
    CHECK(inv_queue_unequip(&q, &s, 0, INV_SLOT_HAND0) && run(&q) == INV_RESULT_DONE, "the sword leaves the hand");
    CHECK(get16(member_va(0) + 0x63) == -100 && backpack(items) == 4 && items[3] == 20 && census(all, COUNT(all)),
          "into the backpack, once");

    doll_party();
    inv_read(&k_memory, &s);
    CHECK(inv_queue_unequip(&q, &s, 0, INV_SLOT_WORN0) && run(&q) == INV_RESULT_DONE, "the helm comes off");
    CHECK(get16(member_va(0) + 0x33) == -100 && backpack(items) == 4 && items[3] == 21 && census(all, COUNT(all)),
          "into the backpack, once");
    CHECK(clicked(inv_worn_code[0]), "through the head's code");

    doll_party();
    inv_read(&k_memory, &s);
    CHECK(inv_queue_give(&q, &s, 0, INV_SLOT_HAND0, 1) && run(&q) == INV_RESULT_DONE, "the sword goes to the other character");
    CHECK(get16(member_va(0) + 0x63) == -100 && get16(member_va(1) + 0x63) == 20 && census(all, COUNT(all)),
          "from one hand to the other, once");

    doll_party();
    inv_read(&k_memory, &s);
    CHECK(inv_queue_give(&q, &s, 0, INV_SLOT_WORN0, 1) && run(&q) == INV_RESULT_DONE, "the helm goes to the other character");
    CHECK(get16(member_va(0) + 0x33) == -100 && get16(member_va(1) + 0x33) == 21 && census(all, COUNT(all)), "worn by the other");
}

static void test_use(void) {
    static const int rest[] = { 1, 3, 20, 21 };
    static const int all[] = { 1, 2, 3, 20, 21 };
    inv_snapshot_t s;
    inv_queue_t q;
    int items[64];

    doll_party();
    inv_read(&k_memory, &s);
    CHECK(inv_queue_use(&q, &s, 1, 0) && run(&q) == INV_RESULT_DONE, "the potion is drunk");
    CHECK(census(rest, COUNT(rest)) && held() < 0, "only the potion is gone");

    doll_party();
    g_fake.decline_use = 1;
    inv_read(&k_memory, &s);
    CHECK(inv_queue_use(&q, &s, 1, 0) && run(&q) == INV_RESULT_REFUSED, "a character that does not take it");
    CHECK(census(all, COUNT(all)) && backpack(items) == 3 && items[1] == 2, "the potion back where it was");
}

static void test_exchange_refusals(void) {
    static const int all[] = { 1, 2, 3, 20, 21 };
    inv_snapshot_t s;
    inv_queue_t q;
    int items[64];

    doll_party();
    inv_read(&k_memory, &s);
    CHECK(!inv_queue_equip(&q, &s, 2, 0, INV_SLOT_HAND0), "a key is never offered to a hand");
    CHECK(!inv_queue_equip(&q, &s, 0, 0, INV_SLOT_WORN0), "a sword is not worn");
    CHECK(!inv_queue_use(&q, &s, 0, 0), "a sword is not used");
    CHECK(!inv_queue_equip(&q, &s, 0, 2, INV_SLOT_HAND0), "an absent character");
    CHECK(!inv_queue_unequip(&q, &s, 1, INV_SLOT_HAND0), "an empty slot");
    CHECK(!inv_queue_give(&q, &s, 0, INV_SLOT_HAND0, 0) && !inv_queue_give(&q, &s, 0, INV_SLOT_HAND0, 3), "nobody to give to");
    CHECK(!inv_queue_equip(&q, &s, 99, 0, INV_SLOT_HAND0) && !inv_queue_equip(&q, &s, 0, 0, INV_SLOTS), "bad entries and slots");
    CHECK(q.op.kind == INV_OP_NONE && !inv_queue_pending(&q), "a refusal leaves nothing queued");

    put16(member_va(1), 13);
    inv_read(&k_memory, &s);
    CHECK(!inv_queue_give(&q, &s, 0, INV_SLOT_HAND0, 1), "characters 12 to 14 hold nothing");
    put16(member_va(1) + INV_MEMBER_CAN_WEAR, 0);
    inv_read(&k_memory, &s);
    CHECK(!inv_queue_give(&q, &s, 0, INV_SLOT_WORN0, 1), "a character that wears nothing");

    doll_party();
    hold(1);
    backpack_remove(0);
    inv_read(&k_memory, &s);
    CHECK(!inv_queue_unequip(&q, &s, 0, INV_SLOT_HAND0) && !inv_queue_use(&q, &s, 0, 0), "never with something in hand");

    doll_party();
    set_spell(1);
    inv_read(&k_memory, &s);
    CHECK(s.spell_ready && !inv_queue_equip(&q, &s, 0, 0, INV_SLOT_HAND1), "a ready spell would take the doll's click");
    put16(INV_SPELL_VA + 2u * INV_SPELL_STRIDE, -1);
    inv_read(&k_memory, &s);
    CHECK(!s.spell_ready && s.hands_locked && !inv_queue_equip(&q, &s, 0, 0, INV_SLOT_HAND1), "no hand opens under region 0");

    doll_party();
    put16(INV_DOLL_VA, 0);
    inv_read(&k_memory, &s);
    CHECK(!inv_queue_equip(&q, &s, 0, 0, INV_SLOT_HAND1), "no exchange while the doll takes no clicks");

    doll_party();
    g_fake.refuse_hands = 1;
    inv_read(&k_memory, &s);
    CHECK(inv_queue_equip(&q, &s, 0, 0, INV_SLOT_HAND1) && run(&q) == INV_RESULT_REFUSED, "the game refuses the hand");
    CHECK(census(all, COUNT(all)) && backpack(items) == 3 && items[0] == 1 && held() < 0, "the sword back in its place");

    doll_party();
    g_fake.ignore_portraits = 1;
    inv_read(&k_memory, &s);
    CHECK(inv_queue_equip(&q, &s, 0, 0, INV_SLOT_HAND1) && run(&q) == INV_RESULT_FAILED, "a doll that never answers");
    CHECK(census(all, COUNT(all)) && held() < 0 && g_fake.clicks <= INV_OP_CLICKS + 4, "gives up in time, nothing taken");

    doll_party();
    g_fake.spell_after = 2;
    inv_read(&k_memory, &s);
    CHECK(inv_queue_equip(&q, &s, 1, 0, INV_SLOT_WORN0) == 0, "a potion is not worn");
    CHECK(inv_queue_use(&q, &s, 1, 0) && run(&q) == INV_RESULT_SPELL, "a spell readied halfway stops the exchange");
    CHECK(census(all, COUNT(all)) && held() < 0, "and the potion goes back");
}

static void test_offers(void) {
    inv_snapshot_t s;
    inv_offer_t o[INV_OFFERS_MAX];
    doll_party();
    inv_read(&k_memory, &s);
    int n = inv_offers(&s, 0, 0, -1, o);
    CHECK(n == 2 && o[0].kind == INV_OP_EQUIP && o[0].slot == INV_SLOT_HAND0 && o[1].slot == INV_SLOT_HAND1, "a sword: either hand");
    n = inv_offers(&s, 1, 0, -1, o);
    CHECK(n == 1 && o[0].kind == INV_OP_USE, "a potion: use");
    CHECK(inv_offers(&s, 2, 0, -1, o) == 0, "a key: nothing");
    n = inv_offers(&s, -1, 0, INV_SLOT_WORN0, o);
    CHECK(n == 2 && o[0].kind == INV_OP_UNEQUIP && o[1].kind == INV_OP_GIVE && o[1].to_member == 1, "a worn helm: off, or to the other");
    CHECK(inv_offers(&s, -1, 1, INV_SLOT_HAND0, o) == 0 && inv_offers(&s, 0, 2, -1, o) == 0, "empty slots and absent characters");
    CHECK(inv_wear_slot(INV_CLASS_NECK) == INV_SLOT_WORN0 + 1 && inv_wear_slot(INV_CLASS_LEGS) == INV_SLOT_WORN0 + 3 &&
              inv_wear_slot(INV_CLASS_WEAPON) == -1,
          "worn slots as 0x47BF3A picks them");
}

static inv_thing_t thing(int item, int type) {
    inv_thing_t t;
    memset(&t, 0, sizeof t);
    t.item = item;
    t.type = type;
    t.cls = type < 0 ? 0 : get16(TYPES_VA + (uint32_t)type * INV_TYPE_BYTES);
    return t;
}

static void test_hand_rules(void) {
    inv_snapshot_t s;
    inv_queue_t q;
    doll_party();
    inv_read(&k_memory, &s);
    const inv_thing_t sword = thing(1, SWORD), axe = thing(1, SWORD2), spear = thing(1, SPEAR2), dart = thing(1, DART);
    CHECK(inv_hand_fits(&s, 0, 0, &sword) && inv_hand_fits(&s, 0, 1, &sword), "Drake: a sword in either hand");
    CHECK(!inv_hand_fits(&s, 1, 0, &sword) && inv_hand_fits(&s, 1, 0, &axe), "Karzak: axes, no swords");
    CHECK(!inv_hand_fits(&s, 0, 2, &sword) && !inv_hand_fits(&s, 2, 0, &sword), "no such hand or character");
    CHECK(inv_two_handed(SPEAR2) && !inv_hand_fits(&s, 0, 1, &spear) && inv_hand_fits(&s, 0, 0, &spear),
          "two hands: only where the other hand is empty");
    s.member[0].slot[0] = thing(20, SPEAR2);
    CHECK(!inv_hand_fits(&s, 0, 1, &sword) && inv_hand_fits(&s, 0, 0, &sword), "nothing beside a two-handed weapon, but it can be swapped");
    s.member[0].slot[0] = thing(20, SWORD2);
    CHECK(!inv_hand_fits(&s, 0, 0, &dart) && !inv_hand_fits(&s, 0, 1, &dart), "ammunition is not held by itself");
    s.member[0].slot[1] = thing(22, DART_BAG);
    CHECK(inv_hand_fits(&s, 0, 1, &dart) && !inv_hand_fits(&s, 0, 0, &dart), "it joins its own bag");
    CHECK(!inv_joins(DART_BAG, SWORD) && inv_joins(0x59, 0x60) && !inv_joins(0x59, DART), "each bag its own kind");

    doll_party();
    set_item(22, DART_BAG, 4);
    set_item(5, DART, 1);
    put16(member_va(0) + 0x65, 22);
    backpack_insert(0, 5);
    inv_read(&k_memory, &s);
    CHECK(!inv_queue_equip(&q, &s, 0, 0, INV_SLOT_HAND0), "the refused exchange is never started");
    CHECK(inv_queue_equip(&q, &s, 0, 0, INV_SLOT_HAND1) && run(&q) == INV_RESULT_DONE && held() < 0 &&
              get16(item_va(22) + INV_ITEM_STACK) == 5 && get16(member_va(0) + 0x65) == 22,
          "the dart joins the bag in hand");
}

static void test_equip_held(void) {
    static const int all[] = { 1, 2, 3, 20, 21 };
    inv_snapshot_t s;
    inv_queue_t q;
    inv_offer_t o[INV_OFFERS_MAX];
    int items[64];

    doll_party();
    put16(INV_SELECTED_VA, 0);
    backpack_remove(0);
    hold(1);
    inv_read(&k_memory, &s);
    CHECK(inv_offers(&s, 0, 0, -1, o) == 2 && o[0].kind == INV_OP_EQUIP && o[1].slot == INV_SLOT_HAND1, "the cursor's sword is what is offered");
    CHECK(!inv_queue_equip_held(&q, &s, 1, INV_SLOT_HAND0), "only the character shown");
    CHECK(!inv_queue_equip_held(&q, &s, 0, INV_SLOT_WORN0), "a sword is not worn");
    CHECK(inv_queue_equip_held(&q, &s, 0, INV_SLOT_HAND1) && run(&q) == INV_RESULT_DONE, "the cursor's sword goes in hand");
    CHECK(get16(member_va(0) + 0x65) == 1 && held() < 0 && census(all, COUNT(all)), "once");

    doll_party();
    put16(INV_SELECTED_VA, 0);
    backpack_remove(0);
    hold(1);
    inv_read(&k_memory, &s);
    CHECK(inv_queue_equip_held(&q, &s, 0, INV_SLOT_HAND0) && run(&q) == INV_RESULT_DONE, "over the weapon already there");
    CHECK(get16(member_va(0) + 0x63) == 1 && backpack(items) == 3 && items[2] == 20 && held() < 0 && census(all, COUNT(all)),
          "the old one in the backpack");

    doll_party();
    put16(INV_SELECTED_VA, 0);
    backpack_remove(0);
    hold(1);
    g_fake.refuse_hands = 1;
    inv_read(&k_memory, &s);
    CHECK(inv_queue_equip_held(&q, &s, 0, INV_SLOT_HAND1) && run(&q) == INV_RESULT_REFUSED && held() < 0 && census(all, COUNT(all)),
          "refused: in the backpack, not lost");

    doll_party();
    put16(INV_SELECTED_VA, 0);
    inv_read(&k_memory, &s);
    CHECK(!inv_queue_equip_held(&q, &s, 0, INV_SLOT_HAND1), "nothing held, nothing to equip");
}

static void test_ui_party(void) {
    inv_snapshot_t s;
    inv_ui_t u;
    inv_command_t c;
    static const int order[] = { 0, 1, 2 };
    doll_party();
    put16(INV_SELECTED_VA, 1);
    inv_read(&k_memory, &s);
    memset(&u, 0, sizeof u);
    inv_ui_open(&u);
    u.columns = 3;
    u.rows = 2;
    inv_ui_sync(&u, &s);
    CHECK(u.member == 1 && u.slot == -1 && u.party == 3 && u.filled[0] == ((1 << 0) | (1 << INV_SLOT_WORN0)), "follows the doll");
    CHECK(inv_ui_key(&u, 3, order, 'W', 1, 0, &c) == INV_UI_CHANGED && u.member == 0, "W: next character, past the absent");
    CHECK(inv_ui_key(&u, 3, order, 'Q', 1, 0, &c) == INV_UI_CHANGED && u.member == 1, "Q: the previous");
    u.member = 0;
    CHECK(inv_ui_key(&u, 3, order, 'G', 1, 0, &c) == INV_UI_CHANGED && u.slot == INV_SLOT_HAND0, "G: the first equipped slot");
    inv_ui_key(&u, 3, order, 'G', 1, 0, &c);
    CHECK(u.slot == INV_SLOT_WORN0, "then the next");
    inv_ui_key(&u, 3, order, 'G', 1, 0, &c);
    CHECK(u.slot == -1, "then back to the grid");
    u.offers = 2;
    CHECK(inv_ui_key(&u, 3, order, '2', 1, 0, &c) == INV_UI_COMMAND && c.cmd == INV_CMD_OFFER && c.entry == 1, "2: the second offer");
    CHECK(inv_ui_key(&u, 3, order, '3', 1, 0, &c) == INV_UI_NOTHING, "no third offer");
    CHECK(inv_ui_pad(&u, 3, order, SK_PAD_BIT_START | SK_PAD_BIT_LS | SK_PAD_BIT_RS, &c) == INV_UI_NOTHING, "no Start or stick clicks");
    inv_ui_key(&u, 3, order, 'G', 1, 0, &c);
    CHECK(u.slot == INV_SLOT_HAND0, "the equipment again");
    inv_ui_key(&u, 3, order, 0x27, 1, 0, &c);
    CHECK(u.slot == -1, "moving on the grid leaves the equipment");
    {
        inv_hits_t hits;
        memset(&hits, 0, sizeof hits);
        hits.hit[0] = (inv_hit_t){ INV_HIT_MEMBER, 1, 0, 0, 10, 10 };
        hits.hit[1] = (inv_hit_t){ INV_HIT_SLOT, 0 * INV_SLOTS + INV_SLOT_WORN0, 0, 20, 10, 30 };
        hits.hit[2] = (inv_hit_t){ INV_HIT_OFFER, 1, 0, 40, 10, 50 };
        hits.count = 3;
        CHECK(inv_ui_pointer(&u, &hits, 3, order, INV_POINTER_PRESS, 5, 5, &c) == INV_UI_CHANGED && u.member == 1, "a portrait");
        CHECK(inv_ui_pointer(&u, &hits, 3, order, INV_POINTER_PRESS, 5, 25, &c) == INV_UI_CHANGED && u.member == 0 &&
                  u.slot == INV_SLOT_WORN0,
              "a slot");
        inv_ui_pointer(&u, &hits, 3, order, INV_POINTER_PRESS, 5, 25, &c);
        CHECK(u.slot == -1, "the same slot again lets it go");
        hits.hit[3] = (inv_hit_t){ INV_HIT_SLOT, 1 * INV_SLOTS + INV_SLOT_HAND1, 0, 60, 10, 70 };
        hits.count = 4;
        CHECK(inv_ui_pointer(&u, &hits, 3, order, INV_POINTER_PRESS, 5, 65, &c) == INV_UI_CHANGED && u.member == 1 && u.slot == -1,
              "an empty slot: its character, nothing selected");
        u.holding = 1;
        CHECK(inv_ui_pointer(&u, &hits, 3, order, INV_POINTER_PRESS, 5, 65, &c) == INV_UI_COMMAND && c.cmd == INV_CMD_EQUIP_HELD &&
                  c.target == 1 * INV_SLOTS + INV_SLOT_HAND1,
              "holding, a slot takes the cursor's item");
        u.holding = 0;
        CHECK(inv_ui_pointer(&u, &hits, 3, order, INV_POINTER_PRESS, 5, 45, &c) == INV_UI_COMMAND && c.cmd == INV_CMD_OFFER && c.entry == 1,
              "an offer");
    }
    put16(member_va(1), -1);
    inv_read(&k_memory, &s);
    u.member = 1;
    u.slot = 0;
    inv_ui_sync(&u, &s);
    CHECK(u.member == 0 && u.slot == -1, "a character that left");
}

/* ---- reading */

static void test_read(void) {
    inv_snapshot_t s;
    standard_backpack();
    CHECK(inv_read(&k_memory, &s) && s.valid && s.consistent, "the backpack reads");
    CHECK(s.count == 3 && s.game_count == 3, "three entries (%d)", s.count);
    CHECK(s.entry[0].thing.item == 1 && s.entry[1].thing.item == 2 && s.entry[2].thing.item == 3, "in the game's order");
    CHECK(s.entry[0].position == 0 && s.entry[1].position == 1 && s.entry[2].position == 2, "positions follow the list");
    CHECK(s.entry[1].count == 3 && s.entry[0].count == 1 && s.entry[2].count == 1, "a stack keeps its quantity");
    int total = 0;
    for (int i = 0; i < s.count; ++i) total += s.entry[i].count;
    CHECK(total == 5, "nothing lost or doubled: 5 items in 3 entries (%d)", total);
    CHECK(!strcmp(s.entry[0].thing.code, "SWD1") && s.entry[0].thing.cls == INV_CLASS_WEAPON, "type record read");
    CHECK(s.entry[0].thing.category == INV_CAT_WEAPONS && s.entry[1].thing.category == INV_CAT_CONSUMABLES &&
              s.entry[2].thing.category == INV_CAT_KEYS,
          "categories");
    CHECK(inv_hand_free(&s) && !inv_hand_holding(&s) && s.hand.item == -1, "the hand is free");
    CHECK(s.member[0].present && !s.member[1].present && !s.member[3].present, "only Drake is in the party");
    CHECK(s.member[0].slot[0].item == 20 && !strcmp(s.member[0].slot[0].code, "SWD2"), "the weapon in hand");
    CHECK(s.member[0].slot[2].item == 21 && s.member[0].slot[2].cls == INV_CLASS_HEAD, "the helm worn");
    CHECK(s.member[0].slot[1].item == -1, "an empty slot stays empty");

    const uint32_t before = s.signature;
    put16(INV_HAND_VA, 1);
    put16(INV_HAND_STATE_VA, INV_HAND_HOLDING);
    static const int rest[] = { 2, 3 };
    set_backpack(rest, COUNT(rest), -1);
    CHECK(inv_read(&k_memory, &s) && s.count == 2 && inv_hand_holding(&s) && s.hand.type == SWORD, "taking moves the sword to the hand");
    CHECK(s.signature != before, "the signature follows the change");
    put16(INV_HAND_STATE_VA, -6);
    CHECK(inv_read(&k_memory, &s) && !inv_hand_holding(&s) && !inv_hand_free(&s), "state -6 is neither free nor holding");
}

static void test_read_refuses_broken_lists(void) {
    inv_snapshot_t s;
    standard_backpack();
    put16(item_va(3) + INV_ITEM_NEXT, 1);
    CHECK(!inv_read(&k_memory, &s) && !s.valid, "a cycle is refused");
    standard_backpack();
    put16(item_va(2) + INV_ITEM_NEXT, 3000);
    CHECK(!inv_read(&k_memory, &s) && !s.valid, "an index past the table is refused");
    standard_backpack();
    put16(INV_BACKPACK_COUNT_VA, 4);
    CHECK(inv_read(&k_memory, &s) && s.valid && !s.consistent, "a count that differs reads but takes no click");
    standard_backpack();
    put16(INV_BACKPACK_ROWS_VA, 0);
    CHECK(inv_read(&k_memory, &s) && !s.consistent, "no visible rows: no click");
    standard_backpack();
    put16(INV_HAND_VA, 2500);
    CHECK(!inv_read(&k_memory, &s), "a hand item past the table is refused");
    CHECK(!inv_read(NULL, &s) && !s.valid, "no memory, nothing");
    reset_guest();
    CHECK(inv_read(&k_memory, &s) && s.valid && s.consistent && s.count == 0, "an empty backpack");
}

static void test_categories(void) {
    CHECK(inv_category(KEY, 0, "KY07") == INV_CAT_KEYS && inv_category(KEYRING, 0, "KYRG") == INV_CAT_KEYS, "keys and the keyring");
    CHECK(inv_category(POTION, INV_CLASS_FOOD, "PO01") == INV_CAT_CONSUMABLES, "food and potions");
    CHECK(inv_category(ORB, INV_CLASS_ARTIFACT, "ORB1") == INV_CAT_MAGIC, "orbs and instruments");
    CHECK(inv_category(SCROLL, INV_CLASS_SCROLL, "SC01") == INV_CAT_MAGIC, "scrolls");
    CHECK(inv_category(WAND, 0, "RC01") == INV_CAT_MAGIC && inv_category(WAND, 0, "rc02") == INV_CAT_MAGIC, "runecasters");
    CHECK(inv_category(HELM, INV_CLASS_HEAD, "HED1") == INV_CAT_ARMOR && inv_category(1, INV_CLASS_SHIELD, "SHD1") == INV_CAT_ARMOR &&
              inv_category(1, INV_CLASS_RING, "RNG1") == INV_CAT_ARMOR,
          "worn things");
    CHECK(inv_category(SWORD, INV_CLASS_WEAPON, "SWD1") == INV_CAT_WEAPONS && inv_category(1, INV_CLASS_MISSILE, "ARW1") == INV_CAT_WEAPONS,
          "weapons and missiles");
    CHECK(inv_category(ROPE, 0x8000, "ROPE") == INV_CAT_MISC && inv_category(-1, 0, "") == INV_CAT_MISC, "everything else");
}

/* ---- the grid's view: presentation only */

static void big_backpack(void) {
    static const int items[] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    static const int types[] = { SWORD, POTION, KEY, HELM, FOOD, SWORD2, ROPE, WAND };
    reset_guest();
    for (int i = 0; i < COUNT(items); ++i) set_item(items[i], types[i], types[i] == POTION ? 4 : 1);
    set_backpack(items, COUNT(items), -1);
}

static void test_view(void) {
    inv_snapshot_t s, copy;
    int order[INV_MAX], n;
    inv_filter_t f = { INV_CAT_ALL, INV_SORT_ORIGINAL, "" };
    big_backpack();
    CHECK(inv_read(&k_memory, &s) && s.count == 8, "eight entries");
    copy = s;
    n = inv_view_build(&s, &f, test_name, NULL, order, INV_MAX);
    CHECK(n == 8, "All shows every entry");
    for (int i = 0; i < n; ++i) CHECK(order[i] == i, "original order is the game's (%d at %d)", order[i], i);
    f.sort = INV_SORT_NAME;
    n = inv_view_build(&s, &f, test_name, NULL, order, INV_MAX);
    CHECK(n == 8 && s.entry[order[0]].thing.type == SWORD && s.entry[order[1]].thing.type == SWORD2 && s.entry[order[7]].thing.type == ROPE,
          "by name: A dwarf sword, A rusty sword ... ROPE");
    {
        int seen[INV_MAX] = { 0 }, unique = 1;
        for (int i = 0; i < n; ++i) unique &= seen[order[i]]++ == 0;
        CHECK(unique, "the order lists each entry once");
    }
    f.sort = INV_SORT_CATEGORY;
    n = inv_view_build(&s, &f, test_name, NULL, order, INV_MAX);
    for (int i = 1; i < n; ++i)
        CHECK(s.entry[order[i - 1]].thing.category <= s.entry[order[i]].thing.category, "by category, then name (%d)", i);
    f.category = INV_CAT_WEAPONS;
    n = inv_view_build(&s, &f, test_name, NULL, order, INV_MAX);
    CHECK(n == 2 && s.entry[order[0]].thing.type == SWORD && s.entry[order[1]].thing.type == SWORD2, "Weapons: the two swords");
    f.category = INV_CAT_CONSUMABLES;
    n = inv_view_build(&s, &f, test_name, NULL, order, INV_MAX);
    CHECK(n == 2, "Consumables: the potions and the bread");
    f.category = INV_CAT_MAGIC;
    CHECK(inv_view_build(&s, &f, test_name, NULL, order, INV_MAX) == 1, "Magic: the runecaster");
    f.category = INV_CAT_MISC;
    CHECK(inv_view_build(&s, &f, test_name, NULL, order, INV_MAX) == 1, "Misc.: the rope");
    f.category = INV_CAT_ALL;
    strcpy(f.search, "SWORD");
    CHECK(inv_view_build(&s, &f, test_name, NULL, order, INV_MAX) == 2, "search by name, any case");
    strcpy(f.search, "ky07");
    n = inv_view_build(&s, &f, test_name, NULL, order, INV_MAX);
    CHECK(n == 1 && s.entry[order[0]].thing.type == KEY, "search by code");
    strcpy(f.search, "rope");
    CHECK(inv_view_build(&s, &f, test_name, NULL, order, INV_MAX) == 1, "a type without a name is found by its code");
    strcpy(f.search, "zzz");
    CHECK(inv_view_build(&s, &f, test_name, NULL, order, INV_MAX) == 0, "nothing matches");
    CHECK(!memcmp(&s, &copy, sizeof s), "views never change the snapshot");
    CHECK(inv_view_build(&s, &f, test_name, NULL, order, 0) == 0, "a full order stops");
    CHECK(inv_matches("Decanter", "") && inv_matches("Decanter", "CANT") && !inv_matches(NULL, "a"), "matching");
}

/* ---- clicks */

static void test_plan(void) {
    inv_snapshot_t s;
    inv_click_t c;
    inv_action_t a;
    big_backpack();
    inv_read(&k_memory, &s);
    a = (inv_action_t){ INV_ACT_TAKE, 2, POTION };
    CHECK(inv_plan(&s, &a, &c) && c.code == 2 && c.scroll == -1, "a visible row: its code, no scrolling (%d %d)", c.code, c.scroll);
    a.item = 7;
    CHECK(inv_plan(&s, &a, &c) && c.scroll == 2 && c.code == 5, "a row below the window scrolls it first (%d %d)", c.code, c.scroll);
    put16(INV_BACKPACK_SCROLL_VA, 3);
    inv_read(&k_memory, &s);
    a.item = 1;
    CHECK(inv_plan(&s, &a, &c) && c.scroll == 0 && c.code == 1, "a row above the window scrolls up");
    a.item = 99;
    CHECK(!inv_plan(&s, &a, &c), "an item no longer there is refused");
    a = (inv_action_t){ INV_ACT_STORE, -1, SWORD };
    CHECK(!inv_plan(&s, &a, &c), "storing with a free hand is refused");
    a = (inv_action_t){ INV_ACT_DROP, -1, SWORD };
    CHECK(!inv_plan(&s, &a, &c), "dropping with a free hand is refused");

    put16(INV_HAND_VA, 30);
    set_item(30, SWORD, 1);
    put16(INV_HAND_STATE_VA, INV_HAND_HOLDING);
    put16(INV_BACKPACK_SCROLL_VA, 0);
    inv_read(&k_memory, &s);
    a = (inv_action_t){ INV_ACT_TAKE, 2, POTION };
    CHECK(!inv_plan(&s, &a, &c), "taking with a full hand is refused");
    a = (inv_action_t){ INV_ACT_STORE, -1, SWORD };
    CHECK(inv_plan(&s, &a, &c) && c.code == INV_CODE_SCROLL_DOWN && c.scroll == 3, "the end: scrolled to the bottom (%d)", c.scroll);
    a = (inv_action_t){ INV_ACT_STORE, 4, SWORD };
    CHECK(inv_plan(&s, &a, &c) && c.code == 4, "before an entry: its row");
    a.type = HELM;
    CHECK(!inv_plan(&s, &a, &c), "a hand that holds another type is refused");
    a = (inv_action_t){ INV_ACT_DROP, -1, SWORD };
    CHECK(inv_plan(&s, &a, &c) && c.code == INV_CODE_VIEW, "drop: the view");
    a = (inv_action_t){ INV_ACT_CLOSE, -1, -1 };
    CHECK(inv_plan(&s, &a, &c) && c.code == INV_CODE_CLOSE, "close");
    CHECK(INV_CODE_CLOSE > 126, "closing is none of the screen's own codes (0x438049); 53 opens the journal after it (%d)", INV_CODE_CLOSE);
    put16(INV_BACKPACK_COUNT_VA, 9);
    inv_read(&k_memory, &s);
    a = (inv_action_t){ INV_ACT_STORE, -1, SWORD };
    CHECK(!inv_plan(&s, &a, &c), "an inconsistent list takes no click");
    a = (inv_action_t){ 77, 0, 0 };
    put16(INV_BACKPACK_COUNT_VA, 8);
    inv_read(&k_memory, &s);
    CHECK(!inv_plan(&s, &a, &c), "an unknown action is refused");
}

static void hold_typed_item(int item, int type) {
    set_item(item, type, 1);
    put16(INV_HAND_VA, item);
    put16(INV_HAND_STATE_VA, INV_HAND_HOLDING);
}

static void test_queue(void) {
    inv_snapshot_t s;
    inv_queue_t q;
    inv_click_t c;
    big_backpack();
    inv_read(&k_memory, &s);
    CHECK(inv_queue_drop(&q, &s, 2) && q.count == 2, "dropping an entry: take, then drop");
    CHECK(inv_queue_next(&q, &s, &c) && c.code == 3, "first the take");
    {
        static const int rest[] = { 1, 2, 4, 5, 6, 7, 8 };
        set_backpack(rest, COUNT(rest), -1);
        hold_typed_item(3, KEY);
    }
    inv_read(&k_memory, &s);
    CHECK(inv_queue_next(&q, &s, &c) && c.code == INV_CODE_VIEW, "then the drop of what the hand took");
    CHECK(!inv_queue_next(&q, &s, &c), "then nothing");

    big_backpack();
    inv_read(&k_memory, &s);
    CHECK(inv_queue_drop(&q, &s, 0) && inv_queue_next(&q, &s, &c), "a take is sent");
    CHECK(!inv_queue_next(&q, &s, &c) && q.count == 0, "the game refused it: the drop is never clicked");
    CHECK(!inv_queue_next(&q, &s, &c), "and the queue stays empty");

    CHECK(inv_queue_move(&q, &s, 0, 5) && q.count == 2, "a drag: take, then store");
    CHECK(inv_queue_next(&q, &s, &c) && c.code == 1, "take the sword");
    {
        static const int rest[] = { 2, 3, 4, 5, 6, 7, 8 };
        set_backpack(rest, COUNT(rest), -1);
        hold_typed_item(1, SWORD);
    }
    inv_read(&k_memory, &s);
    CHECK(inv_queue_next(&q, &s, &c) && c.code == 5, "store before the sixth item, now fifth (%d)", c.code);
    big_backpack();
    inv_read(&k_memory, &s);
    CHECK(inv_queue_move(&q, &s, 0, -1) && q.step[1].item == -1, "a drag to the end");
    CHECK(!inv_queue_move(&q, &s, 3, 3) && !inv_queue_move(&q, &s, 3, 40) && !inv_queue_move(&q, &s, -1, 2), "bad drags");
    CHECK(inv_queue_take(&q, &s, 1) && q.step[0].item == 2, "take names the item, not the place");
    CHECK(!inv_queue_store(&q, &s, 1), "nothing to store");
    CHECK(!inv_queue_drop(&q, &s, -1), "nothing to drop");
    CHECK(!inv_queue_take(&q, &s, 8) && !inv_queue_take(&q, &s, -1), "no such entry");
    hold_typed_item(30, SWORD);
    inv_read(&k_memory, &s);
    CHECK(!inv_queue_take(&q, &s, 1) && !inv_queue_move(&q, &s, 1, 2), "a full hand takes nothing");
    CHECK(inv_queue_store(&q, &s, 1) && q.step[0].item == 2 && q.step[0].type == SWORD, "store at an entry");
    CHECK(inv_queue_store(&q, &s, -1) && q.step[0].item == -1, "store at the end");
    CHECK(inv_queue_drop(&q, &s, -1) && q.count == 1 && q.step[0].act == INV_ACT_DROP, "drop the hand");
    CHECK(inv_queue_close(&q) && inv_queue_next(&q, &s, &c) && c.code == INV_CODE_CLOSE, "close");
}

static void test_guest_is_never_written(void) {
    inv_snapshot_t s;
    inv_queue_t q;
    inv_click_t c;
    ih_view_t v;
    int order[INV_MAX];
    inv_filter_t f = { INV_CAT_ALL, INV_SORT_NAME, "" };
    big_backpack();
    uint8_t* copy = (uint8_t*)malloc(GUEST_SIZE);
    if (!copy) return;
    memcpy(copy, g_guest, GUEST_SIZE);
    inv_read(&k_memory, &s);
    inv_view_build(&s, &f, test_name, NULL, order, INV_MAX);
    inv_queue_drop(&q, &s, 1);
    inv_queue_next(&q, &s, &c);
    ih_read(&k_memory, 10, 10, &v);
    CHECK(!memcmp(copy, g_guest, GUEST_SIZE), "reading, views and plans never write the guest (the saves stay the game's)");
    free(copy);
}

/* ---- the panel */

static int inside(const inv_rect_t* r, const inv_rect_t* outer) {
    return r->x >= outer->x - 0.01f && r->y >= outer->y - 0.01f && r->x + r->w <= outer->x + outer->w + 0.01f &&
           r->y + r->h <= outer->y + outer->h + 0.01f && r->w > 0.0f && r->h > 0.0f;
}

static void test_layout(void) {
    static const float areas[][2] = { { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1440, 1080 }, { 1280, 800 }, { 2880, 2160 } };
    static const float scales[] = { 1.0f, 1.5f, 2.25f };
    for (int a = 0; a < COUNT(areas); ++a)
        for (int k = 0; k < COUNT(scales); ++k) {
            inv_layout_t l;
            const float w = areas[a][0], h = areas[a][1];
            const int ok = inv_layout(10.0f, 20.0f, w, h, scales[k], &l);
            const inv_rect_t area = { 10.0f, 20.0f, w, h };
            CHECK(ok, "the panel fits %gx%g at %g%%", w, h, scales[k] * 100.0f);
            if (!ok) continue;
            const inv_rect_t* parts[] = { &l.title, &l.close, &l.tabs, &l.search, &l.sort, &l.classic, &l.grid, &l.party,
                                          &l.side, &l.offers, &l.hand, &l.primary, &l.store_end, &l.drop, &l.footer };
            CHECK(inside(&l.panel, &area), "the panel stays on the picture");
            for (int i = 0; i < COUNT(parts); ++i) CHECK(inside(parts[i], &l.panel), "part %d inside the panel at %gx%g", i, w, h);
            CHECK(l.grid.x + l.grid.w <= l.side.x, "grid and details side by side");
            CHECK(l.grid.y + l.grid.h <= l.party.y && l.party.x + l.party.w <= l.side.x, "the party under the grid");
            CHECK(l.offers.y > l.side.y && l.offers.y + l.offers.h <= l.hand.y, "the offers over the hand");
            CHECK(l.columns >= 1 && l.rows >= 1 && l.cell_w * (float)l.columns <= l.grid.w + 0.01f &&
                      l.cell_h * (float)l.rows <= l.grid.h + 0.01f,
                  "cells fill the grid (%d x %d)", l.columns, l.rows);
            CHECK(l.cell_w == l.cell_h && l.cell_w >= l.text_px * INV_CELL_LINES - 0.01f, "square cells of a picture's size");
            CHECK(l.text_px >= 7.0f && l.title_px <= l.text_px * 1.5f + 0.01f, "legible text (%g px)", l.text_px);
            CHECK(l.primary.y + l.primary.h <= l.store_end.y && l.store_end.y + l.store_end.h <= l.drop.y && l.hand.y + l.hand.h <= l.primary.y,
                  "buttons stacked under the hand");
        }
    {
        inv_layout_t small, big;
        inv_layout(0, 0, 800, 600, 1.0f, &small);
        inv_layout(0, 0, 800, 600, 2.25f, &big);
        CHECK(big.text_px > small.text_px && big.columns * big.rows < small.columns * small.rows, "a larger scale, larger text and fewer cells");
        inv_layout(0, 0, 1440, 1080, 1.0f, &small);
        CHECK(small.columns * small.rows >= 40, "many items at once at 100%% (%d)", small.columns * small.rows);
    }
    {
        inv_layout_t l;
        CHECK(!inv_layout(0, 0, 100, 80, 1.0f, &l), "no room, no panel");
    }
}

static void test_footer_room(void) {
    inv_layout_t l;
    inv_layout(0, 0, 640, 480, 2.25f, &l);
    CHECK(l.footer.h >= l.text_px * INV_FOOTER_LINE * INV_FOOTER_LINES - 0.01f, "the footer holds both lines of prompts");
}

static void open_ui(inv_ui_t* u, int columns, int rows) {
    memset(u, 0, sizeof *u);
    inv_ui_open(u);
    u->columns = columns;
    u->rows = rows;
}

static void test_ui_keys(void) {
    inv_ui_t u;
    inv_command_t c;
    int order[10];
    for (int i = 0; i < 10; ++i) order[i] = 9 - i;
    open_ui(&u, 4, 2);
    CHECK(u.open && !u.hidden && u.cursor == 0 && u.press == -1, "opens at the first cell");
    CHECK(inv_ui_key(&u, 10, order, 0x27, 1, 0, &c) == INV_UI_CHANGED && u.cursor == 1, "Right");
    CHECK(inv_ui_key(&u, 10, order, 0x28, 1, 0, &c) == INV_UI_CHANGED && u.cursor == 5, "Down: a row");
    CHECK(inv_ui_key(&u, 10, order, 0x28, 1, 0, &c) == INV_UI_CHANGED && u.cursor == 9 && u.top == 1, "Down: clamped, scrolled");
    CHECK(inv_ui_key(&u, 10, order, 0x28, 1, 0, &c) == INV_UI_NOTHING, "nowhere further");
    CHECK(inv_ui_key(&u, 10, order, 0x24, 1, 0, &c) == INV_UI_CHANGED && u.cursor == 0 && u.top == 0, "Home");
    CHECK(inv_ui_key(&u, 10, order, 0x23, 1, 0, &c) == INV_UI_CHANGED && u.cursor == 9, "End");
    CHECK(inv_ui_key(&u, 10, order, 0x0D, 1, 0, &c) == INV_UI_COMMAND && c.cmd == INV_CMD_PRIMARY && c.entry == 0, "Enter: the selected entry");
    CHECK(inv_ui_key(&u, 10, order, 0x0D, 1, 1, &c) == INV_UI_NOTHING, "auto-repeat never acts");
    CHECK(inv_ui_key(&u, 10, order, 0x0D, 0, 0, &c) == INV_UI_NOTHING, "a key-up never acts");
    CHECK(inv_ui_key(&u, 10, order, 'E', 1, 0, &c) == INV_UI_COMMAND && c.cmd == INV_CMD_STORE_END, "E: the end");
    CHECK(inv_ui_key(&u, 10, order, 'D', 1, 0, &c) == INV_UI_COMMAND && c.cmd == INV_CMD_DROP && c.entry == 0, "D: drop");
    CHECK(inv_ui_key(&u, 10, order, 0x2E, 1, 0, &c) == INV_UI_COMMAND && c.cmd == INV_CMD_DROP, "Delete: drop");
    CHECK(inv_ui_key(&u, 10, order, 0x09, 1, 0, &c) == INV_UI_CHANGED && u.category == INV_CAT_WEAPONS && u.cursor == 0, "Tab: next category");
    CHECK(inv_ui_key(&u, 10, order, 0x21, 1, 0, &c) == INV_UI_CHANGED && u.category == INV_CAT_ALL, "PgUp: back");
    CHECK(inv_ui_key(&u, 10, order, 0x21, 1, 0, &c) == INV_UI_CHANGED && u.category == INV_CAT_MISC, "categories wrap");
    CHECK(inv_ui_key(&u, 10, order, 'S', 1, 0, &c) == INV_UI_CHANGED && u.sort == INV_SORT_NAME, "S: next order");
    CHECK(inv_ui_key(&u, 10, order, 'F', 1, 0, &c) == INV_UI_CHANGED && u.searching, "F: search");
    inv_ui_key(&u, 10, order, 'S', 1, 0, &c);
    inv_ui_key(&u, 10, order, 'W', 1, 0, &c);
    inv_ui_key(&u, 10, order, '1', 1, 0, &c);
    CHECK(!strcmp(u.search, "sw1") && u.sort == INV_SORT_NAME, "typed letters search, they do not sort (%s)", u.search);
    inv_ui_key(&u, 10, order, 0x08, 1, 0, &c);
    CHECK(!strcmp(u.search, "sw"), "Backspace erases a letter");
    CHECK(inv_ui_key(&u, 10, order, 0x0D, 1, 0, &c) == INV_UI_CHANGED && !u.searching && c.cmd == INV_CMD_NONE, "Enter ends the search");
    {
        inv_filter_t f;
        inv_ui_filter(&u, &f);
        CHECK(!strcmp(f.search, "sw") && f.category == u.category && f.sort == u.sort, "the filter follows the panel");
    }
    CHECK(inv_ui_key(&u, 10, order, 0x08, 1, 0, &c) == INV_UI_CHANGED && !u.search[0], "Backspace clears the search");
    CHECK(inv_ui_key(&u, 10, order, 'C', 1, 0, &c) == INV_UI_HIDE, "C: the classic screen");
    CHECK(inv_ui_key(&u, 10, order, 0x1B, 1, 0, &c) == INV_UI_COMMAND && c.cmd == INV_CMD_CLOSE, "Esc: close");
    CHECK(inv_ui_key(&u, 0, order, 0x0D, 1, 0, &c) == INV_UI_COMMAND && c.entry == -1, "Enter on an empty grid names no entry");
    inv_ui_close(&u);
    CHECK(inv_ui_key(&u, 10, order, 0x27, 1, 0, &c) == INV_UI_NOTHING, "closed: keys are not its");
}

static void test_ui_pad(void) {
    inv_ui_t u;
    inv_command_t c;
    int order[6] = { 0, 1, 2, 3, 4, 5 };
    open_ui(&u, 3, 2);
    CHECK(inv_ui_pad(&u, 6, order, SK_PAD_BIT_RIGHT, &c) == INV_UI_CHANGED && u.cursor == 1, "d-pad right");
    CHECK(inv_ui_pad(&u, 6, order, SK_PAD_BIT_DOWN, &c) == INV_UI_CHANGED && u.cursor == 4, "d-pad down");
    inv_ui_actions(&u, 2, 1);
    CHECK(inv_ui_pad(&u, 6, order, SK_PAD_BIT_A, &c) == INV_UI_CHANGED && c.cmd == INV_CMD_NONE && u.focus == INV_FOCUS_ACTIONS &&
              u.offer == 0 && u.cursor == 4,
          "A: the item's actions, nothing taken");
    CHECK(inv_ui_pad(&u, 6, order, SK_PAD_BIT_UP, &c) == INV_UI_NOTHING && u.offer == 0, "no action above the first");
    CHECK(inv_ui_pad(&u, 6, order, SK_PAD_BIT_DOWN, &c) == INV_UI_CHANGED && u.offer == 1 && u.cursor == 4, "down: the next action");
    CHECK(inv_ui_pad(&u, 6, order, SK_PAD_BIT_A, &c) == INV_UI_COMMAND && c.cmd == INV_CMD_OFFER && c.entry == 1 &&
              u.focus == INV_FOCUS_GRID && u.offer == -1,
          "A: runs it, back to the grid");
    inv_ui_pad(&u, 6, order, SK_PAD_BIT_A, &c);
    inv_ui_pad(&u, 6, order, SK_PAD_BIT_DOWN, &c);
    inv_ui_pad(&u, 6, order, SK_PAD_BIT_DOWN, &c);
    CHECK(inv_ui_pad(&u, 6, order, SK_PAD_BIT_A, &c) == INV_UI_COMMAND && c.cmd == INV_CMD_PRIMARY && c.entry == 4, "after the offers: take");
    inv_ui_pad(&u, 6, order, SK_PAD_BIT_A, &c);
    for (int i = 0; i < 5; ++i) inv_ui_pad(&u, 6, order, SK_PAD_BIT_DOWN, &c);
    CHECK(u.offer == 3 && inv_ui_pad(&u, 6, order, SK_PAD_BIT_A, &c) == INV_UI_COMMAND && c.cmd == INV_CMD_DROP && c.entry == 4, "last: drop");
    inv_ui_pad(&u, 6, order, SK_PAD_BIT_A, &c);
    CHECK(inv_ui_pad(&u, 6, order, SK_PAD_BIT_B, &c) == INV_UI_CHANGED && c.cmd == INV_CMD_NONE && u.focus == INV_FOCUS_GRID && u.cursor == 4,
          "B: back to the item, the panel stays");
    inv_ui_pad(&u, 6, order, SK_PAD_BIT_A, &c);
    CHECK((inv_ui_pad(&u, 6, order, SK_PAD_BIT_RB, &c) & INV_UI_CHANGED) && u.focus == INV_FOCUS_GRID, "another category leaves the actions");
    inv_ui_pad(&u, 6, order, SK_PAD_BIT_LB, &c);
    inv_ui_pad(&u, 6, order, SK_PAD_BIT_A, &c);
    inv_ui_key(&u, 6, order, 0x27, 1, 0, &c);
    CHECK(u.focus == INV_FOCUS_GRID && u.offer == -1, "the keyboard leaves the actions");
    inv_ui_actions(&u, 0, 0);
    u.holding = 1;
    inv_ui_actions(&u, 0, 0);
    CHECK(u.actions == 2 && inv_ui_pad(&u, 0, order, SK_PAD_BIT_A, &c) == INV_UI_CHANGED && u.focus == INV_FOCUS_ACTIONS,
          "holding over an empty grid: put and drop");
    inv_ui_pad(&u, 0, order, SK_PAD_BIT_B, &c);
    u.holding = 0;
    CHECK((inv_ui_pad(&u, 6, order, SK_PAD_BIT_B, &c) & INV_UI_COMMAND) && c.cmd == INV_CMD_CLOSE, "B: close");
    CHECK(inv_ui_pad(&u, 6, order, SK_PAD_BIT_RB, &c) == INV_UI_CHANGED && u.category == INV_CAT_WEAPONS, "RB: next category");
    CHECK(inv_ui_pad(&u, 6, order, SK_PAD_BIT_LB, &c) == INV_UI_CHANGED && u.category == INV_CAT_ALL, "LB: previous");
    CHECK(inv_ui_pad(&u, 6, order, SK_PAD_BIT_Y, &c) == INV_UI_CHANGED && u.sort == INV_SORT_NAME, "Y: order");
    CHECK(inv_ui_pad(&u, 6, order, SK_PAD_BIT_BACK, &c) == INV_UI_NOTHING && u.open, "View: no classic-screen shortcut on the pad");
    CHECK(inv_ui_pad(&u, 6, order, 0, &c) == INV_UI_NOTHING, "nothing pressed");
}

static void test_ui_pad_party(void) {
    inv_snapshot_t s;
    inv_ui_t u;
    inv_command_t c;
    static const int order[] = { 0, 1, 2 };
    doll_party();
    inv_read(&k_memory, &s);
    open_ui(&u, 3, 2);
    inv_ui_sync(&u, &s);
    CHECK(inv_ui_pad(&u, 3, order, SK_PAD_BIT_DOWN, &c) == INV_UI_CHANGED && u.focus == INV_FOCUS_PARTY && u.party_cursor == INV_SLOT_HAND0,
          "down past the last row: the equipment");
    CHECK(inv_ui_pad(&u, 3, order, SK_PAD_BIT_DOWN, &c) == INV_UI_CHANGED && u.party_cursor == INV_SLOT_WORN0, "down: the head");
    inv_ui_pad(&u, 3, order, SK_PAD_BIT_RIGHT, &c);
    CHECK(u.party_cursor == INV_SLOT_WORN0 + 1, "right: the neck");
    inv_ui_pad(&u, 3, order, SK_PAD_BIT_RIGHT, &c);
    CHECK(u.party_cursor == INV_SLOTS + INV_SLOT_WORN0, "right again: the next character's head");
    CHECK(inv_ui_pad(&u, 3, order, SK_PAD_BIT_RIGHT | SK_PAD_BIT_DOWN, &c) && u.party_cursor == INV_SLOTS + INV_SLOTS - 1, "to the corner");
    CHECK(inv_ui_pad(&u, 3, order, SK_PAD_BIT_RIGHT, &c) == INV_UI_NOTHING && inv_ui_pad(&u, 3, order, SK_PAD_BIT_DOWN, &c) == INV_UI_NOTHING,
          "absent characters are not reached");
    CHECK(inv_ui_pad(&u, 3, order, SK_PAD_BIT_A, &c) == INV_UI_CHANGED && u.member == 1 && u.slot == -1 && u.focus == INV_FOCUS_PARTY &&
              c.cmd == INV_CMD_NONE,
          "A on an empty slot picks the character");
    u.party_cursor = INV_SLOT_HAND0;
    CHECK(inv_ui_pad(&u, 3, order, SK_PAD_BIT_A, &c) == INV_UI_CHANGED && u.member == 0 && u.slot == INV_SLOT_HAND0 &&
              u.focus == INV_FOCUS_ACTIONS,
          "A on the weapon: its actions");
    {
        inv_offer_t o[INV_OFFERS_MAX];
        inv_ui_actions(&u, inv_offers(&s, 0, u.member, u.slot, o), 0);
        CHECK(u.actions == 2 && inv_ui_pad(&u, 3, order, SK_PAD_BIT_A, &c) == INV_UI_COMMAND && c.cmd == INV_CMD_OFFER && c.entry == 0 &&
                  o[0].kind == INV_OP_UNEQUIP && u.focus == INV_FOCUS_PARTY && u.slot == INV_SLOT_HAND0,
              "A: back to the backpack, the slot still selected");
    }
    u.holding = 1;
    CHECK(inv_ui_pad(&u, 3, order, SK_PAD_BIT_A, &c) == INV_UI_COMMAND && c.cmd == INV_CMD_EQUIP_HELD && c.target == INV_SLOT_HAND0,
          "holding, A puts the item in the slot");
    u.holding = 0;
    CHECK(inv_ui_pad(&u, 3, order, SK_PAD_BIT_B, &c) == INV_UI_CHANGED && u.focus == INV_FOCUS_GRID && u.slot == -1 && c.cmd == INV_CMD_NONE,
          "B: the grid");
    CHECK(inv_ui_pad(&u, 3, order, SK_PAD_BIT_X, &c) == INV_UI_CHANGED && u.focus == INV_FOCUS_PARTY, "X: straight to the equipment");
    CHECK(inv_ui_pad(&u, 3, order, SK_PAD_BIT_UP, &c) == INV_UI_CHANGED && u.focus == INV_FOCUS_GRID, "up from the hands: the grid");
}

static void add_hit(inv_hits_t* h, int kind, int value, float x0, float y0, float x1, float y1) {
    inv_hit_t* t = &h->hit[h->count++];
    t->kind = kind;
    t->value = value;
    t->x0 = x0, t->y0 = y0, t->x1 = x1, t->y1 = y1;
}

static void test_ui_pointer(void) {
    inv_ui_t u;
    inv_command_t c;
    inv_hits_t h;
    int order[4] = { 3, 2, 1, 0 };
    memset(&h, 0, sizeof h);
    for (int i = 0; i < 4; ++i) add_hit(&h, INV_HIT_CELL, i, 100.0f * (float)i, 0, 100.0f * (float)(i + 1), 50);
    add_hit(&h, INV_HIT_DROP, 0, 500, 0, 600, 50);
    add_hit(&h, INV_HIT_STORE_END, 0, 500, 60, 600, 110);
    add_hit(&h, INV_HIT_HAND, 0, 500, 120, 600, 170);
    add_hit(&h, INV_HIT_TAB, INV_CAT_KEYS, 0, 200, 50, 230);
    add_hit(&h, INV_HIT_SORT, 0, 60, 200, 110, 230);
    add_hit(&h, INV_HIT_CLOSE, 0, 700, 0, 720, 20);
    add_hit(&h, INV_HIT_CLASSIC, 0, 120, 200, 170, 230);
    add_hit(&h, INV_HIT_SEARCH, 0, 180, 200, 230, 230);
    open_ui(&u, 4, 1);
    CHECK(inv_ui_pointer(&u, &h, 4, order, INV_POINTER_PRESS, 150, 25, &c) == INV_UI_CHANGED && u.cursor == 1, "a click selects");
    CHECK(inv_ui_pointer(&u, &h, 4, order, INV_POINTER_RELEASE, 150, 25, &c) == INV_UI_NOTHING, "a first click only selects");
    inv_ui_pointer(&u, &h, 4, order, INV_POINTER_PRESS, 152, 25, &c);
    CHECK(inv_ui_pointer(&u, &h, 4, order, INV_POINTER_RELEASE, 152, 25, &c) == INV_UI_NOTHING && c.cmd == INV_CMD_NONE && u.cursor == 1,
          "a second click still only selects");
    add_hit(&h, INV_HIT_SLOT, INV_SLOTS + INV_SLOT_HAND1, 500, 180, 600, 230);
    inv_ui_pointer(&u, &h, 4, order, INV_POINTER_PRESS, 150, 25, &c);
    inv_ui_pointer(&u, &h, 4, order, INV_POINTER_MOVE, 550, 200, &c);
    CHECK(inv_ui_pointer(&u, &h, 4, order, INV_POINTER_RELEASE, 550, 200, &c) == INV_UI_COMMAND && c.cmd == INV_CMD_EQUIP_TO &&
              c.entry == 2 && c.target == INV_SLOTS + INV_SLOT_HAND1,
          "dragged onto a slot: equipped there");
    inv_ui_pointer(&u, &h, 4, order, INV_POINTER_PRESS, 50, 25, &c);
    inv_ui_pointer(&u, &h, 4, order, INV_POINTER_MOVE, 52, 26, &c);
    CHECK(!u.drag, "a small move is still a click");
    inv_ui_pointer(&u, &h, 4, order, INV_POINTER_MOVE, 250, 25, &c);
    CHECK(u.drag && u.hover == 2, "a longer move drags");
    CHECK(inv_ui_pointer(&u, &h, 4, order, INV_POINTER_RELEASE, 250, 25, &c) == INV_UI_COMMAND && c.cmd == INV_CMD_MOVE &&
              c.entry == 3 && c.target == 1,
          "dropped on another cell: a move before it");
    inv_ui_pointer(&u, &h, 4, order, INV_POINTER_PRESS, 50, 25, &c);
    inv_ui_pointer(&u, &h, 4, order, INV_POINTER_MOVE, 550, 25, &c);
    CHECK(inv_ui_pointer(&u, &h, 4, order, INV_POINTER_RELEASE, 550, 25, &c) == INV_UI_COMMAND && c.cmd == INV_CMD_DROP && c.entry == 3,
          "dragged onto Drop");
    inv_ui_pointer(&u, &h, 4, order, INV_POINTER_PRESS, 50, 25, &c);
    inv_ui_pointer(&u, &h, 4, order, INV_POINTER_MOVE, 550, 80, &c);
    CHECK(inv_ui_pointer(&u, &h, 4, order, INV_POINTER_RELEASE, 550, 80, &c) == INV_UI_COMMAND && c.cmd == INV_CMD_MOVE && c.target == -1,
          "dragged onto Put at the end");
    inv_ui_pointer(&u, &h, 4, order, INV_POINTER_PRESS, 50, 25, &c);
    inv_ui_pointer(&u, &h, 4, order, INV_POINTER_MOVE, 550, 140, &c);
    CHECK(inv_ui_pointer(&u, &h, 4, order, INV_POINTER_RELEASE, 550, 140, &c) == INV_UI_COMMAND && c.cmd == INV_CMD_PRIMARY,
          "dragged onto the hand: taken");
    inv_ui_pointer(&u, &h, 4, order, INV_POINTER_PRESS, 50, 25, &c);
    inv_ui_pointer(&u, &h, 4, order, INV_POINTER_MOVE, 50, 25 + 300, &c);
    CHECK(inv_ui_pointer(&u, &h, 4, order, INV_POINTER_RELEASE, 50, 325, &c) == INV_UI_CHANGED, "dragged nowhere: nothing");
    CHECK(inv_ui_pointer(&u, &h, 4, order, INV_POINTER_RELEASE, 50, 25, &c) == INV_UI_NOTHING, "a release without a press");
    CHECK(inv_ui_pointer(&u, &h, 4, order, INV_POINTER_PRESS, 20, 210, &c) == INV_UI_CHANGED && u.category == INV_CAT_KEYS, "a tab");
    CHECK(inv_ui_pointer(&u, &h, 4, order, INV_POINTER_PRESS, 80, 210, &c) == INV_UI_CHANGED && u.sort == INV_SORT_NAME, "the order");
    CHECK(inv_ui_pointer(&u, &h, 4, order, INV_POINTER_PRESS, 200, 210, &c) == INV_UI_CHANGED && u.searching, "the search box");
    CHECK(inv_ui_pointer(&u, &h, 4, order, INV_POINTER_PRESS, 150, 210, &c) == INV_UI_HIDE && !u.searching, "the classic screen");
    CHECK(inv_ui_pointer(&u, &h, 4, order, INV_POINTER_PRESS, 710, 10, &c) == INV_UI_COMMAND && c.cmd == INV_CMD_CLOSE, "close");
    CHECK(inv_ui_pointer(&u, &h, 4, order, INV_POINTER_PRESS, 900, 900, &c) == INV_UI_NOTHING, "outside the panel");
    u.cursor = 0;
    u.columns = 2;
    CHECK(inv_ui_pointer(&u, &h, 4, order, INV_POINTER_WHEEL_DOWN, 10, 10, &c) == INV_UI_CHANGED && u.cursor == 2, "the wheel: a row");
}

/* ---- Item Highlight */

static void link_cell(int x, int y, const int* items, int n) {
    const uint32_t cell = GRID_VA + (uint32_t)(y * MAP_W + x) * INV_CELL_BYTES + INV_CELL_ITEMS;
    put16(cell, n ? items[0] : -1);
    for (int i = 0; i < n; ++i) {
        put16(item_va(items[i]) + INV_ITEM_NEXT, i + 1 < n ? items[i + 1] : -1);
        put16(item_va(items[i]) + INV_ITEM_CELL_X, x);
        put16(item_va(items[i]) + INV_ITEM_CELL_Y, y);
    }
}

static void drawn(int item, int top, int bottom, int left, int right) {
    put16(item_va(item) + 0x23, left);
    put16(item_va(item) + 0x25, right);
    put16(item_va(item) + 0x27, top);
    put16(item_va(item) + 0x29, bottom);
}

static void floor_scene(void) {
    static const int on_cell[] = { 40, 41 };
    static const int list[] = { 40, 41, 42, 43, 40 };
    reset_guest();
    put32(INV_GRID_POINTER_VA, GRID_VA);
    put16(INV_MAP_WIDTH_VA, MAP_W);
    put16(INV_MAP_HEIGHT_VA, MAP_H);
    for (int y = 0; y < MAP_H; ++y)
        for (int x = 0; x < MAP_W; ++x) put16(GRID_VA + (uint32_t)(y * MAP_W + x) * INV_CELL_BYTES + INV_CELL_ITEMS, -1);
    set_item(40, SWORD, 1);
    set_item(41, POTION, 1);
    set_item(42, KEY, 1);
    set_item(43, HELM, 1);
    link_cell(3, 4, on_cell, COUNT(on_cell));
    put16(item_va(42) + INV_ITEM_CELL_X, 5);
    put16(item_va(42) + INV_ITEM_CELL_Y, 5);
    link_cell(6, 6, (const int[]){ 43 }, 1);
    drawn(40, 100, 120, 50, 90);
    drawn(41, 110, 130, 200, 230);
    drawn(42, 90, 100, 10, 20);
    drawn(43, 205, 230, 10, 20);
    put16(INV_DRAWN_COUNT_VA, COUNT(list));
    for (int i = 0; i < COUNT(list); ++i) put16(INV_DRAWN_LIST_VA + 2u * (uint32_t)i, list[i]);
}

static void test_highlight(void) {
    ih_view_t v;
    floor_scene();
    CHECK(ih_read(&k_memory, -1, -1, &v), "the drawn list reads");
    CHECK(v.count == 2 && v.item[0].item == 40 && v.item[1].item == 41, "only what lies on its cell, once (%d)", v.count);
    CHECK(v.item[0].x0 == 50 && v.item[0].y0 == 100 && v.item[0].x1 == 90 && v.item[0].y1 == 120 && !strcmp(v.item[0].code, "SWD1"),
          "its rectangle and code");
    CHECK(v.item[0].sx0 == 55 && v.item[0].sy0 == 105 && v.item[0].sx1 == 85 && v.item[0].sy1 == 115,
          "the sprite's rectangle is the hit rectangle without the game's margin");
    CHECK(v.hovered == -1, "no cursor, nothing named");
    CHECK(ih_read(&k_memory, 60, 110, &v) && v.hovered == 0, "the cursor over the sword");
    CHECK(ih_read(&k_memory, 195, 120, &v) && v.hovered == -1, "left of the potion, nothing");
    drawn(41, 194, 214, 200, 230);
    CHECK(ih_read(&k_memory, 210, 190, &v) && v.hovered == 1, "the game's own hit test starts no rectangle below row 189");
    drawn(41, 110, 130, 200, 230);
    CHECK(ih_read(&k_memory, 150, 110, &v) && v.hovered == -1, "between the two, nothing");
    link_cell(3, 4, (const int[]){ 41 }, 1);
    CHECK(ih_read(&k_memory, 60, 110, &v) && v.count == 1 && v.item[0].item == 41 && v.hovered == -1, "picked up: gone at once");
    put16(INV_DRAWN_COUNT_VA, 0);
    CHECK(ih_read(&k_memory, -1, -1, &v) && v.count == 0, "nothing drawn, nothing outlined (behind a wall or another area)");
    floor_scene();
    drawn(40, -5, 30, -5, 12);
    CHECK(ih_read(&k_memory, -1, -1, &v) && v.count == 2 && v.item[0].sx0 == 0 && v.item[0].sy0 == 0 && v.item[0].sx1 == 7,
          "the margin may leave the picture at its corner: still read");
    drawn(40, -40, 30, 300, 340);
    CHECK(ih_read(&k_memory, -1, -1, &v) && v.count == 2 && v.item[0].sx0 == 305 && v.item[0].sx1 == 319 && v.item[0].sy0 == 0 && v.item[0].sy1 == 25,
          "a sprite cut by the picture's edges keeps the part inside");
    floor_scene();
    put16(INV_DRAWN_COUNT_VA, IH_DRAWN_MAX + 1);
    CHECK(!ih_read(&k_memory, -1, -1, &v) && v.count == 0, "a count past the renderer's is not trusted");
    floor_scene();
    put32(INV_GRID_POINTER_VA, 0);
    CHECK(!ih_read(&k_memory, -1, -1, &v), "no floor loaded");
    floor_scene();
    put16(INV_MAP_WIDTH_VA, 0);
    CHECK(!ih_read(&k_memory, -1, -1, &v), "no map size");
    CHECK(!ih_read(NULL, -1, -1, &v) && v.hovered == -1, "no memory");
}

/* ---- the F10 rows and the classic toggle */

static void test_settings_rows(void) {
    sm_state_t s;
    sm_values_t v;
    sm_row_t rows[SM_ROWS_MAX];
    memset(&s, 0, sizeof s);
    memset(&v, 0, sizeof v);
    v.modern_inventory = 1;
    sm_open(&s);
    int count = sm_rows(&s, &v, rows, SM_ROWS_MAX), fm = -1, modern = -1, highlight = -1, compass = -1;
    for (int i = 0; i < count; ++i) {
        if (rows[i].item == SM_ORIGINAL_FM) fm = i;
        if (rows[i].item == SM_MODERN_INVENTORY) modern = i;
        if (rows[i].item == SM_ITEM_HIGHLIGHT) highlight = i;
        if (rows[i].item == SM_COMPASS) compass = i;
    }
    CHECK(count <= SM_ROWS_MAX && modern == fm + 1 && highlight == modern + 1 && compass == highlight + 1,
          "Gameplay: Modern Inventory and Item Highlight after Original FM");
    CHECK(!strcmp(rows[modern].text, "Modern Inventory") && !strcmp(rows[modern].value, "On") && rows[modern].lit, "Modern Inventory: On");
    CHECK(!strcmp(rows[highlight].text, "Item Highlight") && !strcmp(rows[highlight].value, "Off") && !rows[highlight].lit,
          "Item Highlight: Off");
    CHECK(sm_click(&s, &v, SM_MODERN_INVENTORY) == SM_CHANGED && v.modern_inventory == 0 && v.item_highlight == 0, "a click turns it off");
    CHECK(sm_click(&s, &v, SM_ITEM_HIGHLIGHT) == SM_CHANGED && v.item_highlight == 1 && v.modern_inventory == 0, "and the other on");
    s.cursor = SM_ITEM_HIGHLIGHT;
    CHECK(sm_key(&s, &v, 0x25, 1, 0) == SM_CHANGED && v.item_highlight == 0, "Left steps it");
    CHECK(sm_key(&s, &v, 0x26, 1, 0) == SM_NOTHING && s.cursor == SM_MODERN_INVENTORY, "Up reaches Modern Inventory");
    {
        inv_ui_t u;
        memset(&u, 0, sizeof u);
        u.category = 99;
        u.sort = -3;
        inv_ui_open(&u);
        CHECK(u.open && u.category == INV_CAT_ALL && u.sort == INV_SORT_CATEGORY, "opening repairs a stray category or order");
        u.category = INV_CAT_KEYS;
        inv_ui_close(&u);
        inv_ui_open(&u);
        CHECK(u.category == INV_CAT_KEYS && !u.search[0], "the category is kept between openings, the search is not");
    }
}

/* ---- item pictures */

static void test_picture_frame(void) {
    inv_snapshot_t s;
    standard_backpack();
    put16(TYPES_VA + (uint32_t)SWORD * INV_TYPE_BYTES + INV_TYPE_PICTURE, 1);
    CHECK(inv_read(&k_memory, &s) && s.entry[0].thing.picture == 1, "the frame the game draws a type with (OBJTYPE +0x0F)");
    CHECK(s.hand.picture == -1 && s.member[0].slot[1].picture == -1, "nothing held or worn, no picture");
    CHECK(s.member[0].slot[0].picture >= 0, "an equipped item keeps its picture");
}

/* A 3x2 picture: one transparent pixel, then five of colour 7. */
static const uint8_t k_runs[] = { 0x81, 0x05, 0x07, 0x07, 0x07, 0x07, 0x07 };
/* The same runs packed: three literals, then a match of 4 bytes one back. */
static const uint8_t k_packed[] = { 0x08, 0x81, 0x05, 0x07, 0x11, 0x00 };

static size_t poj_frame(uint8_t* at, int raw, const uint8_t* data, size_t n, uint32_t unpacked) {
    const uint16_t head[6] = { 1, 3, 2, 0, 0, 0x140 };
    const uint32_t sizes[2] = { raw ? (uint32_t)n | 0x80000000u : unpacked, raw ? 0u : (uint32_t)n };
    memcpy(at, head, sizeof head);
    memcpy(at + 12, sizes, sizeof sizes);
    memcpy(at + 20, data, n);
    return 20 + n;
}

static size_t make_poj(uint8_t* file) {
    const uint16_t head = 0x8002;
    memcpy(file, &head, 2);
    size_t at = 2 + 6 * 2;
    for (int f = 0; f < 2; ++f) {
        const uint32_t offset = (uint32_t)at;
        const size_t n = f == 0 ? poj_frame(file + at, 1, k_runs, sizeof k_runs, 0)
                                : poj_frame(file + at, 0, k_packed, sizeof k_packed, sizeof k_runs);
        const uint16_t size = (uint16_t)n;
        memcpy(file + 2 + 6 * f, &offset, 4);
        memcpy(file + 2 + 6 * f + 4, &size, 2);
        at += n;
    }
    return at;
}

static void test_picture_decode(void) {
    uint8_t out[16], file[128];
    uint16_t texels[16];
    int w = 0, h = 0;
    CHECK(sk_lz_unpack(k_packed, sizeof k_packed, out, sizeof out) == (long)sizeof k_runs && !memcmp(out, k_runs, sizeof k_runs),
          "the game's LZSS: literals and an overlapping match");
    CHECK(sk_lz_unpack(k_packed, sizeof k_packed, out, 5) == -1, "never past the room it has");
    static const uint8_t far_back[] = { 0x01, 0x21, 0x00 };
    CHECK(sk_lz_unpack(far_back, sizeof far_back, out, sizeof out) == -1, "a match before the start is refused");
    CHECK(sk_lz_unpack(k_packed, 5, out, sizeof out) == -1, "a match cut short is refused");
    const size_t size = make_poj(file);
    for (int frame = 0; frame < 2; ++frame) {
        memset(texels, 0xFF, sizeof texels);
        CHECK(sk_poj_picture(file, size, frame, &w, &h, texels, 16) && w == 3 && h == 2, "frame %d: 3x2", frame);
        CHECK(!(texels[0] & SK_TEXEL_OPAQUE) && texels[1] == (SK_TEXEL_OPAQUE | 7) && texels[5] == (SK_TEXEL_OPAQUE | 7),
              "frame %d: transparency and colour kept", frame);
    }
    CHECK(!sk_poj_picture(file, size, 2, &w, &h, texels, 16), "a frame the file does not have");
    CHECK(!sk_poj_picture(file, size, 1, &w, &h, texels, 5), "no room for the picture");
    CHECK(!sk_poj_picture(file, size - 3, 1, &w, &h, texels, 16), "a file cut short");
    file[1] = 0x00;
    CHECK(!sk_poj_picture(file, size, 0, &w, &h, texels, 16), "not a POJ");
}

/* ---- Item Highlight's outline */

static gs_texture* square_texture(int side, int lo, int hi) {
    gs_texture* t = (gs_texture*)calloc(1, sizeof *t + sizeof(uint16_t) * (size_t)(side * side));
    t->w = t->h = side;
    for (int y = lo; y < hi; ++y)
        for (int x = lo; x < hi; ++x) t->texels[y * side + x] = SK_TEXEL_OPAQUE | 9;
    return t;
}

static void put_cmd(gs_frame* f, gs_texture* t, int x, int y, int side) {
    gs_cmd* c = &f->cmds[f->count++];
    memset(c, 0, sizeof *c);
    c->texture = t;
    c->x = x, c->y = y, c->dw = c->dh = side;
    c->win_w = c->win_h = side;
    c->clip_l = x, c->clip_t = y, c->clip_r = x + side, c->clip_b = y + side;
}

static int segment_length(const io_outline_t* o) {
    int total = 0;
    for (int i = 0; i < o->count; ++i) total += (o->seg[i].x1 - o->seg[i].x0) + (o->seg[i].y1 - o->seg[i].y0);
    return total;
}

static int outline_touches(const io_outline_t* o, int x, int y) {
    for (int i = 0; i < o->count; ++i)
        if (o->seg[i].x0 <= x && x <= o->seg[i].x1 && o->seg[i].y0 <= y && y <= o->seg[i].y1) return 1;
    return 0;
}

/* An item as ih_read gives it: the game's hit rectangle is the sprite's widened by IH_HIT_PAD. */
static void place_sprite(ih_item_t* it, int x0, int y0, int x1, int y1) {
    it->sx0 = x0, it->sy0 = y0, it->sx1 = x1, it->sy1 = y1;
    it->x0 = x0 - IH_HIT_PAD, it->y0 = y0 - IH_HIT_PAD, it->x1 = x1 + IH_HIT_PAD, it->y1 = y1 + IH_HIT_PAD;
}

static void test_outline(void) {
    static gs_frame frame;
    static io_scene_t scene;
    static io_outline_t out;
    gs_texture* item = square_texture(4, 1, 3);
    gs_texture* pillar = square_texture(1, 0, 1);
    ih_view_t v;
    memset(&v, 0, sizeof v);
    memset(&frame, 0, sizeof frame);
    v.count = 1;
    v.hovered = -1;
    place_sprite(&v.item[0], 10, 20, 13, 23);
    put_cmd(&frame, item, 10, 20, 4);
    io_scene_from(&frame, &scene);
    io_outline(&scene, &v, &out);
    CHECK(out.matched == 1 && out.count == 4 && segment_length(&out) == 8, "a 2x2 silhouette: four sides (%d)", out.count);
    CHECK(outline_touches(&out, 11, 21) && outline_touches(&out, 13, 23) && !outline_touches(&out, 10, 20),
          "around the opaque pixels, not the sprite's rectangle");
    put_cmd(&frame, pillar, 12, 22, 1);
    io_scene_from(&frame, &scene);
    io_outline(&scene, &v, &out);
    CHECK(out.matched == 1 && segment_length(&out) == 8 && out.count == 6, "a sprite drawn over a corner cuts it (%d)", out.count);
    CHECK(scene.owner[22 * GS_W + 12] == 1 && scene.owner[21 * GS_W + 11] == 0, "each pixel belongs to the sprite that shows");
    frame.count = 1;
    frame.foreign[21 * GS_W + 11] = SK_TEXEL_OPAQUE | 3;
    io_scene_from(&frame, &scene);
    CHECK(scene.owner[21 * GS_W + 11] == -1, "a pixel something else drew over is no sprite's");
    frame.foreign[21 * GS_W + 11] = 0;
    place_sprite(&v.item[0], 200, 20, 210, 23);
    io_scene_from(&frame, &scene);
    io_outline(&scene, &v, &out);
    CHECK(out.unmatched == 1 && out.matched == 0 && out.count == 0, "no sprite recorded there: no outline, never a rectangle");
    place_sprite(&v.item[0], 10, 20, 13, 23);
    frame.cmds[0].clip_r = 12;
    io_scene_from(&frame, &scene);
    io_outline(&scene, &v, &out);
    CHECK(out.matched == 1 && segment_length(&out) == 6 && !outline_touches(&out, 13, 22), "a sprite half behind a wall: only what shows");
    frame.cmds[0].clip_r = 14;
    frame.cmds[0].x = 318;
    frame.cmds[0].clip_l = 318, frame.cmds[0].clip_r = 320;
    place_sprite(&v.item[0], 318, 20, 319, 23);
    io_scene_from(&frame, &scene);
    io_outline(&scene, &v, &out);
    CHECK(out.matched == 1 && out.count == 4 && segment_length(&out) == 6 && outline_touches(&out, 320, 22),
          "cut by the picture's edge, closed along it");
    free(item);
    free(pillar);
}

/* ---- the minimap's marks */

static void test_seen_on_map(void) {
    static ih_seen_t seen;
    ih_view_t v;
    ih_map_t map;
    ih_seen_reset(&seen);
    floor_scene();
    CHECK(!ih_map_read(&k_memory, &seen, 2, &map) && map.count == 0, "nothing seen on the floor yet");
    CHECK(ih_read(&k_memory, -1, -1, &v), "the drawn list");
    ih_seen_note(&seen, 2, &v);
    CHECK(ih_map_read(&k_memory, &seen, 2, &map) && map.count == 1 && map.cell[0].x == 3 && map.cell[0].y == 4 && map.cell[0].items == 2,
          "one mark a cell, at the item's cell (%d)", map.count);
    CHECK(!ih_map_read(&k_memory, &seen, 3, &map) && map.count == 0, "another floor has its own");
    link_cell(3, 4, (const int[]){ 41 }, 1);
    CHECK(ih_map_read(&k_memory, &seen, 2, &map) && map.count == 1 && map.cell[0].items == 1, "one picked up");
    link_cell(3, 4, NULL, 0);
    link_cell(7, 8, (const int[]){ 41 }, 1);
    CHECK(ih_map_read(&k_memory, &seen, 2, &map) && map.count == 1 && map.cell[0].x == 7 && map.cell[0].y == 8, "moved: the mark follows");
    link_cell(7, 8, NULL, 0);
    CHECK(ih_map_read(&k_memory, &seen, 2, &map) && map.count == 0, "taken: the mark goes at once");
    link_cell(6, 6, (const int[]){ 43 }, 1);
    CHECK(ih_map_read(&k_memory, &seen, 2, &map) && map.count == 0, "an item never drawn is never shown");
    link_cell(3, 4, (const int[]){ 40 }, 1);
    set_item(40, KEY, 1);
    link_cell(3, 4, (const int[]){ 40 }, 1);
    CHECK(ih_map_read(&k_memory, &seen, 2, &map) && map.count == 0, "a slot the game gave another item is not the one seen");
    for (int level = 100; level < 100 + IH_LEVELS; ++level) ih_seen_note(&seen, level, &v);
    CHECK(!ih_map_read(&k_memory, &seen, 2, &map), "the floor least recently seen gives way");
}

/* ---- the device in use and its prompts */

static int prompt_for(const inv_prompt_t* p, int n, const char* action) {
    for (int i = 0; i < n; ++i)
        if (!strcmp(p[i].action, action)) return i;
    return -1;
}

static void test_prompts(void) {
    static const unsigned char k_vk[] = { 13, 'E', 'D', '1', 9, 'F', 'S', 'G', 'C', 27 };
    static const char* const k_key[] = { "Enter", "E", "D", "1-2", "Tab", "F", "S", "G", "C", "Esc" };
    inv_prompt_t p[INV_PROMPTS_MAX];
    inv_command_t c;
    inv_ui_t u;
    int order[6] = { 0, 1, 2, 3, 4, 5 };
    for (int holding = 0; holding < 2; ++holding)
        for (int region = INV_FOCUS_GRID; region <= INV_FOCUS_ACTIONS; ++region)
            for (int pad = 0; pad < 2; ++pad) {
                open_ui(&u, 3, 2);
                inv_ui_actions(&u, 2, 1);
                u.holding = holding;
                u.focus = region;
                const int n = inv_prompts(&u, pad, p);
                CHECK(n >= 3 && n <= INV_PROMPTS_MAX, "prompts for every state (%d)", n);
                for (int i = 0; i < n; ++i) CHECK((p[i].key == NULL) == pad && p[i].action[0], "one device's prompts alone (%d)", i);
            }
    open_ui(&u, 3, 2);
    inv_ui_actions(&u, 2, 1);
    u.party = 1;
    u.member = 0;
    u.filled[0] = 1;
    u.holding = 1;
    const int n = inv_prompts(&u, 0, p);
    for (int i = 0; i < COUNT(k_key); ++i) {
        inv_ui_t copy = u;
        int named = 0;
        for (int k = 0; k < n; ++k) named |= !strcmp(p[k].key, k_key[i]);
        CHECK(named && inv_ui_key(&copy, 6, order, k_vk[i], 1, 0, &c) != INV_UI_NOTHING, "%s is named and answers", k_key[i]);
    }
    const int pads = inv_prompts(&u, 1, p), sort = prompt_for(p, pads, "Sort"), category = prompt_for(p, pads, "Category");
    CHECK(sort >= 0 && p[sort].control == SK_PAD_Y && category >= 0 && p[category].control == SK_PAD_LB && p[category].control2 == SK_PAD_RB &&
              p[prompt_for(p, pads, "Close")].control == SK_PAD_B && p[prompt_for(p, pads, "Equipment")].control == SK_PAD_X,
          "the controller's prompts are the buttons inv_ui_pad answers");
    open_ui(&u, 3, 2);
    u.searching = 1;
    CHECK(inv_prompts(&u, 0, p) == 2 && !strcmp(p[0].key, "Backspace") && !strcmp(p[1].key, "Enter"), "typing a search has its own");
}

static void test_pad_names(void) {
    static const struct {
        int control;
        const char *xbox, *playstation, *deck;
    } k[] = { { SK_PAD_A, "A", "Cross", "A" },      { SK_PAD_B, "B", "Circle", "B" },      { SK_PAD_X, "X", "Square", "X" },
              { SK_PAD_Y, "Y", "Triangle", "Y" },   { SK_PAD_LB, "LB", "L1", "L1" },       { SK_PAD_RB, "RB", "R1", "R1" },
              { SK_PAD_LT, "LT", "L2", "L2" },      { SK_PAD_RT, "RT", "R2", "R2" },       { SK_PAD_BACK, "View", "Create", "View" },
              { SK_PAD_START, "Menu", "Options", "Menu" } };
    for (int i = 0; i < COUNT(k); ++i)
        CHECK(!strcmp(sk_pad_button_name(SK_PAD_FAMILY_XBOX, k[i].control), k[i].xbox) &&
                  !strcmp(sk_pad_button_name(SK_PAD_FAMILY_PLAYSTATION, k[i].control), k[i].playstation) &&
                  !strcmp(sk_pad_button_name(SK_PAD_FAMILY_DECK, k[i].control), k[i].deck),
              "button %d on each family", k[i].control);
    CHECK(!sk_pad_button_name(99, SK_PAD_CONTROL_COUNT)[0] && !strcmp(sk_pad_button_name(99, SK_PAD_A), "A"), "out of range");
    CHECK(sk_pad_family_of(SK_PAD_KIND_XBOX, 0x045E, 0x0B12, "Xbox Series X Controller") == SK_PAD_FAMILY_XBOX, "Xbox");
    CHECK(sk_pad_family_of(SK_PAD_KIND_PLAYSTATION, 0x054C, 0x0CE6, "DualSense") == SK_PAD_FAMILY_PLAYSTATION &&
              sk_pad_family_of(SK_PAD_KIND_OTHER, 0x054C, 0x9999, NULL) == SK_PAD_FAMILY_PLAYSTATION,
          "PlayStation by type or by Sony's vendor id");
    CHECK(sk_pad_family_of(SK_PAD_KIND_XBOX, 0x28DE, 0x1205, NULL) == SK_PAD_FAMILY_DECK &&
              sk_pad_family_of(SK_PAD_KIND_OTHER, 0, 0, "Valve steam deck Controller") == SK_PAD_FAMILY_DECK,
          "the Steam Deck's own");
    CHECK(sk_pad_family_of(SK_PAD_KIND_OTHER, 0x1234, 1, NULL) == SK_PAD_FAMILY_XBOX, "anything else by position, as an Xbox one");
}

static void test_input_device(void) {
    sk_pad_config_t config;
    sk_input_device_t d;
    sk_pad_input_t in;
    memset(&d, 0, sizeof d);
    memset(&in, 0, sizeof in);
    sk_pad_config_defaults(&config);
    for (int i = 0; i < 200; ++i) {
        in.lx = (i & 1) ? config.stick_deadzone * 1.2f : 0.0f;
        in.ry = -config.stick_deadzone * 0.9f;
        in.lt = config.trigger_threshold * 0.5f;
        CHECK(!sk_input_pad(&d, &in, &config) && !d.pad, "a drifting stick does not take over");
    }
    memset(&in, 0, sizeof in);
    in.buttons = SK_PAD_BIT_A;
    CHECK(sk_input_pad(&d, &in, &config) && d.pad, "a button does");
    CHECK(sk_input_keyboard(&d) && !d.pad && !sk_input_pad(&d, &in, &config) && !d.pad, "a key takes it back, the button still held or not");
    in.buttons = 0;
    sk_input_pad(&d, &in, &config);
    in.lx = -1.0f;
    CHECK(sk_input_pad(&d, &in, &config) && d.pad, "a stick pushed for real");
    sk_input_keyboard(&d);
    CHECK(!sk_input_pad(&d, &in, &config), "held there is not a new use");
    in.lx = 0.0f;
    sk_input_pad(&d, &in, &config);
    in.rt = 1.0f;
    CHECK(sk_input_pad(&d, &in, &config) && d.pad, "a trigger");
    CHECK(!sk_input_mouse_move(&d, 500, 500, 0), "the first position is not a move");
    for (unsigned i = 1; i < 60; ++i) CHECK(!sk_input_mouse_move(&d, 500 + (int)(i & 1), 500, i * 300u), "a nudged mouse does not take over");
    CHECK(!sk_input_mouse_move(&d, 510, 500, 20000) && sk_input_mouse_move(&d, 525, 505, 20010) && !d.pad, "a real move does");
    CHECK(!sk_input_mouse_move(&d, 600, 600, 20020), "already the mouse");
}

/* ---- C between the two screens, the tutorial and the notice */

/* C as main.cpp routes it: the panel's key while it is up, the game's while the classic screen is; the switch lets the keys
 * go, so the release can come twice. */
static void test_repeated_classic_key(void) {
    inv_switch_t k = { 0 };
    inv_ui_t u;
    inv_command_t c;
    int switches = 0;
    open_ui(&u, 3, 2);
    for (int press = 0; press < 500; ++press) {
        const int was_open = u.open;
        for (int event = 0; event < 12; ++event) {
            const int repeat = event > 0;
            if (!inv_switch_key(&k, 1, repeat)) continue;
            if (u.open) {
                CHECK(inv_ui_key(&u, 0, NULL, 'C', 1, repeat, &c) == INV_UI_HIDE && c.cmd == INV_CMD_NONE, "C asks for the classic screen, and nothing else");
                inv_ui_close(&u);
            } else {
                inv_ui_open(&u);
                inv_switch_key(&k, 0, 0);
            }
            ++switches;
        }
        CHECK(u.open != was_open, "one switch a press, repeats included (press %d)", press);
        inv_switch_key(&k, 0, 0);
        inv_switch_key(&k, 0, 0);
    }
    CHECK(switches == 500 && !k.held, "every press switched once (%d)", switches);
}

/* ---- the item dots of the minimap */

static nav_snapshot_t g_marker_nav;

static int near_to(float a, float b) { return a - b < 0.01f && b - a < 0.01f; }

static void marker_floor(void) {
    memset(&g_marker_nav, 0, sizeof g_marker_nav);
    g_marker_nav.valid = 1;
    g_marker_nav.width = g_marker_nav.height = 12;
    g_marker_nav.x = g_marker_nav.y = 5;
    g_marker_nav.cells[5 * 12 + 5].flags = NAV_CELL_VISITED;
    g_marker_nav.cells[5 * 12 + 4].flags = NAV_CELL_VOID;
}

static int marker_frame(float scale, float heading, minimap_frame_t* f) {
    const minimap_rect_t picture = { 0.0f, 0.0f, 640.0f * scale, 400.0f * scale };
    float px, py;
    minimap_cell_centre(g_marker_nav.x, g_marker_nav.y, &px, &py);
    return minimap_place_facing(&picture, px, py, heading, MM_ZOOM, f);
}

static void test_item_markers(void) {
    static const float k_scales[] = { 1.0f, 1.5f, 2.25f };
    minimap_point_t at;
    float r, previous = 0.0f;
    marker_floor();
    for (int i = 0; i < 3; ++i) {
        minimap_frame_t f;
        CHECK(marker_frame(k_scales[i], 0.0f, &f), "the minimap fits at %.0f%%", k_scales[i] * 100.0f);
        CHECK(minimap_item_marker(&f, &g_marker_nav, 5, 5, &at, &r) && r >= MM_ITEM_MIN_PX && r >= f.scale * MM_ITEM_K - 0.001f,
              "a dot big enough at %.0f%% (%.2f)", k_scales[i] * 100.0f, r);
        CHECK(r > previous, "bigger with the interface (%.2f)", r);
        previous = r;
        CHECK(minimap_item_marker(&f, &g_marker_nav, 5, 6, &at, &r), "a seen item on a cell not stepped on yet still shows");
    }
    minimap_frame_t f;
    marker_frame(1.0f, 0.0f, &f);
    CHECK(minimap_item_marker(&f, &g_marker_nav, 5, 5, &at, &r) && near_to(at.x, f.cx) && near_to(at.y, f.cy), "the party's own cell is at the centre");
    CHECK(minimap_item_marker(&f, &g_marker_nav, 6, 5, &at, &r) && at.x > f.cx && near_to(at.y, f.cy), "east of the party is to the right");
    CHECK(minimap_item_marker(&f, &g_marker_nav, 5, 4, &at, &r) && at.y < f.cy && near_to(at.x, f.cx), "north of the party is up");
    CHECK(minimap_item_marker(&f, &g_marker_nav, 5, 6, &at, &r) && at.y > f.cy, "south of the party is down");
    marker_frame(1.0f, 90.0f, &f);
    CHECK(minimap_item_marker(&f, &g_marker_nav, 6, 5, &at, &r) && at.y < f.cy && near_to(at.x, f.cx),
          "turning east, what lies east is ahead: up");
    CHECK(minimap_item_marker(&f, &g_marker_nav, 5, 4, &at, &r) && at.x < f.cx, "and what lies north is on the left");
    marker_frame(1.0f, 0.0f, &f);
    CHECK(!minimap_item_marker(&f, &g_marker_nav, 4, 5, &at, &r), "a cell outside the maze gets no dot");
    CHECK(!minimap_item_marker(&f, &g_marker_nav, -1, 5, &at, &r) && !minimap_item_marker(&f, &g_marker_nav, 5, 12, &at, &r), "nor one off the grid");
    g_marker_nav.cells[11 * 12 + 11].flags = 0;
    CHECK(!minimap_item_marker(&f, &g_marker_nav, 11, 11, &at, &r), "nor one beyond the circle");
    CHECK(!minimap_item_marker(&f, NULL, 5, 5, &at, &r), "no floor, no dot");
}

static void test_markers_follow_the_floor(void) {
    static ih_seen_t seen;
    ih_view_t v;
    ih_map_t map;
    ih_seen_reset(&seen);
    floor_scene();
    CHECK(ih_read(&k_memory, -1, -1, &v), "the drawn list");
    ih_seen_note(&seen, 2, &v);
    CHECK(ih_map_read(&k_memory, &seen, 2, &map) && map.count == 1, "one dot for the cell with seen items (%d)", map.count);
    CHECK(ih_map_read(&k_memory, &seen, 2, &map) && map.count == 1, "reading again adds none");
    ih_seen_note(&seen, 2, &v);
    CHECK(ih_map_read(&k_memory, &seen, 2, &map) && map.count == 1, "seeing it again adds none");
    link_cell(3, 4, NULL, 0);
    link_cell(8, 8, (const int[]){ 40, 41 }, 2);
    CHECK(ih_map_read(&k_memory, &seen, 2, &map) && map.count == 1 && map.cell[0].x == 8 && map.cell[0].y == 8 && map.cell[0].items == 2,
          "dropped elsewhere: one dot, there");
    link_cell(8, 8, NULL, 0);
    CHECK(ih_map_read(&k_memory, &seen, 2, &map) && map.count == 0, "all taken: no dot");
}

static int lesson_state(const inv_lesson_t* l) { return l->state; }

static void test_lesson(void) {
    inv_lesson_t l = { 0 };
    CHECK(!inv_lesson_screen_opened(&l) && !inv_lesson_screen_closed(&l), "a save made past the lesson: every opening is the modern one");
    inv_lesson_started(&l);
    inv_lesson_started(&l);
    CHECK(lesson_state(&l) == INV_LESSON_WAITING, "the script ran: the lesson waits for its screen");
    CHECK(inv_lesson_screen_opened(&l) && lesson_state(&l) == INV_LESSON_SCREEN, "the screen it opens by itself is the classic one");
    CHECK(!inv_lesson_screen_opened(&l), "no second opening takes its place");
    CHECK(inv_lesson_screen_closed(&l) && lesson_state(&l) == INV_LESSON_NONE, "closing it ends the lesson, at once");
    CHECK(!inv_lesson_screen_closed(&l), "told once");
    CHECK(!inv_lesson_screen_opened(&l) && lesson_state(&l) == INV_LESSON_NONE, "the next opening, in the same room, is the modern one");
    inv_lesson_reset(&l);
    CHECK(!inv_lesson_screen_opened(&l), "nothing to forget, nothing held back");
    inv_lesson_started(&l);
    inv_lesson_reset(&l);
    CHECK(lesson_state(&l) == INV_LESSON_NONE && !inv_lesson_screen_opened(&l), "a lesson whose screen never came is forgotten");
    inv_lesson_started(&l);
    inv_lesson_screen_opened(&l);
    inv_lesson_reset(&l);
    CHECK(lesson_state(&l) == INV_LESSON_SCREEN && inv_lesson_screen_closed(&l), "the screen being up is never cut short");
    for (int round = 0; round < 3; ++round) {
        inv_lesson_started(&l);
        CHECK(inv_lesson_screen_opened(&l) && inv_lesson_screen_closed(&l) && !inv_lesson_screen_opened(&l), "a lesson ignored by the player ends the same way (%d)", round);
    }
}

static void test_notice(void) {
    inv_notice_t n = { 0 };
    CHECK(inv_notice_step(&n, 0, 1, 1, 0) == 0, "nothing offered, nothing shown");
    inv_notice_offer(&n);
    CHECK(inv_notice_step(&n, 1000, 1, 0, 0) == 0 && inv_notice_step(&n, 9000, 1, 1, 0) == (int)INV_NOTICE_MS, "it waits for the dungeon's view");
    CHECK(INV_NOTICE_MS == 5000u && inv_notice_step(&n, 9000 + INV_NOTICE_MS - 1, 1, 1, 0) == 1 && inv_notice_step(&n, 9000 + INV_NOTICE_MS, 1, 1, 0) == 0,
          "five seconds");
    CHECK(inv_notice_step(&n, 20000, 1, 1, 0) == 0, "once");
    inv_notice_offer(&n);
    inv_notice_step(&n, 0xFFFFFF00u, 1, 1, 0);
    CHECK(inv_notice_step(&n, 0x100u, 1, 1, 0) == (int)INV_NOTICE_MS - 0x200, "the clock may wrap");
    CHECK(inv_notice_step(&n, 0x101u, 1, 1, 1) == 0 && inv_notice_step(&n, 0x102u, 1, 1, 0) == 0, "F10 or the inventory end it at once, for good");
    inv_notice_offer(&n);
    CHECK(inv_notice_step(&n, 0, 0, 1, 0) == 0 && inv_notice_step(&n, 1, 1, 1, 0) == 0, "not with Modern Inventory off");
}

int main(void) {
    g_guest = (uint8_t*)calloc(1, GUEST_SIZE);
    if (!g_guest) {
        printf("inventory tests: no memory for the guest\n");
        return 1;
    }
    test_read();
    test_read_refuses_broken_lists();
    test_categories();
    test_view();
    test_plan();
    test_queue();
    test_guest_is_never_written();
    test_layout();
    test_ui_keys();
    test_ui_pad();
    test_ui_pad_party();
    test_ui_pointer();
    test_equip();
    test_unequip_and_give();
    test_use();
    test_exchange_refusals();
    test_offers();
    test_hand_rules();
    test_equip_held();
    test_footer_room();
    test_prompts();
    test_pad_names();
    test_input_device();
    test_repeated_classic_key();
    test_lesson();
    test_item_markers();
    test_markers_follow_the_floor();
    test_notice();
    test_ui_party();
    test_highlight();
    test_picture_frame();
    test_picture_decode();
    test_outline();
    test_seen_on_map();
    test_settings_rows();
    free(g_guest);
    printf("inventory tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
