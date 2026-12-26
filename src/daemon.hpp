// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "config.hpp"

#include <atomic>
#include <filesystem>
#include <string>
#include <vector>

namespace comfy3d {

struct InboxJob {
    std::string asset_id;
    bool is_directory = false;
    bool is_turnaround_sheet = false;
    std::vector<std::filesystem::path> source_files;
    std::filesystem::path meta_file;
    std::string input_sha256;
};

struct CycleReport {
    int discovered = 0;
    int skipped = 0;
    int succeeded = 0;
    int failed = 0;
};

class HarnessDaemon {
public:
    explicit HarnessDaemon(HarnessConfig cfg);

    std::vector<InboxJob> scan_inbox(const std::filesystem::path& repo_root) const;
    CycleReport run_once() const;
    void watch(std::atomic<bool>& stop_flag) const;

private:
    HarnessConfig cfg_;
};

} // namespace comfy3d
