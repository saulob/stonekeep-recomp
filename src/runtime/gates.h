/* What stands between the party and an objective's cells when no route exists: walls the original code opens for an action
 * (a key used on a lock, a wall struck), the pushed walls the forward key walks through, and the cells that move the party
 * elsewhere when it walks forward (warps, some to another floor). Each one is proven by running its cell callbacks under
 * Unicorn on the MAZ grid (tools/unicorn/sk_gates.py, docs/reverse-engineering.md); the plan only reads the snapshot and never
 * writes the game. */
#ifndef SK_GATES_H
#define SK_GATES_H

#include <stdint.h>

#include "navigation.h"
#include "route.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    GT_ACTION_NONE,
    GT_ACTION_USE_KEY,
    GT_ACTION_TAKE_ITEM,
    GT_ACTION_STRIKE, /* attack the wall ahead until it opens, with the gate's item in the attacking hand when it names one */
    GT_ACTION_WARP,   /* walk forward from the stand carrying the warp's items */
    GT_ACTION_DROP_PRIMROSE,
    GT_ACTION_DEFEAT_ICE_QUEEN,
    GT_ACTION_JUMP_PIT,
    GT_ACTION_FALL_PLATE,
    GT_ACTION_CLIMB_LADDER,
    GT_ACTION_RISE_WITH_ORB,
    GT_ACTION_TAKE_PALACE_KEY,
    GT_ACTION_TAKE_DAISY_CHAIN,
    GT_ACTION_TRADE_FOR_CLOVER,
    GT_ACTION_FIND_FIREBOLT,
    GT_ACTION_READ_FIREBOLT,
    GT_ACTION_INSCRIBE_FIREBOLT,
    GT_ACTION_CHARGE_RUNECASTER,
    GT_ACTION_TAKE_CLOVER,
    GT_ACTION_WOLF_BUTTON,
    GT_ACTION_EXTINGUISH_EAGLE_FIRE,
    GT_ACTION_TAKE_WOLF_KEY,
    GT_ACTION_TAKE_EAGLE_KEY,
    GT_ACTION_PALACE_BUTTON,
    GT_ACTION_WAIT_PORTCULLIS,
    GT_ACTION_CROSS_PORTCULLIS,
    GT_ACTION_PLACE_ORB,
    GT_ACTION_TAKE_BACK_ORB,
    GT_ACTION_FIND_ORB,
    GT_ACTION_TAKE_PALACE_SYMBOL,
    GT_ACTION_PLACE_PALACE_SYMBOL,
    GT_ACTION_SHRINK_MARIF,
    GT_ACTION_GET_MIRROR_SHARD,
    GT_ACTION_OPEN_TOWER,
    GT_ACTION_TOWER_STAIRS,
    GT_ACTION_GATEKEEPER_NO,
    GT_ACTION_GATEKEEPER_YES,
    GT_ACTION_GATEKEEPER_TALK,
    GT_ACTION_LEARN_SHRINK,
    GT_ACTION_ARM_CAGE,
    GT_ACTION_CAPTURE_SHADOWKING,
    GT_ACTION_TAKE_RED_EYE,
    GT_ACTION_INSTALL_CYLINDER,
    GT_ACTION_DRAIN_SEWERS,
    GT_ACTION_PLACE_SEWER_STATUE,
    GT_ACTION_TAKE_THROGGI_KEY,
    GT_ACTION_USE_THROGGI_KEY,
    GT_ACTION_OPEN_DOMBUR_GATE,
    GT_ACTION_RESCUE_DOMBUR,
    GT_ACTION_FACE_SHADOWKING,
    GT_ACTION_WAIT_CAGE_RESET,
    GT_ACTION_ASK_FARLI_BARRIER,
    GT_ACTION_TALK_TO_SMITH,
    GT_ACTION_RECOVER_STORED_ITEM,
    GT_ACTION_INSCRIBE_SHRINK,
    GT_ACTION_RECRUIT_FARLI,
    GT_ACTION_FARLI_DOOR,
    GT_ACTION_ASK_CHISEL,
    GT_ACTION_CHISEL_FLINT,
    GT_ACTION_TAKE_CHISEL,
    GT_ACTION_TAKE_FLINT,
    GT_ACTION_TRADE_FLINT,
    GT_ACTION_GET_KEY_HALF,
    GT_ACTION_OFFER_KEY_HALF,
    GT_ACTION_GET_REPAIRED_KEY,
    GT_ACTION_RELEASE_KITCHEN_ANTS,
    GT_ACTION_TAKE_BRONZE_KEY,
    GT_ACTION_TAKE_KHULL_ORBS,
    GT_ACTION_RECOVER_CAGE_SYMBOLS,
    GT_ACTION_COUNT
} gt_action_t;

