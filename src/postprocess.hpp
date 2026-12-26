// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "config.hpp"

#include <filesystem>

namespace comfy3d {

struct AssetMetaOverrides {
    double target_height_m = 0.0;
    double target_width_m = 0.0;
    int max_triangles = 0;
    int max_texture_px = 0;
    int64_t seed = -1;
    std::string preferred_mode; // "", "single_view", or "multi_view"
};

AssetMetaOverrides load_asset_meta(const std::filesystem::path& meta_path);

void run_blender_finalize(
    const BlenderConfig& cfg,
    const std::filesystem::path& input_mesh,
    const std::filesystem::path& output_glb,
    const std::filesystem::path& preview_png,
    const AssetMetaOverrides& meta
);

} // namespace comfy3d
