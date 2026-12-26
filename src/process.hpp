// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace comfy3d {

struct ProcessResult {
    int exit_code = -1;
    std::string stdout_text;
    std::string stderr_text;
};

ProcessResult run_process(
    const std::vector<std::string>& argv,
    const std::filesystem::path& cwd = {},
    const std::vector<std::pair<std::string, std::string>>& extra_env = {}
);

} // namespace comfy3d
