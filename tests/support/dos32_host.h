// The real dos32.c, built into a test and driven through int 21h on files (dos32_host.c).
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void dos_host_start(const char* root);
// 1 when the call failed (carry set); `result` is eax afterwards. Real mode: names and buffers are guest addresses below 64 KB.
int dos_host_call(uint32_t eax, uint32_t ebx, uint32_t ecx, uint32_t edx, uint32_t edi, uint32_t* result);
void dos_host_poke(uint32_t address, const void* bytes, size_t size);
void dos_host_peek(uint32_t address, void* out, size_t size);
unsigned dos_host_file_errors(void);
// The host's nth write or nth close from here fails, once (0: none does), as a full or a failing disk answers.
void dos_host_fail(int write_number, int close_number);
int dos_host_failed(void);

#ifdef __cplusplus
}
#endif
