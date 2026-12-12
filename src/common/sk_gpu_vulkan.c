/* The Graphics card setting on Linux: the Vulkan physical devices, through libvulkan.so.1 loaded at run time, so a
 * machine without Vulkan lists none and the presenter falls back as on Windows without Direct3D. */
#include "sk_gpu.h"

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char name[SK_GPU_NAME_MAX];
    uint32_t vendor, device, driver, api;
    uint64_t memory;
    int cpu;
} device_info_t;

static int env_set(const char* name) {
    const char* v = getenv(name);
    return v && v[0];
}

/* Every device the loader reports, in its order; software rasterisers keep an empty name, as WARP does on Windows. */
static int enumerate(device_info_t* out, int cap) {
    void* lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return 0;
    PFN_vkGetInstanceProcAddr get = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr");
    PFN_vkCreateInstance create = get ? (PFN_vkCreateInstance)get(NULL, "vkCreateInstance") : NULL;
    int count = 0;
    VkInstance instance = VK_NULL_HANDLE;
    VkApplicationInfo app;
    VkInstanceCreateInfo info;
    memset(&app, 0, sizeof app);
    memset(&info, 0, sizeof info);
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "Stonekeep Recompiled";
    app.apiVersion = VK_API_VERSION_1_0;
    info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    info.pApplicationInfo = &app;
    if (create && create(&info, NULL, &instance) == VK_SUCCESS) {
        PFN_vkEnumeratePhysicalDevices list = (PFN_vkEnumeratePhysicalDevices)get(instance, "vkEnumeratePhysicalDevices");
        PFN_vkGetPhysicalDeviceProperties props =
            (PFN_vkGetPhysicalDeviceProperties)get(instance, "vkGetPhysicalDeviceProperties");
        PFN_vkGetPhysicalDeviceMemoryProperties memory =
            (PFN_vkGetPhysicalDeviceMemoryProperties)get(instance, "vkGetPhysicalDeviceMemoryProperties");
        PFN_vkDestroyInstance destroy = (PFN_vkDestroyInstance)get(instance, "vkDestroyInstance");
        VkPhysicalDevice devices[SK_GPU_MAX];
        uint32_t n = SK_GPU_MAX;
        if (list && props && memory && list(instance, &n, devices) >= 0) {
            for (uint32_t i = 0; i < n && count < cap; i++) {
                VkPhysicalDeviceProperties p;
                VkPhysicalDeviceMemoryProperties m;
                device_info_t* d = &out[count++];
                memset(d, 0, sizeof *d);
                props(devices[i], &p);
                memory(devices[i], &m);
                d->vendor = p.vendorID;
                d->device = p.deviceID;
                d->driver = p.driverVersion;
                d->api = p.apiVersion;
                d->cpu = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
                for (uint32_t h = 0; h < m.memoryHeapCount; h++)
                    if (m.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) d->memory += m.memoryHeaps[h].size;
                if (!d->cpu && (p.apiVersion >> 22) >= 1) {
                    snprintf(d->name, sizeof d->name, "%s", p.deviceName);
                    for (size_t len = strlen(d->name); len && d->name[len - 1] == ' '; len--) d->name[len - 1] = 0;
                }
            }
        }
        if (destroy) destroy(instance, NULL);
    }
    dlclose(lib);
    return count;
}

int sk_gpu_list(sk_gpu_t* out, int cap) {
    device_info_t devices[SK_GPU_MAX];
    const int count = enumerate(devices, cap < SK_GPU_MAX ? cap : SK_GPU_MAX);
    for (int i = 0; i < count; i++) snprintf(out[i].name, sizeof out[i].name, "%s", devices[i].name);
    sk_gpu_assign_labels(out, count);
    return count;
}

static int find_device(const char* request, device_info_t* found, char* label, int cap) {
    device_info_t devices[SK_GPU_MAX];
    sk_gpu_t gpus[SK_GPU_MAX];
    const int count = enumerate(devices, SK_GPU_MAX);
    for (int i = 0; i < count; i++) snprintf(gpus[i].name, sizeof gpus[i].name, "%s", devices[i].name);
    sk_gpu_assign_labels(gpus, count);
    const int index = sk_gpu_resolve(gpus, count, request);
    if (index < 0) return -1;
    *found = devices[index];
    if (label && cap > 0) snprintf(label, (size_t)cap, "%s", gpus[index].label);
    return index;
}

/* Mesa and NVIDIA encode the driver version differently; anything else reads as Vulkan's own packing. */
void sk_gpu_driver(const char* request, char* out, int cap) {
    device_info_t d;
    if (!out || cap <= 0) return;
    out[0] = 0;
    if (find_device(request, &d, NULL, 0) < 0) return;
    if (d.vendor == 0x10DE)
        snprintf(out, (size_t)cap, "%u.%u.%u", d.driver >> 22, (d.driver >> 14) & 0xFF, (d.driver >> 6) & 0xFF);
    else
        snprintf(out, (size_t)cap, "%u.%u.%u", d.driver >> 22, (d.driver >> 12) & 0x3FF,
                 d.driver & 0xFFF);
}

int sk_gpu_memory_mb(const char* request) {
    device_info_t d;
    return find_device(request, &d, NULL, 0) >= 0 ? (int)(d.memory / (1024 * 1024)) : 0;
}

void sk_gpu_prepare(const char* request, char* chosen, int cap) {
    device_info_t d;
    if (chosen && cap > 0) chosen[0] = 0;
    if (env_set("MESA_VK_DEVICE_SELECT") || env_set("DRI_PRIME") || env_set("__NV_PRIME_RENDER_OFFLOAD") ||
        env_set("VK_LOADER_DEVICE_SELECT"))
        return;
    const int index = find_device(request, &d, chosen, cap);
    if (index <= 0 || !request || !request[0]) return; /* the loader's first device is already the default */
    char select[32];
    snprintf(select, sizeof select, "%04x:%04x", d.vendor, d.device);
    setenv("MESA_VK_DEVICE_SELECT", select, 1);
    setenv("MESA_VK_DEVICE_SELECT_FORCE_DEFAULT_DEVICE", "1", 1);
    if (d.vendor == 0x10DE) {
        setenv("__NV_PRIME_RENDER_OFFLOAD", "1", 1);
        setenv("__VK_LAYER_NV_optimus", "NVIDIA_only", 1);
    }
    fprintf(stderr, "[gpu] graphics card \"%s\" selected through the Vulkan loader (%s)\n", chosen ? chosen : request, select);
}
