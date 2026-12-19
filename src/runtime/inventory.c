#include "inventory.h"

#include <string.h>

#include "gamepad.h"

#define VK_BACK_ 0x08u
#define VK_TAB_ 0x09u
#define VK_RETURN_ 0x0Du
#define VK_ESCAPE_ 0x1Bu
#define VK_SPACE_ 0x20u
#define VK_PRIOR_ 0x21u
#define VK_NEXT_ 0x22u
#define VK_END_ 0x23u
#define VK_HOME_ 0x24u
#define VK_LEFT_ 0x25u
#define VK_UP_ 0x26u
#define VK_RIGHT_ 0x27u
#define VK_DOWN_ 0x28u
#define VK_DELETE_ 0x2Eu
#define VK_OEM_2_ 0xBFu

#define DRAG_PIXELS 6.0f
#define HIT_TOP_LIMIT 0xBD /* 0x46E140 never starts a rectangle below this row */

static int clamp_int(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static int word(const nav_memory_t* m, uint32_t va, int* out) {
    const uint8_t* p = m->map(m->user, va, 2);
    if (!p) return 0;
    int16_t v;
    memcpy(&v, p, sizeof v);
    *out = v;
    return 1;
}

static int dword(const nav_memory_t* m, uint32_t va, uint32_t* out) {
    const uint8_t* p = m->map(m->user, va, 4);
    if (!p) return 0;
    memcpy(out, p, sizeof *out);
    return 1;
}

static int item_word(const nav_memory_t* m, int item, uint32_t offset, int* out) {
    if (item < 0 || item >= INV_ITEMS_MAX) return 0;
    return word(m, INV_ITEMS_VA + (uint32_t)item * INV_ITEM_BYTES + offset, out);
}

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int starts(const char* text, const char* prefix) {
    for (; *prefix; ++text, ++prefix)
        if (lower((unsigned char)*text) != lower((unsigned char)*prefix)) return 0;
    return 1;
}

int inv_category(int type, int cls, const char* code) {
    if (type >= INV_KEY_FIRST && type <= INV_KEYRING) return INV_CAT_KEYS;
    if (cls & INV_CLASS_FOOD) return INV_CAT_CONSUMABLES;
    if ((cls & INV_CLASS_ARTIFACT) == INV_CLASS_ARTIFACT || (cls & INV_CLASS_SCROLL) || starts(code, "RC") ||
        starts(code, "SCR"))
        return INV_CAT_MAGIC;
    if (cls & INV_CLASS_WORN) return INV_CAT_ARMOR;
    if (cls & (INV_CLASS_WEAPON | INV_CLASS_MISSILE)) return INV_CAT_WEAPONS;
    return INV_CAT_MISC;
}

static void describe_type(const nav_memory_t* m, uint32_t types, inv_thing_t* t) {
    t->picture = -1;
    if (types && t->type >= 0 && t->type < INV_TYPES) {
        const uint32_t record = types + (uint32_t)t->type * INV_TYPE_BYTES;
        const uint8_t* code = m->map(m->user, record + 6, 9);
        int cls, picture;
        if (word(m, record, &cls)) t->cls = cls & 0xFFFF;
        if (word(m, record + INV_TYPE_PICTURE, &picture) && picture >= 0) t->picture = picture;
        for (int i = 0; code && i < 9 && code[i] >= 0x20 && code[i] < 0x7F; ++i) t->code[i] = (char)code[i];
    }
    t->category = inv_category(t->type, t->cls, t->code);
}

static void describe(const nav_memory_t* m, uint32_t types, int item, inv_thing_t* t) {
    memset(t, 0, sizeof *t);
    t->item = item;
    if (!item_word(m, item, 0, &t->type)) t->type = -1;
    describe_type(m, types, t);
}

static void clear_thing(inv_thing_t* t) {
    memset(t, 0, sizeof *t);
    t->item = t->type = t->picture = -1;
}

static uint32_t mix(uint32_t h, int v) { return (h ^ (uint32_t)v) * 16777619u; }

/* 0x47C7F5's test: with region 0 set and the caster's spell slot filled, a worn slot's or a portrait's click casts. */
static int spell_ready(const nav_memory_t* m) {
    int region, caster, record, spell;
    if (!word(m, INV_REGION0_VA, &region)) return 1;
    if (region != 1) return 0;
    if (!word(m, INV_CASTER_VA, &caster) || caster < 0 || caster > 255 ||
        !word(m, INV_CASTER_TABLE_VA + 2u * (uint32_t)caster, &record) || record < 0 || record > 255 ||
        !word(m, INV_SPELL_VA + (uint32_t)record * INV_SPELL_STRIDE, &spell))
        return 1;
    return spell != -1;
}

int inv_read(const nav_memory_t* m, inv_snapshot_t* s) {
    static const uint32_t k_slots[INV_SLOTS] = { 0x63, 0x65, 0x33, 0x35, 0x37, 0x39 };
    uint8_t seen[INV_ITEMS_MAX / 8 + 1];
    uint32_t types = 0;
    int head, hand;
    memset(s, 0, sizeof *s);
    clear_thing(&s->hand);
    for (int i = 0; i < INV_MEMBERS; ++i)
        for (int k = 0; k < INV_SLOTS; ++k) clear_thing(&s->member[i].slot[k]);
    if (!m || !m->map || !word(m, INV_BACKPACK_VA, &head) || !word(m, INV_BACKPACK_COUNT_VA, &s->game_count) ||
        !word(m, INV_HAND_VA, &hand) || !word(m, INV_HAND_STATE_VA, &s->hand_state) ||
        !word(m, INV_BACKPACK_SCROLL_VA, &s->scroll) || !word(m, INV_BACKPACK_ROWS_VA, &s->rows))
        return 0;
    if (!dword(m, INV_TYPES_POINTER_VA, &types)) types = 0;
    memset(seen, 0, sizeof seen);
    for (int item = head; item != INV_LIST_END;) {
        if (item < 0 || item >= INV_ITEMS_MAX || (seen[item >> 3] >> (item & 7) & 1) || s->count >= INV_MAX) return 0;
        seen[item >> 3] |= (uint8_t)(1 << (item & 7));
        inv_entry_t* e = &s->entry[s->count];
        describe(m, types, item, &e->thing);
        if (!item_word(m, item, INV_ITEM_STACK, &e->count) || e->count < 1) e->count = 1;
        e->position = s->count++;
        if (!item_word(m, item, INV_ITEM_NEXT, &item)) return 0;
    }
    if (hand != INV_HAND_NONE) {
        if (hand < 0 || hand >= INV_ITEMS_MAX) return 0;
        describe(m, types, hand, &s->hand);
    }
    for (int i = 0; i < INV_MEMBERS; ++i) {
        const uint32_t member = INV_PARTY_VA + (uint32_t)i * INV_MEMBER_BYTES;
        int present;
        if (!word(m, member, &present)) return 0;
        s->member[i].present = present != -1;
        if (!s->member[i].present) continue;
        int can_wear = 0;
        s->member[i].id = present;
        s->member[i].can_wear = word(m, member + INV_MEMBER_CAN_WEAR, &can_wear) && can_wear != 0;
        for (int h = 0; h < 2; ++h)
            if (!word(m, member + INV_MEMBER_HAND_OPEN + 2u * (uint32_t)h, &s->member[i].hand_open[h])) s->member[i].hand_open[h] = -1;
        for (int k = 0; k < INV_SLOTS; ++k) {
            int item;
            if (!word(m, member + k_slots[k], &item) || item < 0 || item >= INV_ITEMS_MAX) continue;
            describe(m, types, item, &s->member[i].slot[k]);
            if (s->member[i].slot[k].type < 0) clear_thing(&s->member[i].slot[k]);
        }
    }
    int region = 1;
    if (!word(m, INV_SELECTED_VA, &s->selected) || s->selected < -1 || s->selected >= INV_MEMBERS) s->selected = -1;
    if (!word(m, INV_DOLL_VA, &s->doll)) s->doll = 0;
    s->hands_locked = !word(m, INV_REGION0_VA, &region) || region == 1;
    s->spell_ready = spell_ready(m);
    s->consistent = s->count == s->game_count && s->rows >= 1 && s->rows <= 16 && s->scroll >= 0;
    uint32_t h = 2166136261u;
    for (int i = 0; i < s->count; ++i) h = mix(mix(mix(h, s->entry[i].thing.item), s->entry[i].thing.type), s->entry[i].count);
    h = mix(mix(mix(h, s->hand.item), s->hand_state), s->count);
    h = mix(mix(h, s->selected), s->spell_ready);
    for (int i = 0; i < INV_MEMBERS; ++i) {
        h = mix(mix(h, s->member[i].hand_open[0]), s->member[i].hand_open[1]);
        for (int k = 0; k < INV_SLOTS; ++k) h = mix(h, s->member[i].slot[k].item);
    }
    s->signature = h;
    s->valid = 1;
    return 1;
}

int inv_hand_free(const inv_snapshot_t* s) { return s->valid && s->hand.item < 0 && s->hand_state == INV_HAND_FREE; }

int inv_hand_holding(const inv_snapshot_t* s) { return s->valid && s->hand.item >= 0 && s->hand_state == INV_HAND_HOLDING; }

int inv_matches(const char* text, const char* search) {
    if (!search || !search[0]) return 1;
    if (!text) return 0;
    for (; *text; ++text) {
        const char* a = text;
        const char* b = search;
        while (*a && *b && lower((unsigned char)*a) == lower((unsigned char)*b)) ++a, ++b;
        if (!*b) return 1;
    }
    return 0;
}

static int compare_text(const char* a, const char* b) {
    for (;; ++a, ++b) {
        const int x = lower((unsigned char)*a), y = lower((unsigned char)*b);
        if (x != y || !x) return x - y;
    }
}

static const char* entry_name(const inv_entry_t* e, inv_name_fn name, void* user) {
    const char* text = name ? name(user, e->thing.type, e->thing.code) : NULL;
    return text && text[0] ? text : e->thing.code;
}

static int before(const inv_snapshot_t* s, const char* const* names, int sort, int a, int b) {
    if (sort == INV_SORT_CATEGORY && s->entry[a].thing.category != s->entry[b].thing.category)
        return s->entry[a].thing.category < s->entry[b].thing.category;
    if (sort != INV_SORT_ORIGINAL) {
        const int c = compare_text(names[a], names[b]);
        if (c) return c < 0;
    }
    return s->entry[a].position < s->entry[b].position;
}

int inv_view_build(const inv_snapshot_t* s, const inv_filter_t* f, inv_name_fn name, void* user, int* order, int max) {
    const char* names[INV_MAX];
    int n = 0;
    if (!s->valid) return 0;
    for (int i = 0; i < s->count; ++i) {
        names[i] = entry_name(&s->entry[i], name, user);
        if (f->category != INV_CAT_ALL && s->entry[i].thing.category != f->category) continue;
        if (!inv_matches(names[i], f->search) && !inv_matches(s->entry[i].thing.code, f->search)) continue;
        if (n >= max) break;
        int at = n++;
        while (at > 0 && before(s, names, f->sort, i, order[at - 1])) {
            order[at] = order[at - 1];
            --at;
        }
        order[at] = i;
    }
    return n;
}

static int position_of(const inv_snapshot_t* s, int item) {
    for (int i = 0; i < s->count; ++i)
        if (s->entry[i].thing.item == item) return i;
    return -1;
}

static void row_click(const inv_snapshot_t* s, int position, inv_click_t* out) {
    int top = s->scroll;
    if (position < top) top = position;
    else if (position >= top + s->rows) top = position - s->rows + 1;
    out->scroll = top == s->scroll ? -1 : top;
    out->code = position - top + 1;
}

int inv_plan(const inv_snapshot_t* s, const inv_action_t* a, inv_click_t* out) {
    out->code = -1;
    out->scroll = -1;
    if (!s->valid || !s->consistent) return 0;
    switch (a->act) {
    case INV_ACT_TAKE: {
        const int position = position_of(s, a->item);
        if (!inv_hand_free(s) || position < 0) return 0;
        row_click(s, position, out);
        return 1;
    }
    case INV_ACT_STORE: {
        if (!inv_hand_holding(s) || s->hand.type != a->type) return 0;
        if (a->item < 0) {
            const int top = s->count > s->rows ? s->count - s->rows : 0;
            out->code = INV_CODE_SCROLL_DOWN;
            out->scroll = top == s->scroll ? -1 : top;
            return 1;
        }
        const int position = position_of(s, a->item);
        if (position < 0) return 0;
        row_click(s, position, out);
        return 1;
    }
    case INV_ACT_DROP:
        if (!inv_hand_holding(s) || s->hand.type != a->type) return 0;
        out->code = INV_CODE_VIEW;
        return 1;
    case INV_ACT_CLOSE: out->code = INV_CODE_CLOSE; return 1;
    default: return 0;
    }
}

static void queue_reset(inv_queue_t* q) { memset(q, 0, sizeof *q); }

static void queue_push(inv_queue_t* q, int act, int item, int type) {
    if (q->count >= INV_QUEUE_MAX) return;
    q->step[q->count].act = act;
    q->step[q->count].item = item;
    q->step[q->count].type = type;
    q->count++;
}

static int entry_ok(const inv_snapshot_t* s, int entry) { return s->valid && s->consistent && entry >= 0 && entry < s->count; }

int inv_queue_take(inv_queue_t* q, const inv_snapshot_t* s, int entry) {
    queue_reset(q);
    if (!entry_ok(s, entry) || !inv_hand_free(s)) return 0;
    queue_push(q, INV_ACT_TAKE, s->entry[entry].thing.item, s->entry[entry].thing.type);
    return 1;
}

int inv_queue_store(inv_queue_t* q, const inv_snapshot_t* s, int entry) {
    queue_reset(q);
    if (!s->valid || !s->consistent || !inv_hand_holding(s) || (entry >= 0 && !entry_ok(s, entry))) return 0;
    queue_push(q, INV_ACT_STORE, entry >= 0 ? s->entry[entry].thing.item : -1, s->hand.type);
    return 1;
}

int inv_queue_drop(inv_queue_t* q, const inv_snapshot_t* s, int entry) {
    queue_reset(q);
    if (inv_hand_holding(s) && entry < 0) {
        queue_push(q, INV_ACT_DROP, -1, s->hand.type);
        return 1;
    }
    if (!entry_ok(s, entry) || !inv_hand_free(s)) return 0;
    queue_push(q, INV_ACT_TAKE, s->entry[entry].thing.item, s->entry[entry].thing.type);
    queue_push(q, INV_ACT_DROP, -1, s->entry[entry].thing.type);
    return 1;
}

int inv_queue_move(inv_queue_t* q, const inv_snapshot_t* s, int entry, int target) {
    queue_reset(q);
    if (!entry_ok(s, entry) || !inv_hand_free(s) || entry == target || (target >= 0 && !entry_ok(s, target))) return 0;
    queue_push(q, INV_ACT_TAKE, s->entry[entry].thing.item, s->entry[entry].thing.type);
    queue_push(q, INV_ACT_STORE, target >= 0 ? s->entry[target].thing.item : -1, s->entry[entry].thing.type);
    return 1;
}

int inv_queue_close(inv_queue_t* q) {
    queue_reset(q);
    queue_push(q, INV_ACT_CLOSE, -1, -1);
    return 1;
}

/* ---- exchanges with the party ---- */

const int inv_worn_code[INV_WORN_SLOTS] = { 113, 115, 114, 112 };
const int inv_worn_mask[INV_WORN_SLOTS] = { INV_CLASS_HEAD, INV_CLASS_NECK, INV_CLASS_TORSO, INV_CLASS_LEGS };

int inv_wear_slot(int cls) {
    for (int k = 0; k < INV_WORN_SLOTS; ++k)
        if (cls & inv_worn_mask[k]) return INV_SLOT_WORN0 + k;
    return -1;
}

static int member_ok(const inv_snapshot_t* s, int member) {
    return s->valid && member >= 0 && member < INV_MEMBERS && s->member[member].present;
}

/* 0x47B32A and 0x47B574 refuse characters 12 to 14 anything in hand. */
static int hands_usable(const inv_snapshot_t* s, int member) {
    const int id = s->member[member].id;
    return !s->hands_locked && !(id >= 12 && id <= 14);
}

/* 0x42F363: what each companion takes in hand; Drake takes everything. */
static int character_holds(int id, int type) {
    const int axe_or_shield = type >= 0x2B && type <= 0x32;
    switch (id) {
    case INV_DRAKE: return 1;
    case 8:
    case 9: return axe_or_shield || type == 0x34 || (type >= 0x45 && type <= 0x47) || type == 0x49 || type == 0x4A || type == 0xBC;
    case 10: return axe_or_shield || type == 0x34 || (type >= 0x3E && type <= 0x41) || type == 0xBC;
    case 11: return (type >= 0x3B && type <= 0x41) || type == 0x4D || type == 0x4F || type == 0x50 || type == 0x58;
    default: return 0;
    }
}

int inv_can_hold(const inv_snapshot_t* s, int member, const inv_thing_t* t) {
    return member_ok(s, member) && t->type >= 0 && (t->cls & INV_CLASS_HAND) && hands_usable(s, member) &&
           character_holds(s->member[member].id, t->type);
}

int inv_joins(int holder, int type) {
    switch (holder) {
    case 0x59:
    case 0x63: return type == 0x60;
    case 0x64: return type == 0x44;
    case 0x65: return type == 0x35;
    case 0x66: return type == 0x5F;
    case 0x67: return type == 0x5D;
    case 0x68: return type == 0x5E;
    case 0x7D: return type == 0x7E;
    default: return 0;
    }
}

int inv_two_handed(int type) {
    switch (type) {
    case 0x30: case 0x49: case 0x4A: case 0x4D: case 0x4F: case 0x50: case 0x54: case 0x58: case 0xBC: case 0xBD: return 1;
    default: return 0;
    }
}

int inv_needs_both_hands(const inv_snapshot_t* s, int member, int hand, const inv_thing_t* t) {
    const inv_thing_t* other = &s->member[member].slot[1 - hand];
    return other->item >= 0 && (inv_two_handed(t->type) || inv_two_handed(other->type));
}

int inv_hand_fits(const inv_snapshot_t* s, int member, int hand, const inv_thing_t* t) {
    if (hand < INV_SLOT_HAND0 || hand > INV_SLOT_HAND1 || !inv_can_hold(s, member, t) || inv_needs_both_hands(s, member, hand, t))
        return 0;
    const inv_thing_t* now = &s->member[member].slot[hand];
    if (now->item >= 0 && inv_joins(now->type, t->type)) return 1;
    if ((t->cls & INV_CLASS_MISSILE) || t->type == 0x7D) return 0;
    return now->item < 0 || (t->cls & (member == 0 ? INV_CLASS_SWAP_DRAKE : INV_CLASS_SWAP));
}

int inv_can_wear(const inv_snapshot_t* s, int member, const inv_thing_t* t) {
    return member_ok(s, member) && t->type >= 0 && inv_wear_slot(t->cls) >= 0 && s->member[member].can_wear;
}

/* Only what 0x47BF3A finds no worn slot for reaches the character's eating and drinking. */
int inv_can_use(const inv_snapshot_t* s, int member, const inv_thing_t* t) {
    return member_ok(s, member) && t->type >= 0 && (t->cls & INV_CLASS_USE) && inv_wear_slot(t->cls) < 0;
}

/* A hand may be opened while holding only an item that 0x47B7FE leaves alone when the hand refuses it. */
static int inert(const inv_thing_t* t) {
    return inv_wear_slot(t->cls) < 0 && !(t->cls & INV_CLASS_USE) && !(t->type >= 0xDC && t->type <= 0xE0) &&
           !(t->type >= 0x71 && t->type <= 0x73);
}

static int doll_ready(const inv_snapshot_t* s) { return s->valid && s->consistent && s->doll && !s->spell_ready && inv_hand_free(s); }

static int slot_ok(int slot) { return slot >= 0 && slot < INV_SLOTS; }

static void op_start(inv_queue_t* q, int kind, int member, int slot, int item, int type) {
    queue_reset(q);
    q->op.kind = kind;
    q->op.member = member;
    q->op.slot = slot;
    q->op.to_member = -1;
    q->op.item = item;
    q->op.type = type;
    q->op.back_join = q->op.back_before = -1;
}

static void op_from_entry(inv_queue_t* q, const inv_snapshot_t* s, int entry) {
    q->op.back_join = s->entry[entry].thing.item;
    q->op.back_before = entry + 1 < s->count ? s->entry[entry + 1].thing.item : -1;
}

int inv_queue_equip(inv_queue_t* q, const inv_snapshot_t* s, int entry, int member, int slot) {
    queue_reset(q);
    if (!entry_ok(s, entry) || !doll_ready(s) || !slot_ok(slot)) return 0;
    const inv_thing_t* t = &s->entry[entry].thing;
    if (slot < INV_SLOT_WORN0 ? !inv_hand_fits(s, member, slot, t) : (!inv_can_wear(s, member, t) || inv_wear_slot(t->cls) != slot))
        return 0;
    op_start(q, INV_OP_EQUIP, member, slot, t->item, t->type);
    op_from_entry(q, s, entry);
    return 1;
}

/* Only into the character the doll shows: clicking another portrait while holding is not one of the exchange's clicks. */
int inv_queue_equip_held(inv_queue_t* q, const inv_snapshot_t* s, int member, int slot) {
    queue_reset(q);
    if (!s->valid || !s->consistent || !s->doll || s->spell_ready || !inv_hand_holding(s) || !slot_ok(slot) ||
        !member_ok(s, member) || s->selected != member)
        return 0;
    const inv_thing_t* t = &s->hand;
    if (slot < INV_SLOT_WORN0) {
        if (!inv_hand_fits(s, member, slot, t) || (s->member[member].hand_open[slot] < 2 && !inert(t))) return 0;
    } else if (!inv_can_wear(s, member, t) || inv_wear_slot(t->cls) != slot) {
        return 0;
    }
    op_start(q, INV_OP_EQUIP, member, slot, t->item, t->type);
    q->op.took = 2;
    return 1;
}

int inv_queue_use(inv_queue_t* q, const inv_snapshot_t* s, int entry, int member) {
    queue_reset(q);
    if (!entry_ok(s, entry) || !doll_ready(s) || !inv_can_use(s, member, &s->entry[entry].thing)) return 0;
    op_start(q, INV_OP_USE, member, -1, s->entry[entry].thing.item, s->entry[entry].thing.type);
    op_from_entry(q, s, entry);
    return 1;
}

static int unequip_ok(const inv_snapshot_t* s, int member, int slot) {
    if (!doll_ready(s) || !member_ok(s, member) || !slot_ok(slot) || s->member[member].slot[slot].item < 0) return 0;
    return slot < INV_SLOT_WORN0 ? hands_usable(s, member) : s->member[member].can_wear;
}

int inv_queue_unequip(inv_queue_t* q, const inv_snapshot_t* s, int member, int slot) {
    queue_reset(q);
    if (!unequip_ok(s, member, slot)) return 0;
    op_start(q, INV_OP_UNEQUIP, member, slot, s->member[member].slot[slot].item, s->member[member].slot[slot].type);
    return 1;
}

int inv_queue_give(inv_queue_t* q, const inv_snapshot_t* s, int member, int slot, int to_member) {
    queue_reset(q);
    if (!unequip_ok(s, member, slot) || to_member == member || !member_ok(s, to_member)) return 0;
    const inv_thing_t* t = &s->member[member].slot[slot];
    if (slot < INV_SLOT_WORN0 ? !inv_hand_fits(s, to_member, slot, t) : !inv_can_wear(s, to_member, t)) return 0;
    op_start(q, INV_OP_GIVE, member, slot, t->item, t->type);
    q->op.to_member = to_member;
    return 1;
}

int inv_queue_pending(const inv_queue_t* q) { return q->op.kind != INV_OP_NONE || q->next < q->count; }

int inv_offers(const inv_snapshot_t* s, int entry, int member, int slot, inv_offer_t* out) {
    int n = 0;
    if (!s->valid || !member_ok(s, member)) return 0;
    if (slot >= 0) {
        if (!slot_ok(slot) || s->member[member].slot[slot].item < 0) return 0;
        const inv_thing_t* t = &s->member[member].slot[slot];
        out[n++] = (inv_offer_t){ INV_OP_UNEQUIP, member, slot, -1 };
        for (int to = 0; to < INV_MEMBERS && n < INV_OFFERS_MAX; ++to)
            if (to != member && (slot < INV_SLOT_WORN0 ? inv_hand_fits(s, to, slot, t) : inv_can_wear(s, to, t)))
                out[n++] = (inv_offer_t){ INV_OP_GIVE, member, slot, to };
        return n;
    }
    const int holding = inv_hand_holding(s);
    if (!holding && (entry < 0 || entry >= s->count)) return 0;
    const inv_thing_t* t = holding ? &s->hand : &s->entry[entry].thing;
    if (inv_hand_fits(s, member, INV_SLOT_HAND0, t)) out[n++] = (inv_offer_t){ INV_OP_EQUIP, member, INV_SLOT_HAND0, -1 };
    if (inv_hand_fits(s, member, INV_SLOT_HAND1, t)) out[n++] = (inv_offer_t){ INV_OP_EQUIP, member, INV_SLOT_HAND1, -1 };
    if (inv_can_wear(s, member, t)) out[n++] = (inv_offer_t){ INV_OP_EQUIP, member, inv_wear_slot(t->cls), -1 };
    if (!holding && inv_can_use(s, member, t) && n < INV_OFFERS_MAX) out[n++] = (inv_offer_t){ INV_OP_USE, member, -1, -1 };
    return n;
}

static int op_finish(inv_queue_t* q, int result) {
    memset(&q->op, 0, sizeof q->op);
    q->result = result;
    return 0;
}

static int op_click(inv_queue_t* q, inv_click_t* out, int code) {
    out->code = code;
    out->scroll = -1;
    q->op.clicks++;
    return 1;
}

static int op_store(inv_queue_t* q, const inv_snapshot_t* s, int target, inv_click_t* out) {
    inv_action_t a = { INV_ACT_STORE, target, s->hand.type };
    if (target >= 0 && position_of(s, target) < 0) a.item = -1;
    if (!inv_plan(s, &a, out)) return op_finish(q, INV_RESULT_FAILED);
    q->op.clicks++;
    return 1;
}

/* Puts whatever the hand holds back (the exchange's item where it came from), then ends with `result`. */
static int op_return(inv_queue_t* q, const inv_snapshot_t* s, int result, inv_click_t* out) {
    inv_op_t* o = &q->op;
    o->returning = result;
    if (!inv_hand_holding(s)) return op_finish(q, result);
    if (o->clicks >= INV_OP_CLICKS + 4) return op_finish(q, INV_RESULT_FAILED);
    if (s->hand.item != o->item) return op_store(q, s, -1, out);
    return op_store(q, s, position_of(s, o->back_join) >= 0 ? o->back_join : o->back_before, out);
}

static int op_select(inv_queue_t* q, const inv_snapshot_t* s, int member, inv_click_t* out) {
    if (s->spell_ready) return op_return(q, s, INV_RESULT_SPELL, out);
    return op_click(q, out, INV_CODE_PORTRAIT + member);
}

static int slot_code(int slot) { return slot < INV_SLOT_WORN0 ? INV_CODE_HAND + slot : inv_worn_code[slot - INV_SLOT_WORN0]; }

static int holding_item(const inv_snapshot_t* s, const inv_op_t* o) { return inv_hand_holding(s) && s->hand.item == o->item; }

static int op_take(inv_queue_t* q, const inv_snapshot_t* s, inv_click_t* out) {
    inv_action_t a = { INV_ACT_TAKE, q->op.item, q->op.type };
    if (q->op.took || !inv_plan(s, &a, out)) return op_finish(q, INV_RESULT_FAILED);
    q->op.took = 1;
    q->op.clicks++;
    return 1;
}

static int equip_step(inv_queue_t* q, const inv_snapshot_t* s, inv_click_t* out) {
    inv_op_t* o = &q->op;
    const int m = o->member, k = o->slot;
    if (o->took && s->member[m].slot[k].item == o->item) {
        if (inv_hand_holding(s)) return op_store(q, s, -1, out); /* what it replaced */
        return op_finish(q, INV_RESULT_DONE);
    }
    if (inv_hand_holding(s) && !holding_item(s, o)) return op_return(q, s, INV_RESULT_FAILED, out);
    if (inv_hand_free(s) && o->took)
        return op_finish(q, o->tried && k < INV_SLOT_WORN0 && inv_joins(s->member[m].slot[k].type, o->type) ? INV_RESULT_DONE : INV_RESULT_FAILED);
    if (s->selected != m) return op_select(q, s, m, out);
    if (k < INV_SLOT_WORN0 && s->member[m].hand_open[k] < 2) {
        if (inv_hand_free(s) || inert(&s->hand)) return op_click(q, out, INV_CODE_HAND + k);
        return op_return(q, s, INV_RESULT_FAILED, out);
    }
    if (inv_hand_free(s)) return op_take(q, s, out);
    if (o->tried) return op_return(q, s, INV_RESULT_REFUSED, out);
    o->tried = 1;
    return op_click(q, out, slot_code(k));
}

static int unequip_step(inv_queue_t* q, const inv_snapshot_t* s, inv_click_t* out) {
    inv_op_t* o = &q->op;
    const int m = o->member, k = o->slot;
    if (!o->took && o->tried && holding_item(s, o)) o->took = 2;
    if (o->took) {
        if (inv_hand_holding(s)) return op_store(q, s, -1, out);
        if (o->kind != INV_OP_GIVE) return op_finish(q, INV_RESULT_DONE);
        const int at = position_of(s, o->item);
        if (at < 0) return op_finish(q, INV_RESULT_STORED);
        o->kind = INV_OP_EQUIP;
        o->member = o->to_member;
        o->took = o->tried = 0;
        o->back_join = o->item;
        o->back_before = -1;
        return equip_step(q, s, out);
    }
    if (!inv_hand_free(s) || s->member[m].slot[k].item != o->item) return op_finish(q, INV_RESULT_FAILED);
    if (s->selected != m) return op_select(q, s, m, out);
    if (k < INV_SLOT_WORN0 && s->member[m].hand_open[k] < 2) return op_click(q, out, INV_CODE_HAND + k);
    if (o->tried) return op_finish(q, INV_RESULT_REFUSED);
    o->tried = 1;
    return op_click(q, out, slot_code(k));
}

static int use_step(inv_queue_t* q, const inv_snapshot_t* s, inv_click_t* out) {
    inv_op_t* o = &q->op;
    if (o->tried) {
        if (holding_item(s, o)) return op_return(q, s, INV_RESULT_REFUSED, out);
        if (inv_hand_holding(s)) return op_store(q, s, -1, out); /* what using it left */
        return op_finish(q, INV_RESULT_DONE);
    }
    if (inv_hand_holding(s) && !holding_item(s, o)) return op_return(q, s, INV_RESULT_FAILED, out);
    if (s->selected != o->member) return op_select(q, s, o->member, out);
    if (inv_hand_free(s)) return op_take(q, s, out);
    if (s->spell_ready) return op_return(q, s, INV_RESULT_SPELL, out);
    o->tried = 1;
    return op_click(q, out, inv_worn_code[0]);
}

static int op_next(inv_queue_t* q, const inv_snapshot_t* s, inv_click_t* out) {
    inv_op_t* o = &q->op;
    out->code = -1;
    out->scroll = -1;
    if (!s->valid || !s->consistent) return op_finish(q, INV_RESULT_FAILED);
    if (o->returning) return op_return(q, s, o->returning, out);
    if (o->clicks >= INV_OP_CLICKS) return op_return(q, s, INV_RESULT_FAILED, out);
    if (o->took == 1 && inv_hand_holding(s) && s->hand.type == o->type) {
        o->item = s->hand.item; /* a stack may give one of its items as a record of its own */
        o->took = 2;
    }
    if (o->kind != INV_OP_USE && o->kind != INV_OP_NONE && s->spell_ready && !o->tried)
        return op_return(q, s, INV_RESULT_SPELL, out);
    switch (o->kind) {
    case INV_OP_EQUIP: return equip_step(q, s, out);
    case INV_OP_UNEQUIP:
    case INV_OP_GIVE: return unequip_step(q, s, out);
    case INV_OP_USE: return use_step(q, s, out);
    default: return op_finish(q, INV_RESULT_FAILED);
    }
}

int inv_queue_next(inv_queue_t* q, const inv_snapshot_t* s, inv_click_t* out) {
    if (q->op.kind != INV_OP_NONE) return op_next(q, s, out);
    if (q->next >= q->count) return 0;
    if (!inv_plan(s, &q->step[q->next], out)) {
        queue_reset(q);
        return 0;
    }
    q->next++;
    return 1;
}

/* ---- the panel ---- */

static float at_least(float v, float floor_value) { return v > floor_value ? v : floor_value; }

static inv_rect_t rect(float x, float y, float w, float h) {
    inv_rect_t r = { x, y, w, h };
    return r;
}

static int layout_at(float x, float y, float w, float h, float scale, float shrink, inv_layout_t* o) {
    memset(o, 0, sizeof *o);
    const float pw = w * 0.96f, ph = h * 0.94f;
    o->text_px = at_least(h * 0.024f, 11.0f * scale);
    if (o->text_px > ph / 20.0f) o->text_px = ph / 20.0f;
    o->text_px = at_least(o->text_px * shrink, 7.0f);
    o->title_px = at_least(h * 0.034f, 13.0f * scale) * shrink;
    if (o->title_px > o->text_px * 1.5f) o->title_px = o->text_px * 1.5f;
    o->line_px = at_least(h / 540.0f, 1.0f);
    const float pad = o->text_px * 0.6f, bar = o->text_px * 1.9f, inner = pw - 2.0f * pad;
    o->panel = rect(x + (w - pw) * 0.5f, y + (h - ph) * 0.5f, pw, ph);
    float top = o->panel.y;
    const float title_h = o->title_px * 1.8f, box = title_h * 0.62f;
    o->title = rect(o->panel.x, top, pw, title_h);
    o->close = rect(o->panel.x + pw - pad - box, top + (title_h - box) * 0.5f, box, box);
    top += title_h;
    o->tabs = rect(o->panel.x + pad, top, inner, bar);
    top += bar + pad * 0.5f;
    o->search = rect(o->panel.x + pad, top, inner * 0.5f - pad * 0.5f, bar);
    o->sort = rect(o->search.x + o->search.w + pad, top, inner * 0.25f - pad, bar);
    o->classic = rect(o->sort.x + o->sort.w + pad, top, o->panel.x + pw - pad - (o->sort.x + o->sort.w + pad), bar);
    top += bar + pad * 0.5f;
    const float footer_h = o->text_px * INV_FOOTER_LINE * INV_FOOTER_LINES;
    o->footer = rect(o->panel.x + pad, o->panel.y + ph - footer_h - pad * 0.3f, inner, footer_h);
    const float body_h = o->footer.y - top - pad * 0.5f;
    float side_w = at_least(inner * 0.33f, o->text_px * 12.0f);
    if (side_w > inner * 0.45f) side_w = inner * 0.45f;
    const float party_h = o->text_px * (INV_PARTY_NAME_LINES + INV_PARTY_SLOT_ROWS * INV_PARTY_SLOT_LINES) + pad * 0.5f;
    o->grid = rect(o->panel.x + pad, top, inner - side_w - pad, body_h - party_h - pad * 0.5f);
    o->party = rect(o->grid.x, o->grid.y + o->grid.h + pad * 0.5f, o->grid.w, party_h);
    o->side = rect(o->grid.x + o->grid.w + pad, top, side_w, body_h);
    const float gap = pad * 0.4f;
    o->drop = rect(o->side.x, o->side.y + o->side.h - bar, side_w, bar);
    o->store_end = rect(o->side.x, o->drop.y - gap - bar, side_w, bar);
    o->primary = rect(o->side.x, o->store_end.y - gap - bar, side_w, bar);
    o->hand = rect(o->side.x, o->primary.y - pad - o->text_px * 3.0f, side_w, o->text_px * 3.0f);
    const float offers_h = bar * INV_OFFERS_MAX + gap * (INV_OFFERS_MAX - 1);
    o->offers = rect(o->side.x, o->hand.y - pad - offers_h, side_w, offers_h);
    const float side = o->text_px * INV_CELL_LINES;
    o->columns = (int)(o->grid.w / side);
    o->rows = (int)(o->grid.h / side);
    if (o->columns < 1) o->columns = 1;
    if (o->rows < 1) o->rows = 1;
    o->cell_w = o->grid.w / (float)o->columns;
    o->cell_h = o->grid.h / (float)o->rows;
    if (o->cell_w > o->cell_h) o->cell_w = o->cell_h;
    else o->cell_h = o->cell_w;
    return o->grid.w > 40.0f && o->grid.h >= side && o->offers.y > o->side.y + o->text_px * 3.0f;
}

/* A small picture at a large interface scale shrinks the text until every part has room. */
int inv_layout(float x, float y, float w, float h, float scale, inv_layout_t* o) {
    memset(o, 0, sizeof *o);
    if (!(w >= 200.0f) || !(h >= 150.0f)) return 0;
    if (!(scale > 0.0f)) scale = 1.0f;
    for (float shrink = 1.0f; shrink > 0.3f; shrink *= 0.85f)
        if (layout_at(x, y, w, h, scale, shrink, o)) return 1;
    memset(o, 0, sizeof *o);
    return 0;
}

void inv_ui_open(inv_ui_t* u) {
    u->open = 1;
    u->hidden = 0;
    u->cursor = u->top = 0;
    u->searching = 0;
    u->search[0] = 0;
    u->press = u->hover = -1;
    u->drag = 0;
    u->member = u->slot = u->offer = -1;
    u->offers = u->actions = 0;
    u->focus = u->back = INV_FOCUS_GRID;
    u->party_cursor = -1;
    u->holding = 0;
    if (u->category < 0 || u->category >= INV_CAT_COUNT) u->category = INV_CAT_ALL;
    if (u->sort < 0 || u->sort >= INV_SORT_COUNT) u->sort = INV_SORT_CATEGORY;
}

void inv_ui_close(inv_ui_t* u) {
    u->open = 0;
    u->hidden = 0;
    u->searching = 0;
    u->press = -1;
    u->drag = 0;
}

void inv_ui_clamp(inv_ui_t* u, int shown) {
    if (u->columns < 1) u->columns = 1;
    if (u->rows < 1) u->rows = 1;
    if (u->cursor >= shown) u->cursor = shown - 1;
    if (u->cursor < 0) u->cursor = 0;
    const int row = u->cursor / u->columns;
    const int total = (shown + u->columns - 1) / u->columns;
    if (row < u->top) u->top = row;
    if (row >= u->top + u->rows) u->top = row - u->rows + 1;
    if (u->top > total - u->rows) u->top = total - u->rows;
    if (u->top < 0) u->top = 0;
}

void inv_ui_sync(inv_ui_t* u, const inv_snapshot_t* s) {
    u->party = 0;
    for (int i = 0; i < INV_MEMBERS; ++i) {
        u->filled[i] = 0;
        if (!s->valid || !s->member[i].present) continue;
        u->party |= 1 << i;
        for (int k = 0; k < INV_SLOTS; ++k)
            if (s->member[i].slot[k].item >= 0) u->filled[i] |= 1 << k;
    }
    if (u->member < 0 || u->member >= INV_MEMBERS || !(u->party >> u->member & 1)) {
        u->member = s->valid && s->selected >= 0 && (u->party >> s->selected & 1) ? s->selected : -1;
        for (int i = 0; u->member < 0 && i < INV_MEMBERS; ++i)
            if (u->party >> i & 1) u->member = i;
        u->slot = -1;
    }
    if (u->member < 0 || u->slot < 0 || u->slot >= INV_SLOTS || !(u->filled[u->member] >> u->slot & 1)) u->slot = -1;
}

void inv_ui_actions(inv_ui_t* u, int offers, int has_entry) {
    u->offers = offers;
    u->actions = offers + (u->slot < 0 && (has_entry || u->holding) ? 2 : 0);
    if (u->offer >= u->actions) u->offer = u->actions - 1;
    if (u->focus == INV_FOCUS_ACTIONS && u->actions <= 0) {
        u->focus = u->back;
        u->offer = -1;
    }
}

void inv_ui_filter(const inv_ui_t* u, inv_filter_t* f) {
    f->category = u->category;
    f->sort = u->sort;
    memcpy(f->search, u->search, sizeof f->search);
}

static int selected(const inv_ui_t* u, int shown, const int* order) {
    return shown > 0 && u->cursor >= 0 && u->cursor < shown ? order[u->cursor] : -1;
}

static int command(inv_command_t* out, int cmd, int entry, int target) {
    out->cmd = cmd;
    out->entry = entry;
    out->target = target;
    return INV_UI_COMMAND;
}

static int next_member(inv_ui_t* u, int by) {
    for (int step = 1; step <= INV_MEMBERS; ++step) {
        const int to = ((u->member + by * step) % INV_MEMBERS + INV_MEMBERS) % INV_MEMBERS;
        if (u->party >> to & 1) {
            if (to == u->member) return INV_UI_NOTHING;
            u->member = to;
            u->slot = u->offer = -1;
            return INV_UI_CHANGED;
        }
    }
    return INV_UI_NOTHING;
}

/* The member's next occupied slot, then back to the grid's entry. */
static int next_slot(inv_ui_t* u) {
    if (u->member < 0 || u->member >= INV_MEMBERS) return INV_UI_NOTHING;
    int k = u->slot + 1;
    while (k < INV_SLOTS && !(u->filled[u->member] >> k & 1)) ++k;
    u->slot = k < INV_SLOTS ? k : -1;
    u->offer = -1;
    return INV_UI_CHANGED;
}

static int offer(inv_ui_t* u, int index, inv_command_t* out) {
    if (index < 0 || index >= u->offers) return INV_UI_NOTHING;
    u->offer = -1;
    return command(out, INV_CMD_OFFER, index, -1);
}

static int move(inv_ui_t* u, int shown, int by) {
    u->slot = u->offer = -1;
    if (shown <= 0) return INV_UI_NOTHING;
    int to = u->cursor + by;
    if (to < 0) to = 0;
    if (to >= shown) to = shown - 1;
    if (to == u->cursor) return INV_UI_NOTHING;
    u->cursor = to;
    inv_ui_clamp(u, shown);
    return INV_UI_CHANGED;
}

static int set_category(inv_ui_t* u, int category) {
    u->category = ((category % INV_CAT_COUNT) + INV_CAT_COUNT) % INV_CAT_COUNT;
    u->cursor = u->top = 0;
    return INV_UI_CHANGED;
}

static int cycle_sort(inv_ui_t* u) {
    u->sort = (u->sort + 1) % INV_SORT_COUNT;
    u->cursor = u->top = 0;
    return INV_UI_CHANGED;
}

static int type_char(inv_ui_t* u, unsigned vk) {
    const size_t n = strlen(u->search);
    if (vk == VK_BACK_) {
        if (n) u->search[n - 1] = 0;
    } else if (n + 1 < sizeof u->search) {
        u->search[n] = (char)(vk >= 'A' && vk <= 'Z' ? vk + 32 : vk);
        u->search[n + 1] = 0;
    }
    u->cursor = u->top = 0;
    return INV_UI_CHANGED;
}

int inv_ui_key(inv_ui_t* u, int shown, const int* order, unsigned vk, int down, int repeat, inv_command_t* out) {
    vk &= 0xFFu;
    out->cmd = INV_CMD_NONE;
    if (!down || !u->open) return INV_UI_NOTHING;
    if (u->searching) {
        if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9') || vk == VK_SPACE_ || vk == VK_BACK_) return type_char(u, vk);
        if (vk == VK_RETURN_ || vk == VK_ESCAPE_ || vk == VK_DOWN_ || vk == VK_TAB_) {
            u->searching = 0;
            return INV_UI_CHANGED;
        }
        return INV_UI_NOTHING;
    }
    if (u->focus == INV_FOCUS_ACTIONS) {
        u->focus = INV_FOCUS_GRID;
        u->offer = -1;
    }
    const int entry = selected(u, shown, order);
    switch (vk) {
    case VK_LEFT_: return move(u, shown, -1);
    case VK_RIGHT_: return move(u, shown, 1);
    case VK_UP_: return move(u, shown, -u->columns);
    case VK_DOWN_: return move(u, shown, u->columns);
    case VK_HOME_: return move(u, shown, -shown);
    case VK_END_: return move(u, shown, shown);
    case VK_TAB_:
    case VK_NEXT_: return set_category(u, u->category + 1);
    case VK_PRIOR_: return set_category(u, u->category - 1);
    case 'S': return repeat ? INV_UI_NOTHING : cycle_sort(u);
    case 'F':
    case VK_OEM_2_:
        u->searching = 1;
        return INV_UI_CHANGED;
    case VK_BACK_:
        if (!u->search[0]) return INV_UI_NOTHING;
        u->search[0] = 0;
        u->cursor = u->top = 0;
        return INV_UI_CHANGED;
    case VK_RETURN_:
    case VK_SPACE_: return repeat ? INV_UI_NOTHING : command(out, INV_CMD_PRIMARY, entry, -1);
    case 'E': return repeat ? INV_UI_NOTHING : command(out, INV_CMD_STORE_END, -1, -1);
    case 'D':
    case VK_DELETE_: return repeat ? INV_UI_NOTHING : command(out, INV_CMD_DROP, entry, -1);
    case 'C': return repeat ? INV_UI_NOTHING : INV_UI_HIDE;
    case 'Q': return repeat ? INV_UI_NOTHING : next_member(u, -1);
    case 'W': return repeat ? INV_UI_NOTHING : next_member(u, 1);
    case 'G': return repeat ? INV_UI_NOTHING : next_slot(u);
    case '1':
    case '2':
    case '3':
    case '4': return repeat ? INV_UI_NOTHING : offer(u, (int)vk - '1', out);
    case VK_ESCAPE_: return repeat ? INV_UI_NOTHING : command(out, INV_CMD_CLOSE, -1, -1);
    default: return INV_UI_NOTHING;
    }
}

static int focus(inv_ui_t* u, int region) {
    u->focus = region;
    if (region == INV_FOCUS_GRID) u->slot = u->offer = -1;
    if (region == INV_FOCUS_PARTY && (u->party_cursor < 0 || u->party_cursor >= INV_MEMBERS * INV_SLOTS))
        u->party_cursor = (u->member >= 0 ? u->member : 0) * INV_SLOTS;
    return INV_UI_CHANGED;
}

/* The party strip is each member's two columns of three slots, members side by side. */
static int party_move(inv_ui_t* u, int dx, int dy) {
    int member = u->party_cursor / INV_SLOTS, column = u->party_cursor % INV_SLOTS % 2, row = u->party_cursor % INV_SLOTS / 2;
    if (dy) {
        row += dy;
        if (row < 0) return focus(u, INV_FOCUS_GRID);
        if (row > 2) return INV_UI_NOTHING;
    } else {
        column += dx;
        if (column < 0 || column > 1) {
            int to = member;
            do to += dx;
            while (to >= 0 && to < INV_MEMBERS && !(u->party >> to & 1));
            if (to < 0 || to >= INV_MEMBERS) return INV_UI_NOTHING;
            member = to;
            column = dx > 0 ? 0 : 1;
        }
    }
    u->party_cursor = member * INV_SLOTS + row * 2 + column;
    return INV_UI_CHANGED;
}

static int open_actions(inv_ui_t* u, int from) {
    u->back = from;
    u->focus = INV_FOCUS_ACTIONS;
    u->offer = 0;
    return INV_UI_CHANGED;
}

static int leave_actions(inv_ui_t* u) {
    u->focus = u->back;
    u->offer = -1;
    if (u->back == INV_FOCUS_GRID) u->slot = -1;
    return INV_UI_CHANGED;
}

static int run_action(inv_ui_t* u, int entry, inv_command_t* out) {
    const int index = u->offer;
    if (index < 0 || index >= u->actions) return INV_UI_NOTHING;
    leave_actions(u);
    if (index < u->offers) return command(out, INV_CMD_OFFER, index, -1);
    return command(out, index == u->offers ? INV_CMD_PRIMARY : INV_CMD_DROP, entry, -1);
}

static int pad_grid(inv_ui_t* u, int shown, int entry, unsigned pressed, inv_command_t* out) {
    int result = INV_UI_NOTHING;
    if (pressed & SK_PAD_BIT_LEFT) result |= move(u, shown, -1);
    if (pressed & SK_PAD_BIT_RIGHT) result |= move(u, shown, 1);
    if (pressed & SK_PAD_BIT_UP) result |= move(u, shown, -u->columns);
    if (pressed & SK_PAD_BIT_DOWN) result |= u->cursor + u->columns < shown ? move(u, shown, u->columns) : focus(u, INV_FOCUS_PARTY);
    if (pressed & SK_PAD_BIT_B) return result | command(out, INV_CMD_CLOSE, -1, -1);
    if (pressed & SK_PAD_BIT_X) return result | focus(u, INV_FOCUS_PARTY);
    if ((pressed & SK_PAD_BIT_A) && (entry >= 0 || u->holding)) {
        u->slot = -1;
        return result | open_actions(u, INV_FOCUS_GRID);
    }
    return result;
}

static int pad_party(inv_ui_t* u, unsigned pressed, inv_command_t* out) {
    int result = INV_UI_NOTHING;
    if (u->party_cursor < 0) focus(u, INV_FOCUS_PARTY);
    if (pressed & SK_PAD_BIT_LEFT) result |= party_move(u, -1, 0);
    if (pressed & SK_PAD_BIT_RIGHT) result |= party_move(u, 1, 0);
    if (pressed & SK_PAD_BIT_UP) result |= party_move(u, 0, -1);
    if (pressed & SK_PAD_BIT_DOWN) result |= party_move(u, 0, 1);
    if (u->focus != INV_FOCUS_PARTY) return result;
    if (pressed & (SK_PAD_BIT_B | SK_PAD_BIT_X)) return result | focus(u, INV_FOCUS_GRID);
    if (!(pressed & SK_PAD_BIT_A)) return result;
    const int member = u->party_cursor / INV_SLOTS, slot = u->party_cursor % INV_SLOTS;
    if (u->holding) return result | command(out, INV_CMD_EQUIP_HELD, -1, u->party_cursor);
    if (!(u->party >> member & 1)) return result;
    u->member = member;
    u->slot = u->filled[member] >> slot & 1 ? slot : -1;
    if (u->slot < 0) return INV_UI_CHANGED;
    return result | open_actions(u, INV_FOCUS_PARTY);
}

static int pad_actions(inv_ui_t* u, int entry, unsigned pressed, inv_command_t* out) {
    if (pressed & (SK_PAD_BIT_B | SK_PAD_BIT_LEFT)) return leave_actions(u);
    if ((pressed & SK_PAD_BIT_UP) && u->offer > 0) {
        --u->offer;
        return INV_UI_CHANGED;
    }
    if ((pressed & SK_PAD_BIT_DOWN) && u->offer + 1 < u->actions) {
        ++u->offer;
        return INV_UI_CHANGED;
    }
    if (pressed & SK_PAD_BIT_A) return run_action(u, entry, out);
    return INV_UI_NOTHING;
}

int inv_ui_pad(inv_ui_t* u, int shown, const int* order, unsigned pressed, inv_command_t* out) {
    int result = INV_UI_NOTHING;
    out->cmd = INV_CMD_NONE;
    if (!u->open) return result;
    const int entry = selected(u, shown, order);
    if ((pressed & (SK_PAD_BIT_LB | SK_PAD_BIT_RB | SK_PAD_BIT_Y)) && u->focus == INV_FOCUS_ACTIONS) leave_actions(u);
    if (pressed & SK_PAD_BIT_LB) result |= set_category(u, u->category - 1);
    if (pressed & SK_PAD_BIT_RB) result |= set_category(u, u->category + 1);
    if (pressed & SK_PAD_BIT_Y) result |= cycle_sort(u);
    if (u->focus == INV_FOCUS_ACTIONS) return result | pad_actions(u, entry, pressed, out);
    if (u->focus == INV_FOCUS_PARTY) return result | pad_party(u, pressed, out);
    return result | pad_grid(u, shown, entry, pressed, out);
}

static void prompt_key(inv_prompt_t* out, int* n, const char* key, const char* action) {
    if (*n < INV_PROMPTS_MAX) out[(*n)++] = (inv_prompt_t){ key, 0, 0, action };
}

static void prompt_pad(inv_prompt_t* out, int* n, int control, int control2, const char* action) {
    if (*n < INV_PROMPTS_MAX) out[(*n)++] = (inv_prompt_t){ NULL, control, control2, action };
}

static int pad_prompts(const inv_ui_t* u, inv_prompt_t* out) {
    int n = 0;
    if (u->focus == INV_FOCUS_ACTIONS) {
        prompt_pad(out, &n, INV_PAD_DPAD, 0, "Choose");
        prompt_pad(out, &n, SK_PAD_A, 0, "Confirm");
        prompt_pad(out, &n, SK_PAD_B, 0, "Back");
        return n;
    }
    const int party = u->focus == INV_FOCUS_PARTY;
    prompt_pad(out, &n, INV_PAD_DPAD, 0, "Move");
    prompt_pad(out, &n, SK_PAD_A, 0, party && u->holding ? "Equip" : "Actions");
    prompt_pad(out, &n, SK_PAD_X, 0, party ? "Backpack" : "Equipment");
    prompt_pad(out, &n, SK_PAD_LB, SK_PAD_RB, "Category");
    prompt_pad(out, &n, SK_PAD_Y, 0, "Sort");
    prompt_pad(out, &n, SK_PAD_B, 0, party ? "Back" : "Close");
    return n;
}

int inv_prompts(const inv_ui_t* u, int pad, inv_prompt_t* out) {
    static const char* const k_offer_keys[INV_OFFERS_MAX] = { "1", "1-2", "1-3", "1-4" };
    int n = 0;
    if (pad) return pad_prompts(u, out);
    if (u->searching) {
        prompt_key(out, &n, "Backspace", "Erase");
        prompt_key(out, &n, "Enter", "Confirm");
        return n;
    }
    prompt_key(out, &n, "Arrows", "Select");
    prompt_key(out, &n, "Enter", u->holding ? "Put here" : "Take");
    if (u->holding) prompt_key(out, &n, "E", "Put at the end");
    prompt_key(out, &n, "D", "Drop");
    if (u->offers > 0) prompt_key(out, &n, k_offer_keys[u->offers < INV_OFFERS_MAX ? u->offers - 1 : INV_OFFERS_MAX - 1], "Action");
    prompt_key(out, &n, "Tab", "Category");
    prompt_key(out, &n, "F", "Search");
    prompt_key(out, &n, "S", "Sort");
    prompt_key(out, &n, "Q/W", "Character");
    prompt_key(out, &n, "G", "Equipment");
    prompt_key(out, &n, "C", "Classic screen");
    prompt_key(out, &n, "Esc", "Close");
    return n;
}

int inv_switch_key(inv_switch_t* k, int down, int repeat) {
    const int press = down && !repeat && !k->held;
    k->held = down != 0;
    return press;
}

void inv_lesson_started(inv_lesson_t* l) {
    if (l->state == INV_LESSON_NONE) l->state = INV_LESSON_WAITING;
}

void inv_lesson_reset(inv_lesson_t* l) {
    if (l->state == INV_LESSON_WAITING) l->state = INV_LESSON_NONE;
}

int inv_lesson_screen_opened(inv_lesson_t* l) {
    if (l->state != INV_LESSON_WAITING) return 0;
    l->state = INV_LESSON_SCREEN;
    return 1;
}

int inv_lesson_screen_closed(inv_lesson_t* l) {
    if (l->state != INV_LESSON_SCREEN) return 0;
    l->state = INV_LESSON_NONE;
    return 1;
}

void inv_notice_offer(inv_notice_t* n) { n->state = 1; }

int inv_notice_step(inv_notice_t* n, uint32_t now, int enabled, int visible, int dismiss) {
    if (!n->state) return 0;
    if (!enabled || dismiss) {
        n->state = 0;
        return 0;
    }
    if (n->state == 1) {
        if (!visible) return 0;
        n->state = 2;
        n->from = now;
    }
    if (now - n->from >= INV_NOTICE_MS) {
        n->state = 0;
        return 0;
    }
    return visible ? (int)(INV_NOTICE_MS - (now - n->from)) : 0;
}

static const inv_hit_t* hit_at(const inv_hits_t* hits, float x, float y) {
    for (int i = hits ? hits->count - 1 : -1; i >= 0; --i) {
        const inv_hit_t* h = &hits->hit[i];
        if (x >= h->x0 && x < h->x1 && y >= h->y0 && y < h->y1) return h;
    }
    return NULL;
}

static int cell_entry(int shown, const int* order, int index) { return index >= 0 && index < shown ? order[index] : -1; }

static int release(inv_ui_t* u, const inv_hit_t* h, int shown, const int* order, inv_command_t* out) {
    const int from = cell_entry(shown, order, u->press);
    const int dragged = u->drag;
    u->press = -1;
    u->drag = 0;
    if (from < 0 || !dragged) return INV_UI_NOTHING;
    if (!h) return INV_UI_CHANGED;
    if (h->kind == INV_HIT_SLOT) return command(out, INV_CMD_EQUIP_TO, from, h->value);
    if (h->kind == INV_HIT_CELL) {
        const int to = cell_entry(shown, order, h->value);
        return to >= 0 && to != from ? command(out, INV_CMD_MOVE, from, to) : INV_UI_CHANGED;
    }
    if (h->kind == INV_HIT_DROP) return command(out, INV_CMD_DROP, from, -1);
    if (h->kind == INV_HIT_HAND) return command(out, INV_CMD_PRIMARY, from, -1);
    if (h->kind == INV_HIT_STORE_END) return command(out, INV_CMD_MOVE, from, -1);
    return INV_UI_CHANGED;
}

int inv_ui_pointer(inv_ui_t* u, const inv_hits_t* hits, int shown, const int* order, int event, float x, float y,
                   inv_command_t* out) {
    out->cmd = INV_CMD_NONE;
    if (!u->open) return INV_UI_NOTHING;
    const inv_hit_t* h = hit_at(hits, x, y);
    switch (event) {
    case INV_POINTER_MOVE: {
        const int hover = h && h->kind == INV_HIT_CELL ? h->value : -1;
        int result = hover != u->hover ? INV_UI_CHANGED : INV_UI_NOTHING;
        u->hover = hover;
        if (u->press >= 0 && !u->drag) {
            const float dx = x - u->press_x, dy = y - u->press_y;
            if (dx * dx + dy * dy >= DRAG_PIXELS * DRAG_PIXELS) {
                u->drag = 1;
                result = INV_UI_CHANGED;
            }
        }
        return result;
    }
    case INV_POINTER_RELEASE: return release(u, h, shown, order, out);
    case INV_POINTER_WHEEL_UP: return move(u, shown, -u->columns);
    case INV_POINTER_WHEEL_DOWN: return move(u, shown, u->columns);
    case INV_POINTER_PRESS: break;
    default: return INV_UI_NOTHING;
    }
    if (!h) return INV_UI_NOTHING;
    u->searching = h->kind == INV_HIT_SEARCH;
    switch (h->kind) {
    case INV_HIT_CELL:
        if (h->value < 0 || h->value >= shown) return INV_UI_NOTHING;
        u->slot = u->offer = -1;
        u->focus = INV_FOCUS_GRID;
        u->cursor = h->value;
        u->press = h->value;
        u->drag = 0;
        u->press_x = x;
        u->press_y = y;
        inv_ui_clamp(u, shown);
        return INV_UI_CHANGED;
    case INV_HIT_TAB: return set_category(u, h->value);
    case INV_HIT_SORT: return cycle_sort(u);
    case INV_HIT_SEARCH: return INV_UI_CHANGED;
    case INV_HIT_PRIMARY: return command(out, INV_CMD_PRIMARY, selected(u, shown, order), -1);
    case INV_HIT_STORE_END: return command(out, INV_CMD_STORE_END, -1, -1);
    case INV_HIT_DROP: return command(out, INV_CMD_DROP, selected(u, shown, order), -1);
    case INV_HIT_CLASSIC: return INV_UI_HIDE;
    case INV_HIT_CLOSE: return command(out, INV_CMD_CLOSE, -1, -1);
    case INV_HIT_SCROLL_UP: return move(u, shown, -u->columns * u->rows);
    case INV_HIT_SCROLL_DOWN: return move(u, shown, u->columns * u->rows);
    case INV_HIT_MEMBER:
        if (h->value < 0 || h->value >= INV_MEMBERS) return INV_UI_NOTHING;
        u->member = h->value;
        u->slot = u->offer = -1;
        u->focus = INV_FOCUS_GRID;
        return INV_UI_CHANGED;
    case INV_HIT_SLOT: {
        const int member = h->value / INV_SLOTS, slot = h->value % INV_SLOTS;
        if (h->value < 0 || member >= INV_MEMBERS) return INV_UI_NOTHING;
        u->party_cursor = h->value;
        if (u->holding) return command(out, INV_CMD_EQUIP_HELD, -1, h->value);
        if (!(u->party >> member & 1)) return INV_UI_NOTHING;
        u->slot = !(u->filled[member] >> slot & 1) || (u->member == member && u->slot == slot) ? -1 : slot;
        u->member = member;
        u->offer = -1;
        u->focus = u->slot < 0 ? INV_FOCUS_GRID : INV_FOCUS_PARTY;
        return INV_UI_CHANGED;
    }
    case INV_HIT_OFFER: return offer(u, h->value, out);
    default: return INV_UI_NOTHING;
    }
}

/* ---- Item Highlight ---- */

static int on_cell(const nav_memory_t* m, uint32_t grid, int width, int x, int y, int item) {
    int at;
    if (!word(m, grid + (uint32_t)(y * width + x) * INV_CELL_BYTES + INV_CELL_ITEMS, &at)) return 0;
    for (int steps = 0; at >= 0 && at < INV_ITEMS_MAX && steps < INV_ITEMS_MAX; ++steps) {
        if (at == item) return 1;
        if (!item_word(m, at, INV_ITEM_NEXT, &at)) return 0;
    }
    return 0;
}

int ih_read(const nav_memory_t* m, int cursor_x, int cursor_y, ih_view_t* out) {
    uint32_t grid = 0, types = 0;
    int count, width, height;
    memset(out, 0, sizeof *out);
    out->hovered = -1;
    if (!m || !m->map || !word(m, INV_DRAWN_COUNT_VA, &count) || count < 0 || count > IH_DRAWN_MAX ||
        !dword(m, INV_GRID_POINTER_VA, &grid) || !grid || !word(m, INV_MAP_WIDTH_VA, &width) ||
        !word(m, INV_MAP_HEIGHT_VA, &height) || width <= 0 || height <= 0 || width * height > 128 * 128)
        return 0;
    if (!dword(m, INV_TYPES_POINTER_VA, &types)) types = 0;
    for (int i = 0; i < count && out->count < IH_MAX; ++i) {
        int item, type, left, right, top, bottom, y, x, duplicate = 0;
        if (!word(m, INV_DRAWN_LIST_VA + 2u * (uint32_t)i, &item) || !item_word(m, item, 0, &type) || type < 0 ||
            type >= INV_TYPES || !item_word(m, item, INV_ITEM_LEFT, &left) || !item_word(m, item, INV_ITEM_RIGHT, &right) ||
            !item_word(m, item, INV_ITEM_TOP, &top) || !item_word(m, item, INV_ITEM_BOTTOM, &bottom) ||
            !item_word(m, item, INV_ITEM_CELL_Y, &y) || !item_word(m, item, INV_ITEM_CELL_X, &x))
            continue;
        if (right - left <= 2 * IH_HIT_PAD - 1 || bottom - top <= 2 * IH_HIT_PAD - 1 || right - left > 2 * 320 || bottom - top > 2 * 200 ||
            right < IH_HIT_PAD || bottom < IH_HIT_PAD || left + IH_HIT_PAD >= 320 || top + IH_HIT_PAD >= 200)
            continue;
        if (x < 0 || y < 0 || x >= width || y >= height || !on_cell(m, grid, width, x, y, item)) continue;
        for (int k = 0; k < out->count; ++k) duplicate |= out->item[k].item == item;
        if (duplicate) continue;
        ih_item_t* h = &out->item[out->count++];
        inv_thing_t t;
        describe(m, types, item, &t);
        h->item = item;
        h->type = type;
        h->x0 = left;
        h->y0 = top;
        h->x1 = right;
        h->y1 = bottom;
        h->sx0 = clamp_int(left + IH_HIT_PAD, 0, 319);
        h->sy0 = clamp_int(top + IH_HIT_PAD, 0, 199);
        h->sx1 = clamp_int(right - IH_HIT_PAD, h->sx0, 319);
        h->sy1 = clamp_int(bottom - IH_HIT_PAD, h->sy0, 199);
        memcpy(h->code, t.code, sizeof h->code);
    }
    for (int i = out->count - 1; cursor_x >= 0 && i >= 0; --i) {
        const ih_item_t* h = &out->item[i];
        const int top = h->y0 < HIT_TOP_LIMIT ? h->y0 : HIT_TOP_LIMIT;
        if (cursor_x >= h->x0 && cursor_x <= h->x1 && cursor_y >= top && cursor_y <= h->y1) {
            out->hovered = i;
            break;
        }
    }
    return 1;
}

void ih_seen_reset(ih_seen_t* s) {
    memset(s, 0, sizeof *s);
    for (int i = 0; i < IH_LEVELS; ++i) s->floor[i].level = -1;
}

static ih_floor_seen_t* floor_of(ih_seen_t* s, int level, int make) {
    ih_floor_seen_t* oldest = &s->floor[0];
    for (int i = 0; i < IH_LEVELS; ++i) {
        ih_floor_seen_t* f = &s->floor[i];
        if (f->level == level) return f;
        if (f->level < 0 || (oldest->level >= 0 && f->used < oldest->used)) oldest = f;
    }
    if (!make) return NULL;
    memset(oldest, 0, sizeof *oldest);
    oldest->level = level;
    return oldest;
}

void ih_seen_note(ih_seen_t* s, int level, const ih_view_t* drawn) {
    if (level < 0 || !drawn || !drawn->count) return;
    ih_floor_seen_t* f = floor_of(s, level, 1);
    f->used = ++s->clock;
    for (int i = 0; i < drawn->count; ++i) {
        const int item = drawn->item[i].item;
        if (item < 0 || item >= INV_ITEMS_MAX) continue;
        f->seen[item >> 3] |= (uint8_t)(1u << (item & 7));
        f->type[item] = (int16_t)drawn->item[i].type;
    }
}

int ih_map_read(const nav_memory_t* m, const ih_seen_t* s, int level, ih_map_t* out) {
    uint32_t grid = 0;
    int width, height;
    out->count = 0;
    const ih_floor_seen_t* f = floor_of((ih_seen_t*)s, level, 0);
    if (!f || !m || !m->map || !dword(m, INV_GRID_POINTER_VA, &grid) || !grid || !word(m, INV_MAP_WIDTH_VA, &width) ||
        !word(m, INV_MAP_HEIGHT_VA, &height) || width <= 0 || height <= 0 || width * height > 128 * 128)
        return 0;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            int at, items = 0;
            if (!word(m, grid + (uint32_t)(y * width + x) * INV_CELL_BYTES + INV_CELL_ITEMS, &at)) return 0;
            for (int steps = 0; at >= 0 && at < INV_ITEMS_MAX && steps < INV_ITEMS_MAX; ++steps) {
                int type;
                if ((f->seen[at >> 3] >> (at & 7) & 1) && item_word(m, at, 0, &type) && type == f->type[at]) ++items;
                if (!item_word(m, at, INV_ITEM_NEXT, &at)) break;
            }
            if (!items || out->count >= IH_MAP_MAX) continue;
            out->cell[out->count].x = (int16_t)x;
            out->cell[out->count].y = (int16_t)y;
            out->cell[out->count].items = (uint8_t)(items > 255 ? 255 : items);
            ++out->count;
        }
    return 1;
}
