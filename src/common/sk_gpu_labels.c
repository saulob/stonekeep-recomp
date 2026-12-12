/* The Graphics card setting's labels and lookups, whatever lists the adapters (sk_gpu.c, sk_gpu_vulkan.c). */
#include "sk_gpu.h"

#include <stdio.h>
#include <string.h>

void sk_gpu_assign_labels(sk_gpu_t* gpus, int count) {
    for (int i = 0; i < count; i++) {
        int same = 1;
        gpus[i].label[0] = 0;
        if (!gpus[i].name[0]) continue;
        for (int j = 0; j < i; j++)
            if (!strcmp(gpus[j].name, gpus[i].name)) same++;
        if (same == 1) snprintf(gpus[i].label, sizeof gpus[i].label, "%s", gpus[i].name);
        else snprintf(gpus[i].label, sizeof gpus[i].label, "%s (%d)", gpus[i].name, same);
    }
}

int sk_gpu_find(const sk_gpu_t* gpus, int count, const char* request) {
    if (!request || !request[0]) return -1;
    for (int i = 0; i < count; i++)
        if (gpus[i].label[0] && !strcmp(gpus[i].label, request)) return i;
    return -1;
}

int sk_gpu_resolve(const sk_gpu_t* gpus, int count, const char* request) {
    const int found = sk_gpu_find(gpus, count, request);
    if (found >= 0) return found;
    for (int i = 0; i < count; i++)
        if (gpus[i].label[0]) return i;
    return -1;
}
