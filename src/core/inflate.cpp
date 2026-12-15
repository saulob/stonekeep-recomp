#include "core/inflate.h"

#include <array>

namespace sk {
namespace {

constexpr int kMaxBits = 15;
constexpr int kMaxLitCodes = 286;
constexpr int kMaxDistCodes = 30;
constexpr int kFixedLitCodes = 288;

struct Huffman {
    std::array<uint16_t, kMaxBits + 1> count{};
    std::array<uint16_t, kFixedLitCodes> symbol{};
};

class Decoder {
public:
    Decoder(const uint8_t* data, size_t size, size_t limit, std::vector<uint8_t>* out)
        : data_(data), size_(size), limit_(limit), out_(out) {}

    bool Run(const InflateProgress& progress) {
        progress_ = &progress;
        out_->reserve(limit_);
        bool last = false;
        while (!last) {
            if (!Continue()) return false;
            int bit = 0;
            int type = 0;
            if (!Bits(1, &bit) || !Bits(2, &type)) return false;
            last = bit != 0;
            bool ok = false;
            if (type == 0) ok = Stored();
            else if (type == 1) ok = Codes(FixedLiterals(), FixedDistances());
            else if (type == 2) ok = Dynamic();
            if (!ok) return false;
        }
        return out_->size() == limit_;
    }

private:
    bool Continue() {
        if (out_->size() < next_ && pos_ < next_input_) return true;
        next_ = out_->size() + (1u << 20);
        next_input_ = pos_ + (1u << 20);
        return !*progress_ || (*progress_)(out_->size());
    }

    bool Bits(int need, int* value) {
        long val = bit_buffer_;
        while (bit_count_ < need) {
            if (pos_ >= size_) return false;
            val |= static_cast<long>(data_[pos_++]) << bit_count_;
            bit_count_ += 8;
        }
        bit_buffer_ = static_cast<int>(val >> need);
        bit_count_ -= need;
        *value = static_cast<int>(val & ((1L << need) - 1));
        return true;
    }

    bool Stored() {
        bit_buffer_ = 0;
        bit_count_ = 0;
        if (pos_ + 4 > size_) return false;
        const unsigned len = data_[pos_] | (data_[pos_ + 1] << 8);
        const unsigned inverse = data_[pos_ + 2] | (data_[pos_ + 3] << 8);
        pos_ += 4;
        if (len != (~inverse & 0xFFFFu) || pos_ + len > size_ || out_->size() + len > limit_) return false;
        out_->insert(out_->end(), data_ + pos_, data_ + pos_ + len);
        pos_ += len;
        return true;
    }

    static bool Build(Huffman* h, const uint16_t* length, int n) {
        h->count.fill(0);
        for (int symbol = 0; symbol < n; ++symbol) ++h->count[length[symbol]];
        if (h->count[0] == n) return true;
        int left = 1;
        for (int len = 1; len <= kMaxBits; ++len) {
            left <<= 1;
            left -= h->count[len];
            if (left < 0) return false;
        }
        std::array<uint16_t, kMaxBits + 1> offsets{};
        for (int len = 1; len < kMaxBits; ++len) offsets[len + 1] = static_cast<uint16_t>(offsets[len] + h->count[len]);
        for (int symbol = 0; symbol < n; ++symbol)
            if (length[symbol] != 0) h->symbol[offsets[length[symbol]]++] = static_cast<uint16_t>(symbol);
        return true;
    }

    bool Decode(const Huffman& h, int* symbol) {
        int code = 0, first = 0, index = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            int bit = 0;
            if (!Bits(1, &bit)) return false;
            code |= bit;
            const int count = h.count[len];
            if (code - count < first) {
                *symbol = h.symbol[index + (code - first)];
                return true;
            }
            index += count;
            first += count;
            first <<= 1;
            code <<= 1;
        }
        return false;
    }

