// The system facts a Stonekeep bug report carries: the operating system, CPU, graphics card and driver, RAM and the
// display it runs on. Read only when the player opens the Bug Report page or sends a report.
#pragma once

#include <string>
#include <vector>

#include "common/sk_monitors.h"

namespace sk {

struct SystemSummary {
    std::string cpu;
    std::string ram;
    std::string gpu;
    std::string gpu_driver;
    std::string resolution;
    std::string dpi;
};

SystemSummary GatherSystemSummary(const std::string& gpu_label, int monitor_setting,
                                  const std::vector<sk_monitor_t>& monitors, float display_scale);

std::string SystemCpuText();
std::string SystemRamText();
std::string GpuDriverText(const std::string& gpu_label);
std::string DisplayResolutionText(int monitor_setting, const std::vector<sk_monitor_t>& monitors);
std::string DisplayScaleText(float display_scale);

}  // namespace sk
