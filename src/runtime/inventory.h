/* Modern Inventory and Item Highlight without windows or the guest: the party's items as SK.EXE keeps them, the grid's
 * filters, order, search, keys, pad and pointer, the click codes that drive the original inventory screen (0x4380E3), and
 * the floor items the last rendered frame drew. Guest memory is only read here; every change to the inventory is a click
 * the original screen runs itself (docs/reverse-engineering.md, "Inventory"). */
#ifndef SK_INVENTORY_H
#define SK_INVENTORY_H

#include <stdint.h>

#include "navigation.h"

#ifdef __cplusplus
extern "C" {
#endif

#define INV_ITEMS_VA 0x67E2E0u
#define INV_ITEM_BYTES 0x2F
#define INV_ITEMS_MAX 2000
#define INV_ITEM_CELL_Y 0x06
#define INV_ITEM_CELL_X 0x08
#define INV_ITEM_NEXT 0x18
#define INV_ITEM_STACK 0x1A
#define INV_ITEM_LEFT 0x23 /* the rectangle the last frame drew it in (0x41EABD): left, right, top, bottom */
#define INV_ITEM_RIGHT 0x25
#define INV_ITEM_TOP 0x27
#define INV_ITEM_BOTTOM 0x29
#define INV_BACKPACK_VA 0x69C69Cu
#define INV_BACKPACK_COUNT_VA 0x69C678u
#define INV_BACKPACK_SCROLL_VA 0x69C682u
#define INV_BACKPACK_ROWS_VA 0x69C506u
#define INV_HAND_VA 0x69C6A8u
#define INV_HAND_STATE_VA 0x69C6B4u
#define INV_TYPES_POINTER_VA 0x69A170u
#define INV_TYPE_BYTES 56
#define INV_TYPE_PICTURE 0x0F
#define INV_TYPES 250
#define INV_PARTY_VA 0x69A1E0u
#define INV_MEMBER_BYTES 0x4CF
#define INV_MEMBERS 4
#define INV_SLOTS 6
#define INV_CLICK_CODE_VA 0x69C5E6u
#define INV_DRAWN_COUNT_VA 0x69C47Cu
#define INV_DRAWN_LIST_VA 0x699E64u
#define INV_GRID_POINTER_VA 0x4ECD0Du
#define INV_MAP_HEIGHT_VA 0x69C4F2u
#define INV_MAP_WIDTH_VA 0x69C4F4u
#define INV_CELL_BYTES 21
#define INV_CELL_ITEMS 0x0D
#define INV_SELECTED_VA 0x69C61Eu /* the character the doll shows; -1 none */
#define INV_DOLL_VA 0x69C618u     /* 0x478189 only answers the doll's clicks while it is set */
#define INV_REGION0_VA 0x69BB12u  /* 1: 0x47B14F opens no hand and 0x47C7F5 may take a doll click for a spell */
#define INV_CASTER_VA 0x69C47Eu
#define INV_CASTER_TABLE_VA 0x4EB9A4u
#define INV_SPELL_VA 0x69C893u
#define INV_SPELL_STRIDE 0x91
#define INV_MEMBER_HAND_OPEN 0xD1 /* per hand: 0 to 2; a hand takes or gives only at 2 */
#define INV_MEMBER_CAN_WEAR 0x145

#define INV_LIST_END (-4)
#define INV_HAND_NONE (-5)
#define INV_HAND_HOLDING (-5) /* 0x69C6B4 while the pointer holds an item */
#define INV_HAND_FREE (-7)    /* the only state in which a row click takes */
#define INV_KEY_FIRST 153
#define INV_KEYRING 175

/* The original screen's click codes (its dispatcher at 0x438385 and the table at 0x438049); 1 to rows are the rows. */
enum {
    INV_CODE_SCROLL_UP = 0,   /* at the top, holding: store first */
    INV_CODE_SCROLL_DOWN = 8, /* at the bottom, holding: store last */
    INV_CODE_VIEW = 100,      /* holding: drop in front of the party (0x43AD52) */
    INV_CODE_CLOSE = 200,     /* outside the table, as a click beside the screen; the journal's 53 would open it after closing */
    INV_CODE_HAND = 110,      /* + hand: open it a step, then take or give (0x47B574, 0x47B32A) */
    INV_CODE_PORTRAIT = 116,  /* + member: show the character on the doll (0x478189) */
};
/* The worn slots' codes (0x438664): holding, any of them wears or uses the item (0x47BF3A, 0x47B7FE); empty, it takes. */
#define INV_WORN_SLOTS 4
extern const int inv_worn_code[INV_WORN_SLOTS];
extern const int inv_worn_mask[INV_WORN_SLOTS]; /* 0x4EFAD5: head, neck, torso, legs */
#define INV_CLASS_HAND 0x0017 /* 0x47B32A takes nothing in hand without one of these */
#define INV_CLASS_SWAP 0x0005 /* an occupied hand only swaps for these (0x47B648) */
#define INV_CLASS_SWAP_DRAKE 0x0015
#define INV_DRAKE 7
#define INV_CLASS_USE 0x2020  /* 0x47B7FE gives the item to the character (eat -0x1C, drink -0x1D) */

#define INV_MAX 512
#define INV_NAME_MAX 96
#define INV_CODE_MAX 10
#define INV_SEARCH_MAX 32

typedef enum {
    INV_CAT_ALL,
    INV_CAT_WEAPONS,
    INV_CAT_ARMOR,
    INV_CAT_CONSUMABLES,
    INV_CAT_KEYS,
    INV_CAT_MAGIC,
    INV_CAT_MISC,
    INV_CAT_COUNT
} inv_category_t;

typedef enum { INV_SORT_CATEGORY, INV_SORT_NAME, INV_SORT_ORIGINAL, INV_SORT_COUNT } inv_sort_t;

/* OBJTYPE.DEF word 0: the slot a type fits, as the game's records carry it. */
enum {
    INV_CLASS_WEAPON = 0x0001,
    INV_CLASS_MISSILE = 0x0002,
    INV_CLASS_SHIELD = 0x0004,
    INV_CLASS_SCROLL = 0x0008,
    INV_CLASS_FOOD = 0x0020,
    INV_CLASS_HEAD = 0x0040,
    INV_CLASS_TORSO = 0x0080,
    INV_CLASS_LEGS = 0x0100,
    INV_CLASS_NECK = 0x0200,
    INV_CLASS_RING = 0x0400,
    INV_CLASS_ARTIFACT = 0xA000,
};
enum { INV_SLOT_HAND0, INV_SLOT_HAND1, INV_SLOT_WORN0 };
#define INV_CLASS_WORN (INV_CLASS_SHIELD | INV_CLASS_HEAD | INV_CLASS_TORSO | INV_CLASS_LEGS | INV_CLASS_NECK | INV_CLASS_RING)

typedef struct {
    int item;     /* index into the item table; -1 for none */
    int type;
    int cls;
    int category; /* inv_category_t */
    int picture;  /* the frame of <code>.POJ the game draws it with (OBJTYPE +0x0F); -1 unknown */
    char code[INV_CODE_MAX];
} inv_thing_t;

typedef struct {
    inv_thing_t thing;
    int position; /* place in the backpack list */
    int count;    /* the stack's size */
} inv_entry_t;

typedef struct {
    int valid;
    int consistent;  /* the list's length is the game's count: clicks may index it */
    int count;
    int game_count;
    inv_entry_t entry[INV_MAX];
    inv_thing_t hand;
    int hand_state, scroll, rows;
    int selected, doll, hands_locked, spell_ready;
    struct {
        int present, id, can_wear;
        int hand_open[2];
        inv_thing_t slot[INV_SLOTS]; /* hands at +0x63 and +0x65, worn at +0x33..+0x39 */
    } member[INV_MEMBERS];
    uint32_t signature;
} inv_snapshot_t;

/* The backpack, the hand and the party as the game holds them; 0 (and valid 0) when the list cannot be trusted. */
int inv_read(const nav_memory_t* m, inv_snapshot_t* s);
int inv_category(int type, int cls, const char* code);
int inv_hand_free(const inv_snapshot_t* s);
int inv_hand_holding(const inv_snapshot_t* s);

/* A name for the item type: the game's own text when there is one. */
typedef const char* (*inv_name_fn)(void* user, int type, const char* code);

typedef struct {
    int category;
    int sort;
    char search[INV_SEARCH_MAX];
} inv_filter_t;

/* Indexes of s->entry in the order shown; the game's list is never reordered. Returns how many. */
int inv_view_build(const inv_snapshot_t* s, const inv_filter_t* f, inv_name_fn name, void* user, int* order, int max);
int inv_matches(const char* text, const char* search);

typedef enum { INV_ACT_NONE, INV_ACT_TAKE, INV_ACT_STORE, INV_ACT_DROP, INV_ACT_CLOSE } inv_act_t;

/* Items, not places: a take that empties a record moves every later entry up. */
typedef struct {
    int act;  /* inv_act_t */
    int item; /* TAKE: the entry's item; STORE: the entry it goes before or joins, -1 for the end */
    int type; /* STORE and DROP: the type the hand must hold */
} inv_action_t;

typedef struct {
    int code;
    int scroll; /* the backpack's first row to show before the click; -1 leaves it */
} inv_click_t;

/* The click that makes the action on the screen as it is now; 0 when the game would refuse it or the action no longer
 * fits the state (another item at the place, the hand not as expected). */
int inv_plan(const inv_snapshot_t* s, const inv_action_t* a, inv_click_t* out);

/* An exchange with a character, made with the doll's clicks; each click is chosen against the state the last one left. */
typedef enum { INV_OP_NONE, INV_OP_EQUIP, INV_OP_UNEQUIP, INV_OP_USE, INV_OP_GIVE } inv_op_kind_t;
typedef struct {
    int kind;
    int member, slot; /* EQUIP: where it goes; UNEQUIP and GIVE: where it is; USE: who gets it */
    int to_member;    /* GIVE */
    int item, type;   /* follows the record the hand ends up holding */
    int back_join, back_before; /* a refused item returns to its stack, or before the entry that followed it */
    int took, tried, clicks, returning;
} inv_op_t;

/* STORED: a give ended in the backpack (the item joined a stack there). */
enum { INV_RESULT_NONE, INV_RESULT_DONE, INV_RESULT_REFUSED, INV_RESULT_SPELL, INV_RESULT_STORED, INV_RESULT_FAILED };
#define INV_OP_CLICKS 32

/* Up to two actions run one after the other, each planned against the state the previous one left; or one exchange. */
#define INV_QUEUE_MAX 2
typedef struct {
    inv_action_t step[INV_QUEUE_MAX];
    int count, next;
    inv_op_t op;
    int result; /* inv_result: how the exchange ended */
} inv_queue_t;

/* The actions of the grid's commands: take an entry, store the hand at an entry (merging with a stack of the same type),
 * drop the hand or an entry. 0 when the command does not apply to the state. */
int inv_queue_take(inv_queue_t* q, const inv_snapshot_t* s, int entry);
int inv_queue_store(inv_queue_t* q, const inv_snapshot_t* s, int entry);
int inv_queue_drop(inv_queue_t* q, const inv_snapshot_t* s, int entry);
/* A drag: take `entry`, then store it before `target` (or join its stack); -1 for the end. */
int inv_queue_move(inv_queue_t* q, const inv_snapshot_t* s, int entry, int target);
int inv_queue_close(inv_queue_t* q);
/* The exchanges; 0 when the state does not allow them (the hand must be empty, the doll able to take clicks). */
int inv_queue_equip(inv_queue_t* q, const inv_snapshot_t* s, int entry, int member, int slot);
int inv_queue_unequip(inv_queue_t* q, const inv_snapshot_t* s, int member, int slot);
int inv_queue_use(inv_queue_t* q, const inv_snapshot_t* s, int entry, int member);
int inv_queue_give(inv_queue_t* q, const inv_snapshot_t* s, int member, int slot, int to_member);
int inv_queue_pending(const inv_queue_t* q);
/* The click of the queue's next step against the state now; 0 when nothing is left or the step no longer fits, which
 * empties the queue so a stale step is never clicked later. */
int inv_queue_next(inv_queue_t* q, const inv_snapshot_t* s, inv_click_t* out);

/* The slot a worn item goes to (INV_SLOT_WORN0 + 0..3), as 0x47BF3A picks it; -1 for none. */
int inv_wear_slot(int cls);
int inv_can_hold(const inv_snapshot_t* s, int member, const inv_thing_t* t);
/* 0x47B2CF: the types 0x47B32A takes only with the other hand empty, and never beside another item. */
int inv_two_handed(int type);
/* The type only goes in hand by joining its quiver or bag there (0x4178B3). */
int inv_joins(int holder, int type);
int inv_needs_both_hands(const inv_snapshot_t* s, int member, int hand, const inv_thing_t* t);
/* inv_can_hold for one hand as it is now, by the rules of 0x47B32A and 0x47B648. */
int inv_hand_fits(const inv_snapshot_t* s, int member, int hand, const inv_thing_t* t);
/* An exchange of the item the cursor already holds into a slot of the character the doll shows. */
int inv_queue_equip_held(inv_queue_t* q, const inv_snapshot_t* s, int member, int slot);
int inv_can_wear(const inv_snapshot_t* s, int member, const inv_thing_t* t);
int inv_can_use(const inv_snapshot_t* s, int member, const inv_thing_t* t);

/* What the panel offers for the selected equipped slot, or else for the item the cursor holds or the selected entry. */
#define INV_OFFERS_MAX 4
typedef struct {
    int kind;   /* inv_op_kind_t */
    int member, slot, to_member;
} inv_offer_t;
int inv_offers(const inv_snapshot_t* s, int entry, int member, int slot, inv_offer_t* out);

/* ---- the grid panel ---- */

typedef struct {
    float x, y, w, h;
} inv_rect_t;

/* In lines of text: a grid cell's side, and the party strip's name row and its rows of slots. */
#define INV_CELL_LINES 3.4f
#define INV_PARTY_NAME_LINES 1.4f
#define INV_PARTY_SLOT_ROWS 3
#define INV_PARTY_SLOT_LINES 4.0f
#define INV_FOOTER_LINES 2
#define INV_FOOTER_LINE 1.6f

typedef struct {
    inv_rect_t panel, title, close, tabs, search, sort, classic, grid, party, side, offers, hand, primary, store_end, drop, footer;
    float title_px, text_px, line_px, cell_w, cell_h;
    int columns, rows;
} inv_layout_t;

/* The panel over the game's picture (window pixels) at an interface scale (1, 1.5, 2.25): 0 when it has no room. */
int inv_layout(float x, float y, float w, float h, float scale, inv_layout_t* out);

/* Where the pad is: the grid, the party's slots, or the action list of the selected item or slot. */
enum { INV_FOCUS_GRID, INV_FOCUS_PARTY, INV_FOCUS_ACTIONS };

typedef struct {
    int open;
    int hidden; /* the classic screen was asked for: until the screen closes */
    int category, sort;
    int cursor; /* index into the order */
    int top;    /* first row shown */
    int columns, rows; /* of the last layout */
    int searching;
    char search[INV_SEARCH_MAX];
    int press, drag; /* the cell pressed (-1 none), moved far enough to be a drag */
    float press_x, press_y;
    int hover;
    int member;  /* the character the offers are for; -1 until synced */
    int slot;    /* the selected equipped slot of `member`, -1 for the grid's entry */
    int offer;   /* the action the pad is on (an offer, then Take or Put, then Drop); -1 none */
    int offers;  /* how many offers the panel shows */
    int actions; /* how many actions the pad may pick: the offers, and Take or Put and Drop for an entry */
    int focus, back;  /* INV_FOCUS_*; the region B returns to from the actions */
    int party_cursor; /* member * INV_SLOTS + slot the pad is on in the party strip */
    int holding;      /* the cursor holds an item: a click on a slot equips it */
    int party;   /* bit per present member */
    int filled[INV_MEMBERS]; /* bit per occupied slot */
} inv_ui_t;

enum { INV_UI_NOTHING = 0, INV_UI_CHANGED = 1, INV_UI_COMMAND = 2, INV_UI_HIDE = 4 };

typedef enum {
    INV_CMD_NONE,
    INV_CMD_PRIMARY, /* take the selected entry or store the hand there */
    INV_CMD_STORE_END,
    INV_CMD_DROP,
    INV_CMD_CLOSE,
    INV_CMD_MOVE, /* a drag: from `entry` to `target` */
    INV_CMD_OFFER, /* run offer `entry` */
    INV_CMD_EQUIP_TO,  /* a drag onto a slot: `entry` into `target` (member * INV_SLOTS + slot) */
    INV_CMD_EQUIP_HELD /* a click on a slot while the cursor holds an item: into `target` */
} inv_cmd_t;

typedef struct {
    int cmd;
    int entry;  /* index of s->entry; -1 for the hand */
    int target; /* INV_CMD_MOVE: index of s->entry, or -1 for the end */
} inv_command_t;

void inv_ui_open(inv_ui_t* u);
void inv_ui_close(inv_ui_t* u);
/* How many actions the pad may pick for what is selected: `offers`, plus Take or Put and Drop for an entry. */
void inv_ui_actions(inv_ui_t* u, int offers, int has_entry);
/* Keeps the cursor on the shown entries and its row in view. */
void inv_ui_clamp(inv_ui_t* u, int shown);
/* Follows the party: the character shown on the doll by default, slots that emptied unselected. */
void inv_ui_sync(inv_ui_t* u, const inv_snapshot_t* s);
void inv_ui_filter(const inv_ui_t* u, inv_filter_t* f);
/* Windows virtual keys, as the F10 menu gets them. */
int inv_ui_key(inv_ui_t* u, int shown, const int* order, unsigned vk, int down, int repeat, inv_command_t* out);
/* XInput button bits pressed this tick (PRESENT_PAD_*): the d-pad moves within the grid, the party's slots or the actions
 * and from one region to the next; A opens the actions of the item or slot, or runs the action; B goes back, and closes
 * from the grid; X goes straight to the party's slots and back. */
int inv_ui_pad(inv_ui_t* u, int shown, const int* order, unsigned pressed, inv_command_t* out);

/* What the panel answers now, for the device in use: `key` is a key's name, or the sk_pad_control_t (and the second one
 * beside it) whose name the controller's family gives. All English, for the caller to translate. */
#define INV_PROMPTS_MAX 12
#define INV_PAD_DPAD (-1)
typedef struct {
    const char* key; /* NULL on a controller */
    int control, control2; /* sk_pad_control_t, or INV_PAD_DPAD; control2 0 for none */
    const char* action;
} inv_prompt_t;
int inv_prompts(const inv_ui_t* u, int pad, inv_prompt_t* out);

/* C between the modern and the classic screen: 1 when this event switches. A held key's repeats and its release do not,
 * on whichever screen they arrive. */
typedef struct {
    int held;
} inv_switch_t;
int inv_switch_key(inv_switch_t* k, int down, int repeat);

/* The campaign's first lesson: level01a's cell script (code 410, 0x43F862) opens the inventory by itself the first time
 * it runs. Only that opening stays on the classic screen. */
#define INV_LESSON_LEVEL 15
enum { INV_LESSON_NONE, INV_LESSON_WAITING, INV_LESSON_SCREEN };
typedef struct {
    int state;
} inv_lesson_t;
void inv_lesson_started(inv_lesson_t* l);
void inv_lesson_reset(inv_lesson_t* l);
/* 1 when this opening of the screen is the lesson's. */
int inv_lesson_screen_opened(inv_lesson_t* l);
/* 1, once, when the lesson's opening ends. */
int inv_lesson_screen_closed(inv_lesson_t* l);

#define INV_NOTICE_MS 5000u
typedef struct {
    int state; /* 0 none, 1 waiting for a view to show over, 2 showing */
    uint32_t from;
} inv_notice_t;
void inv_notice_offer(inv_notice_t* n);
/* Milliseconds left to show it, 0 for nothing. `dismiss` (F10, the inventory) and `enabled` 0 end it for good. */
int inv_notice_step(inv_notice_t* n, uint32_t now, int enabled, int visible, int dismiss);

/* Where the last drawn panel can be clicked. */
#define INV_HIT_MAX 256
typedef enum {
    INV_HIT_CELL,
    INV_HIT_TAB,
    INV_HIT_SORT,
    INV_HIT_SEARCH,
    INV_HIT_PRIMARY,
    INV_HIT_STORE_END,
    INV_HIT_DROP,
    INV_HIT_CLASSIC,
    INV_HIT_CLOSE,
    INV_HIT_HAND,
    INV_HIT_SCROLL_UP,
    INV_HIT_SCROLL_DOWN,
    INV_HIT_MEMBER, /* value: the member */
    INV_HIT_SLOT,   /* value: member * INV_SLOTS + slot; empty slots too, as drop targets */
    INV_HIT_OFFER   /* value: the offer */
} inv_hit_kind_t;

typedef struct {
    int kind;
    int value; /* INV_HIT_CELL: index into the order; INV_HIT_TAB: the category */
    float x0, y0, x1, y1;
} inv_hit_t;

typedef struct {
    int count;
    inv_hit_t hit[INV_HIT_MAX];
} inv_hits_t;

enum { INV_POINTER_MOVE, INV_POINTER_PRESS, INV_POINTER_RELEASE, INV_POINTER_WHEEL_UP, INV_POINTER_WHEEL_DOWN };
int inv_ui_pointer(inv_ui_t* u, const inv_hits_t* hits, int shown, const int* order, int event, float x, float y,
                   inv_command_t* out);

/* ---- Item Highlight ---- */

#define IH_MAX 64
#define IH_DRAWN_MAX 200 /* a count past it is not a list the renderer made */

typedef struct {
    int item, type;
    int x0, y0, x1, y1;     /* the game's hit rectangle: frame pixels of the 320x200 picture, inclusive */
    int sx0, sy0, sx1, sy1; /* the sprite's own rectangle, inclusive and inside the picture */
    char code[INV_CODE_MAX];
} ih_item_t;

#define IH_HIT_PAD 5 /* 0x41EABD widens the drawn rectangle by this on every side before storing it */

typedef struct {
    int count;
    ih_item_t item[IH_MAX];
    int hovered; /* index of the item under the cursor, the one a click takes (0x46E140); -1 none */
} ih_view_t;

/* The floor items the last frame drew (0x69C47C, 0x699E64) that are still on their cell: nothing behind a wall, removed
 * or carried. `cursor_x` < 0 when the game shows no cursor over the picture. */
int ih_read(const nav_memory_t* m, int cursor_x, int cursor_y, ih_view_t* out);

/* The floor items the party has seen drawn, per floor, so the minimap shows only those: nothing behind a secret or in
 * a part of the floor not reached yet. */
#define IH_LEVELS 32
#define IH_MAP_MAX 160
typedef struct {
    int level; /* -1 for a free entry */
    uint32_t used;
    uint8_t seen[(INV_ITEMS_MAX + 7) / 8];
    int16_t type[INV_ITEMS_MAX]; /* the type seen, so a slot the game reuses for another item is not shown */
} ih_floor_seen_t;
typedef struct {
    uint32_t clock;
    ih_floor_seen_t floor[IH_LEVELS];
} ih_seen_t;

typedef struct {
    int count;
    struct {
        int16_t x, y;
        uint8_t items;
    } cell[IH_MAP_MAX];
} ih_map_t;

void ih_seen_reset(ih_seen_t* s);
/* Every item of `drawn` on `level` becomes seen; the floor least recently used gives way when all are taken. */
void ih_seen_note(ih_seen_t* s, int level, const ih_view_t* drawn);
/* The cells of the floor's grid holding at least one seen item, one entry per cell, row by row. */
int ih_map_read(const nav_memory_t* m, const ih_seen_t* s, int level, ih_map_t* out);

#ifdef __cplusplus
}
#endif

#endif