    bool Codes(const Huffman& lit, const Huffman& dist) {
        static constexpr uint16_t kLengthBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                                     35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        static constexpr uint16_t kLengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
                                                      3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        static constexpr uint16_t kDistBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129,
                                                   193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
                                                   6145, 8193, 12289, 16385, 24577};
        static constexpr uint16_t kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
                                                    6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
        for (;;) {
            if (!Continue()) return false;
            int symbol = 0;
            if (!Decode(lit, &symbol)) return false;
            if (symbol < 256) {
                if (out_->size() >= limit_) return false;
                out_->push_back(static_cast<uint8_t>(symbol));
            } else if (symbol == 256) {
                return true;
            } else {
                symbol -= 257;
                if (symbol >= 29) return false;
                int extra = 0;
                if (!Bits(kLengthExtra[symbol], &extra)) return false;
                const size_t length = kLengthBase[symbol] + static_cast<size_t>(extra);
                int dsymbol = 0;
                if (!Decode(dist, &dsymbol) || dsymbol >= kMaxDistCodes) return false;
                if (!Bits(kDistExtra[dsymbol], &extra)) return false;
                const size_t distance = kDistBase[dsymbol] + static_cast<size_t>(extra);
                if (distance > out_->size() || out_->size() + length > limit_) return false;
                for (size_t i = 0; i < length; ++i) out_->push_back((*out_)[out_->size() - distance]);
            }
        }
    }

    static const Huffman& FixedLiterals() { return Fixed().first; }
    static const Huffman& FixedDistances() { return Fixed().second; }

    static const std::pair<Huffman, Huffman>& Fixed() {
        static const std::pair<Huffman, Huffman> tables = [] {
            std::array<uint16_t, kFixedLitCodes> lengths{};
            int symbol = 0;
            for (; symbol < 144; ++symbol) lengths[symbol] = 8;
            for (; symbol < 256; ++symbol) lengths[symbol] = 9;
            for (; symbol < 280; ++symbol) lengths[symbol] = 7;
            for (; symbol < kFixedLitCodes; ++symbol) lengths[symbol] = 8;
            std::pair<Huffman, Huffman> built;
            Build(&built.first, lengths.data(), kFixedLitCodes);
            std::array<uint16_t, kMaxDistCodes> distances{};
            distances.fill(5);
            Build(&built.second, distances.data(), kMaxDistCodes);
            return built;
        }();
        return tables;
    }

    bool Dynamic() {
        static constexpr uint8_t kOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
        int nlen = 0, ndist = 0, ncode = 0;
        if (!Bits(5, &nlen) || !Bits(5, &ndist) || !Bits(4, &ncode)) return false;
        nlen += 257;
        ndist += 1;
        ncode += 4;
        if (nlen > kMaxLitCodes || ndist > kMaxDistCodes) return false;
        std::array<uint16_t, 320> lengths{};
        for (int i = 0; i < ncode; ++i) {
            int value = 0;
            if (!Bits(3, &value)) return false;
            lengths[kOrder[i]] = static_cast<uint16_t>(value);
        }
        Huffman code;
        if (!Build(&code, lengths.data(), 19) || code.count[0] == 19) return false;
        lengths.fill(0);
        int index = 0;
        while (index < nlen + ndist) {
            int symbol = 0;
            if (!Decode(code, &symbol)) return false;
            if (symbol < 16) {
                lengths[index++] = static_cast<uint16_t>(symbol);
                continue;
            }
            int previous = 0, repeat = 0;
            if (symbol == 16) {
                if (index == 0) return false;
                previous = lengths[index - 1];
                if (!Bits(2, &repeat)) return false;
                repeat += 3;
            } else if (symbol == 17) {
                if (!Bits(3, &repeat)) return false;
                repeat += 3;
            } else {
                if (!Bits(7, &repeat)) return false;
                repeat += 11;
            }
            if (index + repeat > nlen + ndist) return false;
            while (repeat--) lengths[index++] = static_cast<uint16_t>(previous);
        }
        if (lengths[256] == 0) return false;
        Huffman lit, dist;
        if (!Build(&lit, lengths.data(), nlen)) return false;
        if (!Build(&dist, lengths.data() + nlen, ndist)) return false;
        return Codes(lit, dist);
    }

    const uint8_t* data_;
    size_t size_;
    size_t limit_;
    std::vector<uint8_t>* out_;
    size_t pos_ = 0;
    const InflateProgress* progress_ = nullptr;
    size_t next_ = 0;
    size_t next_input_ = 0;
    int bit_buffer_ = 0;
    int bit_count_ = 0;
};

}

bool Inflate(const uint8_t* data, size_t size, size_t expected_size, std::vector<uint8_t>* out,
             const InflateProgress& progress, size_t history) {
    if (!out || history > 32768 || history > out->size() || expected_size > out->max_size() - history) return false;
    out->resize(history);
    return Decoder(data, size, expected_size + history, out).Run(progress);
}

uint32_t Crc32(const uint8_t* data, size_t size) {
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i) crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

}
