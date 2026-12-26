// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "config.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace comfy3d {

class GitSync {
public:
    explicit GitSync(const GitConfig& cfg);

    void ensure_cloned_and_synced() const;
    bool commit_and_push(
        const std::vector<std::filesystem::path>& rel_paths,
        const std::string& commit_message
    ) const;

    const std::filesystem::path& repo_dir() const { return cfg_.local_clone_dir; }

private:
    void run_git_checked(const std::vector<std::string>& args, const std::filesystem::path& cwd) const;

    GitConfig cfg_;
};

} // namespace comfy3d
