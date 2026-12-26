// SPDX-License-Identifier: AGPL-3.0-only
#include "config.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <stdexcept>

namespace comfy3d {
namespace {

std::string trim(std::string_view sv) {
    size_t a = 0;
    while (a < sv.size() && std::isspace(static_cast<unsigned char>(sv[a]))) ++a;
    size_t b = sv.size();
    while (b > a && std::isspace(static_cast<unsigned char>(sv[b - 1]))) --b;
    return std::string(sv.substr(a, b - a));
}

std::string strip_comment(std::string_view line) {
    bool in_str = false;
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '"' && (i == 0 || line[i - 1] != '\\')) {
            in_str = !in_str;
        } else if (line[i] == '#' && !in_str) {
            return std::string(line.substr(0, i));
        }
    }
    return std::string(line);
}

std::string unquote(const std::string& val) {
    if (val.size() >= 2 && val.front() == '"' && val.back() == '"') {
        return val.substr(1, val.size() - 2);
    }
    return val;
}

bool parse_bool(const std::string& val) {
    if (val == "true") return true;
    if (val == "false") return false;
    throw std::runtime_error("Invalid TOML boolean: " + val);
}

std::vector<std::string> parse_string_array(const std::string& val) {
    if (val.size() < 2 || val.front() != '[' || val.back() != ']') {
        throw std::runtime_error("Invalid TOML array: " + val);
    }
    std::string inner = val.substr(1, val.size() - 2);
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos < inner.size()) {
        size_t comma = inner.find(',', pos);
        std::string item = trim(comma == std::string::npos ? inner.substr(pos) : inner.substr(pos, comma - pos));
        if (!item.empty()) out.push_back(unquote(item));
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    return out;
}

std::array<int, 3> parse_rgb_array(const std::string& val) {
    auto items = parse_string_array(val);
    if (items.size() != 3) {
        throw std::runtime_error("Expected 3-element RGB array: " + val);
    }
    return {std::stoi(items[0]), std::stoi(items[1]), std::stoi(items[2])};
}

std::filesystem::path resolve_rel(const std::filesystem::path& base_dir, const std::string& raw) {
    std::filesystem::path p(raw);
    if (p.is_absolute()) return p;
    return (base_dir / p).lexically_normal();
}

} // namespace

HarnessConfig HarnessConfig::load_toml(const std::filesystem::path& path) {
    std::ifstream in(path);
    if (!in) {
        throw std::runtime_error("Failed to open config file: " + path.string());
    }

    HarnessConfig cfg;
    std::filesystem::path base_dir = std::filesystem::absolute(path).parent_path();
    std::string section;
    std::string raw_line;
    int line_no = 0;

    while (std::getline(in, raw_line)) {
        ++line_no;
        std::string line = trim(strip_comment(raw_line));
        if (line.empty()) continue;

        if (line.front() == '[' && line.back() == ']') {
            section = trim(line.substr(1, line.size() - 2));
            continue;
        }

        size_t eq = line.find('=');
        if (eq == std::string::npos) {
            throw std::runtime_error("Malformed TOML at line " + std::to_string(line_no));
        }

        std::string key = trim(line.substr(0, eq));
        std::string val = trim(line.substr(eq + 1));

        if (section == "git") {
            if (key == "repo_url") cfg.git.repo_url = unquote(val);
            else if (key == "local_clone_dir") cfg.git.local_clone_dir = resolve_rel(base_dir, unquote(val));
            else if (key == "branch") cfg.git.branch = unquote(val);
            else if (key == "auto_push") cfg.git.auto_push = parse_bool(val);
            else if (key == "commit_author_name") cfg.git.commit_author_name = unquote(val);
            else if (key == "commit_author_email") cfg.git.commit_author_email = unquote(val);
        } else if (section == "paths") {
            if (key == "inbox_dir") cfg.paths.inbox_dir = unquote(val);
            else if (key == "output_dir") cfg.paths.output_dir = unquote(val);
            else if (key == "manifest_path") cfg.paths.manifest_path = unquote(val);
            else if (key == "temp_dir") cfg.paths.temp_dir = resolve_rel(base_dir, unquote(val));
        } else if (section == "comfyui") {
            if (key == "base_url") cfg.comfyui.base_url = unquote(val);
            else if (key == "workflow_single_view") cfg.comfyui.workflow_single_view = resolve_rel(base_dir, unquote(val));
            else if (key == "workflow_multi_view") cfg.comfyui.workflow_multi_view = resolve_rel(base_dir, unquote(val));
            else if (key == "http_timeout_sec") cfg.comfyui.http_timeout_sec = std::stoi(val);
            else if (key == "job_timeout_sec") cfg.comfyui.job_timeout_sec = std::stoi(val);
            else if (key == "poll_history_sec") cfg.comfyui.poll_history_sec = std::stod(val);
            else if (key == "mesh_extensions") cfg.comfyui.mesh_extensions = parse_string_array(val);
            else if (key == "default_seed") cfg.comfyui.default_seed = std::stoll(val);
        } else if (section == "slicer") {
            if (key == "enable_auto_slice") cfg.slicer.enable_auto_slice = parse_bool(val);
            else if (key == "turnaround_suffix") cfg.slicer.turnaround_suffix = unquote(val);
            else if (key == "tile_size_px") cfg.slicer.tile_size_px = std::stoi(val);
            else if (key == "backdrop_rgb") cfg.slicer.backdrop_rgb = parse_rgb_array(val);
            else if (key == "foreground_threshold") cfg.slicer.foreground_threshold = std::stoi(val);
        } else if (section == "blender") {
            if (key == "enabled") cfg.blender.enabled = parse_bool(val);
            else if (key == "blender_bin") cfg.blender.blender_bin = unquote(val);
            else if (key == "finalize_script") cfg.blender.finalize_script = resolve_rel(base_dir, unquote(val));
            else if (key == "default_max_triangles") cfg.blender.default_max_triangles = std::stoi(val);
            else if (key == "default_max_texture_px") cfg.blender.default_max_texture_px = std::stoi(val);
            else if (key == "render_preview_png") cfg.blender.render_preview_png = parse_bool(val);
        } else if (section == "daemon") {
            if (key == "poll_interval_sec") cfg.daemon.poll_interval_sec = std::stoi(val);
            else if (key == "max_retries") cfg.daemon.max_retries = std::stoi(val);
        }
    }

    return cfg;
}

} // namespace comfy3d
