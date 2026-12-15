#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace sk {

// Decodes a raw deflate stream into exactly `expected_size` bytes; false when the stream is damaged or its size differs.
using InflateProgress = std::function<bool(size_t)>;
bool Inflate(const uint8_t* data, size_t size, size_t expected_size, std::vector<uint8_t>* out,
             const InflateProgress& progress = {}, size_t history = 0);

uint32_t Crc32(const uint8_t* data, size_t size);

}
