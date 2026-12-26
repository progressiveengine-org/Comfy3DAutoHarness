// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace comfy3d {

class Sha256 {
public:
    Sha256();
    void update(const uint8_t* data, size_t len);
    void update(std::string_view text);
    std::array<uint8_t, 32> digest_bytes();
    std::string digest_hex();

    static std::string hash_string(std::string_view text);
    static std::string hash_file(const std::filesystem::path& path);

private:
    void transform(const uint8_t block[64]);

    std::array<uint32_t, 8> state_{};
    std::array<uint8_t, 64> buffer_{};
    size_t buffer_len_ = 0;
    uint64_t bit_len_ = 0;
};

} // namespace comfy3d
