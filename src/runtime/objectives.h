/* The objectives against the running game: SK.EXE's party_has (0x45B0D8) over guest memory, the floors the game has saved on
 * leaving them (savegame\<name>.SAV: a new game and a load remove them all, a load then copies its slot's), and the tracker
 * fed from both on the game thread at a retrace, published as one snapshot to the presenter. Guest memory is only read and
 * no file is written. No Windows. */
#ifndef SK_OBJECTIVES_H
#define SK_OBJECTIVES_H

#include <stdint.h>

#include "navigation.h"
#include "gates.h"
#include "objective_policy.h"
#include "waypoint.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The item table (2000 records of 0x2F bytes, saved in gameinfo.sav) and what the party holds. */
#define OB_ITEMS_VA 0x67E2E0u
#define OB_ITEMS_MAX 2000
#define OB_ITEM_BYTES 0x2F
#define OB_ITEM_NEXT 0x18          /* the next item of a list */
#define OB_ITEM_Y 0x06             /* the cell of an item on the floor; -1 elsewhere */
#define OB_ITEM_X 0x08
#define OB_CREATURES_VA 0x6771F8u   /* the creature table: 0x60 records of 0x111, the cell at +0x10 (y) and +0x12 (x), health at +0x46 */
#define OB_CREATURE_BYTES 0x111
#define OB_CREATURES 0x60
#define OB_CREATURE_ITEMS 0x36      /* the first item of the list a creature carries (linked by OB_ITEM_NEXT), -1 for none */
#define OB_CELL_ITEMS 0x0D         /* a cell's first floor item, -1 for none */
#define OB_CELL_OBJECTS 0x11
#define OB_OBJECTS_VA 0x695210u
#define OB_OBJECTS_MAX 250
#define OB_OBJECT_BYTES 0x30
#define OB_OBJECT_NEXT 0x10
#define OB_OBJECT_ITEMS 0x22
#define OB_HAND_VA 0x69C6A8u       /* the item in the pointer's hand; -5 for none */
#define OB_BACKPACK_VA 0x69C69Cu   /* the backpack list's first item; -4 for none */
#define OB_JOURNAL_VA 0x69C6ACu    /* the diary's flag: nonzero once it was picked up (0x4239F1, 0x46DC29); saved and loaded, zero in a new game */
#define OB_PARTY_VA 0x69A1E0u
#define OB_MEMBER_BYTES 0x4CF
#define OB_MEMBERS 4
#define OB_KEYRING_TYPE 175
#define OB_KEY_FIRST 153
#define OB_KEY_LAST 174
#define OB_KEY_HIGH 169             /* keys from here keep their bit in the keyring's second word */
#define OB_KEY_MASKS_LOW_VA 0x4ECA8Bu
#define OB_KEY_MASKS_HIGH_VA 0x4ECA6Bu

/* SK.EXE's party_has: 1 when the hand, the backpack or a member's hands or worn items hold the type (keys also on a keyring),
 * 0 when not, -1 when guest memory could not be read. */
int ob_party_has(const nav_memory_t* m, int type);

typedef struct {
    uint8_t known, learned, has_scroll, has_caster, charged, ready;
} ob_spell_t;

typedef struct {
    ob_spell_t spell;
    ob_live_t scroll;
} ob_spell_goal_t;

typedef struct {
    ob_live_t chain, clover;
    int reveal_troll;
} ob_faerie_t;

typedef struct {
    ob_live_t part;
    uint8_t flint, halves;
} ob_smith_t;

typedef struct {
    uint8_t known, placed, correct, next, victory;
} ob_altar_t;

ob_spell_t ob_read_firebolt(const nav_memory_t* m, const uint8_t* has);

typedef int (*ob_exists_fn)(void* user, const char* file_name);
typedef uint32_t (*ob_read_floor_fn)(void* user, const char* file_name, uint8_t* out, uint32_t capacity);
typedef int (*ob_read_mms_fn)(void* user, int level, const char* resource, uint8_t header[7]);
typedef struct {
    ob_exists_fn exists; /* savegame\<file_name> is there */
    void* user;
    ob_read_floor_fn read;
    ob_read_mms_fn read_mms;
} ob_files_t;

/* The floors with a savegame\<name>.SAV, one bit each. */
uint32_t ob_visited_floors(const ob_files_t* files);

