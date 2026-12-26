// SPDX-License-Identifier: AGPL-3.0-only
#include "comfy_client.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace comfy3d {
namespace {

std::string read_file_bytes(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) throw std::runtime_error("Cannot open file for upload: " + p.string());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::string guess_mime(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    if (ext == ".png") return "image/png";
    if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
    if (ext == ".webp") return "image/webp";
    return "application/octet-stream";
}

bool has_mesh_extension(const std::string& filename, const std::vector<std::string>& allowed) {
    std::string lower = filename;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    for (const auto& ext : allowed) {
        if (lower.size() >= ext.size() &&
            lower.compare(lower.size() - ext.size(), ext.size(), ext) == 0) {
            return true;
        }
    }
    return false;
}

void collect_artifacts_from_node(
    const JsonValue& val,
    const std::vector<std::string>& allowed_exts,
    std::vector<ComfyArtifact>& out
) {
    if (val.is_array()) {
        for (const auto& item : val.as_array()) {
            collect_artifacts_from_node(item, allowed_exts, out);
        }
    } else if (val.is_object()) {
        if (val.contains("filename") && val.at("filename").is_string()) {
            std::string fname = val.at("filename").as_string();
            if (has_mesh_extension(fname, allowed_exts)) {
                ComfyArtifact a;
                a.filename = fname;
                a.subfolder = (val.contains("subfolder") && val.at("subfolder").is_string())
                                  ? val.at("subfolder").as_string()
                                  : "";
                a.type = (val.contains("type") && val.at("type").is_string())
                             ? val.at("type").as_string()
                             : "output";
                out.push_back(std::move(a));
            }
        } else {
            for (const auto& [k, v] : val.as_object()) {
                collect_artifacts_from_node(v, allowed_exts, out);
            }
        }
    }
}

} // namespace

ComfyClient::ComfyClient(const ComfyConfig& cfg)
    : cfg_(cfg), http_(cfg.base_url, cfg.http_timeout_sec) {}

bool ComfyClient::is_healthy() const {
    try {
        HttpResponse r = http_.get("/system_stats");
        return r.status_code == 200;
    } catch (...) {
        return false;
    }
}

std::string ComfyClient::upload_image(
    const std::filesystem::path& image_path,
    const std::string& remote_name
) const {
    std::string fname = remote_name.empty() ? image_path.filename().string() : remote_name;
    std::string bytes = read_file_bytes(image_path);
    HttpResponse resp = http_.post_multipart_file(
        "/upload/image",
        "image",
        fname,
        guess_mime(image_path),
        bytes,
        {{"overwrite", "true"}, {"type", "input"}}
    );
    if (resp.status_code != 200) {
        throw std::runtime_error(
            "ComfyUI /upload/image failed with HTTP " + std::to_string(resp.status_code) + ": " + resp.body
        );
    }
    JsonValue j = JsonValue::parse(resp.body);
    if (!j.contains("name") || !j.at("name").is_string()) {
        throw std::runtime_error("ComfyUI /upload/image missing 'name' in response: " + resp.body);
    }
    return j.at("name").as_string();
}

std::string ComfyClient::queue_prompt(const JsonValue& workflow) const {
    JsonValue payload(JsonValue::Object{});
    payload["prompt"] = workflow;
    payload["client_id"] = "comfy3d-autoharness";

    HttpResponse resp = http_.post_json("/prompt", payload.dump());
    if (resp.status_code != 200) {
        throw std::runtime_error(
            "ComfyUI /prompt failed with HTTP " + std::to_string(resp.status_code) + ": " + resp.body
        );
    }
    JsonValue j = JsonValue::parse(resp.body);
    if (!j.contains("prompt_id") || !j.at("prompt_id").is_string()) {
        throw std::runtime_error("ComfyUI /prompt missing 'prompt_id': " + resp.body);
    }
    return j.at("prompt_id").as_string();
}

std::vector<ComfyArtifact> ComfyClient::wait_for_mesh_outputs(const std::string& prompt_id) const {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(cfg_.job_timeout_sec);
    auto sleep_ms = std::chrono::milliseconds(static_cast<int>(cfg_.poll_history_sec * 1000.0));
    if (sleep_ms.count() < 50) sleep_ms = std::chrono::milliseconds(50);

    while (std::chrono::steady_clock::now() < deadline) {
        HttpResponse resp = http_.get("/history/" + HttpClient::url_encode(prompt_id));
        if (resp.status_code == 200 && !resp.body.empty()) {
            JsonValue hist = JsonValue::parse(resp.body);
            if (hist.is_object() && hist.contains(prompt_id)) {
                const JsonValue& entry = hist.at(prompt_id);
                if (entry.contains("status") && entry.at("status").is_object()) {
                    const JsonValue& st = entry.at("status");
                    if (st.contains("status_str") && st.at("status_str").is_string() &&
                        st.at("status_str").as_string() == "error") {
                        throw std::runtime_error("ComfyUI job failed for prompt_id=" + prompt_id);
                    }
                }
                if (entry.contains("outputs") && entry.at("outputs").is_object()) {
                    std::vector<ComfyArtifact> found;
                    collect_artifacts_from_node(entry.at("outputs"), cfg_.mesh_extensions, found);
                    if (!found.empty()) {
                        return found;
                    }
                    // If job status explicitly says completed but no meshes were produced, abort early.
                    if (entry.contains("status") && entry.at("status").contains("completed") &&
                        entry.at("status").at("completed").is_bool() &&
                        entry.at("status").at("completed").as_bool()) {
                        throw std::runtime_error(
                            "ComfyUI job completed without mesh outputs for prompt_id=" + prompt_id
                        );
                    }
                }
            }
        }
        std::this_thread::sleep_for(sleep_ms);
    }

    throw std::runtime_error("Timed out waiting for ComfyUI job prompt_id=" + prompt_id);
}

void ComfyClient::download_artifact(
    const ComfyArtifact& artifact,
    const std::filesystem::path& dest_path
) const {
    std::string q = "/view?filename=" + HttpClient::url_encode(artifact.filename) +
                    "&subfolder=" + HttpClient::url_encode(artifact.subfolder) +
                    "&type=" + HttpClient::url_encode(artifact.type);
    HttpResponse resp = http_.get(q);
    if (resp.status_code != 200) {
        throw std::runtime_error(
            "ComfyUI /view download failed with HTTP " + std::to_string(resp.status_code)
        );
    }
    std::filesystem::create_directories(dest_path.parent_path());
    std::ofstream out(dest_path, std::ios::binary);
    if (!out) throw std::runtime_error("Cannot write downloaded mesh: " + dest_path.string());
    out.write(resp.body.data(), static_cast<std::streamsize>(resp.body.size()));
}

} // namespace comfy3d
