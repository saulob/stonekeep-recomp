#define COBJMACROS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "sk_gpu.h"

#include <d3d11.h>
#include <dxgi.h>
#include <stdio.h>
#include <string.h>

static const D3D_FEATURE_LEVEL k_levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };

static void adapter_name(IDXGIAdapter1* adapter, char* name) {
    DXGI_ADAPTER_DESC1 desc;
    size_t n;
    name[0] = 0;
    if (FAILED(IDXGIAdapter1_GetDesc1(adapter, &desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) return;
    /* No device and no context: Direct3D only answers whether one could be created. */
    if (FAILED(D3D11CreateDevice((IDXGIAdapter*)adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, k_levels,
                                 sizeof k_levels / sizeof k_levels[0], D3D11_SDK_VERSION, NULL, NULL, NULL)))
        return;
    if (!WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name, SK_GPU_NAME_MAX, NULL, NULL)) name[0] = 0;
    for (n = strlen(name); n && name[n - 1] == ' '; n--) name[n - 1] = 0;
}

int sk_gpu_list(sk_gpu_t* out, int cap) {
    IDXGIFactory1* factory = NULL;
    IDXGIAdapter1* adapter = NULL;
    int count = 0;
    if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void**)&factory))) return 0;
    while (count < cap && SUCCEEDED(IDXGIFactory1_EnumAdapters1(factory, (UINT)count, &adapter))) {
        adapter_name(adapter, out[count++].name);
        IDXGIAdapter1_Release(adapter);
    }
    IDXGIFactory1_Release(factory);
    sk_gpu_assign_labels(out, count);
    return count;
}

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

typedef struct {
    char label[SK_GPU_LABEL_MAX];
    char driver[48];
    int memory_mb;
} adapter_info_t;

static void adapter_info(IDXGIAdapter1* adapter, adapter_info_t* info) {
    DXGI_ADAPTER_DESC1 desc;
    LARGE_INTEGER umd;
    info->driver[0] = 0;
    info->memory_mb = 0;
    if (FAILED(IDXGIAdapter1_GetDesc1(adapter, &desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) return;
    info->memory_mb = (int)(desc.DedicatedVideoMemory / (1024 * 1024));
    if (SUCCEEDED(IDXGIAdapter1_CheckInterfaceSupport(adapter, &IID_IDXGIDevice, &umd))) {
        snprintf(info->driver, sizeof info->driver, "%u.%u.%u.%u",
                 (unsigned)HIWORD(umd.HighPart), (unsigned)LOWORD(umd.HighPart),
                 (unsigned)HIWORD(umd.LowPart), (unsigned)LOWORD(umd.LowPart));
    }
}

static int find_adapter(const char* request, adapter_info_t* info) {
    IDXGIFactory1* factory = NULL;
    IDXGIAdapter1* adapter = NULL;
    sk_gpu_t gpus[SK_GPU_MAX];
    int count = 0, found = -1;
    if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void**)&factory))) return -1;
    while (count < SK_GPU_MAX && SUCCEEDED(IDXGIFactory1_EnumAdapters1(factory, (UINT)count, &adapter))) {
        adapter_name(adapter, gpus[count].name);
        IDXGIAdapter1_Release(adapter);
        count++;
    }
    sk_gpu_assign_labels(gpus, count);
    const int index = sk_gpu_resolve(gpus, count, request);
    if (index >= 0 && (UINT)index < (UINT)count && SUCCEEDED(IDXGIFactory1_EnumAdapters1(factory, (UINT)index, &adapter))) {
        snprintf(info->label, sizeof info->label, "%s", gpus[index].label);
        adapter_info(adapter, info);
        IDXGIAdapter1_Release(adapter);
        found = index;
    }
    IDXGIFactory1_Release(factory);
    return found;
}

void sk_gpu_driver(const char* request, char* out, int cap) {
    adapter_info_t info = {0};
    if (!out || cap <= 0) return;
    out[0] = 0;
    if (find_adapter(request, &info) >= 0) snprintf(out, (size_t)cap, "%s", info.driver);
}

int sk_gpu_memory_mb(const char* request) {
    adapter_info_t info = {0};
    return find_adapter(request, &info) >= 0 ? info.memory_mb : 0;
}