/* A floor change, or a change of the saved floors, as play makes it: through a proven stairway, with only the floor just
 * left newly saved. Anything else is a load or a new game, except the grid of the floor just reached rewritten in place
 * after its floor word (nav_snapshot_t.rewritten). */
int ob_change_is_play(int from, int to, int x, int y, uint32_t visited_before, uint32_t visited_after);

/* Where the items objective `index` asks for and the party lacks (`f`) are on the snapshot's floor. OB_LIVE_UNKNOWN for an
 * objective of another floor or without items, or when guest memory could not be read. */
void ob_locate(const nav_memory_t* m, const nav_snapshot_t* nav, const ob_facts_t* f, int index, ob_live_t* out);

/* Retraces between reads of what the party holds, and between checks of the saved floors; reads between looks for the
 * current objective's items, which are also looked for at once when the objective, the floor or the party's items change. */
#define OB_READ_INTERVAL 8
#define OB_FILES_INTERVAL 280
#define OB_LOCATE_READS 4

typedef enum { OB_WHY_START, OB_WHY_PLAY, OB_WHY_FLOOR, OB_WHY_LOAD } ob_why_t;

typedef struct {
    uint32_t reads, file_checks, changes, loads, locates, moves;
} ob_stats_t;

typedef struct {
    ob_tracker_t track;
    int have;
    int level, x, y;
    int left; /* the floor the last floor change by play left, -1 for none */
    uint32_t map_serial, cells_serial;
    int visited_cells;
    uint32_t visited;
    uint32_t since_read, since_files, since_locate;
    uint8_t has[OB_TYPES];
    uint8_t flag[OB_FLAG_COUNT];
    ob_spell_t firebolt;
    ob_spell_goal_t shrink;
    ob_faerie_t faerie;
    ob_smith_t smith;
    ob_altar_t altar;
    ob_live_t live, afri_key, cage_symbols, caster; /* `caster`: a Runecaster a learned spell still needs */
    int saved_item_floor;
    int8_t saved_item_x, saved_item_y;
    uint8_t saved_item_carried;
    uint32_t live_serial; /* changes with `live` */
    int pinned;           /* an objective + 1 the evidence tool holds current; 0 follows the tracker */
    ob_stats_t stats;
} ob_source_t;

void ob_source_reset(ob_source_t* s);
/* One retrace with a valid snapshot: 1 when the objectives changed and should be published; `why` says what changed them.
 * A change of `live` alone shows in live_serial. */
int ob_source_update(ob_source_t* s, const nav_snapshot_t* nav, const nav_memory_t* m, const ob_files_t* files, ob_why_t* why);

/* What the presenter shows. */
typedef struct {
    int ready;
    uint32_t serial, notice_serial;
    int level;
    int current;
    int notice[2];
    int completed;
    int recent[OB_RECENT], recent_count;
    int pending[OB_PENDING], pending_count;
    ob_live_t live, afri_key, cage_symbols, caster;
    uint32_t live_serial;
    uint8_t has[OB_TYPES]; /* party_has for the types the table and the gates ask about */
    uint8_t dombur, farli;
    ob_spell_t firebolt;
    ob_spell_goal_t shrink;
    ob_faerie_t faerie;
    ob_smith_t smith;
    ob_altar_t altar;
} ob_view_t;

void ob_view_from(const ob_source_t* s, ob_view_t* out);
void ob_publish(const ob_view_t* v);
void ob_acquire(ob_view_t* out);

/* The presenter's goal for the view: worked out again when the objective, the map, the cells or where its items are change
 * (cheap: a few cells), never cached as unknown past one of them. The waypoint is aimed at it, or cleared. */
typedef struct {
    uint32_t serial, map_serial, cells_serial, live_serial;
    int current, x, y, facing, unlock;
    uint8_t has[OB_TYPES];
    ob_spell_t firebolt;
    ob_goal_t goal;
    gt_work_t work;
} ob_aim_t;

void ob_aim_reset(ob_aim_t* a);
/* 1 when the goal is new or changed: worth a line in the log. */
int ob_aim(ob_aim_t* a, const ob_view_t* v, const nav_snapshot_t* s, wp_state_t* w);

#ifdef __cplusplus
}
#endif

#endif
