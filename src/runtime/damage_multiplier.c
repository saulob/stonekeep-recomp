#include "damage_multiplier.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dos32.h"
#include "enemy_health.h"
#include "infinite_health.h"
#include "recomp_types.h"

enum { LOG_LINES_MAX = 120 };

typedef struct {
    int active;
    int have;
    int slot, hand, monster;
    int selector;
    int fist[3];
    int base;
} punch_t;

enum { OPEN_MAX = 8, OPEN_POLLS_MAX = 900 };

typedef struct {
    int monster, type, queued, before;
    unsigned polls;
} open_hit_t;

static atomic_int g_factor = 1;
static atomic_int g_unarmed;
static int g_drake; /* the game thread's: a Drake attack is being resolved */
static open_hit_t g_open[OPEN_MAX];
static char g_last[200] = "none yet"; /* the latest attack and hit, for the crash report */
static punch_t g_punch;
static void (*g_log)(const char*);
static unsigned g_logged;
static sk_combat_stats_t g_stats;
static atomic_flag g_stats_lock = ATOMIC_FLAG_INIT;

static void lock(void) {
    while (atomic_flag_test_and_set_explicit(&g_stats_lock, memory_order_acquire)) {
    }
}
static void unlock(void) { atomic_flag_clear_explicit(&g_stats_lock, memory_order_release); }

static const int k_allowed[] = { 1, 2, 4, 6, 10, 100 };

static int allowed(long factor) {
    for (size_t i = 0; i < sizeof k_allowed / sizeof k_allowed[0]; ++i)
        if (factor == k_allowed[i]) return 1;
    return 0;
}

void sk_damage_multiplier_set(int factor) { atomic_store(&g_factor, allowed(factor) ? factor : 1); }
int sk_damage_multiplier(void) { return atomic_load(&g_factor); }
void sk_unarmed_damage_set(int on) { atomic_store(&g_unarmed, on ? 1 : 0); }
int sk_unarmed_damage_enabled(void) { return atomic_load(&g_unarmed); }

int sk_hand_is_fist(uint32_t type_record) { return type_record == SK_FIST_RECORD_VA; }

int sk_punch_damage(int base, int armored) {
    if (armored < 0) armored = 0;
    return base > 0 && armored < SK_PUNCH_MINIMUM ? SK_PUNCH_MINIMUM : armored;
}

int sk_damage_multiplier_parse(const char* key) {
    char* end = NULL;
    const long value = key ? strtol(key, &end, 10) : 0;
    return key && end != key && !*end && allowed(value) ? (int)value : 1;
}

int sk_damage_scaled(int factor, int damage, int pending) {
    if (damage <= 0 || factor <= 1) return damage;
    if (factor > SK_MULTIPLIER_MAX) factor = SK_MULTIPLIER_MAX;
    const int64_t wanted = (int64_t)damage * factor;
    const int64_t room = (int64_t)SK_PENDING_MAX - (pending > 0 ? pending : 0);
    return (int)(wanted < room ? wanted : room);
}

int sk_damage_target_ok(int type, int health, int state) { return eh_type_hostile(type) && health > 0 && !eh_state_dying(state); }

int sk_damage_owner_is_drake(int kind, int slot, int record_id) {
    return kind == SK_OWNER_PARTY && slot == SK_DRAKE_SLOT && record_id == SK_DRAKE_ID;
}

void sk_combat_set_log(void (*log)(const char* line)) { g_log = log; }

sk_combat_stats_t sk_combat_stats(void) {
    lock();
    const sk_combat_stats_t copy = g_stats;
    unlock();
    return copy;
}

void sk_combat_reset(void) {
    lock();
    g_stats = (sk_combat_stats_t){ 0 };
    g_logged = 0;
    memset(g_open, 0, sizeof g_open);
    snprintf(g_last, sizeof g_last, "none yet");
    unlock();
}

static int16_t guest_word(uint32_t va) { return *(const int16_t*)dos32_mem(va); }

static int party_is_drake(int slot) {
    return slot >= 0 && slot < SK_PARTY_SLOTS &&
           sk_damage_owner_is_drake(SK_OWNER_PARTY, slot, guest_word(SK_PARTY_RECORDS_VA + (uint32_t)slot * SK_PARTY_RECORD_SIZE));
}

