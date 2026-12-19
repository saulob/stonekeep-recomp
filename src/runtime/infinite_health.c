#include "infinite_health.h"

#include <stdatomic.h>

#include "recomp_types.h"
#include "dos32.h"

static atomic_int g_enabled;
static atomic_uint g_blocked;
static atomic_int g_allies_enabled;
static atomic_uint g_allies_blocked;

void sk_infinite_health_set(int on) { atomic_store(&g_enabled, on != 0); }
int sk_infinite_health_enabled(void) { return atomic_load(&g_enabled); }
unsigned sk_infinite_health_blocked(void) { return atomic_load(&g_blocked); }

void sk_infinite_ally_health_set(int on) { atomic_store(&g_allies_enabled, on != 0); }
int sk_infinite_ally_health_enabled(void) { return atomic_load(&g_allies_enabled); }
unsigned sk_infinite_ally_health_blocked(void) { return atomic_load(&g_allies_blocked); }

int sk_infinite_health_absorbs(int enabled, int slot, int record_id, int damage, int health) {
    return enabled && slot == SK_DRAKE_SLOT && record_id == SK_DRAKE_ID && damage > 0 && health > 0;
}

int sk_infinite_ally_health_absorbs(int enabled, int slot, int record_id, int damage, int health) {
    return enabled && slot > SK_DRAKE_SLOT && slot < SK_PARTY_SLOTS && record_id > 0 && record_id != SK_DRAKE_ID &&
           damage > 0 && health > 0;
}

void sk_apply_damage(void (*lifted)(void)) {
    const int slot = (int16_t)g_eax;
    const int damage = (int16_t)g_edx;
    const int drake_on = sk_infinite_health_enabled();
    const int allies_on = sk_infinite_ally_health_enabled();
    if ((!drake_on && !allies_on) || slot < 0 || slot >= SK_PARTY_SLOTS) {
        lifted();
        return;
    }
    const uint32_t record = SK_PARTY_RECORDS_VA + (uint32_t)slot * SK_PARTY_RECORD_SIZE;
    const int record_id = *(int16_t*)dos32_mem(record);
    int16_t* health = (int16_t*)dos32_mem(record + SK_HEALTH_OFFSET);
    const int16_t before = *health;
    atomic_uint* counter;
    if (sk_infinite_health_absorbs(drake_on, slot, record_id, damage, before))
        counter = &g_blocked;
    else if (sk_infinite_ally_health_absorbs(allies_on, slot, record_id, damage, before))
        counter = &g_allies_blocked;
    else {
        lifted();
        return;
    }
    /* The routine subtracts `damage` and kills at zero: lend it the same amount, then put the health back (the item
     * that cancels a hit leaves the loan untouched). */
    *health = (int16_t)(before + damage);
    lifted();
    *health = before;
    atomic_fetch_add(counter, 1u);
}
