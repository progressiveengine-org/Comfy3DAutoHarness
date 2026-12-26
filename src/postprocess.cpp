// SPDX-License-Identifier: AGPL-3.0-only
#include "postprocess.hpp"
#include "json.hpp"
#include "process.hpp"

#include <fstream>
#include <sstream>
#include <stdexcept>

namespace comfy3d {

AssetMetaOverrides load_asset_meta(const std::filesystem::path& meta_path) {
    AssetMetaOverrides m;
    if (!std::filesystem::exists(meta_path)) return m;

    std::ifstream in(meta_path);
    if (!in) return m;
    std::ostringstream ss;
    ss << in.rdbuf();
    JsonValue j = JsonValue::parse(ss.str());
    if (!j.is_object()) return m;

    if (j.contains("target_height_m") && j.at("target_height_m").is_number())
        m.target_height_m = j.at("target_height_m").as_double();
    if (j.contains("target_width_m") && j.at("target_width_m").is_number())
        m.target_width_m = j.at("target_width_m").as_double();
    if (j.contains("max_triangles") && j.at("max_triangles").is_number())
        m.max_triangles = static_cast<int>(j.at("max_triangles").as_int());
    if (j.contains("max_texture_px") && j.at("max_texture_px").is_number())
        m.max_texture_px = static_cast<int>(j.at("max_texture_px").as_int());
    if (j.contains("seed") && j.at("seed").is_number())
        m.seed = j.at("seed").as_int();
    if (j.contains("workflow_mode") && j.at("workflow_mode").is_string())
        m.preferred_mode = j.at("workflow_mode").as_string();
    return m;
}

void run_blender_finalize(
    const BlenderConfig& cfg,
    const std::filesystem::path& input_mesh,
    const std::filesystem::path& output_glb,
    const std::filesystem::path& preview_png,
    const AssetMetaOverrides& meta
) {
    int max_tris = meta.max_triangles > 0 ? meta.max_triangles : cfg.default_max_triangles;
    int max_tex = meta.max_texture_px > 0 ? meta.max_texture_px : cfg.default_max_texture_px;

    std::vector<std::string> argv = {
        cfg.blender_bin,
        "--background",
        "--python", cfg.finalize_script.string(),
        "--",
        "--input", input_mesh.string(),
        "--output", output_glb.string(),
        "--target-height", std::to_string(meta.target_height_m),
        "--target-width", std::to_string(meta.target_width_m),
        "--max-tris", std::to_string(max_tris),
        "--max-tex", std::to_string(max_tex),
    };
    if (cfg.render_preview_png && !preview_png.empty()) {
        argv.push_back("--preview");
        argv.push_back(preview_png.string());
    }

    ProcessResult r = run_process(argv);
    if (r.exit_code != 0) {
        throw std::runtime_error(
            "Blender finalize failed (exit " + std::to_string(r.exit_code) + "):\n" +
            r.stderr_text + "\n" + r.stdout_text
        );
    }
}

} // namespace comfy3d