static uint32_t guest_dword(uint32_t va) {
    uint32_t v;
    memcpy(&v, dos32_mem(va), sizeof v);
    return v;
}

static void set_dword(uint32_t va, uint32_t v) { memcpy(dos32_mem(va), &v, sizeof v); }

static uint32_t hand_pointer_va(int slot, int hand) {
    return SK_PARTY_RECORDS_VA + (uint32_t)slot * SK_PARTY_RECORD_SIZE + SK_PARTY_HAND_POINTERS + (uint32_t)hand * 4;
}

static int percents_are(uint32_t record, int a, int b, int c) {
    return guest_word(record + SK_ITEM_PERCENT) == a && guest_word(record + SK_ITEM_PERCENT + 2) == b &&
           guest_word(record + SK_ITEM_PERCENT + 4) == c;
}

/* Drake's starting weapon record, 0 unless the table holds the shapes the cheat relies on: the fist all in component 1
 * and the weapon all in component 3, so the same roll gives both the same power. */
static uint32_t starter_record(void) {
    if (guest_word(SK_FIST_RECORD_VA) != SK_FIST_ID || !percents_are(SK_FIST_RECORD_VA, 100, 0, 0)) return 0;
    for (int i = 0; i < SK_ITEM_TYPES_MAX; ++i) {
        const uint32_t record = SK_ITEM_TYPES_VA + (uint32_t)i * SK_ITEM_TYPE_SIZE;
        const int id = guest_word(record);
        if (id == SK_STARTER_WEAPON_ID) return percents_are(record, 0, 0, 100) ? record : 0;
        if (id == -1) break;
    }
    return 0;
}

static int punch_target_ok(int monster) {
    if (monster < 0 || monster >= EH_ACTOR_COUNT) return 0;
    const uint32_t actor = EH_ACTORS_VA + (uint32_t)monster * EH_ACTOR_SIZE;
    return sk_damage_target_ok(guest_word(actor + EH_ACTOR_TYPE), guest_word(actor + EH_ACTOR_HEALTH), guest_word(actor + EH_ACTOR_STATE));
}

int sk_punch_armored(const int components[3], int type, const int armor[3]) {
    if (type == SK_TYPE_IMMUNE) return 0;
    const int left[3] = { components[0] - armor[1], components[1] - armor[0], components[2] - armor[2] };
    int sum = 0;
    for (int i = 0; i < 3; ++i) sum += left[i] > 0 ? left[i] : 0;
    return sum;
}

static void attack(int drake, void (*lifted)(void)) {
    const int before = g_drake;
    g_drake = drake;
    if (drake) {
        lock();
        g_stats.attacks++;
        unlock();
    }
    lifted();
    g_drake = before;
}

void sk_party_melee(void (*lifted)(void)) {
    const int slot = (int16_t)g_eax, hand = (int16_t)g_edx, monster = (int16_t)g_ebx;
    const int drake = party_is_drake(slot);
    const punch_t outer = g_punch;
    g_punch = (punch_t){ 0 };
    if (drake && sk_unarmed_damage_enabled() && hand >= 0 && hand < SK_HANDS && punch_target_ok(monster) &&
        sk_hand_is_fist(guest_dword(hand_pointer_va(slot, hand))) && starter_record()) {
        g_punch.active = 1;
        g_punch.slot = slot;
        g_punch.hand = hand;
        g_punch.monster = monster;
    }
    if (drake) {
        lock();
        snprintf(g_last, sizeof g_last, "melee slot %d hand %d enemy %d, unarmed punch %s, Damage Multiplier %dx", slot, hand, monster,
                 g_punch.active ? "armed" : "not armed", sk_damage_multiplier());
        unlock();
    }
    attack(drake, lifted);
    g_punch = outer;
}

/* The weapon's components come from one run of the game's own routine with the starting weapon's record in the hand; the
 * fist's, for the log, follow from the same power. The hand holds the fist again before the swing goes on. */
static int effect_is_drake(uint32_t record) {
    if (record < SK_PROJECTILES_VA || (record - SK_PROJECTILES_VA) % SK_PROJECTILE_SIZE ||
        (record - SK_PROJECTILES_VA) / SK_PROJECTILE_SIZE >= SK_PROJECTILES_MAX)
        return 0;
    return guest_word(record + SK_PROJECTILE_OWNER_KIND) == SK_OWNER_PARTY &&
           party_is_drake(guest_word(record + SK_PROJECTILE_OWNER_SLOT));
}

