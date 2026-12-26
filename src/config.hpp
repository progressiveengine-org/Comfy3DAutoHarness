// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace comfy3d {

struct GitConfig {
    std::string repo_url;
    std::filesystem::path local_clone_dir = "./.harness_work/repo";
    std::string branch = "main";
    bool auto_push = true;
    std::string commit_author_name = "Comfy3DAutoHarness";
    std::string commit_author_email = "comfy3d-harness@users.noreply.github.com";
};

struct PathsConfig {
    std::string inbox_dir = "assets/3d_inbox";
    std::string output_dir = "assets/models/generated";
    std::string manifest_path = "assets/models/generated/comfy3d_manifest.json";
    std::filesystem::path temp_dir = "./.harness_work/tmp";
};

struct ComfyConfig {
    std::string base_url = "http://127.0.0.1:8188";
    std::filesystem::path workflow_single_view = "./workflows/trellis2_single_view.json";
    std::filesystem::path workflow_multi_view = "./workflows/hunyuan3d_multiview.json";
    int http_timeout_sec = 30;
    int job_timeout_sec = 900;
    double poll_history_sec = 3.0;
    std::vector<std::string> mesh_extensions = {".glb", ".gltf", ".obj"};
    int64_t default_seed = 42;
};

struct SlicerConfig {
    bool enable_auto_slice = true;
    std::string turnaround_suffix = "_turnaround";
    int tile_size_px = 768;
    std::array<int, 3> backdrop_rgb = {162, 162, 162};
    int foreground_threshold = 28;
};

struct BlenderConfig {
    bool enabled = false;
    std::string blender_bin = "blender";
    std::filesystem::path finalize_script = "./scripts/blender_finalize_glb.py";
    int default_max_triangles = 12000;
    int default_max_texture_px = 1024;
    bool render_preview_png = true;
};

struct DaemonConfig {
    int poll_interval_sec = 60;
    int max_retries = 2;
};

struct HarnessConfig {
    GitConfig git;
    PathsConfig paths;
    ComfyConfig comfyui;
    SlicerConfig slicer;
    BlenderConfig blender;
    DaemonConfig daemon;

    static HarnessConfig load_toml(const std::filesystem::path& path);
};

} // namespace comfy3d
