#include "core/sha256.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>

#include "core/paths.h"

namespace sk {
namespace {

constexpr uint32_t kRound[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

inline uint32_t Rotate(uint32_t value, int bits) {
    return (value >> bits) | (value << (32 - bits));
}

struct Sha256 {
    std::array<uint32_t, 8> state{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                  0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint64_t bytes = 0;
    std::array<uint8_t, 64> buffer{};
    size_t used = 0;

    void Block(const uint8_t* block) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = (uint32_t(block[i * 4]) << 24) | (uint32_t(block[i * 4 + 1]) << 16) |
                   (uint32_t(block[i * 4 + 2]) << 8) | block[i * 4 + 3];
        }
        for (int i = 16; i < 64; ++i) {
            uint32_t s0 = Rotate(w[i - 15], 7) ^ Rotate(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = Rotate(w[i - 2], 17) ^ Rotate(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
        uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t t1 = h + (Rotate(e, 6) ^ Rotate(e, 11) ^ Rotate(e, 25)) +
                          ((e & f) ^ (~e & g)) + kRound[i] + w[i];
            uint32_t t2 = (Rotate(a, 2) ^ Rotate(a, 13) ^ Rotate(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            h = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        state[0] += a;
        state[1] += b;
        state[2] += c;
        state[3] += d;
        state[4] += e;
        state[5] += f;
        state[6] += g;
        state[7] += h;
    }

    void Update(const uint8_t* data, size_t size) {
        bytes += size;
        if (used) {
            size_t take = std::min(size, buffer.size() - used);
            std::memcpy(buffer.data() + used, data, take);
            used += take;
            data += take;
            size -= take;
            if (used == buffer.size()) {
                Block(buffer.data());
                used = 0;
            }
        }
        while (size >= 64) {
            Block(data);
            data += 64;
            size -= 64;
        }
        if (size) {
            std::memcpy(buffer.data(), data, size);
            used = size;
        }
    }

    std::string Finish() {
        uint64_t bits = bytes * 8;
        buffer[used++] = 0x80;
        if (used > 56) {
            std::fill(buffer.begin() + static_cast<ptrdiff_t>(used), buffer.end(), 0);
            Block(buffer.data());
            used = 0;
        }
        std::fill(buffer.begin() + static_cast<ptrdiff_t>(used), buffer.begin() + 56, 0);
        for (int i = 0; i < 8; ++i) buffer[63 - i] = static_cast<uint8_t>(bits >> (8 * i));
        Block(buffer.data());
        static constexpr char kHex[] = "0123456789abcdef";
        std::string out;
        out.reserve(64);
        for (uint32_t value : state) {
            for (int shift = 28; shift >= 0; shift -= 4) out.push_back(kHex[(value >> shift) & 15]);
        }
        return out;
    }
};

}

struct Sha256Stream::Impl {
    Sha256 hash;
};

Sha256Stream::Sha256Stream() : impl_(std::make_unique<Impl>()) {}
Sha256Stream::~Sha256Stream() = default;
void Sha256Stream::Update(const uint8_t* data, size_t size) { impl_->hash.Update(data, size); }
std::string Sha256Stream::Finish() { return impl_->hash.Finish(); }

std::string Sha256Hex(const uint8_t* data, size_t size) {
    Sha256 hash;
    hash.Update(data, size);
    return hash.Finish();
}

bool Sha256File(const std::filesystem::path& path, std::string* hex, std::string* error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        if (error) *error = "cannot open " + PathToUtf8(path);
        return false;
    }
    Sha256 hash;
    std::array<uint8_t, 1 << 16> block{};
    while (file) {
        file.read(reinterpret_cast<char*>(block.data()), static_cast<std::streamsize>(block.size()));
        std::streamsize got = file.gcount();
        if (got > 0) hash.Update(block.data(), static_cast<size_t>(got));
    }
    if (!file.eof()) {
        if (error) *error = "failed while reading " + PathToUtf8(path);
        return false;
    }
    *hex = hash.Finish();
    return true;
}

}
