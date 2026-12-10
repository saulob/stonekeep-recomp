#include "recomp_types.h"
#include "dos32.h"

#include "hmi_host.h"
#include "host_calls.h"
#include "midi_out.h"

/* The driver slot is reached with a far call: the callee pops return address and CS. */
static void far_return(uint32_t result) {
    g_eax = result;
    g_esp += 8;
}

static uint32_t far_argument(int index) {
    return *(volatile uint32_t*)dos32_mem(g_esp + 8 + 4u * (uint32_t)index);
}

static void midi_callback(void) {
    uint32_t data = far_argument(0);
    uint32_t length = far_argument(2);
    sk_midi_send(dos32_mem(data), length);
    far_return(0);
}

static void install_host_callback(void) {
    *(volatile uint32_t*)dos32_mem(HMI_CALLBACK_POINTER_VA) = HMI_MIDI_CALLBACK_VA;
    *(volatile uint32_t*)dos32_mem(HMI_CALLBACK_POINTER_VA + 4) = HMI_CODE_SELECTOR;
}

/* The built-in driver's setter stores its first argument in the callback cell. The game
 * calls it again with FM instrument data meant for hardware drivers, which must not
 * replace the host callback. */
static void midi_set_callback(void) {
    install_host_callback();
    far_return(0);
}

void sk_hmi_register_host_calls(void) {
    sk_host_call_register(HMI_MIDI_CALLBACK_VA, midi_callback);
    sk_host_call_register(HMI_CALLBACK_SETTER_VA, midi_set_callback);
}

void hmi_midi_init(void (*lifted)(void)) {
    lifted();
}

/* The built-in callback driver takes its target from the +0x14/+0x18 fields of the game's
 * init structure, which hold the FM instrument bank pointer for the hardware drivers. The
 * game installs the callback through its setter only for the hardware boards; with the
 * callback board the cell must be live before the first MIDI message. */
void hmi_midi_driver(void (*lifted)(void)) {
    uint32_t init_structure = *(volatile uint32_t*)dos32_mem(g_esp + 4);
    *(volatile uint32_t*)dos32_mem(init_structure + HMI_INIT_CALLBACK_OFFSET) = HMI_MIDI_CALLBACK_VA;
    *(volatile uint32_t*)dos32_mem(init_structure + HMI_INIT_CALLBACK_OFFSET + 4) = HMI_CODE_SELECTOR;
    install_host_callback();
    g_eax = HMI_BOARD_MIDI_CALLBACK;
    lifted();
}
