/* Infinite Health: Drake's damage is taken off his health and given back in the same call, so every reaction the game ties
 * to a hit (pain voice, low-health display, scripts) still runs and his health never changes. Infinite Ally Health does
 * the same for the living companions in party slots 1 to 3, independently. Enemies and NPCs are not party records and take
 * damage as before. No Windows or guest memory here but the override in infinite_health.c. */
#ifndef SK_INFINITE_HEALTH_H
#define SK_INFINITE_HEALTH_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    SK_PARTY_RECORDS_VA = 0x69A1E0, /* 4 records of SK_PARTY_RECORD_SIZE, a word id at +0 (-1 empty) */
    SK_PARTY_RECORD_SIZE = 0x4CF,
    SK_PARTY_SLOTS = 4,
    SK_HEALTH_OFFSET = 0x145,
    SK_DRAKE_SLOT = 0,
    SK_DRAKE_ID = 7
};

void sk_infinite_health_set(int on);
int sk_infinite_health_enabled(void);
/* Hits absorbed since the process started. */
unsigned sk_infinite_health_blocked(void);

void sk_infinite_ally_health_set(int on);
int sk_infinite_ally_health_enabled(void);
/* Hits on companions absorbed since the process started. */
unsigned sk_infinite_ally_health_blocked(void);

/* 1 when this hit is Drake's and the cheat is on: `slot` and `damage` as 0x4367A0 receives them, the slot's record id
 * and its current health. A heal (damage <= 0) and a dead character never count. */
int sk_infinite_health_absorbs(int enabled, int slot, int record_id, int damage, int health);

/* 1 when this hit is a living companion's and Infinite Ally Health is on: a party slot after Drake's holding a character
 * other than Drake. A heal, a dead companion and an empty slot never count. */
int sk_infinite_ally_health_absorbs(int enabled, int slot, int record_id, int damage, int health);

/* The override of 0x4367A0 (damage applied to party slot AX, DX points). */
void sk_apply_damage(void (*lifted)(void));

#ifdef __cplusplus
}
#endif

#endif
