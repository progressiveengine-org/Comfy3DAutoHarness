// SPDX-License-Identifier: AGPL-3.0-only
#include "sha256.hpp"

#include <cstring>
#include <fstream>
#include <stdexcept>

namespace comfy3d {
namespace {

constexpr std::array<uint32_t, 64> kRoundConstants = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

constexpr uint32_t rotr(uint32_t x, uint32_t n) {
    return (x >> n) | (x << (32u - n));
}

} // namespace

Sha256::Sha256() {
    state_ = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };
}

void Sha256::transform(const uint8_t block[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) |
               (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
               (static_cast<uint32_t>(block[i * 4 + 2]) << 8) |
               static_cast<uint32_t>(block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    uint32_t a = state_[0];
    uint32_t b = state_[1];
    uint32_t c = state_[2];
    uint32_t d = state_[3];
    uint32_t e = state_[4];
    uint32_t f = state_[5];
    uint32_t g = state_[6];
    uint32_t h = state_[7];

    for (int i = 0; i < 64; ++i) {
        uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t temp1 = h + S1 + ch + kRoundConstants[i] + w[i];
        uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t temp2 = S0 + maj;

        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }

    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
}

void Sha256::update(const uint8_t* data, size_t len) {
    size_t i = 0;
    while (i < len) {
        size_t space = 64 - buffer_len_;
        size_t take = (len - i < space) ? (len - i) : space;
        std::memcpy(buffer_.data() + buffer_len_, data + i, take);
        buffer_len_ += take;
        i += take;
        if (buffer_len_ == 64) {
            transform(buffer_.data());
            bit_len_ += 512;
            buffer_len_ = 0;
        }
    }
}

void Sha256::update(std::string_view text) {
    update(reinterpret_cast<const uint8_t*>(text.data()), text.size());
}

std::array<uint8_t, 32> Sha256::digest_bytes() {
    uint64_t total_bits = bit_len_ + static_cast<uint64_t>(buffer_len_) * 8u;
    uint8_t pad = 0x80;
    update(&pad, 1);

    uint8_t zero = 0x00;
    while (buffer_len_ != 56) {
        update(&zero, 1);
    }

    uint8_t len_bytes[8];
    for (int i = 0; i < 8; ++i) {
        len_bytes[i] = static_cast<uint8_t>((total_bits >> ((7 - i) * 8)) & 0xffu);
    }
    update(len_bytes, 8);

    std::array<uint8_t, 32> out{};
    for (int i = 0; i < 8; ++i) {
        out[i * 4]     = static_cast<uint8_t>((state_[i] >> 24) & 0xffu);
        out[i * 4 + 1] = static_cast<uint8_t>((state_[i] >> 16) & 0xffu);
        out[i * 4 + 2] = static_cast<uint8_t>((state_[i] >> 8) & 0xffu);
        out[i * 4 + 3] = static_cast<uint8_t>(state_[i] & 0xffu);
    }
    return out;
}

std::string Sha256::digest_hex() {
    static constexpr char kHex[] = "0123456789abcdef";
    auto bytes = digest_bytes();
    std::string hex;
    hex.reserve(64);
    for (uint8_t b : bytes) {
        hex.push_back(kHex[(b >> 4) & 0x0f]);
        hex.push_back(kHex[b & 0x0f]);
    }
    return hex;
}

std::string Sha256::hash_string(std::string_view text) {
    Sha256 h;
    h.update(text);
    return h.digest_hex();
}

std::string Sha256::hash_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("Failed to open file for SHA-256: " + path.string());
    }
    Sha256 h;
    char buf[16384];
    while (in.good()) {
        in.read(buf, sizeof(buf));
        auto n = in.gcount();
        if (n > 0) {
            h.update(reinterpret_cast<const uint8_t*>(buf), static_cast<size_t>(n));
        }
    }
    return h.digest_hex();
}

} // namespace comfy3d
