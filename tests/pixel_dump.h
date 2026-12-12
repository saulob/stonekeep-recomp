// STONEKEEP_SCENE_DUMP=<folder> keeps what a graphics test read back, for tools/scene_parity.py to compare the pixels of
// the two renderers.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace sk_test {

inline std::vector<std::string> g_dumped;

inline void DumpPixels(const char* group, int w, int h, const uint32_t* pixels) {
    const char* folder = std::getenv("STONEKEEP_SCENE_DUMP");
    if (!folder) return;
    const std::string name = std::string(group) + "_" + std::to_string(g_dumped.size());
    std::FILE* f = std::fopen((std::string(folder) + "/" + name + ".raw").c_str(), "wb");
    if (!f) return;
    const int32_t size[2] = {w, h};
    const size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
    const bool whole = std::fwrite(size, sizeof size, 1, f) == 1 && std::fwrite(pixels, 4, count, f) == count;
    if (std::fclose(f) == 0 && whole) g_dumped.push_back(name);
}

// The list names every picture of this run, so a file left from an older run is never compared.
inline void FinishDump(const char* group) {
    const char* folder = std::getenv("STONEKEEP_SCENE_DUMP");
    if (!folder) return;
    std::FILE* f = std::fopen((std::string(folder) + "/" + group + ".list").c_str(), "wb");
    if (!f) return;
    for (const std::string& name : g_dumped) std::fprintf(f, "%s\n", name.c_str());
    std::fclose(f);
}

}  // namespace sk_test
