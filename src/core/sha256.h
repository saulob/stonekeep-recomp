#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace sk {

class Sha256Stream {
public:
    Sha256Stream();
    ~Sha256Stream();
    void Update(const uint8_t* data, size_t size);
    std::string Finish();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

std::string Sha256Hex(const uint8_t* data, size_t size);
bool Sha256File(const std::filesystem::path& path, std::string* hex, std::string* error = nullptr);

}
