// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "config.hpp"
#include "http_client.hpp"
#include "json.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace comfy3d {

struct ComfyArtifact {
    std::string filename;
    std::string subfolder;
    std::string type;
};

class ComfyClient {
public:
    explicit ComfyClient(const ComfyConfig& cfg);

    bool is_healthy() const;
    std::string upload_image(const std::filesystem::path& image_path, const std::string& remote_name = "") const;
    std::string queue_prompt(const JsonValue& workflow) const;
    std::vector<ComfyArtifact> wait_for_mesh_outputs(const std::string& prompt_id) const;
    void download_artifact(const ComfyArtifact& artifact, const std::filesystem::path& dest_path) const;

private:
    ComfyConfig cfg_;
    HttpClient http_;
};

} // namespace comfy3d
