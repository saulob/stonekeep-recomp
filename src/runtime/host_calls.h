#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void sk_host_call_register(uint32_t va, void (*fn)(void));
void sk_host_calls_install(uint32_t image_end, uint32_t guest_size);

#ifdef __cplusplus
}
#endif
