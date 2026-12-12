/* Damage Multiplier: Drake's damage to hostile creatures is scaled once per hit, after the game applied armor and
 * resistance, at the point where 0x4156C2 hands the sum to 0x4359B0 (the creature's pending word). Who struck is known
 * only inside Drake's three entry points (melee 0x415607, projectile 0x464FB0, effect impact 0x495DC0).
 *
 * Unarmed Damage: an empty-handed punch at a hostile creature takes the components of Drake's starting weapon from the
 * game's own 0x41554E (one call, one roll) and a punch armor still reduces to nothing deals 1; the multiplier then
 * scales that damage once. */
#ifndef SK_DAMAGE_MULTIPLIER_H
#define SK_DAMAGE_MULTIPLIER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    SK_MULTIPLIER_MAX = 100,
    SK_PENDING_MAX = 32767,        /* the pending damage word is read as signed */
    SK_PROJECTILES_VA = 0x6980F0,  /* effect records of SK_PROJECTILE_SIZE */
    SK_PROJECTILE_SIZE = 0x66,
    SK_PROJECTILES_MAX = 128,
    SK_PROJECTILE_OWNER_KIND = 0x4F, /* word: 1 for a party member */
    SK_PROJECTILE_OWNER_SLOT = 0x51, /* word */
    SK_OWNER_PARTY = 1,
    SK_ITEM_TYPES_VA = 0x4ED785,   /* item type records of SK_ITEM_TYPE_SIZE: a word id at +0, -1 ends the table */
    SK_ITEM_TYPE_SIZE = 0x1C,
    SK_ITEM_TYPES_MAX = 256,
    SK_ITEM_PERCENT = 0xA,         /* three words: the share of the power each component takes */
    SK_FIST_RECORD_VA = 0x4ED785,  /* the record an empty hand holds: the table's first, id SK_FIST_ID */
    SK_FIST_ID = -1000,
    SK_STARTER_WEAPON_ID = 62,     /* the weapon Drake starts with: 1-4 damage, all of it in the third component */
    SK_PARTY_HAND_POINTERS = 0x105, /* in a party record: a pointer to the type record of each hand */
    SK_HANDS = 2,
    SK_PUNCH_MINIMUM = 1,
    SK_TYPE_IMMUNE = 0x2D,          /* the creature type 0x4156C2 answers 0 for before anything else */
    SK_ARMOR_OFFSET = 0x1A,         /* class record: three armor words; SK_ARMOR_OFFSET_ALT with the other selector */
    SK_ARMOR_OFFSET_ALT = 0x20
};

typedef struct {
    unsigned attacks;        /* Drake's attacks the game resolved: melee swings and projectile or effect impacts */
    unsigned hits;           /* of them, hits that left damage on a creature */
    unsigned no_damage;      /* hits armor or resistance reduced to nothing */
    unsigned scaled;         /* hits the multiplier changed */
    unsigned protected_hits; /* hits on a creature the multiplier leaves alone */
    unsigned lethal;         /* hits that took the creature's health to zero or below */
    unsigned punches;        /* empty-hand punches Unarmed Damage resolved with the weapon's components */
    unsigned punches_benefited; /* of them, punches that dealt more than the game would have */
    unsigned punch_minimum;  /* of them, punches armor reduced to nothing that dealt 1 */
    unsigned applied;        /* creatures whose queued damage the game's tick has taken off since */
    uint64_t applied_damage; /* what the tick took off their health */
    uint64_t damage;         /* what the game would have dealt */
    uint64_t extra;          /* what the multiplier added */
} sk_combat_stats_t;

void sk_damage_multiplier_set(int factor);
int sk_damage_multiplier(void);
void sk_unarmed_damage_set(int on);
int sk_unarmed_damage_enabled(void);
/* The factor a settings key names: 1, 2, 4, 6, 10 or 100; anything else is 1. */
int sk_damage_multiplier_parse(const char* key);

/* The damage the creature receives: `damage` times `factor`, never so much that the pending word (`pending` already
 * waiting) leaves 0..SK_PENDING_MAX; a creature with no room left is dead on its next tick anyway. 0 stays 0, and
 * a factor of 1 is the damage. */
int sk_damage_scaled(int factor, int damage, int pending);

/* 1 when a hit on this creature may be scaled: a hostile type, alive and not already dying. */
int sk_damage_target_ok(int type, int health, int state);
/* 1 when the effect record's owner is Drake: a party member, slot 0, whose record holds his id. */
int sk_damage_owner_is_drake(int kind, int slot, int record_id);

/* 1 when the type record a hand holds is the fist an empty hand holds. Nothing else counts as unarmed: not a held item,
 * not a weapon. */
int sk_hand_is_fist(uint32_t type_record);
/* A punch's damage before the multiplier: `armored` is what the game left after armor; a punch the weapon's components
 * give (`base` > 0) that armor reduced to nothing is SK_PUNCH_MINIMUM. */
int sk_punch_damage(int base, int armored);
/* What 0x4156C2 leaves of three melee components against three armor words (word 1 takes component 1, word 0 takes
 * component 2, word 2 takes component 3); 0 for the immune creature type. Diagnostics only. */
int sk_punch_armored(const int components[3], int type, const int armor[3]);

/* One line for each Drake hit, until the log is full; NULL for none. */
void sk_combat_set_log(void (*log)(const char* line));
sk_combat_stats_t sk_combat_stats(void);
void sk_combat_reset(void);

/* The overrides (tools/run_lift.py OVERRIDES): `lifted` is the game's own routine. */
void sk_party_melee(void (*lifted)(void));       /* 0x415607, AX = party slot */
void sk_projectile_hit(void (*lifted)(void));    /* 0x464FB0, AX = effect record */
void sk_effect_impact(void (*lifted)(void));     /* 0x495DC0, the first stack word = effect index */
void sk_monster_damage(void (*lifted)(void));    /* 0x4359B0, AX = creature, DX = damage */
void sk_melee_components(void (*lifted)(void));  /* 0x41554E, AX = party slot, DX = hand: the swing's components */
void sk_monster_strike(void (*lifted)(void));    /* 0x4156C2, AX = creature, DX = armor set: observed, not changed */
/* Once a frame: reports the damage the creature's tick took off the creatures Drake hit. */
void sk_combat_poll(void);
/* The latest Drake attack and hit as one line, for the crash report. */
void sk_combat_describe_last(char* out, size_t size);

#ifdef __cplusplus
}
#endif

#endif
