// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "config.hpp"

#include <cstdint>
#include <filesystem>
#include <vector>

namespace comfy3d {

struct RgbImage {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgb; // row-major, 3 bytes per pixel
};

RgbImage load_image_rgb(const std::filesystem::path& path);
void save_png_rgb(const std::filesystem::path& path, const RgbImage& img);

struct SlicedTurnaround {
    std::filesystem::path front;
    std::filesystem::path side;
    std::filesystem::path back;
    std::filesystem::path iso;
    bool used_auto_segments = false;
};

SlicedTurnaround slice_turnaround_sheet(
    const std::filesystem::path& sheet_path,
    const std::filesystem::path& out_dir,
    const SlicerConfig& cfg
);

} // namespace comfy3d
