/* No Clip in the guest. The party's two step routines, forward 0x4726E3 and backward 0x472A0F (the only code that moves it
 * from the keys, the mouse and the controller), refuse a step by the wall bit of the cell the party leaves; before them the
 * ahead and behind checks 0x472C8B and 0x472E0F ask 0x4028e0 whether an object blocks that side of the cell. The hooks
 * below (tools/run_lift.py CALL_HOOKS and OVERRIDES) turn such a refusal into a step to the next cell the party may stand on
 * (noclip_policy.h). Creature and projectile markers, the cell scripts' own phase 3 answer and every step the game allows
 * stay the game's, so creatures and NPCs still block, doors are never opened and no wall or flag is written. */
#ifndef SK_NOCLIP_H
#define SK_NOCLIP_H

#ifdef __cplusplus
extern "C" {
#endif

enum {
    SK_NC_PARTY_X_VA = 0x69C69A,
    SK_NC_PARTY_Y_VA = 0x69C698,
    SK_NC_FACING_VA = 0x69C6AE, /* 0 north, 1 west, 2 south, 3 east */
    SK_NC_FLOOR_VA = 0x69C6A0,
    SK_NC_MAP_WIDTH_VA = 0x69C4F4,
    SK_NC_MAP_HEIGHT_VA = 0x69C4F2,
    SK_NC_GRID_POINTER_VA = 0x4ECD0D,
    SK_NC_ROW_OFFSETS_VA = 0x699DF8, /* words: cell index of each row's first cell */
    SK_NC_CELL_BYTES = 21,
    SK_NC_CELL_WALLS = 2,
    SK_NC_CELLS_MAX = 54 * 54,
    SK_NC_STEP_X_VA = 0x4EFA2E, /* words by facing: the step the party takes */
    SK_NC_STEP_Y_VA = 0x4EFA36,
    SK_NC_AHEAD_MASK_VA = 0x4EE97E, /* bytes by facing: the wall bit the forward step tests */
    SK_NC_BEHIND_MASK_VA = 0x4EE982, /* the backward step's */
    SK_NC_VIEW_DEPTH_VA = 0x69C5C2, /* word: cells to the first wall ahead (0x403646), -1 when none within five */
    SK_NC_VIEW_LIMIT_VA = 0x69C3FA,
    SK_NC_VIEW_SLIDE_VA = 0x69C5C8, /* word: the depth times eight, the slide animation's table index */
    SK_NC_WALL_KIND_VA = 0x69C4E4 /* word: the door mark of the wall ahead; the forward key opens that door instead of stepping */
};

/* One line for each refusal, recovery and failure the cheat meets (not for repeats of the same one); with `detailed`
 * also for each step it opens. */
void sk_noclip_set_log(void (*log)(const char* line), int detailed);
/* Forgets the last step's plan and the lines already written: a new game, a loaded save, another floor. */
void sk_noclip_reset(void);

/* Right after the wall byte of the party's cell was read (0x472714 forward, 0x472A3A backward; AL = walls). */
void sk_noclip_wall_ahead(void);
void sk_noclip_wall_behind(void);
/* Right after 0x4028e0 answered whether the objects on that side let the party through (0x472C9A, 0x472E27; AX 0 = no). */
void sk_noclip_objects_ahead(void);
void sk_noclip_objects_behind(void);
/* After 0x474904 at the forward key (0x421770): the wall ahead is not opened as a door where No Clip can step through it. */
void sk_noclip_door_gate(void);
/* The overrides of 0x403646 and 0x4039CB, the first routines a step runs once the party's cell changed: they finish a step
 * that crosses solid cells; the second also leaves the view as the game has it when no wall is near. */
void sk_noclip_arrived(void (*lifted)(void));
void sk_noclip_viewed(void (*lifted)(void));

#ifdef __cplusplus
}
#endif

#endif
