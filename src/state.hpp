// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <filesystem>
#include <map>
#include <string>

namespace comfy3d {

struct AssetState {
    std::string input_sha256;
    std::string status; // "completed" or "failed"
    std::string output_relpath;
    std::string preview_relpath;
    std::string workflow_mode; // "single_view" or "multi_view"
    std::string updated_utc;
    std::string last_error;
    int attempts = 0;
};

class StateManifest {
public:
    static StateManifest load(const std::filesystem::path& path);
    void save(const std::filesystem::path& path) const;

    bool is_up_to_date(
        const std::string& asset_id,
        const std::string& input_sha256,
        const std::filesystem::path& repo_root
    ) const;

    bool is_permanently_failed(
        const std::string& asset_id,
        const std::string& input_sha256,
        int max_retries
    ) const;

    AssetState& operator[](const std::string& asset_id) { return assets_[asset_id]; }
    const std::map<std::string, AssetState>& assets() const { return assets_; }

    static std::string now_utc_iso8601();

private:
    std::map<std::string, AssetState> assets_;
};

} // namespace comfy3d