void sk_projectile_hit(void (*lifted)(void)) { attack(effect_is_drake(g_eax), lifted); }

void sk_effect_impact(void (*lifted)(void)) {
    const int index = (int16_t)guest_word(g_esp + 4);
    attack(index >= 0 && index < SK_PROJECTILES_MAX && effect_is_drake(SK_PROJECTILES_VA + (uint32_t)index * SK_PROJECTILE_SIZE), lifted);
}

void sk_melee_components(void (*lifted)(void)) {
    if (!g_punch.active || g_punch.have || (int16_t)g_eax != g_punch.slot || (int16_t)g_edx != g_punch.hand) {
        lifted();
        return;
    }
    const uint32_t out[3] = { g_ebx, g_ecx, guest_dword(g_esp + 4) };
    const uint32_t pointer_va = hand_pointer_va(g_punch.slot, g_punch.hand), fist = guest_dword(pointer_va);
    set_dword(pointer_va, starter_record());
    lifted();
    set_dword(pointer_va, fist);
    const int power = guest_word(out[2]);
    for (int i = 0; i < 3; ++i) g_punch.fist[i] = (power * guest_word(SK_FIST_RECORD_VA + SK_ITEM_PERCENT + 2 * (uint32_t)i) + 50) / 100;
    g_punch.base = guest_word(out[0]) + guest_word(out[1]) + guest_word(out[2]);
    g_punch.have = 1;
}

void sk_monster_strike(void (*lifted)(void)) {
    if (g_punch.active && g_punch.have && (int16_t)g_eax == g_punch.monster) g_punch.selector = (int16_t)g_edx;
    lifted();
}

static int original_punch(const punch_t* punch, uint32_t actor) {
    const uint32_t armor_va = EH_CLASSES_VA + (uint32_t)guest_word(actor + EH_ACTOR_CLASS) * EH_CLASS_SIZE +
                              (punch->selector ? SK_ARMOR_OFFSET_ALT : SK_ARMOR_OFFSET);
    const int armor[3] = { guest_word(armor_va), guest_word(armor_va + 2), guest_word(armor_va + 4) };
    return sk_punch_armored(punch->fist, guest_word(actor + EH_ACTOR_TYPE), armor);
}

static void creature_name(int type, char name[EH_NAME_MAX]) {
    const uint8_t* t = dos32_mem(EH_TYPES_VA + (uint32_t)type * EH_TYPE_SIZE);
    int n = 0;
    for (; n < EH_NAME_MAX - 1 && n < EH_TYPE_NAME && t[n] >= 0x20 && t[n] < 0x7F; ++n)
        name[n] = (char)(n && t[n] >= 'A' && t[n] <= 'Z' ? t[n] + 32 : t[n]);
    name[n] = 0;
}

static void emit(const char* line) {
    if (!g_log || g_logged >= LOG_LINES_MAX) return;
    g_logged++;
    g_log(line);
}

static void note_queued(int monster, int type, int damage, int factor, int final, int before, int after, const punch_t* punch, int original,
                        int armored, int minimum) {
    char line[256], name[EH_NAME_MAX];
    if (!g_log) return;
    creature_name(type, name);
    if (punch)
        snprintf(line, sizeof line,
                 "combat: enemy %d, %s, unarmed punch: original %d, cheat base %d, after armor %d, minimum %s, x%d = %d, HP %d -> %d queued",
                 monster, name, original, punch->base, armored, minimum ? "applied" : "no", factor, final, before, after);
    else if (factor > 1 && final != damage)
        snprintf(line, sizeof line, "combat: enemy %d, %s, damage %d x%d = %d, HP %d -> %d queued", monster, name, damage, factor, final, before, after);
    else
        snprintf(line, sizeof line, "combat: enemy %d, %s, damage %d, HP %d -> %d queued", monster, name, damage, before, after);
    emit(line);
}

static void open_hit(int monster, int type, int queued, int before) {
    for (int i = 0; i < OPEN_MAX; ++i)
        if (g_open[i].queued && g_open[i].monster == monster) {
            g_open[i].queued += queued;
            return;
        }
    for (int i = 0; i < OPEN_MAX; ++i)
        if (!g_open[i].queued) {
            g_open[i] = (open_hit_t){ monster, type, queued, before, 0 };
            return;
        }
}

