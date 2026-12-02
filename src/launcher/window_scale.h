#pragma once

#include <algorithm>

namespace sk {

inline constexpr double kWindowDisplayShare = 0.9;

inline void FitWindowSize(int& width, int& height, int usable_width, int usable_height) {
    if (usable_width <= 0 || usable_height <= 0) return;
    width = std::min(width, static_cast<int>(usable_width * kWindowDisplayShare));
    height = std::min(height, static_cast<int>(usable_height * kWindowDisplayShare));
}

inline void ScaledWindowSize(int logical_width, int logical_height, float scale, int usable_width, int usable_height,
                             int& width, int& height) {
    width = static_cast<int>(logical_width * scale);
    height = static_cast<int>(logical_height * scale);
    FitWindowSize(width, height, usable_width, usable_height);
}

inline int ScaledMinimum(int logical_minimum, float scale, int window_size) {
    return std::min(static_cast<int>(logical_minimum * scale), window_size);
}

}
