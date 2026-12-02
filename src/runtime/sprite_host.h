#pragma once
#include <stdint.h>

#include "dos32.h"

void sk_sprite_configure(uint32_t image_end, uint32_t guest_size);
dos32_resolve_fn sk_sprite_resolve(uint32_t va);
