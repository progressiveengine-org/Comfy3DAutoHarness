// SPDX-License-Identifier: AGPL-3.0-only
#include "state.hpp"
#include "json.hpp"

#include <ctime>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace comfy3d {

std::string StateManifest::now_utc_iso8601() {
    std::time_t t = std::time(nullptr);
    std::tm utc{};
    gmtime_r(&t, &utc);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &utc);
    return std::string(buf);
}

StateManifest StateManifest::load(const std::filesystem::path& path) {
    StateManifest m;
    if (!std::filesystem::exists(path)) {
        return m;
    }
    std::ifstream in(path);
    if (!in) throw std::runtime_error("Cannot open manifest: " + path.string());
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string text = ss.str();
    if (text.empty()) return m;

    JsonValue root = JsonValue::parse(text);
    if (!root.is_object() || !root.contains("assets") || !root.at("assets").is_object()) {
        return m;
    }
    for (const auto& [id, v] : root.at("assets").as_object()) {
        if (!v.is_object()) continue;
        AssetState st;
        if (v.contains("input_sha256") && v.at("input_sha256").is_string())
            st.input_sha256 = v.at("input_sha256").as_string();
        if (v.contains("status") && v.at("status").is_string())
            st.status = v.at("status").as_string();
        if (v.contains("output_relpath") && v.at("output_relpath").is_string())
            st.output_relpath = v.at("output_relpath").as_string();
        if (v.contains("preview_relpath") && v.at("preview_relpath").is_string())
            st.preview_relpath = v.at("preview_relpath").as_string();
        if (v.contains("workflow_mode") && v.at("workflow_mode").is_string())
            st.workflow_mode = v.at("workflow_mode").as_string();
        if (v.contains("updated_utc") && v.at("updated_utc").is_string())
            st.updated_utc = v.at("updated_utc").as_string();
        if (v.contains("last_error") && v.at("last_error").is_string())
            st.last_error = v.at("last_error").as_string();
        if (v.contains("attempts") && v.at("attempts").is_number())
            st.attempts = static_cast<int>(v.at("attempts").as_int());
        m.assets_[id] = std::move(st);
    }
    return m;
}

void StateManifest::save(const std::filesystem::path& path) const {
    std::filesystem::create_directories(path.parent_path());
    JsonValue root(JsonValue::Object{});
    root["schema_version"] = 1;
    root["updated_utc"] = now_utc_iso8601();

    JsonValue::Object assets_obj;
    for (const auto& [id, st] : assets_) {
        JsonValue item(JsonValue::Object{});
        item["input_sha256"] = st.input_sha256;
        item["status"] = st.status;
        item["output_relpath"] = st.output_relpath;
        item["preview_relpath"] = st.preview_relpath;
        item["workflow_mode"] = st.workflow_mode;
        item["updated_utc"] = st.updated_utc;
        item["last_error"] = st.last_error;
        item["attempts"] = st.attempts;
        assets_obj.emplace(id, std::move(item));
    }
    root["assets"] = JsonValue(std::move(assets_obj));

    std::ofstream out(path, std::ios::binary);
    if (!out) throw std::runtime_error("Cannot write manifest: " + path.string());
    out << root.dump(2) << "\n";
}

bool StateManifest::is_up_to_date(
    const std::string& asset_id,
    const std::string& input_sha256,
    const std::filesystem::path& repo_root
) const {
    auto it = assets_.find(asset_id);
    if (it == assets_.end()) return false;
    const AssetState& st = it->second;
    if (st.status != "completed" || st.input_sha256 != input_sha256 || st.output_relpath.empty()) {
        return false;
    }
    return std::filesystem::exists(repo_root / st.output_relpath);
}

bool StateManifest::is_permanently_failed(
    const std::string& asset_id,
    const std::string& input_sha256,
    int max_retries
) const {
    auto it = assets_.find(asset_id);
    if (it == assets_.end()) return false;
    const AssetState& st = it->second;
    return st.status == "failed" && st.input_sha256 == input_sha256 && st.attempts >= max_retries;
}

} // namespace comfy3d
