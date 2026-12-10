#include "bug_report_facts.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string_view>

#include "common/sk_display.h"
#include "common/sk_gpu.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace sk {
namespace {

#ifdef _WIN32
std::string RegistryString(HKEY root, const wchar_t* path, const wchar_t* name) {
    wchar_t value[256];
    DWORD bytes = sizeof(value);
    if (RegGetValueW(root, path, name, RRF_RT_REG_SZ, nullptr, value, &bytes) != ERROR_SUCCESS) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, value, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string out(static_cast<size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value, -1, out.data(), size, nullptr, nullptr);
    return out;
}
#endif

#ifndef _WIN32
std::string Trimmed(std::string text) {
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' || text.back() == '\n')) text.pop_back();
    const size_t first = text.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? std::string() : text.substr(first);
}
#endif

}  // namespace

std::string SystemCpuText() {
#ifdef _WIN32
    const std::string name = RegistryString(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                                            L"ProcessorNameString");
    if (!name.empty()) return name;
    if (const char* identifier = std::getenv("PROCESSOR_IDENTIFIER")) return identifier;
    return "Unknown";
#else
    std::ifstream in("/proc/cpuinfo");
    for (std::string line; std::getline(in, line);) {
        if (line.rfind("model name", 0) != 0) continue;
        const size_t colon = line.find(':');
        if (colon != std::string::npos) return Trimmed(line.substr(colon + 1));
    }
    return "Unknown";
#endif
}

std::string SystemRamText() {
#ifdef _WIN32
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (!GlobalMemoryStatusEx(&status)) return "Unknown";
    char text[48];
    std::snprintf(text, sizeof(text), "%.1f GiB", double(status.ullTotalPhys) / (1024.0 * 1024.0 * 1024.0));
    return text;
#else
    std::ifstream in("/proc/meminfo");
    for (std::string line; std::getline(in, line);) {
        if (line.rfind("MemTotal:", 0) != 0) continue;
        const unsigned long long kb = std::strtoull(line.c_str() + 9, nullptr, 10);
        char text[48];
        std::snprintf(text, sizeof(text), "%.1f GiB", double(kb) / (1024.0 * 1024.0));
        return text;
    }
    return "Unknown";
#endif
}

std::string GpuDriverText(const std::string& gpu_label) {
#ifdef _WIN32
    char driver[48];
    sk_gpu_driver(gpu_label.empty() ? nullptr : gpu_label.c_str(), driver, sizeof driver);
    return driver;
#else
    (void)gpu_label;
    return {};
#endif
}

std::string DisplayResolutionText(int monitor_setting, const std::vector<sk_monitor_t>& monitors) {
    if (monitors.empty()) return "Unknown";
    const int index = sk_monitor_index(monitor_setting, static_cast<int>(monitors.size()));
    const sk_monitor_t& monitor = monitors[static_cast<size_t>(index)];
    char text[96];
    std::snprintf(text, sizeof(text), "%d x %d%s%s%s", (int)(monitor.bounds.right - monitor.bounds.left),
                  (int)(monitor.bounds.bottom - monitor.bounds.top), monitor.primary ? " (primary)" : "",
                  monitor.name[0] ? ", " : "", monitor.name[0] ? monitor.name : "");
    return text;
}

std::string DisplayScaleText(float display_scale) {
    if (display_scale <= 0.0f) return "Unknown";
    char text[48];
    std::snprintf(text, sizeof(text), "%.0f%% (%d DPI)", double(display_scale) * 100.0,
                  static_cast<int>(display_scale * 96.0f + 0.5f));
    return text;
}

SystemSummary GatherSystemSummary(const std::string& gpu_label, int monitor_setting,
                                  const std::vector<sk_monitor_t>& monitors, float display_scale) {
    SystemSummary summary;
    summary.cpu = SystemCpuText();
    summary.ram = SystemRamText();
    summary.gpu = gpu_label.empty() ? "Unknown" : gpu_label;
    summary.gpu_driver = GpuDriverText(gpu_label);
    summary.resolution = DisplayResolutionText(monitor_setting, monitors);
    summary.dpi = DisplayScaleText(display_scale);
    return summary;
}

}  // namespace sk
