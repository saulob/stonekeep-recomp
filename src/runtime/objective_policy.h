/* The campaign's objectives without the guest (Trespasser's objective_policy): a table built from SK.EXE and the MAZ files,
 * each objective done by the game's own state (an item the party holds, as SK.EXE's party_has 0x45B0D8 decides, a flag word
 * of the game, or a floor the game has saved on leaving it), the floors' proven stairways, which objective is current, and the texts in the four
 * languages of the game versions. tests/objectives_retail.py checks the table against the retail data. */
#ifndef SK_OBJECTIVE_POLICY_H
#define SK_OBJECTIVE_POLICY_H

#include <stdint.h>

#include "navigation.h"
#include "route.h"

#ifdef __cplusplus
extern "C" {
#endif

#define OB_TYPES 256
#define OB_OBJECTIVES_MAX 64
#define OB_TYPES_PER_TEST 9
#define OB_PLACES_MAX 4

typedef enum { OB_LANG_EN, OB_LANG_PT_BR, OB_LANG_FR, OB_LANG_DE, OB_LANG_COUNT } ob_lang_t;
/* "en-US", "pt-BR", "fr-FR", "de-DE" (config/game_versions.ini); English for anything else. */
ob_lang_t ob_language(const char* tag);

typedef enum { OB_PROVEN, OB_PARTIAL, OB_UNKNOWN } ob_evidence_t;

typedef enum {
    OB_TEST_NONE,
    OB_TEST_HAS_ANY, /* the party holds one of the types */
    OB_TEST_HAS_ALL, /* the party holds every type */
    OB_TEST_VISITED, /* the floor was left (its savegame\<name>.SAV exists) or the party stands on it */
    OB_TEST_FLAG,    /* a word the game keeps in its saves is not zero (ob_flag_t) */
    OB_TEST_LIES     /* never done by itself: the item type to look for on the floor until the other test is done */
} ob_test_kind_t;

/* Words of the game's state that record a one-way event; the item involved may no longer exist. */
typedef enum {
    OB_FLAG_NONE,
    OB_FLAG_JOURNAL, /* 0x69C6AC: set when the diary is picked up, which also frees its item record */
    OB_FLAG_VICTORY,
    OB_FLAG_PALACE_SYMBOLS,
    OB_FLAG_GATEKEEPER,
    OB_FLAG_CAGE_ARMED,
    OB_FLAG_CAGE_RESOLVED,
    OB_FLAG_SEWERS_DRAINED,
    OB_FLAG_DOMBUR,
    OB_FLAG_FARLI,
    OB_FLAG_COUNT
} ob_flag_t;

typedef struct {
    uint8_t kind;
    int16_t value[OB_TYPES_PER_TEST]; /* item types, ended by 0; floors for OB_TEST_VISITED, any of them; the ob_flag_t for OB_TEST_FLAG */
} ob_test_t;

typedef enum {
    OB_PLACE_NONE,
    OB_PLACE_STAND, /* stand on the cell facing `facing`: a stairway */
    OB_PLACE_BESIDE /* face the cell from next to it: an item, a container, a creature */
} ob_place_kind_t;

/* How the item of an OB_PLACE_BESIDE place is there, as the MAZ or the level's init puts it. */
typedef enum {
    OB_HOW_NONE,
    OB_HOW_FLOOR,     /* lying on the cell */
    OB_HOW_CREATED,   /* created on the cell by the level's init */
    OB_HOW_CONTAINER, /* in the container that stands on the cell */
    OB_HOW_CARRIED    /* carried by the creature that starts on the cell, which may move */
} ob_how_t;

typedef struct {
    uint8_t kind, how;
    int8_t x, y, facing;
} ob_place_t;

#define OB_EXIT 0x01u /* done when the next stage's floor is reached: ends its stage */
#define OB_KEEP 0x02u /* needed later: never skipped by its stage ending, current again on its own floor */

typedef struct {
    const char* id;
    int stage;
    int level; /* the floor the places are on; the floor to reach for one without places */
    unsigned flags;
    ob_evidence_t evidence;
    ob_test_t done[2]; /* either */
    ob_place_t place[OB_PLACES_MAX];
} ob_objective_t;

int ob_count(void);
const ob_objective_t* ob_at(int index);
int ob_index_of(const char* id);
/* The floor whose proven warp (gates.h) is the only way to the objective's places; -1 when its floor's stairways lead there. */
int ob_entry(int index);

typedef struct {
    int level;              /* the floor the party stands on */
    uint32_t visited;       /* floors left this campaign, one bit each */
    uint8_t has[OB_TYPES];  /* party_has for the types ob_type_needed names */
    uint8_t flag[OB_FLAG_COUNT];
} ob_facts_t;

/* The item types the table asks party_has about. */
int ob_type_needed(int type);
int ob_test_passes(const ob_test_t* t, const ob_facts_t* f);
int ob_done(int index, const ob_facts_t* f);

/* ---- floors */

typedef struct {
    int8_t from, x, y, facing; /* stand here facing that way */
    int8_t to, arrive_x, arrive_y; /* -1: where it arrives is not proven */
    ob_evidence_t evidence;
} ob_stairway_t;

int ob_stairway_count(void);
const ob_stairway_t* ob_stairway_at(int index);
/* The first floor on the shortest chain of proven stairways from one floor to another; -1 when none is known. */
int ob_next_floor(int from, int to);
/* A floor change the stairways explain: the party arrived where one of them leads. 0 means a load or a new game. */
int ob_floor_change_proven(int from, int to, int x, int y);
/* The game's file name of a floor ("level01a"), for its savegame\<name>.SAV. */
const char* ob_floor_file(int level);

/* ---- progress */

#define OB_RECENT 4
#define OB_PENDING 8

enum { OB_NOTICE_NONE, OB_NOTICE_UPDATED, OB_NOTICE_COMPLETED };

typedef struct {
    int ready;
    uint64_t done; /* latched while play goes on: an item used up stays done, a load starts again from the game's state */
    int current;   /* -1 when no objective is known */
    int recent[OB_RECENT], recent_count;  /* the latest done, newest first */
    int notice[2];                        /* OB_NOTICE_*, shown in order */
    uint32_t notice_serial, serial;       /* serial changes with current or done */
    int completed;                        /* the objective notice[0] completed, -1 for none */
} ob_tracker_t;

void ob_tracker_reset(ob_tracker_t* t);
/* The current objective for the facts: the first not done of the first stage whose exit is not done, unless one marked
 * OB_KEEP of an ended stage waits on this floor. */
int ob_select(uint64_t done, int level);
/* New facts. `quiet` after a load or a new game: everything is taken from the facts again and nothing is announced.
 * 1 when the current objective or what is done changed. */
int ob_track(ob_tracker_t* t, const ob_facts_t* f, int quiet);
/* Objectives marked OB_KEEP of ended stages still not done; returns how many were written. */
int ob_pending(const ob_tracker_t* t, int* out, int max);

/* ---- where to go on this floor */

/* Where the items an objective asks for are now, from the game's item table, which holds the current floor's items and the
 * party's: a floor item heads, or follows in, its cell's list (cell +0x0D, then item +0x18). */
typedef enum {
    OB_LIVE_UNKNOWN,   /* not read: the table's places stand */
    OB_LIVE_ON_FLOOR,  /* lying on cells of this floor */
    OB_LIVE_OFF_CELLS, /* on this floor on no cell: in a container or carried */
    OB_LIVE_ABSENT     /* not on this floor: not created yet, or taken elsewhere */
} ob_live_state_t;

typedef struct {
    int state;
    int objective;       /* what was looked for, on which floor's map */
    int level;
    uint32_t map_serial;
    int count;           /* cells, for OB_LIVE_ON_FLOOR */
    int8_t x[OB_PLACES_MAX], y[OB_PLACES_MAX];
    int carried;         /* the cells are where living creatures stand that carry the item */
    int container;
    int saved_floor;
    int8_t saved_x, saved_y;
} ob_live_t;

typedef enum {
    OB_GOAL_NONE,    /* no objective */
    OB_GOAL_HERE,    /* the objective's own places on this floor */
    OB_GOAL_STAIRS,  /* the stairways towards the objective's floor */
    OB_GOAL_UNKNOWN, /* no known place or way: explore */
    OB_GOAL_ACTION   /* the objective's place has no route: the first proven action towards it (gates.h) */
} ob_goal_kind_t;

/* Why a goal has no cells. */
typedef enum {
    OB_REASON_NONE,
    OB_REASON_NO_OBJECTIVE,
    OB_REASON_NOT_ON_FLOOR, /* the item table has none: not created yet, or taken elsewhere */
    OB_REASON_HIDDEN,       /* on this floor in a container or carried, and no proven place holds it */
    OB_REASON_NO_PLACE,     /* no place is known for the objective */
    OB_REASON_NO_STAIRWAY,  /* no chain of proven stairways leads to the objective's floor */
    OB_REASON_NO_STAND,     /* no open cell to stand on at the places, on this grid */
    OB_REASON_COUNT
} ob_reason_t;

typedef struct {
    ob_goal_kind_t kind;
    ob_reason_t reason;
    int live;           /* the places come from the item table */
    int how;            /* ob_how_t of the marker's place */
    int action;         /* gt_action_t for OB_GOAL_ACTION */
    int item;           /* the item type the action names; 0 for none */
    int via;            /* the next floor for OB_GOAL_STAIRS */
    route_goals_t goals;
    int marker_x, marker_y;
} ob_goal_t;

/* The goal cells of objective `index` on the snapshot's floor. `live` (may be NULL) counts only when it was read for this
 * objective on this map: then an item lying on the floor is found where it lies, and one that is not is looked for only
 * where it can be off the cells. */
void ob_goal(int index, const nav_snapshot_t* s, const ob_live_t* live, ob_goal_t* out);
/* The stairways of the snapshot's floor towards `level`, as ob_goal gives them for an objective on that floor. */
void ob_goal_floor(int level, const nav_snapshot_t* s, ob_goal_t* out);
/* "not on this floor", ... for the log. */
const char* ob_reason_text(ob_reason_t reason);

/* ---- texts, UTF-8 */

typedef enum {
    OB_TEXT_UPDATED,
    OB_TEXT_COMPLETED,
    OB_TEXT_PANEL_TITLE,
    OB_TEXT_OBJECTIVE,
    OB_TEXT_DONE_LIST,
    OB_TEXT_PENDING_LIST,
    OB_TEXT_NO_ROUTE,
    OB_TEXT_HERE,
    OB_TEXT_STAIRS,
    OB_TEXT_EXPLORE,
    OB_TEXT_NONE,
    OB_TEXT_DOOR,
    OB_TEXT_LOCKED,
    OB_TEXT_UNEXPLORED,
    OB_TEXT_STEP,
    OB_TEXT_STEPS,
    OB_TEXT_HELP,
    OB_TEXT_WHY_ABSENT,
    OB_TEXT_WHY_HELD,
    OB_TEXT_WHY_STAND,
    OB_TEXT_ACTION_PUSH,
    OB_TEXT_ACTION_KEY,
    OB_TEXT_ACTION_TAKE,
    OB_TEXT_ACTION_THEN,
    OB_TEXT_ACTION_TAKE_CHEST,
    OB_TEXT_ACTION_STRIKE,
    OB_TEXT_ACTION_STRIKE_ITEM,
    OB_TEXT_ACTION_WARP,
    OB_TEXT_ACTION_WARP_ITEM,
    OB_TEXT_ACTION_TAKE_PRIMROSE,
    OB_TEXT_ACTION_DROP_PRIMROSE,
    OB_TEXT_ACTION_DEFEAT_ICE_QUEEN,
    OB_TEXT_ACTION_JUMP_PIT,
    OB_TEXT_ACTION_FALL_PLATE,
    OB_TEXT_ACTION_CLIMB_LADDER,
    OB_TEXT_ACTION_RISE_WITH_ORB,
    OB_TEXT_ACTION_TAKE_PALACE_KEY,
    OB_TEXT_ACTION_TAKE_DAISY_CHAIN,
    OB_TEXT_ACTION_TRADE_FOR_CLOVER,
    OB_TEXT_ACTION_FIND_FIREBOLT,
    OB_TEXT_ACTION_READ_FIREBOLT,
    OB_TEXT_ACTION_INSCRIBE_FIREBOLT,
    OB_TEXT_ACTION_CHARGE_RUNECASTER,
    OB_TEXT_ACTION_TAKE_CLOVER,
    OB_TEXT_ACTION_WOLF_BUTTON,
    OB_TEXT_ACTION_EXTINGUISH_EAGLE_FIRE,
    OB_TEXT_ACTION_TAKE_WOLF_KEY,
    OB_TEXT_ACTION_TAKE_EAGLE_KEY,
    OB_TEXT_ACTION_PALACE_BUTTON,
    OB_TEXT_ACTION_PLACE_ORB,
    OB_TEXT_ACTION_TAKE_BACK_ORB,
    OB_TEXT_ACTION_FIND_ORB,
    OB_TEXT_ACTION_WAIT_PORTCULLIS,
    OB_TEXT_ACTION_CROSS_PORTCULLIS,
    OB_TEXT_ACTION_TAKE_PALACE_SYMBOL,
    OB_TEXT_ACTION_PLACE_PALACE_SYMBOL,
    OB_TEXT_ACTION_SHRINK_MARIF,
    OB_TEXT_ACTION_GET_MIRROR_SHARD,
    OB_TEXT_ACTION_OPEN_TOWER,
    OB_TEXT_ACTION_TOWER_STAIRS,
    OB_TEXT_ACTION_GATEKEEPER_NO,
    OB_TEXT_ACTION_GATEKEEPER_YES,
    OB_TEXT_ACTION_GATEKEEPER_TALK,
    OB_TEXT_ACTION_USE_MIRROR_SHARD,
    OB_TEXT_ACTION_LEARN_SHRINK,
    OB_TEXT_ACTION_ARM_CAGE,
    OB_TEXT_ACTION_CAPTURE_SHADOWKING,
    OB_TEXT_ACTION_TAKE_RED_EYE,
    OB_TEXT_ACTION_INSTALL_CYLINDER,
    OB_TEXT_ACTION_DRAIN_SEWERS,
    OB_TEXT_ACTION_PLACE_SEWER_STATUE,
    OB_TEXT_ACTION_TAKE_THROGGI_KEY,
    OB_TEXT_ACTION_USE_THROGGI_KEY,
    OB_TEXT_ACTION_OPEN_DOMBUR_GATE,
    OB_TEXT_ACTION_RESCUE_DOMBUR,
    OB_TEXT_ACTION_FACE_SHADOWKING,
    OB_TEXT_ACTION_WAIT_CAGE_RESET,
    OB_TEXT_ACTION_ASK_FARLI_BARRIER,
    OB_TEXT_ACTION_TALK_TO_SMITH,
    OB_TEXT_ACTION_RECOVER_STORED_ITEM,
    OB_TEXT_ACTION_INSCRIBE_SHRINK,
    OB_TEXT_ACTION_RECRUIT_FARLI,
    OB_TEXT_ACTION_FARLI_DOOR,
    OB_TEXT_ACTION_ASK_CHISEL,
    OB_TEXT_ACTION_CHISEL_FLINT,
    OB_TEXT_ACTION_TAKE_CHISEL,
    OB_TEXT_ACTION_TAKE_FLINT,
    OB_TEXT_ACTION_TRADE_FLINT,
    OB_TEXT_ACTION_GET_KEY_HALF,
    OB_TEXT_ACTION_OFFER_KEY_HALF,
    OB_TEXT_ACTION_GET_REPAIRED_KEY,
    OB_TEXT_ACTION_RELEASE_KITCHEN_ANTS,
    OB_TEXT_ACTION_TAKE_BRONZE_KEY,
    OB_TEXT_ACTION_TAKE_KHULL_ORBS,
    OB_TEXT_ACTION_RECOVER_CAGE_SYMBOLS,
    OB_TEXT_CAMPAIGN_COMPLETE,
    OB_TEXT_COUNT
} ob_text_t;

const char* ob_text(ob_text_t text, ob_lang_t lang);
const char* ob_title(int index, ob_lang_t lang);
const char* ob_instruction(int index, ob_lang_t lang);
const char* ob_orb_name(int type, ob_lang_t lang);
/* "1 step", "12 steps" in the language. */
void ob_format_steps(int steps, ob_lang_t lang, char* out, int cap);
/* What to tell the player when the goal has no cells: what is missing for `reason`, then to explore; `brief` leaves the
 * explore line out when there is something more specific to say, and is the one line of the HUD. */
void ob_goal_help(ob_reason_t reason, ob_lang_t lang, int brief, char* out, int cap);

#ifdef __cplusplus
}
#endif

#endif
