#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace sk {

// Decodes a raw deflate stream into exactly `expected_size` bytes; false when the stream is damaged or its size differs.
bool Inflate(const uint8_t* data, size_t size, size_t expected_size, std::vector<uint8_t>* out);

uint32_t Crc32(const uint8_t* data, size_t size);

}
