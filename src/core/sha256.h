#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

namespace sk {

std::string Sha256Hex(const uint8_t* data, size_t size);
bool Sha256File(const std::filesystem::path& path, std::string* hex, std::string* error = nullptr);

}
