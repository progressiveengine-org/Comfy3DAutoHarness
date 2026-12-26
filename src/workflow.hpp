// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "json.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>

namespace comfy3d {

JsonValue load_workflow_template(const std::filesystem::path& path);

std::set<std::string> find_placeholders(const JsonValue& node);

JsonValue render_workflow(
    const JsonValue& tmpl,
    const std::map<std::string, std::string>& string_vars,
    const std::map<std::string, int64_t>& int_vars
);

} // namespace comfy3d
