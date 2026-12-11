/* No Clip without the guest: where one step of the party may end when the game's own tests refuse it. The party only ever
 * stands on a cell inside the floor that is not solid rock (cell byte 0 bit 0x10, the loader's padding row and column
 * included); a refused step is opened only toward the first such cell along the step's direction, across at most
 * NC_CROSS_MAX solid cells. A step the game allows is never touched, so the cheat only adds moves. */
#ifndef SK_NOCLIP_POLICY_H
#define SK_NOCLIP_POLICY_H

#ifdef __cplusplus
extern "C" {
#endif

enum { NC_CELL_SOLID = 0x10, NC_CROSS_MAX = 8 };

typedef struct {
    int width, height;
    /* Byte 0 of the cell at (x, y); only called inside the floor. */
    int (*flags)(void* context, int x, int y);
    void* context;
} nc_map_t;

typedef enum {
    NC_ORIGINAL, /* the game's own answer stands */
    NC_OPEN,     /* the step goes on, ending `cells` cells away */
    NC_REFUSE    /* the step must not happen although the game's tests allow it */
} nc_action_t;

typedef enum {
    NC_WHY_OFF,         /* cheat off and the party on a valid cell */
    NC_WHY_FREE,        /* nothing refused the step */
    NC_WHY_WALL,        /* a refused step ends on the next cell */
    NC_WHY_SOLID,       /* a refused step crosses solid cells to the next valid one */
    NC_WHY_LIMIT,       /* a refused step has no valid cell within reach: the game's refusal stands */
    NC_WHY_RECOVER,     /* the party is on an invalid cell and the step leads out of it */
    NC_WHY_STUCK        /* the party is on an invalid cell and this direction leads nowhere */
} nc_why_t;

typedef struct {
    nc_action_t action;
    nc_why_t why;
    int cells; /* NC_OPEN: how many cells the step covers, at least 1 */
} nc_plan_t;

/* 1 when the party may stand on (x, y). */
int nc_cell_valid(const nc_map_t* map, int x, int y);

/* One step from (x, y) in `direction` (0 north, 1 west, 2 south, 3 east, as the game keeps it). `refused` is 1 when the
 * game's own test of this step says no. With the cheat off the plan changes anything only for a party on an invalid
 * cell (a save written elsewhere), which may leave it in any direction and never go deeper into it. */
nc_plan_t nc_plan(const nc_map_t* map, int enabled, int x, int y, int direction, int refused);

/* The setting, read from any thread. */
void nc_set(int on);
int nc_enabled(void);

typedef struct {
    unsigned walls;      /* steps through a wall onto the next cell */
    unsigned solids;     /* steps across solid cells */
    unsigned limits;     /* refused steps with no valid cell in reach */
    unsigned recoveries; /* steps out of an invalid cell */
    unsigned stuck;      /* steps refused inside an invalid cell */
} nc_stats_t;

void nc_count(const nc_plan_t* plan);
nc_stats_t nc_stats(void);
void nc_stats_reset(void);

#ifdef __cplusplus
}
#endif

#endif