typedef enum { GT_SOURCE_CARRIER, GT_SOURCE_CHEST, GT_SOURCE_FLOOR } gt_source_t;
typedef enum { GT_PALACE_SYMBOLS, GT_PALACE_MARIF, GT_PALACE_TOWER, GT_PALACE_GATEKEEPER } gt_palace_step_t;

#define GT_STANDS 2
#define GT_WARP_ITEMS 4

typedef struct {
    int8_t level;
    uint8_t kind;                         /* gt_action_t */
    int8_t edge_x, edge_y, edge_dir;      /* the wall the action opens: the cell and its side */
    int8_t stand_x[GT_STANDS], stand_y[GT_STANDS], stand_dir[GT_STANDS]; /* where to act, facing; -1 when unused */
    int16_t item;                         /* the key, or the weapon a struck wall asks for; 0 for any */
} gt_gate_t;

typedef struct {
    int8_t level, x, y, dir;              /* walk forward from (x, y) facing dir */
    int16_t item[GT_WARP_ITEMS];          /* every one carried (party_has); 0 ends the list */
    int8_t to_level, to_x, to_y, to_dir;  /* where the party is then, facing */
} gt_warp_t;

/* A pushed wall the party at (x, y) walks through facing `direction`; `code` is the cell's behaviour script. */
int gt_passage(int level, int x, int y, int direction, int code);
int gt_key_door(const nav_snapshot_t* s, int x, int y, int direction);

int gt_gate_count(void);
const gt_gate_t* gt_gate_at(int index);
int gt_warp_count(void);
const gt_warp_t* gt_warp_at(int index);
/* A floor change a proven warp explains: the party is where one from `from` to `to` puts it. */
int gt_warp_arrives(int from, int to, int x, int y);
/* An item type a gate or a warp asks the party for: the objectives must read party_has for it. */
int gt_item_needed(int type);
/* Where `item` is on a floor: the cell of its chest or of the creature that starts with it; 0 when not proven. */
int gt_item_source(int level, int item, int* x, int* y, int* how);

typedef struct {
    nav_snapshot_t snap;
    route_scratch_t scratch;
    route_t route;
    const route_doors_t* doors;
} gt_work_t;

typedef struct {
    int action;                 /* gt_action_t; GT_ACTION_NONE when no plan was found */
    int gate;                   /* index of the gate for USE_KEY and STRIKE */
    int warp;                   /* index of the warp for WARP */
    int item;                   /* the item to take or to use; 0 when none is named */
    int source;                 /* gt_source_t for TAKE_ITEM */
    route_goals_t goals;        /* where to stand for the action */
    int marker_x, marker_y;     /* what the action is done to */
} gt_plan_t;

/* `target` cannot be reached on the snapshot's floor from the party's cell, or can: returns 1 and fills `out` with the first
 * action that, with the gates and warps proven for the floor, makes it reachable; 0 when the target is reachable already or no
 * proven action helps. `has` is party_has by item type (NULL: nothing held). */
int gt_plan(gt_work_t* w, const nav_snapshot_t* s, const route_goals_t* target, const uint8_t* has, gt_plan_t* out);

/* The first action towards a proven warp from this floor to `level` whose items the party carries: the warp itself when its
 * stand is reachable, else what gt_plan asks first to reach it. 0 when there is none. */
int gt_plan_floor(gt_work_t* w, const nav_snapshot_t* s, int level, const uint8_t* has, gt_plan_t* out);
int gt_plan_pits(gt_work_t* w, const nav_snapshot_t* s, int destination, const uint8_t* has, gt_plan_t* out);
int gt_plan_faerie(gt_work_t* w, const nav_snapshot_t* s, const uint8_t* has, gt_plan_t* out);
int gt_palace_symbol_done(const nav_snapshot_t* s);
int gt_palace_gatekeeper_done(const nav_snapshot_t* s);
int gt_plan_palace(gt_work_t* w, const nav_snapshot_t* s, const uint8_t* has, gt_palace_step_t step, int firebolt_ready,
                   gt_plan_t* out);

/* Text for the log when nothing explains a missing route: cell counts of the party's and the target's regions and what
 * closed doors and gates lie between. */
void gt_diagnose(gt_work_t* w, const nav_snapshot_t* s, const route_goals_t* target, char* out, int cap);

#ifdef __cplusplus
}
#endif

#endif
