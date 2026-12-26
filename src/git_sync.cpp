// SPDX-License-Identifier: AGPL-3.0-only
#include "git_sync.hpp"
#include "process.hpp"

#include <stdexcept>

namespace comfy3d {

GitSync::GitSync(const GitConfig& cfg) : cfg_(cfg) {}

void GitSync::run_git_checked(
    const std::vector<std::string>& args,
    const std::filesystem::path& cwd
) const {
    std::vector<std::string> cmd = {"git"};
    cmd.insert(cmd.end(), args.begin(), args.end());

    std::vector<std::pair<std::string, std::string>> env = {
        {"GIT_TERMINAL_PROMPT", "0"},
        {"GIT_AUTHOR_NAME", cfg_.commit_author_name},
        {"GIT_AUTHOR_EMAIL", cfg_.commit_author_email},
        {"GIT_COMMITTER_NAME", cfg_.commit_author_name},
        {"GIT_COMMITTER_EMAIL", cfg_.commit_author_email},
    };

    ProcessResult r = run_process(cmd, cwd, env);
    if (r.exit_code != 0) {
        std::string msg = "git failed (exit " + std::to_string(r.exit_code) + "):";
        for (const auto& a : cmd) msg += " " + a;
        if (!r.stderr_text.empty()) msg += "\n" + r.stderr_text;
        else if (!r.stdout_text.empty()) msg += "\n" + r.stdout_text;
        throw std::runtime_error(msg);
    }
}

void GitSync::ensure_cloned_and_synced() const {
    if (!std::filesystem::exists(cfg_.local_clone_dir / ".git")) {
        if (cfg_.repo_url.empty()) {
            throw std::runtime_error("git.repo_url is empty and local_clone_dir is not a git repo");
        }
        std::filesystem::create_directories(cfg_.local_clone_dir.parent_path());
        run_git_checked(
            {"clone", "--branch", cfg_.branch, cfg_.repo_url, cfg_.local_clone_dir.string()},
            {}
        );
        return;
    }

    run_git_checked({"fetch", "origin", cfg_.branch}, cfg_.local_clone_dir);
    run_git_checked({"checkout", cfg_.branch}, cfg_.local_clone_dir);
    run_git_checked({"pull", "--rebase", "--autostash", "origin", cfg_.branch}, cfg_.local_clone_dir);
}

bool GitSync::commit_and_push(
    const std::vector<std::filesystem::path>& rel_paths,
    const std::string& commit_message
) const {
    if (rel_paths.empty()) return false;

    std::vector<std::string> add_args = {"add", "--"};
    for (const auto& p : rel_paths) {
        add_args.push_back(p.generic_string());
    }
    run_git_checked(add_args, cfg_.local_clone_dir);

    // Check if anything is actually staged.
    ProcessResult diff = run_process(
        {"git", "diff", "--cached", "--quiet"},
        cfg_.local_clone_dir,
        {{"GIT_TERMINAL_PROMPT", "0"}}
    );
    if (diff.exit_code == 0) {
        return false;
    }

    run_git_checked({"commit", "-m", commit_message}, cfg_.local_clone_dir);

    if (cfg_.auto_push) {
        // Rebase right before push to avoid conflicts if remote advanced during GPU job.
        run_git_checked({"pull", "--rebase", "--autostash", "origin", cfg_.branch}, cfg_.local_clone_dir);
        run_git_checked({"push", "origin", cfg_.branch}, cfg_.local_clone_dir);
    }
    return true;
}

} // namespace comfy3d
