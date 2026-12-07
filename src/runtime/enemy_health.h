/* Show Enemy Health: the hostile creatures within reach of the party, read from the game's creature table and never written.
 * A creature is in reach when it shares the party's cell or stands in the cell the party faces with no wall or closed
 * door between. The maximum is the class health the game starts a creature with, shown only while the current health does
 * not exceed it. No Windows or Direct3D: guest memory arrives through nav_memory_t. */
#ifndef SK_ENEMY_HEALTH_H
#define SK_ENEMY_HEALTH_H

#include <stdint.h>

#include "navigation.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    EH_ACTORS_VA = 0x6771F8, /* creature table: EH_ACTOR_COUNT records of EH_ACTOR_SIZE */
    EH_ACTOR_COUNT = 0x60,
    EH_ACTOR_SIZE = 0x111,
    EH_ACTOR_TYPE = 0x00,   /* word: index of the type table */
    EH_ACTOR_Y = 0x10,      /* words: the cell */
    EH_ACTOR_X = 0x12,
    EH_ACTOR_STATE = 0x3E,  /* word: -0x30 and -0x2F are dying */
    EH_ACTOR_HEALTH = 0x46, /* word */
    EH_ACTOR_PENDING = 0x62, /* word: damage waiting for the creature's next tick */
    EH_ACTOR_CLASS = 0xD3,  /* word: index of the class table */
    EH_TYPES_VA = 0x4F0E26, /* type table: records of EH_TYPE_SIZE, the name at +0 */
    EH_TYPE_SIZE = 0x52,
    EH_TYPE_NAME = 9,
    EH_TYPE_COUNT = 60,
    EH_CLASSES_VA = 0x4EDCC5, /* class table: records of EH_CLASS_SIZE, the class health at +2 */
    EH_CLASS_SIZE = 0x28,
    EH_CLASS_COUNT = 70,
    EH_MAX = 6,
    EH_NAME_MAX = 12
};

typedef struct {
    int actor;          /* index in the creature table */
    int type;           /* index in the type table */
    int x, y;
    int health;         /* the game's current health, above zero */
    int max_health;     /* the class health, or -1 when it cannot be proven */
    int ahead;          /* 0 in the party's cell, 1 in the cell it faces */
    char name[EH_NAME_MAX];
} eh_enemy_t;

typedef struct {
    int count;
    eh_enemy_t enemy[EH_MAX];
} eh_view_t;

void sk_enemy_health_set(int on);
int sk_enemy_health_enabled(void);

/* 1 for a type of creature that fights the party, from the type table's names; NPCs, companions and bosses are not. */
int eh_type_hostile(int type);
/* The state word of a creature the game is killing. */
int eh_state_dying(int state);

/* The hostile creatures in reach of the party standing at (x, y) facing `direction` on `s`'s level, nearest first. */
void eh_read(const nav_memory_t* memory, const nav_snapshot_t* s, eh_view_t* out);

#ifdef __cplusplus
}
#endif

#endif