void sk_combat_describe_last(char* out, size_t size) {
    if (!out || !size) return;
    /* No lock: a crash report must not wait for the spin lock a faulting thread may hold; a torn line is still text. */
    snprintf(out, size, "%.*s", (int)sizeof g_last - 1, g_last);
}

void sk_combat_poll(void) {
    for (int i = 0; i < OPEN_MAX; ++i) {
        open_hit_t* hit = &g_open[i];
        if (!hit->queued) continue;
        const uint32_t actor = EH_ACTORS_VA + (uint32_t)hit->monster * EH_ACTOR_SIZE;
        if (guest_word(actor + EH_ACTOR_PENDING) > 0 && ++hit->polls < OPEN_POLLS_MAX) continue;
        const int health = guest_word(actor + EH_ACTOR_HEALTH), type = (int16_t)guest_word(actor + EH_ACTOR_TYPE);
        /* The game frees a dead creature's record with type -1 and the template's health of 100 (0x466030). */
        const char* fate = type == -1 ? ", record freed by the game (creature gone)"
                         : type != hit->type ? ", record now holds another creature (this one is gone)"
                         : health > hit->before ? ", health went up (healed or restored, not damage)" : "";
        const int gone = type == -1 || type != hit->type;
        const int now = gone ? 0 : health > 0 ? health : 0;
        const int taken = hit->before > now && !(health > hit->before && !gone) ? hit->before - now : 0;
        lock();
        g_stats.applied++;
        g_stats.applied_damage += (uint64_t)taken;
        unlock();
        if (g_log) {
            char line[200], name[EH_NAME_MAX];
            creature_name(hit->type, name);
            snprintf(line, sizeof line, "combat: enemy %d, %s, applied by the game: HP %d -> %d (queued %d)%s", hit->monster, name, hit->before, now,
                     hit->queued, fate);
            emit(line);
        }
        hit->queued = 0;
    }
}

void sk_monster_damage(void (*lifted)(void)) {
    const int monster = (int16_t)g_eax, damage = (int16_t)g_edx;
    if (!g_drake || monster < 0 || monster >= EH_ACTOR_COUNT) {
        lifted();
        return;
    }
    const uint32_t actor = EH_ACTORS_VA + (uint32_t)monster * EH_ACTOR_SIZE;
    const int type = guest_word(actor + EH_ACTOR_TYPE), health = guest_word(actor + EH_ACTOR_HEALTH);
    const int pending = guest_word(actor + EH_ACTOR_PENDING);
    const int ok = sk_damage_target_ok(type, health, guest_word(actor + EH_ACTOR_STATE));
    const int punch = ok && g_punch.active && g_punch.have && monster == g_punch.monster;
    const int base = punch ? sk_punch_damage(g_punch.base, damage) : damage;
    const int minimum = base != damage;
    const int original = punch ? original_punch(&g_punch, actor) : damage;
    int final = base;
    lock();
    if (base <= 0) {
        g_stats.no_damage++;
    } else if (!ok) {
        g_stats.protected_hits++;
    } else {
        final = sk_damage_scaled(sk_damage_multiplier(), base, pending);
        g_stats.hits++;
        g_stats.damage += (uint64_t)base;
        g_stats.extra += final > base ? (uint64_t)(final - base) : 0;
        g_stats.scaled += final != base;
        g_stats.lethal += health - pending - final <= 0;
        if (punch) {
            g_stats.punches++;
            g_stats.punches_benefited += base > original;
            g_stats.punch_minimum += minimum;
        }
    }
    snprintf(g_last, sizeof g_last, "hit enemy %d: damage %d, base %d, queued %d, pending %d, HP %d, %s", monster, damage, base, final,
             pending, health, punch ? "unarmed punch" : "other attack");
    unlock();
    if (base > 0 && ok) {
        const int before = health > pending ? health - pending : 0;
        note_queued(monster, type, base, sk_damage_multiplier(), final, before, before > final ? before - final : 0, punch ? &g_punch : NULL,
                    original, damage, minimum);
        open_hit(monster, type, final, health);
    }
    if (final != damage) g_edx = (uint32_t)(int32_t)final;
    lifted();
}
