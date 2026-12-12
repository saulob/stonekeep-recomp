/* The Graphics card setting: a DXGI adapter (a Vulkan device on Linux) by its label, the first usable adapter when no label matches
 * (Trespasser's jpt_gpu). */
#ifndef SK_GPU_H
#define SK_GPU_H

#ifdef __cplusplus
extern "C" {
#endif

#define SK_GPU_MAX 16
#define SK_GPU_NAME_MAX 128
#define SK_GPU_LABEL_MAX 144

typedef struct {
    char name[SK_GPU_NAME_MAX];   /* the adapter's description; empty: an adapter Direct3D 11 cannot use */
    char label[SK_GPU_LABEL_MAX]; /* what the launcher shows and graphics_card stores: the name, " (2)" for repeats */
} sk_gpu_t;

/* The DXGI adapters in enumeration order: entry i is EnumAdapters1(i). Returns the count, labels assigned. */
int sk_gpu_list(sk_gpu_t* out, int cap);
void sk_gpu_assign_labels(sk_gpu_t* gpus, int count);
/* The index of the usable adapter labelled exactly `request`; -1 when the request is empty or matches none. */
int sk_gpu_find(const sk_gpu_t* gpus, int count, const char* request);
/* The adapter labelled `request`, else the first usable one; -1 only when no adapter is usable. */
int sk_gpu_resolve(const sk_gpu_t* gpus, int count, const char* request);
/* The driver version (UMD) of the adapter labelled `request`, "" when unknown. */
void sk_gpu_driver(const char* request, char* out, int cap);
/* The adapter's dedicated video memory in MiB, 0 when unknown. */
int sk_gpu_memory_mb(const char* request);

#ifndef _WIN32
/* Linux: SDL GPU takes the Vulkan loader's device, so the adapter labelled `request` is chosen through the loader's
 * environment (Mesa's device select layer, NVIDIA's PRIME offload) before the device is made. A selection already in
 * the environment is left alone. `chosen` gets the label that applies. */
void sk_gpu_prepare(const char* request, char* chosen, int cap);
#endif

#ifdef __cplusplus
}
#endif

#endif
