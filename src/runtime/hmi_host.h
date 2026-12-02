#pragma once
#include <stdint.h>

#define HMI_MIDI_DRIVER_ARG_BYTES 0x10u
#define HMI_MIDI_CALLBACK_VA 0x7F000000u
#define HMI_BOARD_MIDI_CALLBACK 0xA003u
#define HMI_INIT_CALLBACK_OFFSET 0x14u
#define HMI_CALLBACK_SETTER_VA 0x4C07E0u
#define HMI_CALLBACK_POINTER_VA 0x4FDFEAu
#define HMI_CODE_SELECTOR 0x170u

#ifdef __cplusplus
extern "C" {
#endif
void sk_hmi_register_host_calls(void);
#ifdef __cplusplus
}
#endif
